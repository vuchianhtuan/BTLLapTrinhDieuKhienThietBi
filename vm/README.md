# QEMU ARM64 virt trên Windows

Đây là cấu hình cần chuẩn bị; chưa có guest ARM64 đã cài sẵn trong gói mã.

1. Lấy ISO **arm64**, không phải amd64, từ https://www.debian.org/distrib/netinst và kiểm tra checksum theo trang phát hành. Debian được dùng theo nhánh nền tảng QEMU ARM64 virt của đề; nhánh này không ấn định phiên bản kernel 7.0.
2. Trong PowerShell tại thư mục bạn muốn lưu VM:

```powershell
& 'C:\Program Files\qemu\qemu-img.exe' create -f qcow2 sbpipe-arm64.qcow2 16G
```

3. Khởi động trình cài đặt bằng script trong gói, thay đường dẫn ISO bằng file thực tế:

```powershell
.\vm\Start-QemuArm64.ps1 -Disk .\sbpipe-arm64.qcow2 -InstallerIso .\debian-arm64-netinst.iso
```

Cài hệ thống tối thiểu, chọn **SSH server** và **standard system utilities**, không cần desktop. Tạo tài khoản thường có sudo, hoặc thao tác bằng root trong guest. Script dành 4 vCPU, RAM 2 GiB, dùng TCG và giữ thay đổi trên disk qcow2. Firmware vars được sao chép riêng cạnh disk. Cổng SSH host 2224 tránh đụng môi trường Lab cũ ở 2222.

4. Sau khi cài xong, tắt guest rồi chạy lại không truyền InstallerIso:

```powershell
.\vm\Start-QemuArm64.ps1 -Disk .\sbpipe-arm64.qcow2
ssh -p 2224 student@localhost
```

`student` là ví dụ; dùng tài khoản bạn đã tạo. Trong guest:

```sh
sudo apt-get update
sudo apt-get install build-essential linux-headers-$(uname -r) kmod python3
uname -r
uname -m
getconf _NPROCESSORS_ONLN
tr '\0' '\n' </proc/device-tree/compatible
```

Kết quả phải là aarch64, >=2 CPU và compatible có `linux,dummy-virt`. Nếu apt không có headers trùng kernel đang chạy, cập nhật kernel/headers, reboot rồi đối chiếu lại. Không dùng headers x86-64 hoặc vermagic từ Lab cũ.

5. Chuyển thư mục sbpipe_project từ Windows sang guest qua SCP:

```powershell
scp -P 2224 -r .\sbpipe_project student@localhost:~/
```

Trong guest: `cd ~/sbpipe_project` rồi `sudo bash run_tests.sh`.

## Kernel debug

Để có bằng chứng mạnh về lock/sleep, nên build và boot kernel ARM64 có `CONFIG_DEBUG_KERNEL=y`, `CONFIG_DEBUG_ATOMIC_SLEEP=y`, `CONFIG_PROVE_LOCKING=y`, `CONFIG_DEBUG_MUTEXES=y`, `CONFIG_LOCKDEP=y`, `CONFIG_MODULES=y`, `CONFIG_MODULE_UNLOAD=y`, `CONFIG_DEVTMPFS=y`, `CONFIG_DEVTMPFS_MOUNT=y`. Giữ nguyên kernel build tree để Kbuild module trùng với kernel đó. Có thể bật KASAN hoặc KCSAN trong các lần kiểm thử riêng; không cần bật cả hai cùng lúc.

Script lưu cấu hình kernel vào environment.txt nếu guest công bố. Dù có bật debug hay không, mọi Oops/BUG/WARNING phát sinh trong khoảng chạy test đều làm suite thất bại. Không suy diễn 'không có WARNING' thành đã chạy lockdep nếu cấu hình không bật.
