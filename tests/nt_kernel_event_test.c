/* SPDX-License-Identifier: MIT */
#define _POSIX_C_SOURCE 200809L
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif
#include "nt_kernel_event.h"
#include <stdio.h>
#include <string.h>
#include <pthread.h>
static void *signal_worker(void *arg)
{
    struct timespec delay={.tv_sec=0,.tv_nsec=20000000};
    while(nanosleep(&delay,&delay) && errno==EINTR) {}
    return nt_kernel_event_signal(arg)?NULL:arg;
}
int main(void)
{
    struct nt_kernel_event e;
    if(!nt_kernel_event_open(&e)) {
        int error=errno;
        if(error==ENOSYS || error==ENOENT || error==EACCES || error==EPERM || error==ENODEV || error==ENOTTY) {
            printf("SKIP NTSYNC unavailable: %s\n",strerror(error));return 77;
        }
        fprintf(stderr,"NTSYNC open: %s\n",strerror(error));return 1;
    }
    int ok=!nt_kernel_event_wait(&e,0) && errno==ETIMEDOUT &&
        nt_kernel_event_signal(&e) && nt_kernel_event_wait(&e,100) &&
        !nt_kernel_event_wait(&e,0) && errno==ETIMEDOUT;
    pthread_t thread;
    if(ok && pthread_create(&thread,NULL,signal_worker,&e)==0) {
        void *out=NULL;
        ok=nt_kernel_event_wait(&e,1000);
        if(pthread_join(thread,&out) || out) ok=0;
    } else ok=0;
    nt_kernel_event_close(&e);
    puts(ok?"PASS NTSYNC auto-reset, timeout and threaded signal":"FAIL NTSYNC event contract");
    return !ok;
}
