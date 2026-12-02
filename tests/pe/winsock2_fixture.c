/* SPDX-License-Identifier: MIT */
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0601
#endif
#include <winsock2.h>
#include <windows.h>
#include <stdint.h>
static int run_udp(void)
{
    SOCKET a=WSASocketW(AF_INET,SOCK_DGRAM,IPPROTO_UDP,NULL,0,WSA_FLAG_OVERLAPPED);
    SOCKET b=WSASocketA(AF_INET,SOCK_DGRAM,IPPROTO_UDP,NULL,0,0);
    if(a==INVALID_SOCKET||b==INVALID_SOCKET)return 1;
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    int len=sizeof(addr);
    if(bind(b,(struct sockaddr *)&addr,len)||getsockname(b,(struct sockaddr *)&addr,&len))return 2;
    WSAPOLLFD p={.fd=b,.events=POLLRDNORM};
    if(WSAPoll(&p,1,0)!=0||p.revents)return 3;
    char one[]="abc",two[]="defg",x[3]={0},y[4]={0};
    WSABUF sendbuf[2]={{3,one},{4,two}},recvbuf[2]={{3,x},{4,y}};
    DWORD done=0,flags=0;
    if(WSASendTo(a,sendbuf,2,&done,0,(struct sockaddr *)&addr,len,NULL,NULL)||done!=7)return 4;
    if(WSAPoll(&p,1,1000)!=1||!(p.revents&POLLRDNORM))return 5;
    struct sockaddr_in peer={0};int peerlen=sizeof(peer);
    if(WSARecvFrom(b,recvbuf,2,&done,&flags,(struct sockaddr *)&peer,&peerlen,NULL,NULL)||done!=7||
       peer.sin_family!=AF_INET||x[0]!='a'||x[2]!='c'||y[0]!='d'||y[3]!='g')return 6;
    if(WSAConnect(a,(struct sockaddr *)&addr,len,NULL,NULL,NULL,NULL))return 7;
    if(WSASend(a,sendbuf,2,&done,0,NULL,NULL)||done!=7)return 8;
    recvbuf[0].len=2;
    if(WSARecv(b,recvbuf,1,&done,&flags,NULL,NULL)!=SOCKET_ERROR||WSAGetLastError()!=WSAEMSGSIZE||
       done!=2||flags!=0||x[0]!='a'||x[1]!='b')return 9;
    /* Windows Probe: 5-byte UDP packet into a 2-byte buffer. The
     * datagram is consumed, the two copied bytes and flags survive
     * WSAEMSGSIZE. Check the guard byte and readiness as well. */
    char trunc_payload[5]={'A','B','C','D','E'},trunc_out[3]={0,0,'X'};
    WSABUF trunc_send={5,trunc_payload},trunc_recv={2,trunc_out};
    done=0;flags=0;
    if(WSASend(a,&trunc_send,1,&done,0,NULL,NULL)||done!=5)return 18;
    if(WSAPoll(&p,1,1000)!=1||p.revents!=POLLRDNORM)return 19;
    done=0;
    if(WSARecv(b,&trunc_recv,1,&done,&flags,NULL,NULL)!=SOCKET_ERROR||
       WSAGetLastError()!=WSAEMSGSIZE||done!=2||flags!=0||
       trunc_out[0]!='A'||trunc_out[1]!='B'||trunc_out[2]!='X')return 20;
    if(WSAPoll(&p,1,0)!=0)return 10;
    OVERLAPPED ov={0};
    if(WSASend(a,sendbuf,2,&done,0,&ov,NULL)!=SOCKET_ERROR||WSAGetLastError()!=WSAEOPNOTSUPP)return 11;
    u_long nonblocking=1;
    if(ioctlsocket(b,FIONBIO,&nonblocking)||WSARecv(b,recvbuf,1,&done,&flags,NULL,NULL)!=SOCKET_ERROR||
       WSAGetLastError()!=WSAEWOULDBLOCK)return 12;
    if(closesocket(b))return 13;
    if(WSAPoll(&p,1,0)!=SOCKET_ERROR||WSAGetLastError()!=WSAENOTSOCK||p.revents!=POLLNVAL)return 14;
    WSAPOLLFD mixed[2]={{b,POLLRDNORM,0},{a,POLLWRNORM,0}};
    if(WSAPoll(mixed,2,0)!=1||mixed[0].revents!=POLLNVAL||!(mixed[1].revents&POLLWRNORM))return 15;
    mixed[1].events=POLLWRBAND;
    if(WSAPoll(mixed,2,0)!=SOCKET_ERROR||WSAGetLastError()!=WSAEINVAL)return 16;
    return closesocket(a)?17:0;
}
static int run_tcp(void)
{
    SOCKET listener=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP),client=socket(AF_INET,SOCK_STREAM,IPPROTO_TCP);
    if(listener==INVALID_SOCKET||client==INVALID_SOCKET)return 21;
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
    int len=sizeof(addr);
    if(bind(listener,(struct sockaddr *)&addr,len)||listen(listener,1)||getsockname(listener,(struct sockaddr *)&addr,&len))return 22;
    if(WSAConnect(client,(struct sockaddr *)&addr,len,NULL,NULL,NULL,NULL))return 23;
    SOCKET peer=accept(listener,NULL,NULL);
    if(peer==INVALID_SOCKET)return 24;
    WSAPOLLFD p={.fd=client,.events=POLLWRNORM};
    if(WSAPoll(&p,1,1000)!=1||!(p.revents&POLLWRNORM))return 25;
    char a[]="12",b[]="345",out[5]={0};
    WSABUF src[2]={{2,a},{3,b}},dst[2]={{1,out},{4,out+1}};
    DWORD bytes=0,flags=MSG_WAITALL;
    if(WSASend(client,src,2,&bytes,0,NULL,NULL)||bytes!=5)return 26;
    if(WSARecv(peer,dst,2,&bytes,&flags,NULL,NULL)||bytes!=5||out[0]!='1'||out[4]!='5')return 27;
    if(shutdown(client,SD_SEND))return 28;
    flags=0;if(WSARecv(peer,dst,2,&bytes,&flags,NULL,NULL)||bytes!=0)return 29;
    return closesocket(peer)||closesocket(client)||closesocket(listener)?30:0;
}
int import_fixture_entry(void)
{
    WSADATA data;
    if(WSAStartup(MAKEWORD(2,2),&data))return 40;
    int r=run_udp();if(!r)r=run_tcp();
    if(WSACleanup()&&!r)r=41;
    return r;
}
