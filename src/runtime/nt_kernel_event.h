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
static inline bool nt_kernel_event_open_peer(struct nt_kernel_event *e,const struct nt_kernel_event *peer)
{
    *e=(struct nt_kernel_event){-1,-1};
#ifdef NT_KERNEL_EVENT_AVAILABLE
    struct stat st;
    e->device=peer?fcntl(peer->device,F_DUPFD_CLOEXEC,3):open("/dev/ntsync",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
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
    (void)peer;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_event_open(struct nt_kernel_event *e)
{return nt_kernel_event_open_peer(e,NULL);}
static inline bool nt_kernel_event_signal(const struct nt_kernel_event *e)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    uint32_t previous=0;
    return ioctl(e->event,NTSYNC_IOC_EVENT_SET,&previous)==0;
#else
    (void)e;errno=ENOSYS;return false;
#endif
}
/* All members must originate in the same NTSYNC open-file namespace.
 * The kernel validates the association and atomically consumes WaitAll. */
static inline bool nt_kernel_event_wait_many(const struct nt_kernel_event *const *events,
    uint32_t count,bool all,uint32_t milliseconds,uint32_t *index)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    if(!events || !count || count>NTSYNC_MAX_WAIT_COUNT) {errno=EINVAL;return false;}
    uint32_t fds[NTSYNC_MAX_WAIT_COUNT];
    for(uint32_t i=0;i<count;i++) {
        if(!events[i] || events[i]->device<0 || events[i]->event<0) {errno=EINVAL;return false;}
        fds[i]=(uint32_t)events[i]->event;
        for(uint32_t j=0;j<i;j++) if(fds[j]==fds[i]) {errno=EINVAL;return false;}
    }
    struct timespec now;
    if(clock_gettime(CLOCK_MONOTONIC,&now)) return false;
    uint64_t timeout=(uint64_t)now.tv_sec*UINT64_C(1000000000)+(uint64_t)now.tv_nsec+
        (uint64_t)milliseconds*UINT64_C(1000000);
    struct ntsync_wait_args args={.timeout=timeout,.objs=(uintptr_t)fds,.count=count,.owner=1};
    int r;
    do r=ioctl(events[0]->device,all?NTSYNC_IOC_WAIT_ALL:NTSYNC_IOC_WAIT_ANY,&args);
    while(r<0 && errno==EINTR);
    if(r) return false;
    if(args.index>=count || (all && args.index!=0)) {errno=EIO;return false;}
    if(index) *index=args.index;
    return true;
#else
    (void)events;(void)count;(void)all;(void)milliseconds;(void)index;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_event_wait(const struct nt_kernel_event *e,uint32_t milliseconds)
{
    const struct nt_kernel_event *events[]={e};
    return nt_kernel_event_wait_many(events,1,false,milliseconds,NULL);
}
#endif
