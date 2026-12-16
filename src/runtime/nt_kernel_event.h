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
#include <sys/sysmacros.h>
#include <sys/vfs.h>
#include <linux/magic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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
enum nt_kernel_wait_result { NT_KERNEL_WAIT_ERROR,NT_KERNEL_WAIT_READY,NT_KERNEL_WAIT_TIMEOUT,NT_KERNEL_WAIT_ABANDONED };
static inline void nt_kernel_event_close(struct nt_kernel_event *e)
{
    if(e->event>=0) close(e->event);
    if(e->device>=0) close(e->device);
    *e=(struct nt_kernel_event){-1,-1};
}
/* NTSYNC is a misc character device. st_uid is namespace-relative;
 * the kernel-assigned device number is not. Never authorize by an
 * environment variable or assume a fixed dynamic minor. */
static inline bool nt_kernel_misc_minor(FILE *listing,unsigned int *minor_out)
{
    char line[256],number[16],name[64],extra;
    unsigned int value=0,found=0;
    while(fgets(line,sizeof(line),listing)) {
        if(!strchr(line,'\n')) return false;
        if(sscanf(line," %15[0-9] %63s %c",number,name,&extra)==2 &&
           strcmp(name,"ntsync")==0) {
            errno=0;
            unsigned long m=strtoul(number,NULL,10);
            if(++found!=1 || errno || m>1048575UL) return false;
            value=(unsigned int)m;
        }
    }
    if(ferror(listing) || found!=1) return false;
    *minor_out=value;
    return true;
}
static inline bool nt_kernel_misc_matches(const struct stat *st,unsigned int registered_minor)
{
    return S_ISCHR(st->st_mode) && major(st->st_rdev)==10U &&
        minor(st->st_rdev)==registered_minor;
}
static inline bool nt_kernel_device_identity(int fd)
{
    struct stat st;
    struct statfs fs;
    unsigned int registered_minor;
    if(fstat(fd,&st)) return false;
    FILE *listing=fopen("/proc/misc","r");
    if(!listing) return false;
    bool ok=fstatfs(fileno(listing),&fs)==0 && fs.f_type==PROC_SUPER_MAGIC &&
        nt_kernel_misc_minor(listing,&registered_minor) &&
        nt_kernel_misc_matches(&st,registered_minor);
    fclose(listing);
    if(!ok) errno=EACCES;
    return ok;
}
static inline bool nt_kernel_object_open(struct nt_kernel_event *e,const struct nt_kernel_event *peer,
    unsigned long request,const void *args)
{
    *e=(struct nt_kernel_event){-1,-1};
#ifdef NT_KERNEL_EVENT_AVAILABLE
    e->device=peer?fcntl(peer->device,F_DUPFD_CLOEXEC,3):open("/dev/ntsync",O_RDONLY|O_CLOEXEC|O_NOFOLLOW);
    if(e->device<0) return false;
    if(!nt_kernel_device_identity(e->device)) {
        int error=errno;nt_kernel_event_close(e);errno=error;return false;
    }
    e->event=ioctl(e->device,request,args);
    if(e->event<0) {
        int error=errno;nt_kernel_event_close(e);errno=error;return false;
    }
    if(fcntl(e->event,F_SETFD,FD_CLOEXEC)<0) {
        int error=errno;nt_kernel_event_close(e);errno=error;return false;
    }
    return true;
#else
    (void)peer;(void)request;(void)args;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_event_create(struct nt_kernel_event *e,const struct nt_kernel_event *peer,
    bool manual,bool signaled)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    const struct ntsync_event_args args={.manual=manual,.signaled=signaled};
    return nt_kernel_object_open(e,peer,NTSYNC_IOC_CREATE_EVENT,&args);
#else
    *e=(struct nt_kernel_event){-1,-1};(void)peer;(void)manual;(void)signaled;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_event_open_peer(struct nt_kernel_event *e,const struct nt_kernel_event *peer)
{return nt_kernel_event_create(e,peer,false,false);}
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
static inline bool nt_kernel_event_reset(const struct nt_kernel_event *e,uint32_t *previous)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    uint32_t value=0;
    if(ioctl(e->event,NTSYNC_IOC_EVENT_RESET,&value)) return false;
    if(previous) *previous=value;
    return true;
#else
    (void)e;(void)previous;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_semaphore_create(struct nt_kernel_event *e,const struct nt_kernel_event *peer,
    uint32_t initial,uint32_t maximum)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    if(!maximum || initial>maximum) {*e=(struct nt_kernel_event){-1,-1};errno=EINVAL;return false;}
    const struct ntsync_sem_args args={.count=initial,.max=maximum};
    return nt_kernel_object_open(e,peer,NTSYNC_IOC_CREATE_SEM,&args);
#else
    *e=(struct nt_kernel_event){-1,-1};(void)peer;(void)initial;(void)maximum;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_semaphore_release(const struct nt_kernel_event *e,uint32_t count,uint32_t *previous)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    if(!count) {errno=EINVAL;return false;}
    if(ioctl(e->event,NTSYNC_IOC_SEM_RELEASE,&count)) return false;
    if(previous) *previous=count;
    return true;
#else
    (void)e;(void)count;(void)previous;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_semaphore_query(const struct nt_kernel_event *e,uint32_t *count,uint32_t *maximum)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    struct ntsync_sem_args args={0};
    if(ioctl(e->event,NTSYNC_IOC_SEM_READ,&args)) return false;
    if(count) *count=args.count;
    if(maximum) *maximum=args.max;
    return true;
#else
    (void)e;(void)count;(void)maximum;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_mutex_create(struct nt_kernel_event *e,const struct nt_kernel_event *peer,
    uint32_t owner,uint32_t recursion)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    if((!owner)!=(!recursion)) {*e=(struct nt_kernel_event){-1,-1};errno=EINVAL;return false;}
    const struct ntsync_mutex_args args={.owner=owner,.count=recursion};
    return nt_kernel_object_open(e,peer,NTSYNC_IOC_CREATE_MUTEX,&args);
#else
    *e=(struct nt_kernel_event){-1,-1};(void)peer;(void)owner;(void)recursion;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_mutex_unlock(const struct nt_kernel_event *e,uint32_t owner,uint32_t *previous)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    struct ntsync_mutex_args args={.owner=owner};
    if(!owner) {errno=EINVAL;return false;}
    if(ioctl(e->event,NTSYNC_IOC_MUTEX_UNLOCK,&args)) return false;
    if(previous) *previous=args.count;
    return true;
#else
    (void)e;(void)owner;(void)previous;errno=ENOSYS;return false;
#endif
}
static inline bool nt_kernel_mutex_abandon(const struct nt_kernel_event *e,uint32_t owner)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    if(!owner) {errno=EINVAL;return false;}
    return ioctl(e->event,NTSYNC_IOC_MUTEX_KILL,&owner)==0;
#else
    (void)e;(void)owner;errno=ENOSYS;return false;
#endif
}
/* All members must originate in the same NTSYNC open-file namespace.
 * The kernel validates the association and atomically consumes WaitAll. */
static inline enum nt_kernel_wait_result nt_kernel_wait_objects(const struct nt_kernel_event *const *events,
    uint32_t count,bool all,uint32_t milliseconds,uint32_t owner,uint32_t *index)
{
#ifdef NT_KERNEL_EVENT_AVAILABLE
    if(!events || !count || count>NTSYNC_MAX_WAIT_COUNT || !owner) {errno=EINVAL;return NT_KERNEL_WAIT_ERROR;}
    uint32_t fds[NTSYNC_MAX_WAIT_COUNT];
    for(uint32_t i=0;i<count;i++) {
        if(!events[i] || events[i]->device<0 || events[i]->event<0) {errno=EINVAL;return NT_KERNEL_WAIT_ERROR;}
        fds[i]=(uint32_t)events[i]->event;
        for(uint32_t j=0;j<i;j++) if(fds[j]==fds[i]) {errno=EINVAL;return NT_KERNEL_WAIT_ERROR;}
    }
    struct timespec now;
    if(clock_gettime(CLOCK_MONOTONIC,&now)) return NT_KERNEL_WAIT_ERROR;
    uint64_t timeout=(uint64_t)now.tv_sec*UINT64_C(1000000000)+(uint64_t)now.tv_nsec+
        (uint64_t)milliseconds*UINT64_C(1000000);
    struct ntsync_wait_args args={.timeout=timeout,.objs=(uintptr_t)fds,.count=count,.owner=owner};
    int r;
    do r=ioctl(events[0]->device,all?NTSYNC_IOC_WAIT_ALL:NTSYNC_IOC_WAIT_ANY,&args);
    while(r<0 && errno==EINTR);
    bool abandoned=r<0 && errno==EOWNERDEAD;
    if(r && !abandoned) return errno==ETIMEDOUT?NT_KERNEL_WAIT_TIMEOUT:NT_KERNEL_WAIT_ERROR;
    if(args.index>=count || (all && args.index!=0)) {errno=EIO;return NT_KERNEL_WAIT_ERROR;}
    if(index) *index=args.index;
    return abandoned?NT_KERNEL_WAIT_ABANDONED:NT_KERNEL_WAIT_READY;
#else
    (void)events;(void)count;(void)all;(void)milliseconds;(void)owner;(void)index;errno=ENOSYS;return NT_KERNEL_WAIT_ERROR;
#endif
}
/* Only event objects use this boolean compatibility helper; mutex
 * callers must preserve ABANDONED because acquisition has happened. */
static inline bool nt_kernel_event_wait_many(const struct nt_kernel_event *const *events,
    uint32_t count,bool all,uint32_t milliseconds,uint32_t *index)
{return nt_kernel_wait_objects(events,count,all,milliseconds,1,index)==NT_KERNEL_WAIT_READY;}
static inline bool nt_kernel_event_wait(const struct nt_kernel_event *e,uint32_t milliseconds)
{
    const struct nt_kernel_event *events[]={e};
    return nt_kernel_event_wait_many(events,1,false,milliseconds,NULL);
}
#endif
