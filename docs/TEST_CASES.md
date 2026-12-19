# Thiết kế kiểm thử sbpipe

Mỗi case chưa chạy có trạng thái NOT_RUN; kết quả thật do run_tests.sh ghi vào evidence/run-.../.

## T01 — Đăng ký và tham số

- Yêu cầu: Hai node tự động, major động, minor 0/1, capacity riêng.
- Ban đầu: Chưa có module; chạy root trong Ubuntu x86-64 Linux 7.0, 4 vCPU.
- Thực hiện: Nạp không tham số để xác nhận mặc định 4096; thử 64, 65 và 4096; đối chiếu stat, sysfs và /proc/devices.
- Đạt: Hai character node có cùng major, minor 0/1; capacity đúng tham số; không dùng mknod.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T02 — Stream và độ dài 0

- Yêu cầu: open gọi stream_open; lseek trả ESPIPE.
- Ban đầu: Thiết bị rỗng, mở O_RDWR|O_NONBLOCK.
- Thực hiện: Gọi lseek với SET/CUR/END; gọi read/write độ dài 0.
- Đạt: Cả ba seek trả -1/ESPIPE; read/write 0 trả 0.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T03 — FIFO, partial và quay vòng

- Yêu cầu: Read lấy byte cũ nhất, write nhận tối đa chỗ trống.
- Ban đầu: Thiết bị rỗng, dữ liệu kiểm chứng theo vị trí.
- Thực hiện: Ghi capacity+65, đọc capacity-10, ghi tiếp và đọc toàn bộ.
- Đạt: Độ dài trả về đúng; 10 byte cũ đứng trước dữ liệu mới; đọc lại rỗng là EAGAIN.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T04 — Chờ đọc và EOF

- Yêu cầu: Rỗng còn writer thì chờ; rỗng hết writer trả 0.
- Ban đầu: Một reader blocking, một writer giữ mở; /proc theo dõi trạng thái thread.
- Thực hiện: Xác nhận reader ngủ; ghi ABCD rồi join. Lặp lại bằng đóng writer cuối; kiểm tra dup.
- Đạt: Reader nhận đúng ABCD hoặc EOF sau đóng cuối; dup còn mở giữ EAGAIN thay vì EOF.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T05 — Chờ ghi khi đầy

- Yêu cầu: Write ngủ đến khi reader giải phóng chỗ.
- Ban đầu: Buffer đầy ký tự F; writer blocking ghi Z.
- Thực hiện: Xác nhận writer ngủ; đọc 1 byte rồi join và đọc cả buffer.
- Đạt: Writer trả 1 sau khi có chỗ; dữ liệu còn lại là capacity-1 byte F rồi Z.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T06 — Ghi nhỏ nguyên tử

- Yêu cầu: Write 1..64 byte phải nhận toàn bộ, không xen kẽ.
- Ban đầu: Buffer rỗng rồi được làm đầy; writer blocking và nonblocking.
- Thực hiện: Thử mọi độ dài 1..64; khi chỉ trống 63 byte, ghi 64 phải chờ/EAGAIN; giải phóng thêm 1.
- Đạt: Không trả short write cho <=64; không đổi dữ liệu khi EAGAIN; nhận đúng toàn bộ 64 byte.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T07 — O_NONBLOCK

- Yêu cầu: Các thao tác cần chờ do buffer trả EAGAIN.
- Ban đầu: Mở O_RDWR|O_NONBLOCK; lần lượt rỗng và đầy.
- Thực hiện: Read khi rỗng; write khi đầy. Giải phóng 1 byte và write yêu cầu 65 byte.
- Đạt: Hai thao tác đầu trả EAGAIN; write >64 trả đúng 1 byte, không chờ thêm.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T08 — Signal ngắt chờ

- Yêu cầu: Kernel trả ERESTARTSYS khi chờ bị signal ngắt.
- Ban đầu: Handler SIGUSR1 không bật SA_RESTART; read rỗng hoặc write đầy đang ngủ.
- Thực hiện: pthread_kill gửi signal đúng thread; join và kiểm tra dữ liệu còn lại.
- Đạt: User space nhận -1/EINTR ở cả read/write; dữ liệu F trong buffer vẫn nguyên.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T09 — EFAULT có rollback

- Yêu cầu: Con trỏ user lỗi: EFAULT và ring không đổi.
- Ban đầu: Hai trang mmap; trang sau PROT_NONE; buffer có ABCDEFGH.
- Thực hiện: Read/write 8 byte vào trang cấm và qua ranh giới trang. Dịch 17 vị trí mỗi vòng.
- Đạt: Mỗi lần lỗi là EFAULT; đọc lại vẫn đúng 8 byte, không có dữ liệu thêm. Với 64/65/4096, quét đủ vị trí ring.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T10 — poll và đánh thức

- Yêu cầu: Có dữ liệu thì đọc được; có chỗ thì ghi được.
- Ban đầu: Buffer lần lượt rỗng/đầy; poll đang chờ với timeout hữu hạn.
- Thực hiện: Ghi để đánh thức POLLIN; đọc để đánh thức POLLOUT; đóng writer cuối khi poll reader.
- Đạt: Bit readiness đúng; poll được đánh thức, không chỉ snapshot; hết writer có POLLHUP và EOF.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T11 — Hai thiết bị độc lập

- Yêu cầu: Buffer, mutex và wait queue riêng từng minor.
- Ban đầu: Reader thiết bị A đang chờ; thiết bị B rỗng.
- Thực hiện: Ghi/đọc B trong lúc A ngủ; đánh thức A đúng thiết bị. Làm đầy A rồi tiếp tục I/O B.
- Đạt: B không bị A chặn; dữ liệu X/Y/Z đúng thiết bị, A không đọc byte của B.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T12 — Giữ module và dọn tài nguyên

- Yêu cầu: rmmod bị từ chối khi mở; đóng hết thì gỡ sạch.
- Ban đầu: Module đã nạp; ghi lại hai số hiệu sysfs.
- Thực hiện: Giữ fd ở từng node và thử rmmod; đóng rồi gỡ; kiểm tra node/class/dev_t.
- Đạt: Không gỡ được khi fd còn mở; gỡ sau đóng thành công; /dev, sysfs và /proc/devices sạch.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T13 — Stress 4 ghi + 4 đọc

- Yêu cầu: Mỗi byte đúng một lần và small write không xen kẽ.
- Ban đầu: Module mới nạp capacity=4096; record 64 byte chứa id, sequence, payload kiểm chứng.
- Thực hiện: 8 pthread cùng start; ghi/đọc >=60 giây mỗi thiết bị; dừng writers, đóng anchor, drain rồi đối chiếu.
- Đạt: Không short frame, payload sai, duplicate hay thiếu sequence; written=received với mỗi writer; elapsed>=60 s.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T14 — Kernel log và debug

- Yêu cầu: Không Oops, BUG hoặc WARNING trong mọi test.
- Ban đầu: Root mở /dev/kmsg ở cuối log; watcher báo sẵn sàng trước lần nạp đầu.
- Thực hiện: Theo dõi toàn thời gian; lưu kmsg gốc và dmesg trước/sau; kiểm tra mã thoát watcher.
- Đạt: Không mẫu lỗi/debug, không EPIPE mất log; mọi lỗi monitor hoặc kernel đều làm suite fail.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T15 — Nhiều tiến trình

- Yêu cầu: Các tiến trình độc lập cùng dùng FIFO, mỗi byte một lần.
- Ban đầu: Buffer rỗng; parent giữ writer anchor.
- Thực hiện: Fork 4 writer và 4 reader; mỗi writer gửi 512 record 64 byte; reader lưu tệp riêng.
- Đạt: Đủ 2048 record duy nhất, payload đúng; không thiếu/trùng/trộn; mọi child exit 0.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T16 — Giới hạn atomic capacity

- Yêu cầu: Cấu hình không thể chứa atomic write phải bị từ chối.
- Ban đầu: Không module hoặc node tồn tại; build đúng đã chạy trước đó.
- Thực hiện: Thử insmod capacity=63 và kiểm tra tài nguyên đã công bố.
- Đạt: insmod thất bại; không có module, class và device node còn lại.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## T17 — Test phát hiện lỗi thật

- Yêu cầu: Bộ test phải thất bại trên driver cố ý mắc lỗi.
- Ban đầu: T04 của bản đúng đã PASS; build riêng BAD_WAIT=1.
- Thực hiện: Nạp mutant giữ mutex khi chờ đọc; chạy cùng T04 dưới timeout 8 giây; gỡ module.
- Đạt: Có RUN T04 và mã 124 do deadlock; bản đúng trước đó hoàn thành. Nếu mutant cũng pass, suite fail.
- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.

## Bảng đối chiếu

| Yêu cầu | Test |
|---|---|
| Hai node, major động, capacity và trạng thái riêng | T01, T11, T16 |
| Stream / ESPIPE | T02 |
| Read có dữ liệu: FIFO, consume, tối đa request | T03, T13, T15 |
| Read rỗng còn writer: chờ | T04 |
| Read rỗng không writer: EOF | T04, T10, T13 |
| Write còn chỗ: tối đa chỗ trống | T03, T07 |
| Write đầy: chờ reader | T05 |
| Write <=64 nguyên tử, không xen kẽ | T06, T13, T15 |
| O_NONBLOCK / EAGAIN | T06, T07 |
| Signal / ERESTARTSYS | T08 |
| Con trỏ lỗi / EFAULT, ring không đổi | T09 |
| poll readiness và wakeup | T10 |
| rmmod bị chặn và dọn sạch | T12 |
| Mỗi byte đúng một lần, đa thread/process | T13, T15 |
| Không chờ giữ lock mà phía đánh thức cần | T04, T05, T11, T17; review mã |
| Không Oops/BUG/WARNING/debug diagnostics | T14 |
| Stress tối thiểu 4+4, >=60 giây | T13 |
| Mutation phải bị phát hiện | T17 |
