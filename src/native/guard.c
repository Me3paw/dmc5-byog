#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "budget.h"

typedef unsigned long long U64;
typedef struct { int pid,ppid,owned; U64 rss,swap; } Task;
typedef struct { U64 rss,swap,largest,available,free_swap; int count,largest_pid; } Sample;
static Task tasks[1024];
static int logfd=2;
static const char *fault;
static int bad_pid,bad_errno;

static int unavailable(const char *reason,int pid,int error) {
    fault=reason;
    bad_pid=pid;
    bad_errno=error;
    return 0;
}

static U64 millis(void) {
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC,&t);
    return (U64)t.tv_sec*1000+t.tv_nsec/1000000;
}

static int memory(Sample *s) {
    FILE *f=fopen("/proc/meminfo","re");
    if(!f) return unavailable("meminfo",0,errno);
    char line[256];
    int ok=0,swap_ok=0;
    while(fgets(line,sizeof line,f)) {
        if(sscanf(line,"MemAvailable: %llu",&s->available)==1) ok=1;
        if(sscanf(line,"SwapFree: %llu",&s->free_swap)==1) { swap_ok=1; break; }
    }
    fclose(f);
    return (ok && swap_ok) || unavailable(ok?"swapfree":"available",0,0);
}

static int status(int pid,Task *task) {
    char path[64],line[256];
    snprintf(path,sizeof path,"/proc/%d/status",pid);
    FILE *f=fopen(path,"re");
    if(!f) return unavailable("open-status",pid,errno);
    *task=(Task){.pid=pid,.ppid=-1};
    int seen=0,zombie=0;
    while(fgets(line,sizeof line,f)) {
        if(!strncmp(line,"State:",6)) zombie=strchr(line,'Z')!=NULL || strchr(line,'X')!=NULL;
        if(sscanf(line,"PPid: %d",&task->ppid)==1) continue;
        if(sscanf(line,"VmRSS: %llu",&task->rss)==1) seen=1;
        if(sscanf(line,"VmSwap: %llu",&task->swap)==1) break;
    }
    fclose(f);
    if(task->ppid<0) return unavailable("missing-ppid",pid,0);
    if(!seen && !zombie) return unavailable("missing-rss",pid,0);
    return 1;
}

static int collect(Sample *s,int ui,int runner,int terminate) {
    int self=getpid(),n=0,found_self=0,found_ui=!ui,found_runner=!runner,overflow=0;
    DIR *dir=opendir("/proc");
    if(!dir) return unavailable("proc",0,errno);
    struct dirent *de;
    while((de=readdir(dir))) {
        char *end;
        long pid=strtol(de->d_name,&end,10);
        if(*end || pid<=0) continue;
        struct stat st;
        if(fstatat(dirfd(dir),de->d_name,&st,AT_SYMLINK_NOFOLLOW) || st.st_uid!=getuid()) continue;
        Task t;
        if(!status((int)pid,&t)) {
            if(!fstatat(dirfd(dir),de->d_name,&st,AT_SYMLINK_NOFOLLOW) && st.st_uid==getuid()) overflow=1;
            continue;
        }
        if(terminate && t.ppid==self) kill(t.pid,SIGKILL);
        if(n==1024) { unavailable("too-many",pid,0); overflow=1; continue; }
        if(pid==self) { found_self=1; t.owned=1; }
        if(pid==ui) found_ui=1;
        tasks[n++]=t;
    }
    closedir(dir);
    if(terminate) return 1;
    if(overflow) return 0;
    if(!found_self) return unavailable("missing-supervisor",self,0);
    if(!found_ui) return unavailable("missing-ui",ui,0);
    for(int pass=0;pass<n;pass++) {
        int changed=0;
        for(int i=0;i<n;i++) if(!tasks[i].owned) {
            for(int j=0;j<n;j++) if(tasks[j].owned && tasks[i].ppid==tasks[j].pid) {
                tasks[i].owned=1;
                changed=1;
                break;
            }
        }
        if(!changed) break;
    }
    for(int i=0;i<n;i++) {
        Task *t=tasks+i;
        if(!t->owned && t->pid!=ui) continue;
        if(t->pid==runner) found_runner=1;
        s->rss+=t->rss;
        s->swap+=t->swap;
        s->count++;
        if(t->rss>s->largest) { s->largest=t->rss; s->largest_pid=t->pid; }
    }
    if(!found_runner) return unavailable("missing-runner",runner,0);
    return memory(s);
}

static int measure(Sample *s,int ui,int runner) {
    for(int retry=0;retry<4;++retry) {
        *s=(Sample){0};
        fault="unknown";
        bad_pid=bad_errno=0;
        if(collect(s,ui,runner,0)) return 1;
        budget_print(logfd,"MISS %llu reason=%s pid=%d errno=%d attempt=%d\n",millis(),fault,bad_pid,bad_errno,retry+1);
        if(retry<3) usleep(10000);
    }
    return 0;
}

typedef struct { U64 low; } Pressure;

static U64 continuous(U64 *since,int active,U64 ms) {
    if(!active) *since=0;
    else if(!*since) *since=ms;
    return *since?ms-*since:0;
}

static const char *decision(const Sample *s,Pressure *p,U64 ms,U64 limit) {
    U64 elapsed=continuous(&p->low,s->available<HEADROOM_KIB,ms);

    if(s->rss>=limit) return "resident";
    if(s->available<EMERGENCY_KIB) return "reserve";
    if(s->available<512U*1024U && s->free_swap<SWAP_RESERVE_KIB) return "swap-pressure";
    if(s->available<HEADROOM_KIB && elapsed>=GRACE_MS) return "pressure";
    return NULL;
}

static void report(const Sample *s,const char *event) {
    budget_print(logfd,"RAM %llu %s rss=%llu swap=%llu largest=%llu pid=%d tasks=%d available=%llu swapfree=%llu\n",
        millis(),event,s->rss,s->swap,s->largest,s->largest_pid,s->count,s->available,s->free_swap);
}

static int reap_tree(void) {
    for(unsigned n=0;n<80;n++) {
        while(waitpid(-1,NULL,WNOHANG)>0) {}
        if(waitpid(-1,NULL,WNOHANG)<0 && errno==ECHILD) return 1;
        collect(NULL,0,0,1);
        usleep(20000);
    }
    return 0;
}

static void fixture(void) {
    pid_t sub=fork();
    if(sub<0) _exit(104);
    if(!sub) {
        if(setsid()<0) _exit(105);
        volatile unsigned char *mem=malloc(12*MIB);
        if(!mem) _exit(106);
        for(unsigned i=0;i<12*MIB;i+=4096) mem[i]=1;
        sleep(5);
        _exit(107);
    }
    sleep(4);
    _exit(108);
}

int main(int argc,char **argv) {
    if(argc!=2) return 100;
    int test=!strcmp(argv[1],"--check");
    if(!test && strcmp(argv[1],"game") && strcmp(argv[1],"probe")) return 100;
    int ui=test?0:getppid();
    if(!test) {
        char path[PATH_MAX];
        if(!realpath("live",path) || strlen(path)+16>=sizeof path) return 101;
        strcat(path,"/budget.log");
        logfd=open(path,O_WRONLY|O_APPEND|O_CREAT|O_NOFOLLOW|O_CLOEXEC,0600);
        if(logfd<0 || flock(logfd,LOCK_EX|LOCK_NB) || ftruncate(logfd,0) ||
            setenv("HOM25_LIMIT_LOG",path,1)) return 101;
    }
    Sample base={0};
    if(prctl(PR_SET_CHILD_SUBREAPER,1,0,0,0) || !measure(&base,ui,0)) {
        budget_print(logfd,"STOP monitor-unavailable errno=%d\n",errno);
        return 102;
    }
    U64 limit=test?base.rss+8*1024:RSS_KIB;
    if(HOM25_OBSERVE && !test) budget_print(logfd,"OBSERVE ram_stop=0 gpu_cap=0 pacing=0 poll_ms=%u\n",POLL_MS);
    else budget_print(logfd,"LIMIT rss_kib=%llu floor_kib=%u emergency_kib=%u gpu_bytes=%llu poll_ms=%u grace_ms=%u swap_kib=%u\n",
        limit,HEADROOM_KIB,EMERGENCY_KIB,GPU_BYTES,POLL_MS,GRACE_MS,SWAP_RESERVE_KIB);
    report(&base,"start");
    if(!HOM25_OBSERVE && !test && (base.available<START_KIB || base.rss>=limit)) return 103;
    pid_t child=fork();
    if(child<0) return 104;
    if(child==0) {
        if(test) fixture();
        execl("/system/bin/sh","sh","live/run.sh",argv[1],"monitored",(char *)NULL);
        _exit(110);
    }
    Pressure pressure={0};
    U64 next=0;
    const char *stop=NULL;
    for(;;) {
        int code;
        pid_t done=waitpid(child,&code,WNOHANG);
        if(done==child) {
            int rc=WIFEXITED(code)?WEXITSTATUS(code):128+WTERMSIG(code);
            int clean=reap_tree();
            budget_print(logfd,"END rc=%d clean=%d\n",rc,clean);
            return test || !clean?111:rc;
        }
        if(done<0 && errno!=EINTR) { stop="wait"; break; }
        Sample sample={0};
        if(!test && getppid()!=ui) {
            budget_print(logfd,"PARENT lost=%d current=%d\n",ui,getppid());
            stop="monitor-unavailable";
            break;
        }
        if(!measure(&sample,ui,child)) {
            if(HOM25_OBSERVE && !test) { usleep(POLL_MS*1000); continue; }
            stop="monitor-unavailable";
            break;
        }
        U64 ms=millis();
        if(!HOM25_OBSERVE || test) stop=decision(&sample,&pressure,ms,limit);
        if(stop || sample.available<HEADROOM_KIB || ms>=next) {
            report(&sample,stop?stop:"sample");
            next=ms+500;
        }
        if(stop) break;
        usleep(POLL_MS*1000);
    }
    budget_print(logfd,"STOP %s\n",stop);
    kill(child,SIGKILL);
    int clean=reap_tree();
    budget_print(logfd,"END clean=%d\n",clean);
    if(test) return clean && !strcmp(stop,"resident")?0:112;
    if(!clean) return 114;
    return !strcmp(stop,"monitor-unavailable") || !strcmp(stop,"wait")?115:113;
}
