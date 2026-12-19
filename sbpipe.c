// SPDX-License-Identifier: GPL-2.0
/* Derived from the student's Lab5, exercise 3; see original/PROVENANCE.md. */
#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/string.h>
#include <linux/errno.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/uaccess.h>
#include <linux/mutex.h>
#include <linux/wait.h>
#include <linux/poll.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <linux/version.h>

#define DEVICE_COUNT 2
#define ATOMIC_BYTES 64
#define MAX_CAPACITY (16U * 1024U * 1024U)

static unsigned int capacity = 4096;
module_param(capacity, uint, 0444);
MODULE_PARM_DESC(capacity, "Per-device bytes, 64..16777216 (default 4096)");

struct sbpipe_device {
	struct cdev cdev;
	dev_t devt;
	u8 *buffer;
	size_t head, tail, count;
	unsigned int writers;
	struct mutex lock;
	wait_queue_head_t readable, writable;
};

static struct sbpipe_device devices[DEVICE_COUNT];
static dev_t first_dev;
static struct class *sbclass;

static int sbpipe_open(struct inode *inode, struct file *file)
{
	struct sbpipe_device *dev;
	int ret;

	dev = container_of(inode->i_cdev, struct sbpipe_device, cdev);
	ret = stream_open(inode, file);
	if (ret)
		return ret;
	if (mutex_lock_interruptible(&dev->lock))
		return -ERESTARTSYS;
	file->private_data = dev;
	if (file->f_mode & FMODE_WRITE)
		WRITE_ONCE(dev->writers, dev->writers + 1);
	mutex_unlock(&dev->lock);
	wake_up_interruptible(&dev->readable);
	return 0;
}

static int sbpipe_release(struct inode *inode, struct file *file)
{
	struct sbpipe_device *dev = file->private_data;

	mutex_lock(&dev->lock);
	if (file->f_mode & FMODE_WRITE)
		WRITE_ONCE(dev->writers, dev->writers - 1);
	mutex_unlock(&dev->lock);
	/* Also wake empty readers/pollers when the last writer disappears. */
	wake_up_interruptible(&dev->readable);
	return 0;
}

static ssize_t sbpipe_read(struct file *file, char __user *buf,
			   size_t len, loff_t *ppos)
{
	struct sbpipe_device *dev = file->private_data;
	size_t n, first;
	int ret;

	if (!len)
		return 0;
	for (;;) {
		if (mutex_lock_interruptible(&dev->lock))
			return -ERESTARTSYS;
		if (dev->count)
			break;
		if (!dev->writers) {
			mutex_unlock(&dev->lock);
			return 0;
		}
		if (file->f_flags & O_NONBLOCK) {
			mutex_unlock(&dev->lock);
			return -EAGAIN;
		}
#ifndef SBPIPE_BAD_WAIT
		mutex_unlock(&dev->lock);
#endif
		/* Correct build holds NO device lock while waiting. */
		ret = wait_event_interruptible(dev->readable,
			READ_ONCE(dev->count) || !READ_ONCE(dev->writers));
#ifdef SBPIPE_BAD_WAIT
		/* Deliberate mutant: the writer needs the mutex we retained. */
		mutex_unlock(&dev->lock);
#endif
		if (ret)
			return -ERESTARTSYS;
		/* A competing reader may have won: lock and recheck. */
	}

	n = min(len, dev->count);
	first = min(n, (size_t)capacity - dev->head);
	/* Do not consume ANY bytes until BOTH user copies succeed.
	 * The user destination may be partly modified on EFAULT; ring stays intact.
	 * A mutex, unlike a spinlock, permits the user-copy page fault to sleep.
	 */
	if (copy_to_user(buf, dev->buffer + dev->head, first) ||
	    (n > first && copy_to_user(buf + first, dev->buffer, n - first))) {
		mutex_unlock(&dev->lock);
		return -EFAULT;
	}
	dev->head = (dev->head + n) % capacity;
	WRITE_ONCE(dev->count, dev->count - n);
	mutex_unlock(&dev->lock);
	wake_up_interruptible(&dev->writable);
	return n;
}

static ssize_t sbpipe_write(struct file *file, const char __user *buf,
			    size_t len, loff_t *ppos)
{
	struct sbpipe_device *dev = file->private_data;
	size_t n, need, first;
	u8 *temp;
	ssize_t result;
	int ret;

	if (!len)
		return 0;
	/* Small writes wait for the WHOLE request, including O_NONBLOCK. */
	need = len <= ATOMIC_BYTES ? len : 1;
	for (;;) {
		if (mutex_lock_interruptible(&dev->lock))
			return -ERESTARTSYS;
		if ((size_t)capacity - dev->count >= need)
			break;
		mutex_unlock(&dev->lock);
		if (file->f_flags & O_NONBLOCK)
			return -EAGAIN;
		ret = wait_event_interruptible(dev->writable,
			(size_t)capacity - READ_ONCE(dev->count) >= need);
		if (ret)
			return -ERESTARTSYS;
	}

	n = min(len, (size_t)capacity - dev->count);
	/* Stage exactly the bytes this call will accept. No ring state changes
	 * until copy_from_user succeeds in full, even across a page fault.
	 */
	temp = kvmalloc(n, GFP_KERNEL);
	if (!temp) {
		result = -ENOMEM;
		goto out_unlock;
	}
	if (copy_from_user(temp, buf, n)) {
		result = -EFAULT;
		goto out_free;
	}
	first = min(n, (size_t)capacity - dev->tail);
	memcpy(dev->buffer + dev->tail, temp, first);
	memcpy(dev->buffer, temp + first, n - first);
	dev->tail = (dev->tail + n) % capacity;
	WRITE_ONCE(dev->count, dev->count + n);
	result = n;
out_free:
	kvfree(temp);
out_unlock:
	mutex_unlock(&dev->lock);
	if (result > 0)
		wake_up_interruptible(&dev->readable);
	return result;
}

static __poll_t sbpipe_poll(struct file *file, poll_table *wait)
{
	struct sbpipe_device *dev = file->private_data;
	__poll_t mask = 0;

	/* Register before the locked snapshot, so no readiness transition is lost. */
	poll_wait(file, &dev->readable, wait);
	poll_wait(file, &dev->writable, wait);
	mutex_lock(&dev->lock);
	if ((file->f_mode & FMODE_READ) && dev->count)
		mask |= EPOLLIN | EPOLLRDNORM;
	if ((file->f_mode & FMODE_WRITE) && dev->count < capacity)
		mask |= EPOLLOUT | EPOLLWRNORM;
	if ((file->f_mode & FMODE_READ) && !dev->writers)
		mask |= EPOLLHUP;
	mutex_unlock(&dev->lock);
	return mask;
}

static const struct file_operations sbpipe_fops = {
	.owner = THIS_MODULE,
	.open = sbpipe_open,
	.release = sbpipe_release,
	.read = sbpipe_read,
	.write = sbpipe_write,
	.poll = sbpipe_poll,
	/* stream_open clears FMODE_LSEEK/PREAD/PWRITE: VFS returns ESPIPE. */
};

static int __init sbpipe_init(void)
{
	struct device *node;
	int i, ret, added = 0, created = 0;

	/* A 64-byte atomic write cannot fit in a smaller buffer. */
	if (capacity < ATOMIC_BYTES || capacity > MAX_CAPACITY)
		return -EINVAL;
	/* Allocate all state BEFORE publishing the first cdev. */
	for (i = 0; i < DEVICE_COUNT; i++) {
		devices[i].buffer = kvzalloc(capacity, GFP_KERNEL);
		if (!devices[i].buffer) {
			ret = -ENOMEM;
			goto err_buffers;
		}
		mutex_init(&devices[i].lock);
		init_waitqueue_head(&devices[i].readable);
		init_waitqueue_head(&devices[i].writable);
	}
	ret = alloc_chrdev_region(&first_dev, 0, DEVICE_COUNT, "sbpipe");
	if (ret)
		goto err_buffers;
#if LINUX_VERSION_CODE >= KERNEL_VERSION(6, 4, 0)
	sbclass = class_create("sbpipe");
#else
	sbclass = class_create(THIS_MODULE, "sbpipe");
#endif
	if (IS_ERR(sbclass)) {
		ret = PTR_ERR(sbclass);
		goto err_region;
	}
	for (i = 0; i < DEVICE_COUNT; i++) {
		devices[i].devt = MKDEV(MAJOR(first_dev), MINOR(first_dev) + i);
		cdev_init(&devices[i].cdev, &sbpipe_fops);
		devices[i].cdev.owner = THIS_MODULE;
		ret = cdev_add(&devices[i].cdev, devices[i].devt, 1);
		if (ret)
			goto err_devices;
		added++;
		node = device_create(sbclass, NULL, devices[i].devt, NULL,
				     "sbpipe%d", i);
		if (IS_ERR(node)) {
			ret = PTR_ERR(node);
			goto err_devices;
		}
		created++;
	}
	pr_info("sbpipe: major=%u devices=%d capacity=%u atomic=%d\n",
		MAJOR(first_dev), DEVICE_COUNT, capacity, ATOMIC_BYTES);
	return 0;
err_devices:
	while (created-- > 0)
		device_destroy(sbclass, devices[created].devt);
	while (added-- > 0)
		cdev_del(&devices[added].cdev);
	class_destroy(sbclass);
err_region:
	unregister_chrdev_region(first_dev, DEVICE_COUNT);
err_buffers:
	for (i = 0; i < DEVICE_COUNT; i++)
		kvfree(devices[i].buffer);
	return ret;
}

static void __exit sbpipe_exit(void)
{
	int i;

	for (i = DEVICE_COUNT - 1; i >= 0; i--) {
		device_destroy(sbclass, devices[i].devt);
		cdev_del(&devices[i].cdev);
	}
	class_destroy(sbclass);
	unregister_chrdev_region(first_dev, DEVICE_COUNT);
	for (i = 0; i < DEVICE_COUNT; i++)
		kvfree(devices[i].buffer);
	pr_info("sbpipe: removed\n");
}

module_init(sbpipe_init);
module_exit(sbpipe_exit);
MODULE_LICENSE("GPL");
MODULE_AUTHOR("Vu Chi Anh Tuan");
MODULE_DESCRIPTION("Two independent concurrent FIFO character devices");
