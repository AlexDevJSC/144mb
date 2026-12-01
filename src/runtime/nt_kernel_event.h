/* SPDX-License-Identifier: MIT */
/* Use the distro's Linux UAPI, not a copied private ioctl ABI. */
#ifndef NT_KERNEL_EVENT_H
#define NT_KERNEL_EVENT_H
#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#if defined(__has_include)
# if __has_include(<linux/ntsync.h>)
#  include <linux/ntsync.h>
#  if defined(NTSYNC_IOC_CREATE_EVENT) && defined(NTSYNC_IOC_WAIT_ANY)
#   define NT_KERNEL_EVENT_AVAILABLE 1
#  endif
# endif
#endif
struct nt_kernel_event { int device,event; };
static inline void nt_kernel_event_close(struct nt_kernel_event *e)
{
    if(e->event>=0) close(e->event);
    if(e->device>=0) close(e->device);
    *e=(struct nt_kernel_event){-1,-1};
}
static inline bool nt_kernel_event_open(struct nt_kernel_event *e)
{
    *e=(struct nt_kernel_event){-1,-1};
#ifdef NT_KERNEL_EVENT_AVAILABLE
    struct stat st;
    e->device=open("/dev/ntsync",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(e->device<0) return false;
    if(fstat(e->device,&st) || !S_ISCHR(st.st_mode) || st.st_uid!=0) {
        nt_kernel_event_close(e);errno=EACCES;return false;
    }
    const struct ntsync_event_args args={.manual=0,.signaled=0};
    e->event=ioctl(e->device,NTSYNC_IOC_CREATE_EVENT,&args);
    if(e->event<0) {
        int error=errno;nt_kernel_event_close(e);errno=error;return false;
    }
    if(fcntl(e->event,F_SETFD,FD_CLOEXEC)<0) {
        int error=errno;nt_kernel_event_close(e);errno=error;return false;
    }
    return true;
#else
    errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_event_signal(const struct nt_kernel_event *e)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    uint32_t previous=0;
    return ioctl(e->event,NTSYNC_IOC_EVENT_SET,&previous)==0;
#else
    (void)e;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_event_wait(const struct nt_kernel_event *e,uint32_t milliseconds)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    struct timespec now;
    if(clock_gettime(CLOCK_MONOTONIC,&now)) return false;
    uint64_t timeout=(uint64_t)now.tv_sec*UINT64_C(1000000000)+(uint64_t)now.tv_nsec+
        (uint64_t)milliseconds*UINT64_C(1000000);
    uint32_t fd=(uint32_t)e->event;
    struct ntsync_wait_args args={.timeout=timeout,.objs=(uintptr_t)&fd,.count=1,.owner=1};
    int r;
    do r=ioctl(e->device,NTSYNC_IOC_WAIT_ANY,&args); while(r<0 && errno==EINTR);
    return r==0 && args.index==0;
#else
    (void)e;(void)milliseconds;errno=ENOSYS;return false;
#endif
}
#endif
