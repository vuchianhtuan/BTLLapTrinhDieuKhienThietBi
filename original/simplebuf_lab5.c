// SPDX-License-Identifier: GPL-2.0
#include <linux/module.h>
#include <linux/init.h>
#include <linux/kernel.h>
#include <linux/fs.h>
#include <linux/cdev.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/uaccess.h>
#include <linux/errno.h>
#include <linux/string.h>

#define DEVICE_NAME "simplebuf"
#define DEVICE_COUNT 2
#define BUFFER_SIZE 128

struct simplebuf_device {
    struct cdev cdev;
    dev_t devt;
    char buffer[BUFFER_SIZE];
    size_t data_size;
};

static struct simplebuf_device devices[DEVICE_COUNT];
static dev_t first_dev;
static struct class *sbclass;

static int simplebuf_open(struct inode *inode, struct file *filp)
{
    struct simplebuf_device *dev;
    dev = container_of(inode->i_cdev, struct simplebuf_device, cdev);
    filp->private_data = dev;
    pr_info("simplebuf: opened minor=%u\n", MINOR(dev->devt));
    return 0;
}

static int simplebuf_release(struct inode *inode, struct file *filp)
{
    struct simplebuf_device *dev = filp->private_data;
    pr_info("simplebuf: released minor=%u\n", MINOR(dev->devt));
    return 0;
}


static ssize_t simplebuf_read(struct file *filp, char __user *buf,
                             size_t count, loff_t *ppos)
{
    struct simplebuf_device *dev = filp->private_data;
    size_t available, not_copied, copied;

    if (count == 0)
        return 0;
    if (*ppos < 0 || *ppos > (loff_t)BUFFER_SIZE)
        return -EINVAL;
    if (*ppos >= (loff_t)dev->data_size) {
        pr_info("simplebuf: minor=%u EOF, offset=%lld\n",
                MINOR(dev->devt), (long long)*ppos);
        return 0;
    }

    available = dev->data_size - (size_t)*ppos;
    if (count > available)
        count = available;
    not_copied = copy_to_user(buf, dev->buffer + (size_t)*ppos, count);
    copied = count - not_copied;
    if (copied == 0)
        return -EFAULT;
    *ppos += copied;
    pr_info("simplebuf: minor=%u read %zu bytes, offset=%lld\n",
            MINOR(dev->devt), copied, (long long)*ppos);
    return copied;
}

static ssize_t simplebuf_write(struct file *filp, const char __user *buf,
                              size_t count, loff_t *ppos)
{
    struct simplebuf_device *dev = filp->private_data;
    char temp[BUFFER_SIZE];
    size_t available, not_copied, copied;

    if (count == 0)
        return 0;
    if (*ppos < 0 || *ppos > (loff_t)BUFFER_SIZE)
        return -EINVAL;
    if (*ppos == (loff_t)BUFFER_SIZE) {
        pr_info("simplebuf: minor=%u write failed, ENOSPC\n", MINOR(dev->devt));
        return -ENOSPC;
    }
    available = BUFFER_SIZE - (size_t)*ppos;
    if (count > available)
        count = available;
    not_copied = copy_from_user(temp, buf, count);
    copied = count - not_copied;
    if (copied == 0)
        return -EFAULT;
    memcpy(dev->buffer + (size_t)*ppos, temp, copied);
    *ppos += copied;
    if (*ppos > (loff_t)dev->data_size)
        dev->data_size = (size_t)*ppos;
    pr_info("simplebuf: minor=%u write %zu bytes, offset=%lld, data_size=%zu\n",
            MINOR(dev->devt), copied, (long long)*ppos, dev->data_size);
    return copied;
}

static loff_t simplebuf_llseek(struct file *filp, loff_t offset, int whence)
{
    struct simplebuf_device *dev = filp->private_data;
    loff_t base, new_pos;

    switch (whence) {
    case SEEK_SET:
        base = 0;
        break;
    case SEEK_CUR:
        base = filp->f_pos;
        break;
    case SEEK_END:
        base = (loff_t)dev->data_size;
        break;
    default:
        return -EINVAL;
    }
    if (offset < -base || offset > (loff_t)dev->data_size - base)
        return -EINVAL;
    new_pos = base + offset;
    pr_info("simplebuf: minor=%u seek %lld -> %lld, whence=%d\n",
            MINOR(dev->devt), (long long)filp->f_pos, (long long)new_pos, whence);
    filp->f_pos = new_pos;
    return new_pos;
}


static const struct file_operations simplebuf_fops = {
    .owner   = THIS_MODULE,
    .open    = simplebuf_open,
    .release = simplebuf_release,
    .read    = simplebuf_read,
    .write   = simplebuf_write,
    .llseek  = simplebuf_llseek,
};

static int __init simplebuf_init(void)
{
    struct device *dev;
    int ret, i;
    int added = 0;
    int created = 0;

    ret = alloc_chrdev_region(&first_dev, 0, DEVICE_COUNT, DEVICE_NAME);
    if (ret < 0)
        return ret;

    /* Initialize and register independent cdev objects */
    for (i = 0; i < DEVICE_COUNT; i++) {
        devices[i].devt = MKDEV(MAJOR(first_dev), i);
        devices[i].data_size = 0;
        memset(devices[i].buffer, 0, BUFFER_SIZE);
        cdev_init(&devices[i].cdev, &simplebuf_fops);
        devices[i].cdev.owner = THIS_MODULE;
        ret = cdev_add(&devices[i].cdev, devices[i].devt, 1);
        if (ret < 0)
            goto err_cdev;
        added++;
    }

    /* Create the common device class */
    sbclass = class_create(THIS_MODULE, DEVICE_NAME);
    if (IS_ERR(sbclass)) {
        ret = PTR_ERR(sbclass);
        goto err_cdev;
    }

    /* Create two device objects */
    for (i = 0; i < DEVICE_COUNT; i++) {
        dev = device_create(sbclass, NULL, devices[i].devt, NULL,
                            "simplebuf%d", i);
        if (IS_ERR(dev)) {
            ret = PTR_ERR(dev);
            goto err_devices;
        }
        created++;
        pr_info("simplebuf: registered simplebuf%d (major=%u, minor=%u)\n",
                i, MAJOR(devices[i].devt), MINOR(devices[i].devt));
    }
    pr_info("simplebuf: two independent buffers ready\n");
    return 0;
err_devices:
    while (created > 0) {
        created--;
        device_destroy(sbclass, devices[created].devt);
    }
    class_destroy(sbclass);
err_cdev:
    while (added > 0) {
        added--;
        cdev_del(&devices[added].cdev);
    }
    unregister_chrdev_region(first_dev, DEVICE_COUNT);
    return ret;
}

static void __exit simplebuf_exit(void)
{
    int i;
    for (i = DEVICE_COUNT - 1; i >= 0; i--) {
        device_destroy(sbclass, devices[i].devt);
        pr_info("simplebuf: destroyed simplebuf%d\n", i);
    }
    class_destroy(sbclass);
    for (i = DEVICE_COUNT - 1; i >= 0; i--)
        cdev_del(&devices[i].cdev);
    unregister_chrdev_region(first_dev, DEVICE_COUNT);
    pr_info("simplebuf: unregistered all devices\n");
}

module_init(simplebuf_init);
module_exit(simplebuf_exit);
MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("Modern simplebuf driver - two independent devices");
