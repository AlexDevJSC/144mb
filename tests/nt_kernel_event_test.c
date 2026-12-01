/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "nt_kernel_event.h"
#include <pthread.h>
#include <stdio.h>
#include <string.h>
static void *signal_worker(void *arg)
{
    struct timespec delay={.tv_sec=0,.tv_nsec=20000000};
    while(nanosleep(&delay,&delay) && errno==EINTR) {}
    return nt_kernel_event_signal(arg)?NULL:arg;
}
int main(void)
{
    struct nt_kernel_event a,b;
    if(!nt_kernel_event_open(&a)) {
        int error=errno;
        if(error==ENOSYS || error==ENOENT || error==EACCES || error==EPERM ||
           error==ENODEV || error==ENOTTY) {
            printf("SKIP NTSYNC unavailable: %s\n",strerror(error));return 77;
        }
        fprintf(stderr,"NTSYNC open: %s\n",strerror(error));return 1;
    }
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
    nt_kernel_event_close(&b);
    puts(ok?"PASS NTSYNC shared namespace, atomic WaitAll, auto-reset and peer lifetime":"FAIL NTSYNC event contract");
    return !ok;
}
