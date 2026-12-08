/* SPDX-License-Identifier: MIT */
/* Test-only Linux scheduling adapters: real runtime, real owned pthreads,
 * synthetic cpuset per TID. No host affinity syscalls are forwarded. */
#define _GNU_SOURCE
#include <errno.h>
#include <pthread.h>
#include <sched.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/types.h>

struct slot { bool used; pthread_t thread; pid_t tid; cpu_set_t mask; };
static struct slot slots[16];
static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static pthread_once_t once = PTHREAD_ONCE_INIT;
static cpu_set_t allowed;

static void initialize(void)
{
    CPU_ZERO(&allowed);
    for (int i=24; i<64; ++i) CPU_SET(i, &allowed);
    for (int i=72; i<104; ++i) CPU_SET(i, &allowed);
    for (int i=200; i<208; ++i) CPU_SET(i, &allowed);
    slots[0]=(struct slot){true,pthread_self(),gettid(),allowed};
}
static struct slot *by_tid(pid_t tid)
{
    if (!tid) tid=gettid();
    for (size_t i=0;i<16;++i)
        if (slots[i].used && slots[i].tid==tid) return &slots[i];
    return NULL;
}
static struct slot *by_thread(pthread_t thread)
{
    for (size_t i=0;i<16;++i)
        if (slots[i].used && pthread_equal(slots[i].thread,thread)) return &slots[i];
    return NULL;
}
static bool valid(size_t bytes,const cpu_set_t *mask)
{
    if(bytes<sizeof(*mask)||!CPU_COUNT(mask)) return false;
    for(int i=0;i<CPU_SETSIZE;++i)
        if(CPU_ISSET(i,mask)&&!CPU_ISSET(i,&allowed)) return false;
    return true;
}
int __wrap_sched_getaffinity(pid_t tid,size_t bytes,cpu_set_t *mask)
{
    pthread_once(&once,initialize);
    pthread_mutex_lock(&lock);
    struct slot *s=by_tid(tid);
    int err=!s?ESRCH:bytes<sizeof(*mask)?EINVAL:0;
    if(!err)*mask=s->mask;
    pthread_mutex_unlock(&lock);
    if(err){errno=err;return -1;}return 0;
}
int __wrap_sched_setaffinity(pid_t tid,size_t bytes,const cpu_set_t *mask)
{
    pthread_once(&once,initialize);
    pthread_mutex_lock(&lock);
    struct slot *s=by_tid(tid);
    int err=!s?ESRCH:!valid(bytes,mask)?EINVAL:0;
    if(!err)s->mask=*mask;
    pthread_mutex_unlock(&lock);
    if(err){errno=err;return -1;}return 0;
}
int __wrap_pthread_getaffinity_np(pthread_t thread,size_t bytes,cpu_set_t *mask)
{
    pthread_once(&once,initialize);
    pthread_mutex_lock(&lock);
    struct slot *s=by_thread(thread);
    int err=!s?ESRCH:bytes<sizeof(*mask)?EINVAL:0;
    if(!err)*mask=s->mask;
    pthread_mutex_unlock(&lock);
    return err;
}
int __wrap_pthread_setaffinity_np(pthread_t thread,size_t bytes,const cpu_set_t *mask)
{
    pthread_once(&once,initialize);
    pthread_mutex_lock(&lock);
    struct slot *s=by_thread(thread);
    int err=!s?ESRCH:!valid(bytes,mask)?EINVAL:0;
    if(!err)s->mask=*mask;
    pthread_mutex_unlock(&lock);
    return err;
}
int __wrap_sched_getcpu(void)
{
    cpu_set_t mask;
    if(__wrap_sched_getaffinity(0,sizeof(mask),&mask)) return -1;
    for(int i=0;i<CPU_SETSIZE;++i)if(CPU_ISSET(i,&mask))return i;
    errno=EINVAL;return -1;
}
struct start { void *(*fn)(void *); void *arg; cpu_set_t inherited; };
static void *enter(void *opaque)
{
    struct start start=*(struct start *)opaque;
    free(opaque);
    pthread_mutex_lock(&lock);
    struct slot *s=NULL;
    for(size_t i=1;i<16;++i)if(!slots[i].used){s=&slots[i];break;}
    if(!s)abort(); /* fixture bound, never fabricate a thread */
    *s=(struct slot){true,pthread_self(),gettid(),start.inherited};
    pthread_mutex_unlock(&lock);
    void *result=start.fn(start.arg);
    pthread_mutex_lock(&lock);
    s->used=false;
    pthread_mutex_unlock(&lock);
    return result;
}
int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
int __wrap_pthread_create(pthread_t *thread,const pthread_attr_t *attr,void *(*fn)(void *),void *arg)
{
    struct start *s=malloc(sizeof(*s));
    if(!s)return ENOMEM;
    s->fn=fn;s->arg=arg;
    int err=__wrap_pthread_getaffinity_np(pthread_self(),sizeof(s->inherited),&s->inherited);
    if(!err)err=__real_pthread_create(thread,attr,enter,s);
    if(err)free(s);
    return err;
}
