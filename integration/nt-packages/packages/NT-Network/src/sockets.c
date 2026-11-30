/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <sys/socket.h>
#include <netdb.h>
#include <unistd.h>
#include <errno.h>
int nti_tcp_connect(const char *host,const char *service,int *ge){struct addrinfo h={.ai_family=AF_UNSPEC,.ai_socktype=SOCK_STREAM},*a=NULL;int r=getaddrinfo(host,service,&h,&a);if(ge)*ge=r;if(r){if(r!=EAI_SYSTEM)errno=EHOSTUNREACH;return -1;}int fd=-1,e=ECONNREFUSED;for(struct addrinfo *p=a;p;p=p->ai_next){fd=socket(p->ai_family,p->ai_socktype|SOCK_CLOEXEC,p->ai_protocol);if(fd<0){e=errno;continue;}if(connect(fd,p->ai_addr,p->ai_addrlen)==0)break;e=errno;close(fd);fd=-1;}freeaddrinfo(a);if(fd<0)errno=e;return fd;}
