# SBPipe

## Biên dịch

Trong máy ảo Ubuntu x86-64 chạy Linux 7.0.x với ít nhất 2 CPU ảo, mở terminal tại thư mục chứa Makefile. Dùng thư mục có đường dẫn không chứa khoảng trắng.

```bash
sudo apt update
sudo apt install build-essential kmod linux-headers-$(uname -r)
make -j2
```

Nếu dùng kernel tự biên dịch, cài build-essential và kmod, rồi thay lệnh make bằng lệnh dưới đây. Đặt KDIR trỏ tới thư mục build của đúng kernel đang chạy.

```bash
export KDIR=/duong/dan/toi/kernel-build
make -j2 KDIR="$KDIR"
```

## Chạy kiểm thử

Chạy trong máy ảo khi module sbpipe chưa được nạp. Script tự biên dịch, nạp và gỡ module, bao gồm bản cố ý gây lỗi để kiểm tra T17.

```bash
sudo bash run_tests.sh
```

Nếu đã đặt KDIR, dùng lệnh sau thay cho lệnh trên.

```bash
sudo env KDIR="$KDIR" bash run_tests.sh
```

Khi thành công, script in `ALL TESTS PASS` và trả mã 0. Kết quả từng lần chạy nằm trong `evidence/run-*/`.
