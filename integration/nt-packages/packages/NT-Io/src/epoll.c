/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <sys/epoll.h>
int nti_epoll_new(void){return epoll_create1(EPOLL_CLOEXEC);}
int nti_epoll_add(int ep,int fd,uint32_t events,uint64_t key){struct epoll_event e={.events=events,.data.u64=key};return epoll_ctl(ep,EPOLL_CTL_ADD,fd,&e);}
int nti_epoll_wait(int ep,struct epoll_event *e,int n,int t){return epoll_wait(ep,e,n,t);}
