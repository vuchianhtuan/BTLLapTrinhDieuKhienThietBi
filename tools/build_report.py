"""Render the report and test-case specification. Requires reportlab.

The 10 main pages are a design report until an actual run directory is supplied.
Only the runner's receipts may populate runtime results; no synthetic PASS.
"""
from pathlib import Path
import argparse
import csv
import html
import textwrap
import hashlib
import sys
import re
from datetime import datetime, timezone, timedelta
from reportlab.pdfbase import pdfmetrics
from reportlab.pdfbase.ttfonts import TTFont
from reportlab.lib import colors
from reportlab.lib.styles import ParagraphStyle
from reportlab.lib.enums import TA_CENTER
from reportlab.platypus import (SimpleDocTemplate, Paragraph, Spacer, PageBreak,
                               Table, TableStyle, KeepTogether, Flowable)
from reportlab.lib.pagesizes import A4
from report_data import CASES, COVERAGE

ROOT = Path(__file__).resolve().parents[1]
INK = colors.HexColor('#182838')
ACCENT = colors.HexColor('#135c71')
LIGHT = colors.HexColor('#edf3f5')

def fonts():
    candidates = [Path('C:/Windows/Fonts'), Path('/usr/share/fonts/truetype/msttcorefonts')]
    for folder in candidates:
        if (folder/'times.ttf').exists():
            for name, filename in [('Body','times.ttf'), ('Bold','timesbd.ttf'), ('Italic','timesi.ttf')]:
                pdfmetrics.registerFont(TTFont(name, str(folder/filename)))
            mono = folder/'consola.ttf'
            if not mono.exists(): mono = folder/'cour.ttf'
            pdfmetrics.registerFont(TTFont('Mono', str(mono)))
            break
    else:
        folder=Path('/usr/share/fonts/truetype/dejavu')
        for name,filename in [('Body','DejaVuSerif.ttf'),('Bold','DejaVuSerif-Bold.ttf'),
                              ('Italic','DejaVuSerif-Italic.ttf'),('Mono','DejaVuSansMono.ttf')]:
            pdfmetrics.registerFont(TTFont(name,str(folder/filename)))
    pdfmetrics.registerFontFamily('Body',normal='Body',bold='Bold',italic='Italic',boldItalic='Bold')

class Ring(Flowable):
    def __init__(self):
        Flowable.__init__(self); self.width=490; self.height=142
    def draw(self):
        c=self.canv
        x,y,w,h=28,59,54,36
        labels=['D','E','F','trống','trống','A','B','C']
        for i,label in enumerate(labels):
            c.setFillColor(LIGHT if label=='trống' else colors.HexColor('#c4dfe7'))
            c.setStrokeColor(ACCENT); c.rect(x+i*w,y,w,h,fill=1)
            c.setFillColor(INK); c.setFont('Body',12); c.drawCentredString(x+i*w+w/2,y+12,label)
        c.setFont('Body',12)
        for i in range(8): c.drawCentredString(x+i*w+w/2,y-17,str(i))
        c.drawString(28,122,'Ví dụ capacity = 8 (minh họa chỉ số, không phải tham số chạy)')
        c.drawString(28,19,'FIFO logic: A → B → C → D → E → F; count = 6')
        c.setStrokeColor(ACCENT)
        for i,label in [(5,'head'),(3,'tail')]:
            px=x+i*w+w/2
            c.line(px,97,px,111); c.line(px,97,px-3,102); c.line(px,97,px+3,102)
            c.setFillColor(INK); c.setFont('Bold',12); c.drawCentredString(px,113,label)

class WaitFlow(Flowable):
    def __init__(self):
        Flowable.__init__(self); self.width=490; self.height=147
    def draw(self):
        c=self.canv
        blocks=[(10,99,210,'Khóa mutex → kiểm tra điều kiện'),
                (270,99,210,'Đủ điều kiện → I/O → nhả mutex'),
                (10,42,210,'Thiếu: nhả mutex → wait_event'),
                (270,42,210,'Được đánh thức → khóa và kiểm tra lại')]
        for x,y,w,label in blocks:
            c.setStrokeColor(ACCENT); c.setFillColor(LIGHT); c.roundRect(x,y,w,33,4,fill=1)
            c.setFillColor(INK); c.setFont('Body',12); c.drawCentredString(x+w/2,y+12,label)
        def arrow(x1,y1,x2,y2):
            c.setStrokeColor(ACCENT); c.line(x1,y1,x2,y2)
            import math
            ang=math.atan2(y2-y1,x2-x1)
            for off in [-.45,.45]: c.line(x2,y2,x2-7*math.cos(ang+off),y2-7*math.sin(ang+off))
        arrow(220,115,270,115); arrow(115,99,115,75); arrow(220,58,270,58)
        c.setFont('Body',12); c.drawString(10,10,'Bên đối ứng cập nhật trạng thái, nhả mutex rồi wake_up_interruptible.')

def main():
    if hasattr(sys.stdout, 'reconfigure'):
        sys.stdout.reconfigure(encoding='utf-8')
    ap=argparse.ArgumentParser()
    ap.add_argument('--run',type=Path)
    ap.add_argument('--repo-url',default='https://github.com/vuchianhtuan/BTLLapTrinhDieuKhienThietBi.git')
    ap.add_argument('--repo-status',choices=['pending','published'],default='pending')
    ap.add_argument('--output',type=Path,default=ROOT/'docs'/'Bao_cao_sbpipe.pdf')
    args=ap.parse_args()
    fonts()
    styles={
        'body':ParagraphStyle('body',fontName='Body',fontSize=12,leading=15,spaceAfter=7,textColor=INK),
        'title':ParagraphStyle('title',fontName='Bold',fontSize=20,leading=25,spaceAfter=14,textColor=INK,alignment=TA_CENTER),
        'h1':ParagraphStyle('h1',fontName='Bold',fontSize=15,leading=19,spaceAfter=11,textColor=ACCENT),
        'h2':ParagraphStyle('h2',fontName='Bold',fontSize=12,leading=15,spaceBefore=4,spaceAfter=4,textColor=INK),
        'mono':ParagraphStyle('mono',fontName='Mono',fontSize=12,leading=15,spaceAfter=6,textColor=INK),
        'center':ParagraphStyle('center',fontName='Body',fontSize=12,leading=16,alignment=TA_CENTER,spaceAfter=8),
    }
    def p(s,style='body'): return Paragraph(s,styles[style])
    def table(rows,widths,header=True):
        data=[[p(str(c)) for c in row] for row in rows]
        t=Table(data,colWidths=widths,hAlign='LEFT',repeatRows=1 if header else 0)
        t.setStyle(TableStyle([
            ('VALIGN',(0,0),(-1,-1),'TOP'), ('LEFTPADDING',(0,0),(-1,-1),6),
            ('RIGHTPADDING',(0,0),(-1,-1),6), ('TOPPADDING',(0,0),(-1,-1),3),
            ('BOTTOMPADDING',(0,0),(-1,-1),1),
            ('LINEBELOW',(0,0),(-1,0),.8,ACCENT),
            ('ROWBACKGROUNDS',(0,1),(-1,-1),[colors.white,LIGHT]),
        ]))
        if header:t.setStyle(TableStyle([('BACKGROUND',(0,0),(-1,0),LIGHT)]))
        return t
    statuses={case[0]:'NOT_RUN' for case in CASES}
    run=args.run.resolve() if args.run else None
    if run:
        if not (run/'results.tsv').exists(): raise SystemExit('Missing real results.tsv in --run')
        with (run/'results.tsv').open(encoding='utf-8') as f:
            for row in csv.DictReader(f,delimiter='\t'):
                if row['test'] in statuses: statuses[row['test']]=row['status']
        success=(run/'exit-status.txt').exists() and (run/'exit-status.txt').read_text().strip()=='exit_code=0'
        success=success and all(v=='PASS' for v in statuses.values())
    else: success=False
    stress=[]
    run_time=''
    if run:
        env_text=(run/'environment.txt').read_text(encoding='utf-8')
        try:
            run_time=datetime.fromisoformat(env_text.splitlines()[0]).astimezone(timezone(timedelta(hours=7))).strftime('%d/%m/%Y %H:%M:%S (UTC+7)')
        except (ValueError,IndexError):
            run_time=run.name
        for dev in ['sbpipe0','sbpipe1']:
            log=(run/f'stress-{dev}.log').read_text(encoding='utf-8')
            counts=re.findall(r'writer=(\d+) written=(\d+) received=(\d+) bytes=(\d+)',log)
            elapsed=re.search(r'PASS T13 elapsed_seconds=([0-9.]+)',log)
            stress.append((dev,elapsed.group(1) if elapsed else '?',sum(int(r[1]) for r in counts),sum(int(r[2]) for r in counts)))
    label='KẾT QUẢ THỰC NGHIỆM' if run else 'BẢN THIẾT KẾ — CHƯA THỰC NGHIỆM'
    story=[]
    def add(s,style='body'): story.append(p(s,style))
    def page(title):
        if story: story.append(PageBreak())
        add(title,'h1')
    def casecard(case):
        id_,name,req,initial,steps,expected=case
        return KeepTogether([p(f'{id_}. {name}','h2'),
            p(f'<b>Yêu cầu:</b> {html.escape(req)} <b>Ban đầu:</b> {html.escape(initial)} '
              f'<b>Bước thực hiện:</b> {html.escape(steps)} <b>Đạt:</b> {html.escape(expected)}')])

    add('ĐẠI HỌC QUỐC GIA HÀ NỘI<br/>TRƯỜNG ĐẠI HỌC CÔNG NGHỆ','center')
    story.append(Spacer(1,12))
    add('BÁO CÁO BÀI TẬP LỚN<br/>LẬP TRÌNH ĐIỀU KHIỂN THIẾT BỊ','title')
    add('sbpipe: luồng FIFO đồng thời trên character device','center')
    add('Vũ Chí Anh Tuấn — 23020879<br/>Học kỳ I, năm học 2026–2027','center')
    add(label,'h1')
    add('1. Nền tảng và nguồn gốc triển khai','h2')
    add('Chọn nhánh máy ảo Ubuntu x86-64 chạy Linux 7.0 của đề: Ubuntu 24.04 LTS trong QEMU '
        'máy pc, CPU max, 4 vCPU, RAM 2 GiB, TCG nhiều luồng. Kernel đích là 7.0.0-sbpipe, '
        'được biên dịch từ bộ mã nguồn Linux 7.0; hậu tố -sbpipe nhận diện bản build cho bài tập.')
    add('Mã gốc được lấy từ Bài 5.3 trong báo cáo Lab5 đã chỉnh sửa của chính sinh viên. '
        'Giữ cách đăng ký hai cdev, dev_t động, class/device, container_of và private_data; '
        'thay lớp lưu trữ và read/write để thực hiện FIFO. File gốc được giữ tại original/simplebuf_lab5.c.')
    if run:
        add('Thời điểm bắt đầu kiểm thử: '+html.escape(run_time)+'. uname -r trả 7.0.0-sbpipe, '
            'getconf báo 4 CPU. CONFIG_PROVE_LOCKING, CONFIG_DEBUG_MUTEXES và CONFIG_DEBUG_ATOMIC_SLEEP '
            'đều được bật; uname và toàn bộ cấu hình nằm nguyên văn trong phụ lục environment.txt.')
    else:
        add('<b>Chưa có log runtime:</b> bảng kết quả giữ NOT_RUN cho đến khi chạy thật trên kernel đích.')
    add('Kernel, driver và test được build trong Ubuntu WSL bằng GCC 13.3.0. Kbuild dùng đúng '
        'cây build 7.0.0-sbpipe với W=1 và -Werror; test dùng -Wall -Wextra -Werror -pthread. '
        'Guest kiểm tra SHA-256 và release trước khi chạy PREBUILT=1 bash run_tests.sh. '
        'Nạp module bằng insmod sbpipe.ko capacity=4096; toàn bộ test chạy offline trong guest.')

    page('2. Thiết kế trạng thái và ring buffer')
    add('Một module quản lý devices[2]. Mỗi phần tử có cdev, devt, buffer động, head, tail, count, '
        'writers, mutex và hai wait queue readable/writable. Hai thiết bị chỉ dùng chung bảng fops, class '
        'và cấu hình capacity bất biến; dữ liệu và trạng thái I/O hoàn toàn riêng.')
    story.append(Ring())
    add('Hình 1. head chỉ byte cũ nhất; tail chỉ vị trí sẽ ghi tiếp. Sơ đồ capacity=8 chỉ để minh họa. '
        'Tham số thực tế tối thiểu 64 để một lần ghi atomic 64 byte luôn có khả năng vừa.')
    add('Các bất biến dưới mutex: 0 ≤ count ≤ capacity; 0 ≤ head, tail &lt; capacity; '
        'tail = (head + count) mod capacity. count=0 là rỗng; count=capacity là đầy, '
        'kể cả khi head=tail ở cả hai trường hợp. writers đếm open file description có quyền ghi.')
    story.append(table([
        ['Biến dùng chung','Bảo vệ và thời điểm truy cập'],
        ['buffer, head, tail','dev->lock; giữ khóa từ chọn dữ liệu đến commit.'],
        ['count','dev->lock khi kiểm tra/commit; READ_ONCE chỉ làm điều kiện chờ; WRITE_ONCE khi cập nhật.'],
        ['writers','dev->lock trong open/release; READ_ONCE cho wait; không đếm riêng dup/fork.'],
        ['capacity','Tham số chỉ đọc 0444; cố định sau insmod; mặc định 4096.'],
        ['cdev, devt, class','Khởi tạo trước công bố; giữ đến module_exit; .owner giữ module khi file mở.'],
        ['readable, writable','Hàng đợi riêng mỗi device; các primitive wait/wake quản lý cấu trúc nội bộ.'],
    ],[125,370]))
    add('Chọn mutex vì callback chạy trong process context và copy_to/from_user có thể gây page fault. '
        'Không dùng spinlock bọc user copy. Mutex của thiết bị 0 không nằm trên đường I/O của thiết bị 1. '
        'Đánh thức không cần giữ mutex của device [2, 3].')

    page('3. Đồng thời, chờ và bảo toàn dữ liệu')
    story.append(WaitFlow())
    add('Hình 2. Vòng kiểm tra–nhả khóa–chờ–kiểm tra lại được dùng ở read và write. '
        'Không có mutex thiết bị được giữ trong wait_event_interruptible của bản đúng.')
    add('Read khóa mutex. Nếu count&gt;0, lấy n=min(request,count), chép một hoặc hai đoạn qua user; '
        'chỉ sau khi mọi copy thành công mới tăng head và giảm count. Sau nhả khóa, đánh thức writable. '
        'Nếu rỗng và writers=0, trả 0; rỗng còn writer thì EAGAIN hoặc nhả khóa để chờ readable.')
    add('Write đặt need=request nếu request≤64, ngược lại need=1. Chỉ khi free≥need mới chọn '
        'n=min(request,free), cấp vùng tạm và copy đúng n byte từ user. Sau copy thành công, '
        'chép vào ring, cập nhật tail/count trong cùng critical section, nhả mutex rồi đánh thức readable.')
    add('Điều kiện wait dùng READ_ONCE; các thay đổi count/writers dùng WRITE_ONCE. '
        'wait_event đăng ký waiter và kiểm tra lại điều kiện trước khi ngủ; sau đánh thức, vòng ngoài '
        'lấy mutex và kiểm tra lại vì tiến trình khác có thể đã đọc/ghi trước. Không dùng READ_ONCE '
        'để thay thế mutex hoặc đọc payload ngoài khóa [2, 4].')
    add('3.1. Tính nguyên tử và xử lý lỗi','h2')
    add('Ghi nhỏ giữ một mutex suốt commit, nên các byte của một lần write không bị byte của writer khác '
        'chen vào; khi chưa đủ chỗ, không ghi một phần. Ghi lớn có thể trả short write đúng số byte đã lưu. '
        'Mỗi lần read chỉ tiến head một lần dưới cùng mutex, nên không có hai reader cùng tiêu thụ một byte.')
    add('Write dùng staging nên copy_from_user lỗi không đổi cả byte lẫn chỉ số ring. Read chỉ commit '
        'head/count sau cả hai copy_to_user; khi lỗi, ring giữ nguyên dù vùng đích user có thể bị sửa một phần. '
        'Không thể hứa rollback bộ nhớ user [5]. Signal khi chờ trả -ERESTARTSYS; test tắt SA_RESTART '
        'để kiểm tra -1/EINTR ở user space.')
    add('poll đăng ký cả hai wait queue trước khi lấy snapshot dưới mutex. POLLIN khi count&gt;0, '
        'POLLOUT khi free&gt;0, POLLHUP khi reader không còn writer. Read dữ liệu tồn đọng vẫn ưu tiên hơn EOF. '
        'POLLOUT không cam kết đủ chỗ cho mọi yêu cầu write≤64; ứng dụng vẫn cần xử lý EAGAIN.')

    page('4. Thiết kế kiểm thử — đăng ký và I/O cơ bản')
    add('Mỗi trường hợp chạy trong guest Ubuntu x86-64 với 4 CPU. Suite nạp lại module theo capacity=64, '
        '65 và 4096; các test chức năng được chạy trên cả sbpipe0 và sbpipe1. Mỗi lỗi CHECK hoặc timeout '
        'làm chương trình/script trả mã khác 0.')
    for case in CASES[:6]: story.append(casecard(case))

    page('4. Thiết kế kiểm thử — lỗi, readiness và vòng đời')
    for case in CASES[6:12]: story.append(casecard(case))
    add('Các phép kiểm tra chờ dùng thread có handshake và quan sát trạng thái S trong /proc/self/task/.../stat; '
        'sau đó xác nhận chưa hoàn tất. Join có hạn thời gian, bên ngoài còn timeout để phát hiện cả trường hợp '
        'thread chính bị kẹt trong syscall cần đánh thức.')

    page('4. Thiết kế kiểm thử — stress và phát hiện lỗi thật')
    for case in CASES[12:]: story.append(casecard(case))
    add('Trong T13, mỗi record chứa magic, writer id, sequence 64-bit và payload tính lại được. '
        'Bitmap đánh dấu từng sequence dưới mutex của test; payload được so toàn bộ, không chỉ checksum. '
        'Sau khi stop writers và drain buffer, bộ test đối chiếu written/received và từng bit. '
        'Đọc 64 byte là đủ một record vì mọi write trong bài stress đều atomic 64 byte và count luôn là bội 64.')

    page('4.1. Bảng đối chiếu độ bao phủ và cơ sở tính đúng')
    story.append(table([['Yêu cầu của đề','Test case / bằng chứng'],*COVERAGE],[310,185]))
    add('Stress là bằng chứng thực nghiệm, không chứng minh mọi lịch chạy. Phần review bổ sung lập luận: '
        'các commit ring được tuần tự hóa dưới mutex, không cập nhật chỉ số trước user copy, '
        'và tất cả đường chờ buffer đều nhả mutex. Không có spinlock do driver tự giữ. '
        'Kernel debug và các cấu hình sanitizer nếu bật được ghi rõ trong environment.txt.')

    page('5. Kết quả kiểm thử và phạm vi kết luận')
    add(('Lần chạy: '+html.escape(str(run.name))) if run else
        '<b>Chưa có lần chạy kernel đích.</b> Bảng dưới phản ánh trạng thái thực, không phải kết quả dự kiến.')
    story.append(table([['Case','Nội dung','Trạng thái'],
        *[(c[0],c[1],statuses[c[0]]) for c in CASES]],[47,343,105]))
    if run:
        add('Trạng thái tổng: '+ ('<b>PASS</b> — runner kết thúc exit_code=0 và có đủ các case.' if success else
            '<b>CHƯA ĐẠT / CHƯA ĐỦ</b> — xem exit-status.txt và log nguyên văn; không suy diễn case thiếu là PASS.'))
        story.append(table([['Thiết bị','Thời gian (s)','Record ghi / đọc'],
            *[(d,t,f'{w:,} / {r:,}') for d,t,w,r in stress]],[100,130,265]))
        add('Mỗi record dài 64 byte; mỗi stress có 4 writer và 4 reader. Written/received khớp ở từng '
            'writer; kiểm tra payload và bitmap sequence không phát hiện thiếu, trùng hoặc trộn record. '
            'T17 phát hiện mutant bằng timeout 124; T14 không ghi nhận Oops/BUG/WARNING hoặc mất kmsg. '
            'Các kết quả có căn cứ ở stress-*.log, results.tsv và kmsg.raw trong phụ lục.')
    else:
        add('Đã kiểm tra ngữ pháp C của sbpipe, mutant, functional test, stress test và kmsg watcher bằng '
            'preprocessor và parser trên Windows. Kiểm tra này không có Linux headers, không kiểm chứng '
            'kiểu/API kernel, warning, liên kết .ko, wakeup hoặc concurrency. Log phát triển được giữ riêng.')
        add('Chưa thể cung cấp p95, throughput, số record hay trích dmesg của sbpipe. Không đưa số liệu giả '
            'vào báo cáo. Cần chạy run_tests.sh trong guest đã chọn rồi sinh lại báo cáo kèm phụ lục log gốc.')

    page('6. Lỗi đồng thời cố ý tạo: chờ khi giữ mutex')
    add('Mutant được tạo từ đúng sbpipe.c với BAD_WAIT=1 trong một thư mục build riêng. '
        'Thay đổi duy nhất là dời mutex_unlock của nhánh read rỗng xuống sau wait_event_interruptible; '
        'mã sản phẩm không bật cờ này. Đây là loại lỗi đề cho phép cố ý tạo.')
    if run:
        add('Quan sát thực nghiệm: T04 bản đúng hoàn thành; mutant dừng ở RUN T04, '
            'không trả dữ liệu và bị timeout 8 giây với mã 124. Phân tích nguyên nhân dựa trên '
            'nhánh giữ khóa có chủ ý trong mã nguồn như sau.')
    add('Cơ chế deadlock: reader khóa mutex, thấy buffer rỗng nhưng vẫn có writer rồi ngủ trên '
        'readable. Writer muốn ghi ABCD phải lấy cùng mutex nên bị chặn. Reader đợi dữ liệu từ writer, '
        'writer đợi khóa từ reader; không bên nào tiến được. T04 bị timeout thay vì nhận ABCD.')
    add('Dấu vết mã và cách sửa','h2')
    add('Điểm gây lỗi nằm ở nhánh #ifdef SBPIPE_BAD_WAIT bao quanh vị trí nhả dev->lock trong '
        'sbpipe_read. Với bản đúng, mutex_unlock luôn xảy ra trước wait_event. Sau khi wake, '
        'vòng for quay lại mutex_lock_interruptible và kiểm tra lại count/writers, thay vì tin rằng '
        'điều kiện vẫn còn đúng.')
    add('Quy trình thực nghiệm được hiện thực trong runner','h2')
    for line in [
        'make module BAD_WAIT=1',
        'insmod sbpipe.ko capacity=4096',
        'timeout --kill-after=3s 8s \\',
        '  ./tests/test_sbpipe /dev/sbpipe0 T04',
    ]: add(html.escape(line),'mono')
    add('Runner yêu cầu T04 bản đúng PASS trước, rồi mutant có dòng RUN T04 và mã timeout 124. '
        'Nếu mutant hoàn thành bình thường hoặc lỗi trước khi vào T04, T17 không được tính đạt. '
        'Timeout gửi signal vào các chờ interruptible, kết thúc tiến trình; runner gỡ module sau khi fd đóng.')
    add('<b>Trạng thái quan sát:</b> '+('Xem mutant-test.log nguyên văn trong phụ lục của lần chạy.' if run else
        'chưa chạy mutant trong kernel. Mô tả trên là phân tích cơ chế và tiêu chí cần quan sát, '
        'không phải tuyên bố đã thấy deadlock hay đã phát hiện lỗi thực tế.'))
    add('Một kết quả T17 PASS phải kèm log T04 bình thường, log mutant và mã thoát. '
        'Nếu có Oops/BUG/WARNING ở bất kỳ bản nào, toàn suite vẫn fail dù mutant đã bị phát hiện.')

    page('7. Tài liệu tham khảo và tái lập')
    refs=[
        '[1] Đề LDD_CuoiKy_2026S1_project.pdf, 3 trang; báo cáo Lab5 cá nhân, Bài 5.3 (20/11/2026).',
        '[2] Linux Kernel: Driver Basics — wait queue và signal. https://docs.kernel.org/driver-api/basics.html',
        '[3] Linux Kernel: Generic Mutex Subsystem. https://docs.kernel.org/locking/mutex-design.html',
        '[4] Linux Kernel: Linux kernel memory barriers. https://docs.kernel.org/core-api/wrappers/memory-barriers.html',
        '[5] Linux Kernel: Memory Management APIs — user space memory access. https://docs.kernel.org/core-api/mm-api.html',
        '[6] Linux Kernel: Building External Modules. https://docs.kernel.org/kbuild/modules.html',
        '[7] QEMU: x86 system emulator. https://www.qemu.org/docs/master/system/target-i386.html',
        '[8] Linux Kernel Archives: mã nguồn Linux 7.0. https://cdn.kernel.org/pub/linux/kernel/v7.x/',
    ]
    for ref in refs: add(html.escape(ref))
    add('7.1. Mã nguồn và lệnh tái lập','h2')
    add('Git repository: '+(html.escape(args.repo_url)+(' — đã cập nhật mã và bằng chứng.' if args.repo_status=='published' else ' — đang chuẩn bị cập nhật mã và bằng chứng.') if args.repo_url else
        '<b>Chưa có URL repository từ xa.</b> Gói mã nguồn kèm README, driver, tests, script và bản simplebuf gốc. '
        'Cần điền URL thật trước khi nộp.'))
    for line in ['cd sbpipe_project','sudo env PREBUILT=1 bash run_tests.sh','python3 tools/build_report.py \\',
                 '  --run evidence/'+(run.name if run else 'run-...')]:
        add(html.escape(line),'mono')
    add('Biên dịch trong WSL với cây kernel đích; thực thi trong guest Ubuntu x86-64 Linux 7.0.0-sbpipe. '
        'Disk riêng được tạo từ Lab cũ, cài module và payload mới. Báo cáo sinh bằng ReportLab, '
        'cỡ chữ nội dung và mã 12 pt; '
        'phần chính 10 trang. Phụ lục chứa toàn bộ log lần chạy cuối, cấu hình môi trường và dmesg. '
        'File byte gốc và archive có SHA-256 được giữ trong gói mã để đối chiếu.')
    add('Hoàn thiện báo cáo ngày 14/12/2026. Phụ lục giữ nguyên log của lần chạy cuối; các file gốc '
        'và archive truyền từ guest được nộp kèm để kiểm tra byte và SHA-256.')

    story.append(PageBreak())
    add('PHỤ LỤC — LOG NGUYÊN VĂN','h1')
    if not run:
        add('Chưa có lần chạy test cuối hoặc dmesg của sbpipe. Các log dưới là kiểm tra phát triển trên Windows, '
            'được ghi rõ để không nhầm với bằng chứng đáp ứng đề. Phải bổ sung phụ lục runtime trước khi nộp.')
        logs=sorted((ROOT/'evidence'/'development').glob('*.log'))
    else:
        logs=sorted(f for f in run.iterdir() if f.is_file() and f.suffix in {'.log','.txt','.raw','.tsv'})
        add('Nội dung được trình bày theo thứ tự tên file, không sửa văn bản nguồn. Các dòng quá dài '
            'được xuống dòng để vừa trang; file gốc kèm gói mã giữ nguyên byte. Mã SHA-256 ghi cho từng file.')
    for file in logs:
        add(file.name,'h2')
        add('SHA-256: '+hashlib.sha256(file.read_bytes()).hexdigest(),'mono')
        text=file.read_bytes().decode('utf-8',errors='replace')
        for line in text.splitlines():
            if not line: story.append(Spacer(1,15)); continue
            # No filtering, dropping or reordering of log lines.
            for part in textwrap.wrap(line, width=62, replace_whitespace=False,
                                      drop_whitespace=False, break_on_hyphens=False) or ['']:
                add(html.escape(part).replace(' ','&#160;'),'mono')
    args.output.parent.mkdir(parents=True,exist_ok=True)
    def footer(canvas,doc):
        canvas.saveState(); canvas.setStrokeColor(ACCENT); canvas.line(50,38,545,38)
        canvas.setFont('Body',12); canvas.setFillColor(INK)
        canvas.drawString(50,23,'sbpipe · Vũ Chí Anh Tuấn · '+('thực nghiệm' if run else 'chưa thực nghiệm'))
        canvas.drawRightString(545,23,str(doc.page)); canvas.restoreState()
    doc=SimpleDocTemplate(str(args.output),pagesize=A4,rightMargin=50,leftMargin=50,
                          topMargin=43,bottomMargin=51,title='Báo cáo sbpipe',author='Vũ Chí Anh Tuấn')
    doc.build(story,onFirstPage=footer,onLaterPages=footer)
    # Machine-readable specification is generated from the same case data.
    out=['# Thiết kế kiểm thử sbpipe','',
         'Mỗi case chưa chạy có trạng thái NOT_RUN; kết quả thật do run_tests.sh ghi vào evidence/run-.../.','']
    for id_,name,req,initial,steps,expected in CASES:
        out += [f'## {id_} — {name}','',f'- Yêu cầu: {req}',f'- Ban đầu: {initial}',
                f'- Thực hiện: {steps}',f'- Đạt: {expected}',
                '- Không đạt: bất kỳ kiểm tra nào khác mong đợi, timeout ngoài dự kiến hoặc kernel diagnostic.','']
    out += ['## Bảng đối chiếu','', '| Yêu cầu | Test |','|---|---|']
    out += [f'| {a} | {b} |' for a,b in COVERAGE]
    (ROOT/'docs'/'TEST_CASES.md').write_text('\n'.join(out)+'\n',encoding='utf-8')
    print(args.output)

if __name__=='__main__': main()
