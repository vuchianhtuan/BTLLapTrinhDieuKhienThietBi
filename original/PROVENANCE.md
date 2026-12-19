# Nguồn gốc mã

`simplebuf_lab5.c` được trích từ phần **Bài thực hành 5 – Bài 3**, mục **2. Mã nguồn chương trình**, trong `Bao_cao_Lab5_da_chinh_sua.docx` của Vũ Chí Anh Tuấn – 23020879, đã lưu ngày 20/11/2026. Giữ nguyên các nhóm mã theo báo cáo; chỉ bỏ tab dùng để dàn trang trước hai khai báo `static`.

File báo cáo nguồn: https://chatgpt.com/library?file_id=libfile_53c1c6c841488191a7676eb687867a5a&account_id=personal

Không lấy bản `LDD05_simplebuf_core.c` làm gốc vì đó là mã tái dựng từ slide, khác phiên bản trong báo cáo cá nhân.

Kế thừa: mảng hai device, embedded cdev, dev_t động, container_of/private_data, class/device và rollback init.

Thay đổi: buffer tĩnh và data_size được thay bởi ring buffer động/head/tail/count; read tiêu thụ dữ liệu, write nối vào FIFO; bỏ llseek theo offset, gọi stream_open; thêm mutex, wait queue, số phiên ghi, nonblocking và poll; staging write để EFAULT không làm đổi ring.
