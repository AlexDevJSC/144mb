/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "winsock.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <netinet/tcp.h>
#include <netdb.h>
#include <stdlib.h>
#include <stddef.h>
#include <poll.h>
#include <pthread.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

enum { SOCKET_COUNT = 256, WSAEINVAL = 10022, WSAEFAULT = 10014, WSAENOTSOCK = 10038,
       WSAENOPROTOOPT = 10042, WSAEOPNOTSUPP = 10045, WSAEAFNOSUPPORT = 10047,
       WSAENOBUFS = 10055, WSAVERNOTSUPPORTED = 10092, WSANOTINITIALISED = 10093 };
_Static_assert(sizeof(struct nt_wsa_data) == 408, "WSADATA AMD64 layout");
_Static_assert(sizeof(struct nt_fd_set) == 520, "Winsock fd_set AMD64 layout");

struct socket_handle { uintptr_t id; int fd; };
static struct socket_handle sockets[SOCKET_COUNT];
static uintptr_t next_socket = 0x78000001;
static pthread_mutex_t socket_lock = PTHREAD_MUTEX_INITIALIZER;
static uint32_t startup_count;
static _Thread_local int last_socket_error;

static int socket_error(int error)
{
    switch (error) {
    case EINTR: return 10004;
    case EACCES: case EPERM: return 10013;
    case EFAULT: return WSAEFAULT;
    case EINVAL: return WSAEINVAL;
    case EMFILE: case ENFILE: return 10024;
    case EAGAIN: return 10035;
    case EINPROGRESS: return 10036;
    case EALREADY: return 10037;
    case EBADF: case ENOTSOCK: return WSAENOTSOCK;
    case EDESTADDRREQ: return 10039;
    case EMSGSIZE: return 10040;
    case EPROTOTYPE: return 10041;
    case ENOPROTOOPT: return WSAENOPROTOOPT;
    case EPROTONOSUPPORT: return 10043;
    case ESOCKTNOSUPPORT: return 10044;
    case EOPNOTSUPP: return WSAEOPNOTSUPP;
    case EPFNOSUPPORT: return 10046;
    case EAFNOSUPPORT: return WSAEAFNOSUPPORT;
    case EADDRINUSE: return 10048;
    case EADDRNOTAVAIL: return 10049;
    case ENETDOWN: return 10050;
    case ENETUNREACH: return 10051;
    case ENETRESET: return 10052;
    case ECONNABORTED: return 10053;
    case ECONNRESET: case EPIPE: return 10054;
    case ENOMEM: case ENOBUFS: return WSAENOBUFS;
    case EISCONN: return 10056;
    case ENOTCONN: return 10057;
    case ESHUTDOWN: return 10058;
    case ETIMEDOUT: return 10060;
    case ECONNREFUSED: return 10061;
    case EHOSTUNREACH: return 10065;
    default: return 10107; /* WSASYSCALLFAILURE */
    }
}

static int fail(int error)
{
    last_socket_error = error;
    return -1;
}

int NT_MS_ABI nt_WSAGetLastError(void) { return last_socket_error; }

int NT_MS_ABI nt_WSAStartup(uint16_t version, struct nt_wsa_data *data)
{
    if (data == NULL)
        return WSAEFAULT;
    const uint8_t major = (uint8_t)version, minor = (uint8_t)(version >> 8);
    if (major == 0 || major > 2)
        return WSAVERNOTSUPPORTED;
    pthread_mutex_lock(&socket_lock);
    const bool ok = startup_count != UINT32_MAX;
    if (ok)
        ++startup_count;
    pthread_mutex_unlock(&socket_lock);
    if (!ok)
        return WSAENOBUFS;
    memset(data, 0, sizeof(*data));
    data->version = major == 1 ? (minor == 0 ? 1 : 0x0101) : (minor <= 2 ? version : 0x0202);
    data->highest_version = 0x0202;
    strcpy(data->description, "Winsock on Linux sockets");
    strcpy(data->system_status, "Running");
    return 0;
}

static struct socket_handle *find_socket(uintptr_t id)
{
    for (size_t i = 0; i < SOCKET_COUNT; ++i)
        if (sockets[i].id == id)
            return &sockets[i];
    return NULL;
}

static uintptr_t new_socket(int fd)
{
    pthread_mutex_lock(&socket_lock);
    struct socket_handle *slot = find_socket(0);
    uintptr_t handle = UINTPTR_MAX;
    if (startup_count == 0) {
        fail(WSANOTINITIALISED);
    } else if (slot == NULL || next_socket == UINTPTR_MAX) {
        fail(WSAENOBUFS);
    } else {
        handle = next_socket++;
        *slot = (struct socket_handle){handle, fd};
    }
    pthread_mutex_unlock(&socket_lock);
    if (handle == UINTPTR_MAX)
        close(fd);
    return handle;
}

static int borrow_socket(uintptr_t handle)
{
    pthread_mutex_lock(&socket_lock);
    const struct socket_handle *socket = handle != 0 ? find_socket(handle) : NULL;
    int fd;
    if (startup_count == 0)
        fd = fail(WSANOTINITIALISED);
    else if (socket == NULL)
        fd = fail(WSAENOTSOCK);
    else {
        fd = fcntl(socket->fd, F_DUPFD_CLOEXEC, 3);
        if (fd < 0)
            fail(socket_error(errno));
    }
    pthread_mutex_unlock(&socket_lock);
    return fd;
}

static void retire_socket(int fd)
{
    (void)shutdown(fd, SHUT_RDWR);
    close(fd);
}

int NT_MS_ABI nt_WSACleanup(void)
{
    int closing[SOCKET_COUNT];
    size_t count = 0;
    pthread_mutex_lock(&socket_lock);
    if (startup_count == 0) {
        pthread_mutex_unlock(&socket_lock);
        return fail(WSANOTINITIALISED);
    }
    if (--startup_count == 0) {
        for (size_t i = 0; i < SOCKET_COUNT; ++i) {
            if (sockets[i].id != 0) {
                closing[count++] = sockets[i].fd;
                sockets[i].id = 0;
            }
        }
    }
    pthread_mutex_unlock(&socket_lock);
    for (size_t i = 0; i < count; ++i)
        retire_socket(closing[i]);
    return 0;
}

uintptr_t NT_MS_ABI nt_socket(int domain, int type, int protocol)
{
    pthread_mutex_lock(&socket_lock);
    const bool ready = startup_count != 0;
    pthread_mutex_unlock(&socket_lock);
    if (!ready) {
        fail(WSANOTINITIALISED);
        return UINTPTR_MAX;
    }
    const int family = domain == 2 ? AF_INET : domain == 23 ? AF_INET6 : -1;
    const int style = type == 1 ? SOCK_STREAM : type == 2 ? SOCK_DGRAM : -1;
    if (family < 0 || style < 0) {
        fail(family < 0 ? WSAEAFNOSUPPORT : 10044);
        return UINTPTR_MAX;
    }
    const int fd = socket(family, style | SOCK_CLOEXEC, protocol);
    if (fd < 0) {
        fail(socket_error(errno));
        return UINTPTR_MAX;
    }
    return new_socket(fd);
}

int NT_MS_ABI nt_closesocket(uintptr_t handle)
{
    pthread_mutex_lock(&socket_lock);
    struct socket_handle *socket = handle != 0 ? find_socket(handle) : NULL;
    const int error = startup_count == 0 ? WSANOTINITIALISED : socket == NULL ? WSAENOTSOCK : 0;
    const int fd = error == 0 ? socket->fd : -1;
    if (fd >= 0)
        socket->id = 0;
    pthread_mutex_unlock(&socket_lock);
    if (fd < 0)
        return fail(error);
    retire_socket(fd);
    return 0;
}

static int finish(int fd, int result)
{
    const int error = errno;
    close(fd);
    return result < 0 ? fail(socket_error(error)) : result;
}

static int decode_address(const void *address, int length, struct sockaddr_storage *native)
{
    if (address == NULL || length < 2)
        return fail(WSAEFAULT);
    uint16_t family;
    memcpy(&family, address, sizeof(family));
    const size_t size = family == 2 ? sizeof(struct sockaddr_in) :
                        family == 23 ? sizeof(struct sockaddr_in6) : 0;
    if (size == 0)
        return fail(WSAEAFNOSUPPORT);
    if ((size_t)length < size)
        return fail(WSAEFAULT);
    memset(native, 0, sizeof(*native));
    memcpy(native, address, size);
    native->ss_family = family == 2 ? AF_INET : AF_INET6;
    return (int)size;
}

static bool encode_address(void *address, int *length, struct sockaddr_storage *native, socklen_t size)
{
    if (*length < 0 || (uint32_t)*length < size) {
        fail(WSAEFAULT);
        return false;
    }
    native->ss_family = native->ss_family == AF_INET ? 2 : 23;
    memcpy(address, native, size);
    *length = (int)size;
    return true;
}

static int set_address(uintptr_t handle, const void *address, int length, bool connect_socket)
{
    struct sockaddr_storage native;
    const int size = decode_address(address, length, &native);
    if (size < 0)
        return -1;
    const int fd = borrow_socket(handle);
    if (fd < 0)
        return -1;
    const struct sockaddr *addr = (const struct sockaddr *)&native;
    const int status = connect_socket ? connect(fd, addr, (socklen_t)size) : bind(fd, addr, (socklen_t)size);
    if (connect_socket && status < 0 && errno == EINPROGRESS) {
        close(fd);
        return fail(10035);
    }
    return finish(fd, status);
}

int NT_MS_ABI nt_bind(uintptr_t handle, const void *address, int length)
{
    return set_address(handle, address, length, false);
}

int NT_MS_ABI nt_connect(uintptr_t handle, const void *address, int length)
{
    return set_address(handle, address, length, true);
}

int NT_MS_ABI nt_getsockname(uintptr_t handle, void *address, int *length)
{
    if (address == NULL || length == NULL)
        return fail(WSAEFAULT);
    const int fd = borrow_socket(handle);
    if (fd < 0)
        return -1;
    struct sockaddr_storage native;
    socklen_t size = sizeof(native);
    if (getsockname(fd, (struct sockaddr *)&native, &size) != 0)
        return finish(fd, -1);
    close(fd);
    return encode_address(address, length, &native, size) ? 0 : -1;
}

int NT_MS_ABI nt_listen(uintptr_t handle, int backlog)
{
    const int fd = borrow_socket(handle);
    return fd >= 0 ? finish(fd, listen(fd, backlog)) : -1;
}

uintptr_t NT_MS_ABI nt_accept(uintptr_t handle, void *address, int *length)
{
    if (address != NULL && (length == NULL || *length < 0)) {
        fail(WSAEFAULT);
        return UINTPTR_MAX;
    }
    const int fd = borrow_socket(handle);
    if (fd < 0)
        return UINTPTR_MAX;
    const int status = fcntl(fd, F_GETFL);
    struct sockaddr_storage native;
    socklen_t size = sizeof(native);
    const int client = status >= 0 ? accept4(fd, (struct sockaddr *)&native, &size,
        SOCK_CLOEXEC | ((status & O_NONBLOCK) != 0 ? SOCK_NONBLOCK : 0)) : -1;
    if (finish(fd, client) < 0)
        return UINTPTR_MAX;
    if (address != NULL && !encode_address(address, length, &native, size)) {
        close(client);
        return UINTPTR_MAX;
    }
    return new_socket(client);
}

static int transfer(uintptr_t handle, const void *input, void *output, int length, int flags, bool writing)
{
    if (length < 0 || (length != 0 && (writing ? input == NULL : output == NULL)))
        return fail(WSAEFAULT);
    const int allowed = writing ? 5 : 11;
    if ((flags & ~allowed) != 0)
        return fail(WSAEOPNOTSUPP);
    int native = (flags & 1) != 0 ? MSG_OOB : 0;
    if ((flags & 2) != 0)
        native |= MSG_PEEK;
    if ((flags & 4) != 0)
        native |= MSG_DONTROUTE;
    if ((flags & 8) != 0)
        native |= MSG_WAITALL;
    const int fd = borrow_socket(handle);
    if (fd < 0)
        return -1;
    const ssize_t result = writing ? send(fd, input, (size_t)length, native | MSG_NOSIGNAL) :
                                     recv(fd, output, (size_t)length, native);
    return finish(fd, (int)result);
}

int NT_MS_ABI nt_send(uintptr_t handle, const char *buffer, int length, int flags)
{
    return transfer(handle, buffer, NULL, length, flags, true);
}

int NT_MS_ABI nt_recv(uintptr_t handle, char *buffer, int length, int flags)
{
    return transfer(handle, NULL, buffer, length, flags, false);
}

int NT_MS_ABI nt_ioctlsocket(uintptr_t handle, int32_t command, uint32_t *value)
{
    if (value == NULL)
        return fail(WSAEFAULT);
    if ((uint32_t)command != UINT32_C(0x8004667e) && (uint32_t)command != UINT32_C(0x4004667f))
        return fail(WSAEINVAL);
    const int fd = borrow_socket(handle);
    if (fd < 0)
        return -1;
    int arg = *value != 0;
    const bool query = (uint32_t)command == UINT32_C(0x4004667f);
    const int result = ioctl(fd, query ? FIONREAD : FIONBIO, &arg);
    if (result == 0 && query)
        *value = (uint32_t)arg;
    return finish(fd, result);
}

int NT_MS_ABI nt_setsockopt(uintptr_t handle, int level, int option, const void *value, int length)
{
    if (value == NULL || length < 4)
        return fail(WSAEFAULT);
    int native_level = level, native_option = -1;
    int integer;
    memcpy(&integer, value, sizeof(integer));
    const void *data = &integer;
    socklen_t size = sizeof(integer);
    struct timeval timeout;
    struct linger linger;
    if (level == 0xffff) {
        native_level = SOL_SOCKET;
        switch (option) {
        case 0x0004: native_option = SO_REUSEADDR; break;
        case 0x0008: native_option = SO_KEEPALIVE; break;
        case 0x0010: native_option = SO_DONTROUTE; break;
        case 0x0020: native_option = SO_BROADCAST; break;
        case 0x0080: {
            uint16_t words[2];
            memcpy(words, value, sizeof(words));
            linger = (struct linger){words[0], words[1]};
            native_option = SO_LINGER;
            data = &linger;
            size = sizeof(linger);
            break;
        }
        case 0x0100: native_option = SO_OOBINLINE; break;
        case 0x1001: native_option = SO_SNDBUF; break;
        case 0x1002: native_option = SO_RCVBUF; break;
        case 0x1005: case 0x1006:
            if (integer < 0)
                return fail(WSAEINVAL);
            timeout = (struct timeval){integer / 1000, (integer % 1000) * 1000};
            native_option = option == 0x1005 ? SO_SNDTIMEO : SO_RCVTIMEO;
            data = &timeout;
            size = sizeof(timeout);
            break;
        }
    } else if (level == IPPROTO_TCP && option == 1) {
        native_option = TCP_NODELAY;
    } else if (level == IPPROTO_IPV6 && option == 27) {
        native_option = IPV6_V6ONLY;
    }
    if (native_option < 0)
        return fail(WSAENOPROTOOPT);
    const int fd = borrow_socket(handle);
    return fd >= 0 ? finish(fd, setsockopt(fd, native_level, native_option, data, size)) : -1;
}

int NT_MS_ABI nt_select(int ignored, struct nt_fd_set *readable, struct nt_fd_set *writable,
                       struct nt_fd_set *exceptions, const struct nt_socket_time *timeout)
{
    (void)ignored;
    struct nt_fd_set *const sets[] = {readable, writable, exceptions};
    const short events[] = {POLLIN, POLLOUT, POLLPRI};
    const short ready[] = {POLLIN | POLLHUP | POLLERR, POLLOUT | POLLHUP | POLLERR, POLLPRI};
    if (timeout != NULL && (timeout->seconds < 0 || timeout->microseconds < 0 || timeout->microseconds >= 1000000))
        return fail(WSAEINVAL);
    struct pollfd fds[3 * NT_FD_SETSIZE];
    size_t count = 0;
    for (size_t group = 0; group < 3; ++group) {
        const struct nt_fd_set *set = sets[group];
        if (set == NULL)
            continue;
        if (set->count > NT_FD_SETSIZE) {
            fail(WSAEINVAL);
            goto failure;
        }
        for (size_t i = 0; i < set->count; ++i) {
            const int fd = borrow_socket(set->handles[i]);
            if (fd < 0)
                goto failure;
            fds[count++] = (struct pollfd){.fd = fd, .events = events[group]};
        }
    }
    if (count == 0)
        return fail(WSAEINVAL);
    const struct timespec delay = {timeout != NULL ? timeout->seconds : 0,
                                   timeout != NULL ? (long)timeout->microseconds * 1000 : 0};
    if (ppoll(fds, count, timeout != NULL ? &delay : NULL, NULL) < 0) {
        fail(socket_error(errno));
        goto failure;
    }
    size_t at = 0;
    int total = 0;
    for (size_t group = 0; group < 3; ++group) {
        struct nt_fd_set *set = sets[group];
        if (set == NULL)
            continue;
        uint32_t written = 0;
        for (size_t i = 0; i < set->count; ++i) {
            if ((fds[at].revents & ready[group]) != 0)
                set->handles[written++] = set->handles[i];
            close(fds[at++].fd);
        }
        set->count = written;
        total += (int)written;
    }
    return total;
failure:
    for (size_t i = 0; i < count; ++i)
        close(fds[i].fd);
    return -1;
}

uint32_t NT_MS_ABI nt_htonl(uint32_t value) { return htonl(value); }
uint16_t NT_MS_ABI nt_htons(uint16_t value) { return htons(value); }

/* M5-09: datagrams and peer operations share the existing socket table. */
void NT_MS_ABI nt_WSASetLastError(int error) { last_socket_error=error; }
uint32_t NT_MS_ABI nt_ntohl(uint32_t value) { return ntohl(value); }
uint16_t NT_MS_ABI nt_ntohs(uint16_t value) { return ntohs(value); }

int NT_MS_ABI nt_getpeername(uintptr_t handle,void *address,int *length)
{
    if(!address || !length) return fail(WSAEFAULT);
    int fd=borrow_socket(handle);
    if(fd<0) return -1;
    struct sockaddr_storage native;
    socklen_t size=sizeof(native);
    if(getpeername(fd,(struct sockaddr*)&native,&size)!=0) return finish(fd,-1);
    close(fd);
    return encode_address(address,length,&native,size)?0:-1;
}

int NT_MS_ABI nt_shutdown(uintptr_t handle,int how)
{
    if(how<0 || how>2) return fail(WSAEINVAL);
    int fd=borrow_socket(handle);
    return fd>=0?finish(fd,shutdown(fd,how)):-1;
}

int NT_MS_ABI nt_sendto(uintptr_t handle,const char *buffer,int length,int flags,
                        const void *address,int address_length)
{
    if(length<0 || (length && !buffer)) return fail(WSAEFAULT);
    if(flags&~5) return fail(WSAEOPNOTSUPP);
    if(!address && address_length) return fail(WSAEFAULT);
    struct sockaddr_storage native;
    int size=address?decode_address(address,address_length,&native):0;
    if(size<0) return -1;
    int fd=borrow_socket(handle);
    if(fd<0) return -1;
    int native_flags=MSG_NOSIGNAL|(flags&1?MSG_OOB:0)|(flags&4?MSG_DONTROUTE:0);
    ssize_t result=sendto(fd,buffer,(size_t)length,native_flags,
                         address?(struct sockaddr*)&native:NULL,(socklen_t)size);
    return finish(fd,(int)result);
}

int NT_MS_ABI nt_recvfrom(uintptr_t handle,char *buffer,int length,int flags,
                          void *address,int *address_length)
{
    if(length<0 || (length && !buffer) || (address && !address_length))
        return fail(WSAEFAULT);
    if(flags&~11) return fail(WSAEOPNOTSUPP);
    int fd=borrow_socket(handle);
    if(fd<0) return -1;
    struct sockaddr_storage native={0};
    socklen_t size=sizeof(native);
    if(address) {
        if(getsockname(fd,(struct sockaddr*)&native,&size)!=0) return finish(fd,-1);
        if(*address_length<0 || (uint32_t)*address_length<size) {
            close(fd); return fail(WSAEFAULT);
        }
    }
    struct iovec vec={buffer,(size_t)length};
    struct msghdr msg={.msg_iov=&vec,.msg_iovlen=1};
    if(address) {msg.msg_name=&native;msg.msg_namelen=sizeof(native);}
    int native_flags=(flags&1?MSG_OOB:0)|(flags&2?MSG_PEEK:0)|(flags&8?MSG_WAITALL:0);
    ssize_t result=recvmsg(fd,&msg,native_flags);
    if(result<0) return finish(fd,-1);
    close(fd);
    if(address && msg.msg_namelen && !encode_address(address,address_length,&native,msg.msg_namelen))
        return -1;
    /* A datagram that does not fit is truncated/discarded by Linux.
     * Winsock reports WSAEMSGSIZE instead of a successful short receive. */
    if(msg.msg_flags&MSG_TRUNC) return fail(10040);
    return (int)result;
}

int NT_MS_ABI nt_getsockopt(uintptr_t handle,int level,int option,void *value,int *length)
{
    if(!value || !length || *length<4) return fail(WSAEFAULT);
    int native_level=level,native_option=-1;
    bool time=false,linger_option=false,error_option=false,buffer_option=false;
    if(level==0xffff) {
        native_level=SOL_SOCKET;
        switch(option) {
        case 0x0004:native_option=SO_REUSEADDR;break;
        case 0x0008:native_option=SO_KEEPALIVE;break;
        case 0x0010:native_option=SO_DONTROUTE;break;
        case 0x0020:native_option=SO_BROADCAST;break;
        case 0x0080:native_option=SO_LINGER;linger_option=true;break;
        case 0x0100:native_option=SO_OOBINLINE;break;
        case 0x1001:native_option=SO_SNDBUF;buffer_option=true;break;
        case 0x1002:native_option=SO_RCVBUF;buffer_option=true;break;
        case 0x1005:native_option=SO_SNDTIMEO;time=true;break;
        case 0x1006:native_option=SO_RCVTIMEO;time=true;break;
        case 0x1007:native_option=SO_ERROR;error_option=true;break;
        case 0x1008:native_option=SO_TYPE;break;
        case 0x0002:native_option=SO_ACCEPTCONN;break;
        }
    } else if(level==IPPROTO_TCP && option==1) native_option=TCP_NODELAY;
    else if(level==IPPROTO_IPV6 && option==27) native_option=IPV6_V6ONLY;
    if(native_option<0) return fail(WSAENOPROTOOPT);
    int fd=borrow_socket(handle);
    if(fd<0) return -1;
    int integer=0;
    struct timeval timeout={0};
    struct linger linger={0};
    void *out=time?(void*)&timeout:linger_option?(void*)&linger:(void*)&integer;
    socklen_t size=time?sizeof(timeout):linger_option?sizeof(linger):sizeof(integer);
    if(getsockopt(fd,native_level,native_option,out,&size)!=0) return finish(fd,-1);
    close(fd);
    if(time) {
        int64_t ms=(int64_t)timeout.tv_sec*1000+timeout.tv_usec/1000;
        integer=ms>INT_MAX?INT_MAX:(int)ms;
    } else if(error_option && integer) integer=socket_error(integer);
    else if(buffer_option) integer/=2; /* Linux doubles these buffer limits. */
    if(linger_option) {
        uint16_t words[2]={(uint16_t)(linger.l_onoff!=0),
                          (uint16_t)(linger.l_linger>UINT16_MAX?UINT16_MAX:linger.l_linger)};
        memcpy(value,words,sizeof(words));
    } else memcpy(value,&integer,sizeof(integer));
    *length=4;
    return 0;
}


_Static_assert(sizeof(struct nt_addrinfo)==48,"ADDRINFOA Win64 ABI");
_Static_assert(offsetof(struct nt_addrinfo,canonname)==24,"ADDRINFOA canonname");
_Static_assert(offsetof(struct nt_addrinfo,addr)==32,"ADDRINFOA address");

static int resolver_error(int error)
{
    switch(error) {
    case EAI_AGAIN:return 11002;
    case EAI_BADFLAGS:return WSAEINVAL;
    case EAI_FAIL:return 11003;
    case EAI_FAMILY:return WSAEAFNOSUPPORT;
    case EAI_MEMORY:return WSAENOBUFS;
    case EAI_NONAME:return 11001;
    case EAI_SERVICE:return 10109;
    case EAI_SOCKTYPE:return 10044;
    case EAI_SYSTEM:return socket_error(errno);
    default:return 11003;
    }
}

static int dns_fail(int error)
{
    last_socket_error=error;
    return error;
}

void NT_MS_ABI nt_freeaddrinfo(struct nt_addrinfo *list)
{
    while(list) {
        struct nt_addrinfo *next=list->next;
        free(list->addr);free(list->canonname);free(list);
        list=next;
    }
}

int NT_MS_ABI nt_getaddrinfo(const char *node,const char *service,
                            const struct nt_addrinfo *hints,struct nt_addrinfo **out)
{
    if(!out) return dns_fail(WSAEFAULT);
    *out=NULL;
    pthread_mutex_lock(&socket_lock);
    bool ready=startup_count!=0;
    pthread_mutex_unlock(&socket_lock);
    if(!ready) return dns_fail(WSANOTINITIALISED);
    if((!node && !service) || (node && strnlen(node,1025)>1024) ||
       (service && strnlen(service,257)>256)) return dns_fail(WSAEINVAL);
    struct addrinfo native={0};
    if(hints) {
        if(hints->addrlen || hints->canonname || hints->addr || hints->next)
            return dns_fail(WSAEINVAL);
        unsigned flags=(unsigned)hints->flags;
        if(flags&~0xd0fu) return dns_fail(WSAEINVAL);
        if(flags&1) native.ai_flags|=AI_PASSIVE;
        if(flags&2) native.ai_flags|=AI_CANONNAME;
        if(flags&4) native.ai_flags|=AI_NUMERICHOST;
        if(flags&8) native.ai_flags|=AI_NUMERICSERV;
        if(flags&0x100) native.ai_flags|=AI_ALL;
        if(flags&0x400) native.ai_flags|=AI_ADDRCONFIG;
        if(flags&0x800) native.ai_flags|=AI_V4MAPPED;
        switch(hints->family) {
        case 0:native.ai_family=AF_UNSPEC;break;
        case 2:native.ai_family=AF_INET;break;
        case 23:native.ai_family=AF_INET6;break;
        default:return dns_fail(WSAEAFNOSUPPORT);
        }
        if(hints->socktype!=0 && hints->socktype!=1 && hints->socktype!=2)
            return dns_fail(10044);
        native.ai_socktype=hints->socktype==1?SOCK_STREAM:hints->socktype==2?SOCK_DGRAM:0;
        if(hints->protocol!=0 && hints->protocol!=IPPROTO_TCP && hints->protocol!=IPPROTO_UDP)
            return dns_fail(10043);
        native.ai_protocol=hints->protocol;
    }
    struct addrinfo *resolved=NULL;
    int error=getaddrinfo(node,service,&native,&resolved);
    if(error) return dns_fail(resolver_error(error));
    struct nt_addrinfo *head=NULL,**tail=&head;
    unsigned count=0;
    for(struct addrinfo *p=resolved;p;p=p->ai_next) {
        if((p->ai_family!=AF_INET && p->ai_family!=AF_INET6) ||
           (p->ai_socktype!=SOCK_STREAM && p->ai_socktype!=SOCK_DGRAM)) continue;
        size_t length=p->ai_family==AF_INET?sizeof(struct sockaddr_in):sizeof(struct sockaddr_in6);
        if(!p->ai_addr || p->ai_addrlen!=length || ++count>256) {
            error=WSAENOBUFS;break;
        }
        struct nt_addrinfo *entry=calloc(1,sizeof(*entry));
        if(!entry) {error=WSAENOBUFS;break;}
        *tail=entry;tail=&entry->next;
        entry->addr=malloc(length);
        if(!entry->addr) {error=WSAENOBUFS;break;}
        struct sockaddr_storage storage={0};
        memcpy(&storage,p->ai_addr,length);
        int capacity=(int)length;
        if(!encode_address(entry->addr,&capacity,&storage,(socklen_t)length)) {
            error=WSAEFAULT;break;
        }
        entry->family=p->ai_family==AF_INET?2:23;
        entry->socktype=p->ai_socktype==SOCK_STREAM?1:2;
        entry->protocol=p->ai_protocol;entry->addrlen=length;
        entry->flags=hints?hints->flags:0;
        if(p->ai_canonname) {
            if(strnlen(p->ai_canonname,1025)>1024 ||
               !(entry->canonname=strdup(p->ai_canonname))) {error=WSAENOBUFS;break;}
        }
    }
    freeaddrinfo(resolved);
    if(error || !head) {
        nt_freeaddrinfo(head);
        return dns_fail(error?error:11001);
    }
    *out=head;
    return 0;
}

/* M7.3: synchronous Winsock2 scatter/gather and readiness. One Linux
 * sendmsg/recvmsg per operation, including UDP packet boundaries. No
 * shadow socket table, copying payloads or fabricated async completion. */
_Static_assert(sizeof(struct nt_wsa_buf)==16 && offsetof(struct nt_wsa_buf,data)==8,"WSABUF AMD64");
_Static_assert(sizeof(struct nt_wsa_pollfd)==16 && offsetof(struct nt_wsa_pollfd,events)==8,"WSAPOLLFD AMD64");
enum { NT_WSA_MAX_IOV=64, NT_WSA_MAX_POLL=256 };
uintptr_t NT_MS_ABI nt_WSASocketW(int af,int type,int protocol,const void *info,uint32_t group,uint32_t flags)
{
    /* Overlapped sockets are usable synchronously; async operations are
     * rejected below. Linux FDs always remain close-on-exec. */
    if(info||group||(flags&~1u)){fail(WSAEOPNOTSUPP);return UINTPTR_MAX;}
    return nt_socket(af,type,protocol);
}
uintptr_t NT_MS_ABI nt_WSASocketA(int af,int type,int protocol,const void *info,uint32_t group,uint32_t flags)
{return nt_WSASocketW(af,type,protocol,info,group,flags);}
int NT_MS_ABI nt_WSAConnect(uintptr_t s,const void *addr,int len,const void *caller,
    void *callee,const void *sqos,const void *gqos)
{
    if(caller||callee||sqos||gqos)return fail(WSAEOPNOTSUPP);
    return nt_connect(s,addr,len);
}
static int vector_transfer(uintptr_t s,const struct nt_wsa_buf *buffers,uint32_t count,
    uint32_t *done,uint32_t *received_flags,uint32_t send_flags,
    const void *to,int tolen,void *from,int *fromlen,bool sending,
    const void *overlapped,const void *callback)
{
    if(overlapped||callback)return fail(WSAEOPNOTSUPP);
    if(!done||!buffers||!count||(!sending&&!received_flags)||
       (!sending&&from&&!fromlen)|| (sending&&!to&&tolen))return fail(WSAEFAULT);
    if(count>NT_WSA_MAX_IOV)return fail(WSAEINVAL);
    uint32_t flags=sending?send_flags:*received_flags;
    if(flags&~(sending?5u:11u))return fail(WSAEOPNOTSUPP);
    struct iovec vec[NT_WSA_MAX_IOV];
    uint64_t bytes=0;
    for(uint32_t i=0;i<count;i++){
        if(buffers[i].length&&!buffers[i].data)return fail(WSAEFAULT);
        bytes+=buffers[i].length;
        if(bytes>INT_MAX)return fail(WSAEINVAL);
        vec[i]=(struct iovec){buffers[i].data,buffers[i].length};
    }
    struct sockaddr_storage addr={0};
    int addrsize=to?decode_address(to,tolen,&addr):0;
    if(addrsize<0)return -1;
    int fd=borrow_socket(s);
    if(fd<0)return -1;
    if(from){
        socklen_t local=sizeof(addr);
        if(getsockname(fd,(struct sockaddr *)&addr,&local)!=0)return finish(fd,-1);
        if(*fromlen<0||(uint32_t)*fromlen<local){close(fd);return fail(WSAEFAULT);}
    }
    struct msghdr msg={.msg_iov=vec,.msg_iovlen=count};
    if(to||from){msg.msg_name=&addr;msg.msg_namelen=to?(socklen_t)addrsize:sizeof(addr);}
    int native=(flags&1u?MSG_OOB:0)|(flags&2u?MSG_PEEK:0)|
               (flags&4u?MSG_DONTROUTE:0)|(flags&8u?MSG_WAITALL:0);
    ssize_t n=sending?sendmsg(fd,&msg,native|MSG_NOSIGNAL):recvmsg(fd,&msg,native);
    if(n<0)return finish(fd,-1);
    close(fd);
    if(from&&msg.msg_namelen&&!encode_address(from,fromlen,&addr,msg.msg_namelen))return -1;
    *done=(uint32_t)n;
    if(!sending){
        *received_flags=(msg.msg_flags&MSG_OOB)?1u:0u;
        if(msg.msg_flags&MSG_TRUNC)return fail(10040);
    }
    return 0;
}
int NT_MS_ABI nt_WSASend(uintptr_t s,const struct nt_wsa_buf *b,uint32_t n,uint32_t *done,uint32_t flags,const void *ov,const void *cb)
{return vector_transfer(s,b,n,done,NULL,flags,NULL,0,NULL,NULL,true,ov,cb);}
int NT_MS_ABI nt_WSARecv(uintptr_t s,const struct nt_wsa_buf *b,uint32_t n,uint32_t *done,uint32_t *flags,const void *ov,const void *cb)
{return vector_transfer(s,b,n,done,flags,0,NULL,0,NULL,NULL,false,ov,cb);}
int NT_MS_ABI nt_WSASendTo(uintptr_t s,const struct nt_wsa_buf *b,uint32_t n,uint32_t *done,uint32_t flags,const void *to,int len,const void *ov,const void *cb)
{return vector_transfer(s,b,n,done,NULL,flags,to,len,NULL,NULL,true,ov,cb);}
int NT_MS_ABI nt_WSARecvFrom(uintptr_t s,const struct nt_wsa_buf *b,uint32_t n,uint32_t *done,uint32_t *flags,void *from,int *len,const void *ov,const void *cb)
{return vector_transfer(s,b,n,done,flags,0,NULL,0,from,len,false,ov,cb);}
int NT_MS_ABI nt_WSAPoll(struct nt_wsa_pollfd *items,uint32_t count,int timeout)
{
    if(!count||count>NT_WSA_MAX_POLL)return fail(WSAEINVAL);
    if(!items)return fail(WSAEFAULT);
    pthread_mutex_lock(&socket_lock);
    bool ready=startup_count!=0;
    pthread_mutex_unlock(&socket_lock);
    if(!ready)return fail(WSANOTINITIALISED);
    struct pollfd fds[NT_WSA_MAX_POLL];
    unsigned valid=0;bool bad_flags=false;
    for(uint32_t i=0;i<count;i++){
        short events=items[i].events;
        int fd=borrow_socket(items[i].socket);
        fds[i]=(struct pollfd){.fd=fd,.events=(short)((events&0x100?POLLIN:0)|
                 (events&0x200?POLLPRI:0)|(events&0x10?POLLOUT:0))};
        if(fd<0){
            if(last_socket_error!=WSAENOTSOCK){
                for(uint32_t j=0;j<i;j++)if(fds[j].fd>=0)close(fds[j].fd);
                return -1;
            }
        }else ++valid;
        if(items[i].socket!=UINTPTR_MAX && (events&~0x310u))bad_flags=true;
    }
    /* Wine's Windows differential tests: invalid entries carry POLLNVAL
     * but are not counted as ready; all-invalid fails WSAENOTSOCK. */
    if(!valid||bad_flags){
        for(uint32_t i=0;i<count;i++){
            if(fds[i].fd>=0)close(fds[i].fd);
            items[i].revents=fds[i].fd<0?4:0;
        }
        return fail(valid?WSAEINVAL:WSAENOTSOCK);
    }
    int result=poll(fds,count,timeout<0?-1:timeout),err=errno;
    int total=0;
    for(uint32_t i=0;i<count;i++){
        short flags=0,native=fds[i].revents;
        if(fds[i].fd<0)flags=4;
        else{
            close(fds[i].fd);
            if(native&POLLIN)flags|=items[i].events&0x100;
            if(native&POLLPRI)flags|=items[i].events&0x200;
            if(native&POLLOUT)flags|=items[i].events&0x10;
            if(native&POLLERR)flags|=1;
            if(native&POLLHUP)flags|=2;
            if(native&POLLNVAL)flags|=4;
            pthread_mutex_lock(&socket_lock);
            bool live=find_socket(items[i].socket)!=NULL;
            pthread_mutex_unlock(&socket_lock);
            if(!live)flags=4;
            if(flags)++total;
        }
        if(result>=0)items[i].revents=flags;
    }
    if(result<0)return fail(socket_error(err));
    last_socket_error=0;return total;
}
