/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "nt_kernel_event.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#ifdef NT_KERNEL_EVENT_AVAILABLE
static void *signal_worker(void *arg)
{
    struct timespec delay={.tv_sec=0,.tv_nsec=20000000};
    while(nanosleep(&delay,&delay) && errno==EINTR) {}
    return nt_kernel_event_signal(arg)?NULL:arg;
}
static bool primitives(const struct nt_kernel_event *peer)
{
    struct nt_kernel_event manual={-1,-1},sem={-1,-1},mutex={-1,-1};
    bool ok=nt_kernel_event_create(&manual,peer,true,true) &&
        nt_kernel_semaphore_create(&sem,peer,1,2) && nt_kernel_mutex_create(&mutex,peer,0,0);
    uint32_t previous=0,count=0,maximum=0,index=99;
    const struct nt_kernel_event *pair[]={&manual,&sem};
    const struct nt_kernel_event *one[]={&mutex};
    if(ok) ok=nt_kernel_wait_objects(pair,2,true,0,101,&index)==NT_KERNEL_WAIT_READY && index==0 &&
        nt_kernel_event_wait(&manual,0) && !nt_kernel_event_wait(&sem,0) &&
        nt_kernel_semaphore_release(&sem,2,&previous) && previous==0 &&
        !nt_kernel_semaphore_release(&sem,1,NULL) &&
        nt_kernel_semaphore_query(&sem,&count,&maximum) && count==2 && maximum==2 &&
        nt_kernel_event_reset(&manual,&previous) && previous==1 &&
        nt_kernel_wait_objects(pair,2,true,0,101,&index)==NT_KERNEL_WAIT_TIMEOUT &&
        nt_kernel_semaphore_query(&sem,&count,NULL) && count==2 &&
        nt_kernel_wait_objects(one,1,false,0,101,&index)==NT_KERNEL_WAIT_READY &&
        nt_kernel_wait_objects(one,1,false,0,101,&index)==NT_KERNEL_WAIT_READY &&
        nt_kernel_wait_objects(one,1,false,0,202,&index)==NT_KERNEL_WAIT_TIMEOUT &&
        !nt_kernel_mutex_unlock(&mutex,202,NULL) &&
        nt_kernel_mutex_unlock(&mutex,101,&previous) && previous==2 &&
        nt_kernel_mutex_abandon(&mutex,101) &&
        nt_kernel_wait_objects(one,1,false,0,202,&index)==NT_KERNEL_WAIT_ABANDONED &&
        index==0 && nt_kernel_mutex_unlock(&mutex,202,&previous) && previous==1;
    nt_kernel_event_close(&mutex);nt_kernel_event_close(&sem);nt_kernel_event_close(&manual);
    return ok;
}
#endif
int main(void)
{
#ifndef NT_KERNEL_EVENT_AVAILABLE
    puts("SKIP NTSYNC build UAPI unavailable");
    return 77;
#else
    /* Separate device admission from the actual CREATE_EVENT ioctl.
     * ENOTTY on an admitted node is a contract failure, not a skip. */
    int fd = open("/dev/ntsync", O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0) {
        const int error = errno;
        if (error == ENOENT || error == EACCES || error == EPERM ||
            error == ENODEV || error == ENXIO) {
            printf("SKIP NTSYNC admission blocked: %s\n", strerror(error));
            return 77;
        }
        fprintf(stderr, "FAIL NTSYNC device open: %s\n", strerror(error));
        return 1;
    }
    struct stat st;
    if (fstat(fd, &st) || !S_ISCHR(st.st_mode) || st.st_uid != 0) {
        close(fd);
        fputs("FAIL NTSYNC device identity\n", stderr);
        return 1;
    }
    struct nt_kernel_event admitted = {fd, -1}, a, b;
    if (!nt_kernel_event_open_peer(&a, &admitted)) {
        const int error = errno;
        close(fd);
        fprintf(stderr, "FAIL NTSYNC CREATE_EVENT after admission: %s\n", strerror(error));
        return 1;
    }
    close(fd);
    puts("M7514_NTSYNC admitted device and real CREATE_EVENT");
    if(!nt_kernel_event_open_peer(&b,&a)) {nt_kernel_event_close(&a);return 2;}
    const struct nt_kernel_event *both[]={&a,&b};
    uint32_t index=99;
    bool ok=!nt_kernel_event_wait(&a,0) && errno==ETIMEDOUT &&
        nt_kernel_event_signal(&a) && !nt_kernel_event_wait_many(both,2,true,0,&index) &&
        errno==ETIMEDOUT && nt_kernel_event_wait_many(both,2,false,0,&index) && index==0 &&
        !nt_kernel_event_wait(&a,0) && errno==ETIMEDOUT &&
        nt_kernel_event_signal(&a) && nt_kernel_event_signal(&b) &&
        nt_kernel_event_wait_many(both,2,true,100,&index) && index==0 &&
        !nt_kernel_event_wait(&a,0) && errno==ETIMEDOUT &&
        !nt_kernel_event_wait(&b,0) && errno==ETIMEDOUT;
    /* Closing the originating event/descriptor cannot invalidate its peer. */
    nt_kernel_event_close(&a);
    pthread_t thread;
    if(ok && pthread_create(&thread,NULL,signal_worker,&b)==0) {
        void *out=NULL;
        ok=nt_kernel_event_wait(&b,1000);
        if(pthread_join(thread,&out) || out) ok=false;
    } else ok=false;
    if(ok) ok=primitives(&b);
    nt_kernel_event_close(&b);
    puts(ok?"PASS NTSYNC events, semaphore count/overflow, mutex recursion/abandonment and atomic WaitAll":"FAIL NTSYNC event contract");
    return !ok;
#endif
}
