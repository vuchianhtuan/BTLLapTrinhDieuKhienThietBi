#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define CHECK(x) do { if (!(x)) { \
    fprintf(stderr, "FAIL %s:%d: %s (errno=%d %s)\n", \
            __func__, __LINE__, #x, errno, strerror(errno)); exit(1); \
} } while (0)

static const char *path = "/dev/sbpipe0";
static size_t cap;
static void pause_ms(long ms)
{
    struct timespec t = {ms / 1000, (ms % 1000) * 1000000};
    while (nanosleep(&t, &t) && errno == EINTR) { }
}
static int device(int flags)
{
    int fd = open(path, flags);
    CHECK(fd >= 0);
    return fd;
}
static int fresh(void)
{
    char b[1024];
    ssize_t n;
    int fd = device(O_RDWR | O_NONBLOCK);
    do { n = read(fd, b, sizeof(b)); } while (n > 0);
    CHECK(n == -1 && errno == EAGAIN);
    return fd;
}
static void fill(int fd)
{
    char *b = malloc(cap + 65);
    CHECK(b);
    memset(b, 'F', cap + 65);
    CHECK(write(fd, b, cap + 65) == (ssize_t)cap);
    free(b);
}
static void drain(int fd)
{
    char b[1024];
    while (read(fd, b, sizeof(b)) > 0) { }
    CHECK(errno == EAGAIN);
}
enum operation { OP_READ, OP_WRITE, OP_POLL };
struct job {
    int fd, err;
    enum operation op;
    size_t n;
    char data[128];
    ssize_t result;
    short events, revents;
    atomic_int started, done, tid;
};
static void *worker(void *arg)
{
    struct job *j = arg;
    struct pollfd p = {j->fd, j->events, 0};
    atomic_store(&j->tid, (int)syscall(SYS_gettid));
    atomic_store(&j->started, 1);
    errno = 0;
    if (j->op == OP_READ)
        j->result = read(j->fd, j->data, j->n);
    else if (j->op == OP_WRITE)
        j->result = write(j->fd, j->data, j->n);
    else {
        j->result = poll(&p, 1, 3000);
        j->revents = p.revents;
    }
    j->err = errno;
    atomic_store(&j->done, 1);
    return NULL;
}
static pthread_t start(struct job *j)
{
    pthread_t t;
    atomic_init(&j->started, 0);
    atomic_init(&j->done, 0);
    atomic_init(&j->tid, 0);
    CHECK(pthread_create(&t, NULL, worker, j) == 0);
    return t;
}
static void blocked(struct job *j)
{
    int i, sleeping = 0;
    /* Observe this worker inside a sleeping syscall, not just a fixed delay. */
    for (i = 0; i < 3000; i++) {
        if (atomic_load(&j->done)) break;
        if (atomic_load(&j->started)) {
            char filename[128], line[1024], *end;
            FILE *f;
            snprintf(filename, sizeof(filename), "/proc/self/task/%d/stat",
                     atomic_load(&j->tid));
            f = fopen(filename, "r");
            if (f) {
                if (fgets(line, sizeof(line), f)) {
                    end = strrchr(line, ')');
                    if (end && end[1] == ' ' && end[2] == 'S')
                        sleeping = 1;
                }
                fclose(f);
            }
        }
        if (sleeping) break;
        pause_ms(1);
    }
    CHECK(sleeping);
    pause_ms(20);
    CHECK(!atomic_load(&j->done));
}
static void joined(pthread_t t)
{
    struct timespec until;
    CHECK(clock_gettime(CLOCK_REALTIME, &until) == 0);
    until.tv_sec += 4;
    CHECK(pthread_timedjoin_np(t, NULL, &until) == 0);
}

static void t02_stream(void)
{
    int fd = fresh();
    char b;
    CHECK(lseek(fd, 0, SEEK_SET) == -1 && errno == ESPIPE);
    CHECK(lseek(fd, 0, SEEK_CUR) == -1 && errno == ESPIPE);
    CHECK(lseek(fd, 0, SEEK_END) == -1 && errno == ESPIPE);
    CHECK(read(fd, &b, 0) == 0);
    CHECK(write(fd, &b, 0) == 0);
    close(fd);
}
static void t03_fifo_wrap(void)
{
    size_t i;
    int fd = fresh();
    unsigned char *a = malloc(cap + 65), *b = malloc(cap + 65);
    CHECK(a && b);
    for (i = 0; i < cap + 65; i++) a[i] = (unsigned char)(i * 37 + 11);
    CHECK(write(fd, a, cap + 65) == (ssize_t)cap);
    CHECK(read(fd, b, cap - 10) == (ssize_t)(cap - 10));
    CHECK(memcmp(a, b, cap - 10) == 0);
    CHECK(write(fd, a, cap + 65) == (ssize_t)(cap - 10));
    CHECK(read(fd, b, cap + 65) == (ssize_t)cap);
    CHECK(memcmp(b, a + cap - 10, 10) == 0);
    CHECK(memcmp(b + 10, a, cap - 10) == 0);
    CHECK(read(fd, b, 1) == -1 && errno == EAGAIN);
    free(a); free(b); close(fd);
}
static void t04_blocking_read(void)
{
    int anchor = fresh(), rfd = device(O_RDONLY);
    struct job j = {.fd=rfd, .op=OP_READ, .n=4};
    pthread_t t = start(&j);
    blocked(&j);
    CHECK(write(anchor, "ABCD", 4) == 4);
    joined(t);
    CHECK(j.result == 4 && memcmp(j.data, "ABCD", 4) == 0);
    close(rfd); close(anchor);
    rfd = device(O_RDONLY);
    CHECK(read(rfd, j.data, 1) == 0);
    close(rfd);
    /* Buffered bytes must be delivered BEFORE EOF after the last writer. */
    anchor = device(O_WRONLY);
    rfd = device(O_RDONLY | O_NONBLOCK);
    CHECK(write(anchor, "TAIL", 4) == 4);
    close(anchor);
    CHECK(read(rfd, j.data, sizeof(j.data)) == 4);
    CHECK(memcmp(j.data, "TAIL", 4) == 0);
    CHECK(read(rfd, j.data, 1) == 0);
    close(rfd);
    /* Last writer close must wake a sleeping reader with EOF. */
    anchor = device(O_WRONLY);
    rfd = device(O_RDONLY);
    j = (struct job){.fd=rfd, .op=OP_READ, .n=1};
    t = start(&j); blocked(&j);
    close(anchor);
    joined(t); CHECK(j.result == 0); close(rfd);
    /* dup retains the same open file description until LAST close. */
    anchor = device(O_WRONLY);
    int duplicate = dup(anchor);
    CHECK(duplicate >= 0);
    close(anchor);
    rfd = device(O_RDONLY | O_NONBLOCK);
    CHECK(read(rfd, j.data, 1) == -1 && errno == EAGAIN);
    close(duplicate);
    CHECK(read(rfd, j.data, 1) == 0);
    close(rfd);
}
static void t05_blocking_write(void)
{
    int fd = fresh(), wfd = device(O_WRONLY);
    char b;
    struct job j = {.fd=wfd, .op=OP_WRITE, .n=1, .data="Z"};
    fill(fd);
    pthread_t t = start(&j); blocked(&j);
    CHECK(read(fd, &b, 1) == 1 && b == 'F');
    joined(t); CHECK(j.result == 1);
    char *out = malloc(cap);
    CHECK(out);
    CHECK(read(fd, out, cap) == (ssize_t)cap);
    for (size_t i = 0; i < cap - 1; i++) CHECK(out[i] == 'F');
    CHECK(out[cap - 1] == 'Z');
    free(out); close(wfd); close(fd);
}
static void t06_small_atomic(void)
{
    int fd = fresh(), wfd = device(O_WRONLY);
    char b[64], message[64];
    memset(message, 'A', sizeof(message));
    /* Every length 1..64 must return whole length. */
    for (size_t n = 1; n <= 64; n++) {
        CHECK(write(fd, message, n) == (ssize_t)n);
        CHECK(read(fd, b, n) == (ssize_t)n);
        CHECK(memcmp(b, message, n) == 0);
    }
    fill(fd);
    CHECK(read(fd, b, 63) == 63);
    CHECK(write(fd, message, 64) == -1 && errno == EAGAIN);
    struct job j = {.fd=wfd, .op=OP_WRITE, .n=64};
    memcpy(j.data, message, 64);
    pthread_t t = start(&j); blocked(&j);
    CHECK(read(fd, b, 1) == 1);
    joined(t); CHECK(j.result == 64);
    char *out = malloc(cap);
    CHECK(out);
    CHECK(read(fd, out, cap) == (ssize_t)cap);
    for (size_t i = 0; i < cap - 64; i++) CHECK(out[i] == 'F');
    CHECK(memcmp(out + cap - 64, message, 64) == 0);
    free(out); close(wfd); close(fd);
}
static void t07_nonblock(void)
{
    int fd = fresh();
    char b;
    CHECK(read(fd, &b, 1) == -1 && errno == EAGAIN);
    fill(fd);
    CHECK(write(fd, "A", 1) == -1 && errno == EAGAIN);
    CHECK(read(fd, &b, 1) == 1);
    char msg[65] = {0};
    CHECK(write(fd, msg, sizeof(msg)) == 1); /* >64 may return short */
    drain(fd); close(fd);
}
static volatile sig_atomic_t signal_seen;
static void handler(int sig) { (void)sig; signal_seen = 1; }
static void t08_signal(void)
{
    struct sigaction sa = {0};
    sa.sa_handler = handler; /* Deliberately no SA_RESTART. */
    CHECK(sigemptyset(&sa.sa_mask) == 0);
    CHECK(sigaction(SIGUSR1, &sa, NULL) == 0);
    int fd = fresh(), rfd = device(O_RDONLY), wfd = device(O_WRONLY);
    struct job j = {.fd=rfd, .op=OP_READ, .n=1};
    pthread_t t = start(&j); blocked(&j);
    signal_seen = 0;
    CHECK(pthread_kill(t, SIGUSR1) == 0);
    joined(t); CHECK(signal_seen && j.result == -1 && j.err == EINTR);
    fill(fd);
    j = (struct job){.fd=wfd, .op=OP_WRITE, .n=1, .data="S"};
    t = start(&j); blocked(&j);
    signal_seen = 0;
    CHECK(pthread_kill(t, SIGUSR1) == 0);
    joined(t); CHECK(signal_seen && j.result == -1 && j.err == EINTR);
    char *out = malloc(cap); CHECK(out);
    CHECK(read(fd, out, cap) == (ssize_t)cap);
    for (size_t i = 0; i < cap; i++) CHECK(out[i] == 'F');
    free(out); close(rfd); close(wfd); close(fd);
}
static void t09_fault(void)
{
    int fd = fresh();
    long page = sysconf(_SC_PAGESIZE);
    CHECK(page > 0);
    char *mem = mmap(NULL, (size_t)page * 2, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    CHECK(mem != MAP_FAILED);
    memset(mem, 'X', (size_t)page);
    CHECK(mprotect(mem + page, (size_t)page, PROT_NONE) == 0);
    /* Step by 17 positions each round (coprime to tested 64,65,4096),
     * covering every physical head/tail and both halves of wrapped copies.
     */
    for (size_t position = 0; position < cap; position++) {
        char *in = malloc(cap + 65), *out = malloc(cap + 65);
        CHECK(in && out); memset(in, 'K', cap + 65);
        for (int partial = 0; partial < 2; partial++) {
            char *bad = partial ? mem + page - 4 : mem + page;
            CHECK(write(fd, "ABCDEFGH", 8) == 8);
            CHECK(write(fd, bad, 8) == -1 && errno == EFAULT);
            CHECK(read(fd, bad, 8) == -1 && errno == EFAULT);
            CHECK(read(fd, out, cap + 65) == 8);
            CHECK(memcmp(out, "ABCDEFGH", 8) == 0);
            CHECK(read(fd, out, 1) == -1 && errno == EAGAIN);
        }
        CHECK(write(fd, "J", 1) == 1);
        CHECK(read(fd, out, 1) == 1 && out[0] == 'J');
        free(in); free(out);
    }
    CHECK(munmap(mem, (size_t)page * 2) == 0); close(fd);
}
static short ready(int fd, short events)
{
    struct pollfd p = {fd, events, 0};
    CHECK(poll(&p, 1, 0) >= 0);
    return p.revents;
}
static void t10_poll(void)
{
    int fd = fresh();
    char b;
    CHECK(!(ready(fd, POLLIN) & POLLIN));
    CHECK(ready(fd, POLLOUT) & POLLOUT);
    struct job j = {.fd=fd, .op=OP_POLL, .events=POLLIN};
    pthread_t t = start(&j); blocked(&j);
    CHECK(write(fd, "P", 1) == 1);
    joined(t); CHECK(j.result == 1 && (j.revents & POLLIN));
    CHECK(read(fd, &b, 1) == 1 && b == 'P');
    fill(fd);
    CHECK(!(ready(fd, POLLOUT) & POLLOUT));
    j = (struct job){.fd=fd, .op=OP_POLL, .events=POLLOUT};
    t = start(&j); blocked(&j);
    CHECK(read(fd, &b, 1) == 1);
    joined(t); CHECK(j.result == 1 && (j.revents & POLLOUT));
    drain(fd); close(fd);
    int rfd = device(O_RDONLY | O_NONBLOCK), wfd = device(O_WRONLY);
    CHECK(!(ready(rfd, POLLIN) & POLLHUP));
    j = (struct job){.fd=rfd, .op=OP_POLL, .events=POLLIN};
    t = start(&j); blocked(&j); close(wfd);
    joined(t); CHECK(j.result == 1 && (j.revents & POLLHUP));
    CHECK(read(rfd, &b, 1) == 0); close(rfd);
}
static void t11_independent(void)
{
    const char *saved = path;
    int fd0 = fresh();
    path = strcmp(saved, "/dev/sbpipe0") == 0 ? "/dev/sbpipe1" : "/dev/sbpipe0";
    int fd1 = fresh();
    path = saved;
    int rfd = device(O_RDONLY);
    struct job j = {.fd=rfd, .op=OP_READ, .n=1};
    pthread_t t = start(&j); blocked(&j);
    CHECK(write(fd1, "Y", 1) == 1);
    char b;
    CHECK(read(fd1, &b, 1) == 1 && b == 'Y');
    CHECK(!atomic_load(&j.done));
    CHECK(write(fd0, "X", 1) == 1);
    joined(t); CHECK(j.result == 1 && j.data[0] == 'X');
    fill(fd0);
    CHECK(write(fd1, "Z", 1) == 1);
    CHECK(read(fd1, &b, 1) == 1 && b == 'Z');
    drain(fd0); close(rfd); close(fd0); close(fd1);
}

static void t15_processes(void)
{
    enum {N=4, RECORDS=512, BYTES=64};
    int anchor = fresh(), status;
    FILE *files[N]; pid_t readers[N], writers[N];
    unsigned char seen[N][RECORDS] = {{0}};
    for (int i=0; i<N; i++) { files[i]=tmpfile(); CHECK(files[i]); }
    fflush(NULL);
    for (int i=0; i<N; i++) {
        readers[i]=fork(); CHECK(readers[i]>=0);
        if (!readers[i]) {
            close(anchor);
            int fd=device(O_RDONLY | O_NONBLOCK);
            unsigned char record[BYTES];
            for (;;) {
                ssize_t n=read(fd, record, BYTES);
                if (!n) break;
                if (n<0 && errno==EINTR) continue;
                if (n<0 && errno==EAGAIN) { pause_ms(1); continue; }
                if (n!=BYTES || fwrite(record, BYTES, 1, files[i])!=1) _exit(2);
            }
            if (fflush(files[i])) _exit(3);
            close(fd); _exit(0);
        }
    }
    for (int i=0; i<N; i++) {
        writers[i]=fork(); CHECK(writers[i]>=0);
        if (!writers[i]) {
            close(anchor);
            int fd=device(O_WRONLY);
            for (int k=0; k<RECORDS; k++) {
                unsigned char record[BYTES];
                for (int b=0; b<BYTES; b++) record[b]=(unsigned char)(i*43+k*7+b);
                record[0]=(unsigned char)i;
                record[1]=(unsigned char)(k & 255);
                record[2]=(unsigned char)(k >> 8);
                ssize_t n;
                do { n=write(fd,record,BYTES); } while(n<0 && errno==EINTR);
                if(n!=BYTES) _exit(4);
            }
            close(fd); _exit(0);
        }
    }
    for(int i=0;i<N;i++) {
        CHECK(waitpid(writers[i], &status, 0)==writers[i]);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status)==0);
    }
    close(anchor);
    for(int i=0;i<N;i++) {
        CHECK(waitpid(readers[i], &status, 0)==readers[i]);
        CHECK(WIFEXITED(status) && WEXITSTATUS(status)==0);
        rewind(files[i]);
        unsigned char record[BYTES]; size_t n;
        while((n=fread(record,1,BYTES,files[i]))!=0) {
            CHECK(n==BYTES);
            int id=record[0], k=record[1]+256*record[2];
            CHECK(id<N && k<RECORDS && !seen[id][k]);
            seen[id][k]=1;
            for(int b=3;b<BYTES;b++) CHECK(record[b]==(unsigned char)(id*43+k*7+b));
        }
        CHECK(!ferror(files[i])); fclose(files[i]);
    }
    for(int i=0;i<N;i++) for(int k=0;k<RECORDS;k++) CHECK(seen[i][k]);
}
struct testcase { const char *id; void (*run)(void); };
static const struct testcase cases[] = {
    {"T02",t02_stream}, {"T03",t03_fifo_wrap}, {"T04",t04_blocking_read},
    {"T05",t05_blocking_write}, {"T06",t06_small_atomic}, {"T07",t07_nonblock},
    {"T08",t08_signal}, {"T09",t09_fault}, {"T10",t10_poll},
    {"T11",t11_independent}, {"T15",t15_processes}
};
int main(int argc, char **argv)
{
    FILE *f=fopen("/sys/module/sbpipe/parameters/capacity", "r");
    CHECK(f && fscanf(f,"%zu",&cap)==1); fclose(f);
    CHECK(cap>=64);
    if(argc>1) path=argv[1];
    if(argc>3) { fprintf(stderr,"usage: %s [device [Txx]]\n",argv[0]); return 2; }
    setvbuf(stdout,NULL,_IOLBF,0);
    int ran=0;
    for(size_t i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        if(argc==3 && strcmp(argv[2],cases[i].id)) continue;
        printf("RUN %s %s capacity=%zu\n",cases[i].id,path,cap);
        cases[i].run(); printf("PASS %s\n",cases[i].id); ran++;
    }
    CHECK(ran>0);
    return 0;
}
