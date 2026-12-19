# sbpipe — Bài tập lớn Lập trình điều khiển thiết bị

Vũ Chí Anh Tuấn — 23020879. Nền tảng đã kiểm thử: **Ubuntu 24.04 x86-64 trong QEMU, Linux 7.0.0-sbpipe, 4 vCPU, RAM 2 GiB**. Bộ test cũng giữ hỗ trợ QEMU ARM64 virt, nhưng lần thực nghiệm này sử dụng nhánh Ubuntu x86-64 của đề.

## Trạng thái bàn giao

Kết quả dưới đây và hai báo cáo ghi nhận lần chạy ngày 14/12/2026. Sau lần đó, script đã bổ sung kiểm tra gỡ module, đối chiếu từng dòng PASS và ghi mã thoát của bản lỗi. Bộ thu log mới đã kiểm tra lại dữ liệu cũ. Cần chạy lại máy ảo với script mới để xác nhận các thay đổi này. Khi dùng ảnh QEMU đã chuẩn bị trước đó, hãy tạo lại ảnh theo [hướng dẫn Linux 7](vm/README-Linux7.md) để cập nhật script trong guest.

**17/17 nhóm test PASS**, 81 dòng kết quả PASS, `exit_code=0` trong lần chạy `run-20261214T080926Z-202` ngày 14/12/2026. Build driver/test không có warning; kernel bật PROVE_LOCKING, DEBUG_MUTEXES và DEBUG_ATOMIC_SLEEP. Không có Oops/BUG/WARNING hoặc mất kmsg trong khoảng chạy test.

| Thiết bị | Thời gian stress | Record ghi / đọc | Luồng |
|---|---:|---:|---|
| sbpipe0 | 60.071 s | 3,241,078 / 3,241,078 | 4 ghi + 4 đọc |
| sbpipe1 | 60.044 s | 3,128,586 / 3,128,586 | 4 ghi + 4 đọc |

Không phát hiện payload sai, thiếu hoặc trùng sequence. Mutant cố ý chờ trong khi giữ mutex bị T04 phát hiện bằng timeout 124. Log gốc của lần cuối nằm trong `evidence/run-20261214T080926Z-202/`; archive truyền nguyên byte từ guest là `evidence/guest-evidence-linux7.tar.gz`. Phụ lục báo cáo giữ toàn bộ log cuối và dmesg.

Kernel, driver và test được build trong WSL; guest chạy binary đã biên dịch, kiểm tra SHA-256 trước khi nạp. Lần boot thu log cuối dùng `systemd.mask=serial-getty@ttyS0.service` để dịch vụ đăng nhập không giành console serial. QEMU không có card mạng trong lúc kiểm thử.

Hướng dẫn mới: `vm/README-Linux7.md`. Script chuẩn bị tạo riêng kernel, bản sao disk, driver và test đã biên dịch; guest có thể chạy test hoàn toàn offline bằng `PREBUILT=1`. Manifest SHA-256 và kernel release được kiểm tra trước khi nạp module.

Gói ZIP kèm `sbpipe.ko`, ba executable trong `tests/` và thư mục `prebuilt/` đúng bản đã kiểm thử. Trong guest 7.0.0-sbpipe, giải nén gói rồi chạy `sudo env PREBUILT=1 bash run_tests.sh`. Các binary này không được commit vào Git; khi clone repository, dùng Makefile để build lại hoặc chạy script chuẩn bị trong WSL.

Kiểm tra ngữ pháp C trên Windows trước đó được giữ làm log phát triển; kết luận đạt ở trên dựa vào build Linux và runtime thực tế.

## Các file chính

- `sbpipe.c`: module hai thiết bị, mutex/wait queue riêng, FIFO và atomic write <=64 byte.
- `original/simplebuf_lab5.c`: mã nền trích từ đúng báo cáo Lab5 cá nhân; nguồn ở `original/PROVENANCE.md`.
- `tests/test_sbpipe.c`: các test chức năng T02–T11 và kiểm thử nhiều tiến trình T15.
- `tests/stress_sbpipe.c`: 4 writers + 4 readers, kiểm chứng đủ từng record 64 byte.
- `tests/kmsg_watch.c`: theo dõi toàn bộ thông báo kernel mới, phát hiện cả mất log.
- `run_tests.sh`: build warning-as-error, test 64/65/4096 byte, stress >=60 giây trên mỗi thiết bị, thử rmmod và mutant.
- `docs/Bao_cao_sbpipe.docx`: báo cáo Word theo mẫu, kèm kết quả kiểm thử và phụ lục log.
- `docs/TEST_CASES.md`: điều kiện đầu, bước chạy và tiêu chí của mỗi case; bảng phủ yêu cầu.
- `vm/README.md`: chuẩn bị QEMU ARM64 trên Windows.
- `tools/build_report.py`: sinh PDF 12 pt, tối đa 10 trang phần chính; khi có run thật sẽ đính kèm toàn bộ log vào phụ lục.

## Chuẩn bị và chạy trong guest

Xem `vm/README-Linux7.md` cho nhánh đã kiểm thử; `vm/README.md` cho nhánh ARM64. Cần nền tảng được đề cho phép, /dev/kmsg, sysfs, devtmpfs, Bash và GNU coreutils. Build tại guest cần GCC/pthreads, make, kmod và kernel headers/build tree khớp `uname -r`.

```sh
uname -r
uname -m
getconf _NPROCESSORS_ONLN
make
sudo bash run_tests.sh
echo $?
```

Chỉ mã thoát **0** cùng dòng `ALL TESTS PASS` mới chứng minh suite đã hoàn thành. Script tự build nên lệnh `make` riêng là tùy chọn. Dùng `KDIR=/path/to/kernel/build sudo -E bash run_tests.sh` nếu tree không nằm ở /lib/modules/.../build. Mặc định mỗi stress chạy ít nhất 60 giây, một lần trên sbpipe0 và một lần trên sbpipe1; có thể tăng bằng `sudo env STRESS_SECONDS=120 bash run_tests.sh`.

Muốn thao tác module riêng:

```sh
sudo insmod sbpipe.ko capacity=4096
ls -l /dev/sbpipe0 /dev/sbpipe1
cat /sys/class/sbpipe/sbpipe{0,1}/dev
sudo rmmod sbpipe
```

Không chạy suite khi đã có module sbpipe của lần làm việc khác. Script sẽ dừng ở preflight thay vì gỡ module đó. Không dùng rmmod -f.

## Quy ước I/O

`capacity` mặc định 4096; chấp nhận 64..16777216, nhỏ hơn 64 bị EINVAL vì một write 64 byte phải có khả năng vừa nguyên lần. Giới hạn trên tránh cấp phát vô hạn; lỗi cấp phát trả ENOMEM. Không có buffer reset khi open/close. Đọc tiêu thụ dữ liệu cũ nhất; buffer sống đến rmmod.

Open không làm rendezvous như FIFO hệ thống: mở đọc/ghi thành công ngay. Khi rỗng, read trả 0 nếu không có **open file description** có FMODE_WRITE; O_RDWR tự tính là một writer. dup/fork không tăng số writer trong driver; release chỉ chạy sau tham chiếu cuối cùng. Có dữ liệu thì đọc hết trước, kể cả khi writer đã đóng.

Write >64 byte chấp nhận min(request,free); write 1..64 byte chỉ chấp nhận toàn bộ hoặc chờ/EAGAIN khi chưa đủ chỗ. Không có quy định EPIPE/SIGPIPE khi không còn reader trong đề nên driver vẫn cho ghi đến khi đầy. Read/write len=0 trả 0. Khi buffer cho phép truyền, con trỏ lỗi trả EFAULT và ring giữ nguyên; dữ liệu ở vùng đích user có thể đã bị chép một phần khi read lỗi. Lỗi chờ ngắt bởi signal trả ERESTARTSYS trong kernel; test không bật SA_RESTART để quan sát EINTR ở user space.

poll báo POLLIN khi có dữ liệu, POLLOUT khi còn ít nhất một byte trống, thêm POLLHUP khi không còn writer. POLLOUT không hứa một yêu cầu atomic 64 byte sẽ vừa; ứng dụng vẫn xử lý EAGAIN. lseek trả ESPIPE nhờ stream_open. Mutex bảo vệ cả các lần user copy; không giữ mutex qua wait_event ở bản đúng.

## Log và báo cáo

Mỗi lần chạy tạo thư mục mới `evidence/run-.../`: environment.txt, build.log, functional-*.log, stress-*.log, mutant-build.log, mutant-test.log, results.tsv, kmsg.raw, dmesg.initial.raw, dmesg.final.raw, exit-status.txt và console.log. Không xóa dmesg toàn hệ thống. Watcher đọc từ cuối /dev/kmsg và được xác nhận đã sẵn sàng trước lần nạp module đầu tiên; EPIPE do kernel log ring bị ghi đè cũng làm suite fail.

Để sinh lại báo cáo từ log thực tế, cài ReportLab trong môi trường sinh báo cáo, rồi chạy:

```sh
python3 tools/build_report.py --run evidence/run-20261214T080926Z-202 --repo-url https://github.com/vuchianhtuan/BTLLapTrinhDieuKhienThietBi.git
```

Giữ nguyên log gốc trong thư mục đó và nộp kèm ZIP; phụ lục PDF là cách trình bày văn bản log, file gốc mới bảo toàn chính xác byte. Khi chưa có run, chạy `python3 tools/build_report.py` sẽ sinh bản NOT_RUN.

## Git

Mã nguồn, bộ kiểm thử, bằng chứng chạy và báo cáo được quản lý tại:

https://github.com/vuchianhtuan/BTLLapTrinhDieuKhienThietBi

Nhánh chính: `main`. Sao chép repository bằng:

```sh
git clone https://github.com/vuchianhtuan/BTLLapTrinhDieuKhienThietBi.git
cd BTLLapTrinhDieuKhienThietBi
```

`docs/sbpipe_history.bundle` lưu lịch sử phát triển cục bộ từ mã Lab5 gốc đến lần kiểm thử Linux 7.0 hoàn tất. Có thể mở lịch sử riêng bằng:

```sh
git clone docs/sbpipe_history.bundle sbpipe-development-history
```

Bản PDF và bản DOCX nằm trong `docs/`. Các file bằng chứng trong `evidence/` giữ nguyên byte của lần chạy cuối. Repository không kèm ảnh đĩa QEMU hoặc binary module/test; xem Makefile và hướng dẫn môi trường để biên dịch lại.
