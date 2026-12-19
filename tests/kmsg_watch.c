#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static volatile sig_atomic_t stopping;
static void stop(int sig) { (void)sig; stopping=1; }
int main(int argc,char **argv)
{
    if(argc!=3) return 2;
    int fd=open("/dev/kmsg",O_RDONLY|O_NONBLOCK), failed=0;
    if(fd<0 || lseek(fd,0,SEEK_END)<0) { perror("kmsg open/seek"); return 2; }
    FILE *out=fopen(argv[1],"wb");
    if(!out) { perror("kmsg log"); return 2; }
    struct sigaction sa={0}; sa.sa_handler=stop;
    sigemptyset(&sa.sa_mask);
    if(sigaction(SIGTERM,&sa,NULL) || sigaction(SIGINT,&sa,NULL)) return 2;
    FILE *ready=fopen(argv[2],"w");
    if(!ready) return 2;
    fputs("ready\n",ready); fclose(ready);
    for(;;) {
        char line[16385];
        ssize_t n=read(fd,line,sizeof(line)-1);
        if(n>0) {
            line[n]='\0';
            if(fwrite(line,1,(size_t)n,out)!=(size_t)n || fflush(out)) return 2;
            static const char *const bad[]={"oops","bug:","warning","kernel panic",
                "kasan:","kcsan:","possible circular locking","inconsistent lock state",
                "scheduling while atomic","sleeping function called"};
            for(size_t i=0;i<sizeof(bad)/sizeof(bad[0]);i++) {
                if(strcasestr(line,bad[i])) {
                    fprintf(stderr,"FAIL T14 kernel message: %s",line);
                    failed=1; break;
                }
            }
            continue;
        }
        if(n<0 && errno==EINTR) continue;
        if(n<0 && errno==EPIPE) {
            /* Reader overrun means evidence was lost: cannot claim a clean run. */
            fprintf(stderr,"FAIL T14 /dev/kmsg overrun\n"); failed=1; continue;
        }
        if(n<0 && errno==EAGAIN) {
            if(stopping) break;
            struct pollfd p={fd,POLLIN,0};
            if(poll(&p,1,100)<0 && errno!=EINTR) { perror("kmsg poll"); return 2; }
            continue;
        }
        perror("kmsg read"); return 2;
    }
    close(fd);
    if(fclose(out)) return 2;
    return failed?1:0;
}
