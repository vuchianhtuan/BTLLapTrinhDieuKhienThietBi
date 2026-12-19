# Ubuntu x86-64 / Linux 7.0 trong QEMU

Đây là nhánh nền tảng Ubuntu x86-64 Linux 7.0 của đề. WSL dùng để build; kernel 7.0 được boot trong QEMU. Không thay kernel WSL hoặc sửa disk Lab gốc.

## Đã xác nhận

- Người dùng đã cài build-essential, bc, bison, flex, libssl-dev, libelf-dev, libncurses-dev, cpio, rsync, xz-utils, kmod và python3 trong Ubuntu WSL.
- `D:\LDD_Project\linux-7.0.tar.xz` có SHA-256 `bb7f6d80b387c757b7d14bb93028fcb90f793c5c0d367736ee815a100b3891f0`, khớp file `sha256sums.asc.txt` đã tải.
- WSL hoạt động trong terminal thường của người dùng; lệnh WSL của phiên tự động hóa vẫn trả E_ACCESSDENIED.

## Bước cần chạy trong terminal WSL thường

Tắt QEMU Lab cũ bằng `sudo poweroff` trong guest nếu đang chạy, để bản sao disk nhất quán. Sau đó trong Ubuntu WSL:

```bash
bash "/mnt/c/Users/tuanv/OneDrive/Documents/ChatGPT/Điều khiển thiết bị/sbpipe_project/tools/prepare_linux7_wsl.sh"
```

Script kiểm tra cú pháp Bash và SHA-256 trước, rồi:

1. Dùng thư mục build riêng `~/OS_Labs/sbpipe-linux7`, kế thừa `.config` của Lab cũ nếu có.
2. Bật virtio/ext4/serial built-in và các tùy chọn debug lock/sleep; đồng bộ cấu hình bằng syncconfig/prepare rồi lấy release thật từ Kbuild. Bộ mã nguồn Linux 7.0 có tên nền `7.0.0`, nên release dự kiến là `7.0.0-sbpipe`.
3. Build kernel, sbpipe, test C và mutant với warning-as-error cho phần bài tập.
4. Sao chép `~/rootfs.img` vào disk riêng; kiểm tra và mở rộng bản sao lên ít nhất 12 GiB.
5. Nạp modules kernel và payload test vào bản sao, tạo dịch vụ tự kiểm thử khi có `sbpipe.autorun=1`.
6. Xuất qcow2, bzImage, log build và manifest vào `C:\Users\tuanv\AppData\Local\Temp\sbpipe-linux7\<run-id>`.

Mật khẩu sudo có thể được hỏi ở bước mount bản sao disk. Kernel build lần đầu có thể mất nhiều phút tùy cấu hình; script in tiến độ thật. Không đóng terminal. Cần khoảng 15 GiB trở lên trong filesystem WSL; disk raw được tạo dạng sparse và bản xuất dùng qcow2.

Nếu có lỗi, gửi phần cuối log từ dòng lỗi đầu tiên. Script dừng ngay và giữ log, không gán PASS cho runtime. Nếu cần thay đường dẫn Lab: dùng biến `LAB_ROOTFS`, `LAB_CONFIG`, `WORK_DIR` hoặc `DOWNLOADS_DIR` khi gọi script. Chỉ dùng WORK_DIR riêng không có dấu cách.

## Bước tự động hóa sau khi chuẩn bị xong

Script ghi `vm/linux7-ready.json` vào dự án. Lúc đó có thể chạy PowerShell:

```powershell
& '.\vm\Start-QemuLinux7.ps1'
```

QEMU dùng disk mới, 4 vCPU, RAM 2 GiB, tắt card mạng và không dùng `-snapshot`. Guest tự chạy toàn suite bằng binary đã build trong WSL. Nó truyền nguyên archive log qua serial rồi tự poweroff. `tools/collect_serial.py` xác nhận SHA-256, giải nén log an toàn và kiểm tra mã thoát. Dữ liệu test và dmesg được giữ nguyên trong archive.

Chỉ `suite_exit=0`, receipt `exit_code=0` và đầy đủ kết quả từng case mới là bằng chứng đạt. Build thành công chưa đồng nghĩa driver đã qua kiểm thử.
