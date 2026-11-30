/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <liburing.h>
#include <errno.h>
int nti_uring_read(int fd,void *buf,unsigned n,off_t off){
 struct io_uring r; int ret=io_uring_queue_init(2,&r,0); if(ret<0){errno=-ret;return -1;}
 struct io_uring_sqe *s=io_uring_get_sqe(&r); if(!s){io_uring_queue_exit(&r);errno=EAGAIN;return -1;}
 io_uring_prep_read(s,fd,buf,n,off); ret=io_uring_submit(&r); if(ret==1){struct io_uring_cqe *c;do{ret=io_uring_wait_cqe(&r,&c);}while(ret==-EINTR);if(!ret){ret=c->res;io_uring_cqe_seen(&r,c);}}else if(ret>=0)ret=-EIO;
 io_uring_queue_exit(&r);if(ret<0){errno=-ret;return -1;}return ret;
}
