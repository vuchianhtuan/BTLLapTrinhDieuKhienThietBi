#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { WRITERS=4, READERS=4, LIMIT=1<<24 };
struct record { uint32_t magic, id; uint64_t seq; uint8_t payload[48]; };
_Static_assert(sizeof(struct record)==64, "record must be exactly 64 bytes");
static const char *path;
static pthread_barrier_t barrier;
static pthread_mutex_t ledger=PTHREAD_MUTEX_INITIALIZER;
static atomic_int stop_writers, failed;
static unsigned char *seen[WRITERS];
static uint64_t written[WRITERS], received[WRITERS];
static void error(const char *what)
{
    if(!atomic_exchange(&failed,1)) perror(what);
    atomic_store(&stop_writers,1);
}
static struct record make_record(unsigned int id, uint64_t seq)
{
    struct record r={.magic=UINT32_C(0x53425050), .id=id, .seq=seq};
    for(size_t b=0;b<sizeof(r.payload);b++)
        r.payload[b]=(uint8_t)(id*71+b*19+(seq >> ((b%8)*8)));
    return r;
}
static void *writer(void *arg)
{
    unsigned int id=*(unsigned int *)arg;
    int fd=open(path,O_WRONLY|O_NONBLOCK);
    if(fd<0) error("writer open");
    int br=pthread_barrier_wait(&barrier);
    if(br && br!=PTHREAD_BARRIER_SERIAL_THREAD) error("writer barrier");
    if(fd<0) return NULL;
    while(!atomic_load(&stop_writers)) {
        if(written[id]>=LIMIT) { errno=EOVERFLOW; error("ledger limit"); break; }
        struct record r=make_record(id,written[id]);
        ssize_t n=write(fd,&r,sizeof(r));
        if(n==(ssize_t)sizeof(r)) { written[id]++; continue; }
        if(n<0 && errno==EINTR) continue;
        if(n<0 && errno==EAGAIN) {
            struct pollfd p={fd,POLLOUT,0};
            if(poll(&p,1,10)<0 && errno!=EINTR) error("writer poll");
            continue;
        }
        errno=EPROTO; error("atomic write returned short/error"); break;
    }
    close(fd); return NULL;
}
static void inspect(const struct record *r)
{
    if(r->magic!=UINT32_C(0x53425050) || r->id>=WRITERS || r->seq>=LIMIT) {
        errno=EBADMSG; error("record header corrupted"); return;
    }
    struct record expected=make_record(r->id,r->seq);
    if(memcmp(r,&expected,sizeof(expected))) {
        errno=EBADMSG; error("record payload interleaved/corrupted"); return;
    }
    pthread_mutex_lock(&ledger);
    unsigned char mask=(unsigned char)(1U << (r->seq%8));
    if(seen[r->id][r->seq/8]&mask) {
        errno=EEXIST; error("duplicate record");
    }
    seen[r->id][r->seq/8]|=mask;
    received[r->id]++;
    pthread_mutex_unlock(&ledger);
}
static void *reader(void *arg)
{
    (void)arg;
    int fd=open(path,O_RDONLY|O_NONBLOCK);
    if(fd<0) error("reader open");
    int br=pthread_barrier_wait(&barrier);
    if(br && br!=PTHREAD_BARRIER_SERIAL_THREAD) error("reader barrier");
    if(fd<0) return NULL;
    for(;;) {
        struct record r;
        ssize_t n=read(fd,&r,sizeof(r));
        if(n==0) break;
        if(n<0 && errno==EINTR) continue;
        if(n<0 && errno==EAGAIN) {
            struct pollfd p={fd,POLLIN,0};
            if(poll(&p,1,10)<0 && errno!=EINTR) error("reader poll");
            continue;
        }
        if(n!=(ssize_t)sizeof(r)) {
            errno=EBADMSG; error("reader got partial/corrupted frame");
        } else inspect(&r);
        /* Keep draining on a detected fault so writers can finish. */
    }
    close(fd); return NULL;
}
static double monotonic(void)
{
    struct timespec ts;
    if(clock_gettime(CLOCK_MONOTONIC,&ts)) { perror("clock_gettime"); exit(2); }
    return (double)ts.tv_sec+(double)ts.tv_nsec/1e9;
}
int main(int argc,char **argv)
{
    if(argc!=3) { fprintf(stderr,"usage: %s /dev/sbpipeN seconds(>=60)\n",argv[0]); return 2; }
    char *end;
    long seconds=strtol(argv[2],&end,10);
    if(*end || seconds<60 || seconds>3600) return 2;
    path=argv[1];
    setvbuf(stdout,NULL,_IOLBF,0);
    int anchor=open(path,O_WRONLY|O_NONBLOCK);
    if(anchor<0) { perror("anchor open"); return 2; }
    /* The runner reloads the module before this test: no leftover bytes. */
    pthread_t w[WRITERS],r[READERS];
    unsigned int ids[WRITERS];
    for(int i=0;i<WRITERS;i++) {
        seen[i]=calloc(LIMIT/8,1);
        if(!seen[i]) { perror("calloc"); return 2; }
    }
    if(pthread_barrier_init(&barrier,NULL,WRITERS+READERS+1)) return 2;
    atomic_init(&stop_writers,0); atomic_init(&failed,0);
    for(unsigned int i=0;i<WRITERS;i++) {
        ids[i]=i;
        if(pthread_create(&w[i],NULL,writer,&ids[i])) return 2;
    }
    for(int i=0;i<READERS;i++) if(pthread_create(&r[i],NULL,reader,NULL)) return 2;
    int br=pthread_barrier_wait(&barrier);
    if(br && br!=PTHREAD_BARRIER_SERIAL_THREAD) return 2;
    double begin=monotonic();
    printf("RUN T13 %s writers=%d readers=%d requested_seconds=%ld\n",
           path,WRITERS,READERS,seconds);
    /* Sleep in short intervals and measure elapsed wall time, not CPU time. */
    while(monotonic()-begin<(double)seconds && !atomic_load(&failed)) {
        struct timespec delay={0,100000000};
        while(nanosleep(&delay,&delay) && errno==EINTR) { }
    }
    atomic_store(&stop_writers,1);
    for(int i=0;i<WRITERS;i++) if(pthread_join(w[i],NULL)) return 2;
    double elapsed=monotonic()-begin;
    close(anchor); /* Last writer: empty readers now receive EOF. */
    for(int i=0;i<READERS;i++) if(pthread_join(r[i],NULL)) return 2;
    for(int i=0;i<WRITERS;i++) {
        if(!written[i] || written[i]!=received[i]) {
            errno=ENODATA; error("lost/extra records or idle writer");
        }
        for(uint64_t seq=0;seq<written[i];seq++) {
            if(!(seen[i][seq/8]&(1U << (seq%8)))) {
                errno=ENODATA; error("missing sequence"); break;
            }
        }
        printf("writer=%d written=%llu received=%llu bytes=%llu\n",i,
               (unsigned long long)written[i],(unsigned long long)received[i],
               (unsigned long long)(written[i]*64));
        free(seen[i]);
    }
    pthread_barrier_destroy(&barrier);
    if(elapsed<(double)seconds) { errno=ETIMEDOUT; error("stress ended too early"); }
    printf("%s T13 elapsed_seconds=%.3f\n",atomic_load(&failed)?"FAIL":"PASS",elapsed);
    return atomic_load(&failed)?1:0;
}
