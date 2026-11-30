/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"
#include "ntintegration-features.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>
static void events(void){int fd=nti_event_new();assert(fd>=0);int ep=nti_epoll_new();assert(ep>=0);assert(nti_epoll_add(ep,fd,EPOLLIN,123)==0);assert(nti_event_signal(fd,4)==0);struct epoll_event e;assert(nti_epoll_wait(ep,&e,1,1000)==1&&e.data.u64==123);uint64_t v=0;assert(nti_event_consume(fd,&v)==0&&v==4);close(ep);close(fd);puts("PASS eventfd + epoll");}
static void mem(void){int fd=nti_section_fd(4096);assert(fd>=0);char *a=mmap(NULL,4096,PROT_READ|PROT_WRITE,MAP_SHARED,fd,0);char *b=mmap(NULL,4096,PROT_READ,MAP_SHARED,fd,0);assert(a!=MAP_FAILED&&b!=MAP_FAILED);a[0]='X';assert(b[0]=='X');assert(ftruncate(fd,8192)<0);munmap(a,4096);munmap(b,4096);close(fd);void *p=nti_reserve(4096);assert(p!=MAP_FAILED);assert(!nti_protect(p,4096,PROT_READ|PROT_WRITE));memset(p,0xab,4096);assert(nti_protect(p,4096,PROT_WRITE|PROT_EXEC)<0&&errno==EPERM);assert(!nti_release(p,4096));puts("PASS memfd shared views, size seals, mmap/W^X");}
static void paths(void){char dir[]="/tmp/nti-test-XXXXXX";assert(mkdtemp(dir));int d=open(dir,O_DIRECTORY|O_RDONLY|O_CLOEXEC);assert(d>=0);int fd=nti_open_beneath(d,"x",O_CREAT|O_RDWR,0600);if(fd<0&&(errno==ENOSYS||errno==EPERM)){puts("SKIP openat2: host restricted");close(d);rmdir(dir);return;}assert(fd>=0);assert(nti_ofd_lock(fd,F_WRLCK,0,1)==0);int fd2=nti_open_beneath(d,"x",O_RDWR,0);assert(fd2>=0);assert(nti_ofd_lock(fd2,F_WRLCK,0,1)<0&&(errno==EAGAIN||errno==EACCES));assert(symlinkat("/etc/passwd",d,"escape")==0);assert(nti_open_beneath(d,"escape",O_RDONLY,0)<0);assert(nti_open_beneath(d,"../",O_RDONLY,0)<0);close(fd2);close(fd);unlinkat(d,"x",0);unlinkat(d,"escape",0);close(d);rmdir(dir);puts("PASS openat2 confinement + OFD locks");}
static void misc(void){int p=nti_pidfd_open(getpid());if(p>=0){assert(nti_pidfd_signal(p,0)==0);close(p);puts("PASS pidfd identity");}else puts("SKIP pidfd: host unavailable");uint32_t x=1;assert(nti_futex_wait(&x,2,NULL)<0&&errno==EAGAIN);assert(nti_futex_wake(&x,1)==0);puts("PASS futex mismatch and wake");int t=nti_timer_new();assert(t>=0);struct itimerspec it={.it_value={.tv_nsec=1000000}};assert(!nti_timer_arm(t,&it));close(t);int i=nti_inotify_new();assert(i>=0);assert(nti_inotify_watch(i,"/tmp",0x100)>=0);close(i);puts("PASS timerfd + inotify");int n=nti_ntsync_open();if(n>=0){close(n);puts("PASS ntsync device open only");}else puts("SKIP ntsync: device unavailable");int l=nti_landlock_abi();if(l>0)puts("PASS Landlock ABI query only");else puts("SKIP Landlock unavailable");}
#ifdef NTI_HAVE_SQLITE
static void registry(void){char dir[]="/tmp/nti-reg-XXXXXX";assert(mkdtemp(dir));char path[256];assert(snprintf(path,sizeof path,"%s/registry.db",dir)>0);void *db=NULL;assert(!nti_registry_open(path,&db));const char s[]="hello";assert(!nti_registry_set(db,"HKCU/Software/NT","example",1,s,sizeof s));nti_registry_close(db);assert(!nti_registry_open(path,&db));char got[16];int n=2,t=0;assert(nti_registry_get(db,"HKCU/Software/NT","example",&t,got,&n)!=0&&n==(int)sizeof s);n=sizeof got;assert(!nti_registry_get(db,"HKCU/Software/NT","example",&t,got,&n)&&t==1&&!memcmp(s,got,sizeof s));nti_registry_close(db);unlink(path);rmdir(dir);puts("PASS SQLite typed persistence and buffer sizing");}
#endif
int main(void){events();mem();paths();misc();
#ifdef NTI_HAVE_SQLITE
registry();
#endif
#ifdef NTI_HAVE_OPENSSL
unsigned char digest[32];assert(!nti_sha256("abc",3,digest));const unsigned char prefix[]={0xba,0x78,0x16,0xbf};assert(!memcmp(digest,prefix,4));puts("PASS OpenSSL SHA256");
#endif
#ifdef NTI_HAVE_ICU
uint16_t w[]={0x0041,0x00e9};char out[8];int n=0;assert(!nti_utf16_to_utf8(w,2,out,sizeof out,&n)&&n==3&&!memcmp(out,"A\xc3\xa9",3));puts("PASS ICU UTF16->UTF8");
#endif
return 0;}
