/* SPDX-License-Identifier: MIT */
#ifndef NTINTEGRATION_H
#define NTINTEGRATION_H
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <sys/types.h>
#include <time.h>
#include <sys/epoll.h>
#ifdef __cplusplus
extern "C" {
#endif
int nti_pidfd_open(pid_t pid);
int nti_pidfd_signal(int fd, int sig);
int nti_section_fd(size_t bytes);
void *nti_reserve(size_t bytes);
int nti_protect(void *p,size_t bytes,int protection);
int nti_release(void *p,size_t bytes);
int nti_futex_wait(uint32_t *p,uint32_t expected,const struct timespec *timeout);
int nti_futex_wake(uint32_t *p,int count);
int nti_event_new(void);
int nti_event_signal(int fd,uint64_t value);
int nti_event_consume(int fd,uint64_t *value);
int nti_timer_new(void);
int nti_timer_arm(int fd,const struct itimerspec *spec);
int nti_ntsync_open(void);
int nti_epoll_new(void);
int nti_epoll_add(int ep,int fd,uint32_t events,uint64_t key);
int nti_epoll_wait(int ep,struct epoll_event *events,int count,int timeout_ms);
int nti_uring_read(int fd,void *buf,unsigned bytes,off_t offset);
int nti_open_beneath(int rootfd,const char *path,int flags,mode_t mode);
int nti_ofd_lock(int fd,short type,off_t offset,off_t length);
int nti_inotify_new(void);
int nti_inotify_watch(int fd,const char *path,uint32_t mask);
int nti_fanotify_new(void);
int nti_fuse_version(void);
int nti_landlock_abi(void);
int nti_selinux_enforcing(void);
int nti_seccomp_deny_ptrace(void);
int nti_sha256(const void *p,size_t n,unsigned char out[32]);
int nti_registry_open(const char *file,void **db);
int nti_registry_set(void *db,const char *key,const char *name,int type,const void *data,int bytes);
int nti_registry_get(void *db,const char *key,const char *name,int *type,void *buf,int *bytes);
void nti_registry_close(void *db);
int nti_utf16_to_utf8(const uint16_t *src,int len,char *dst,int cap,int *written);
int nti_ffi_u64_pair(void (*fn)(void),uint64_t a,uint64_t b,uint64_t *out);
int nti_unwind_ip(uintptr_t *out);
int nti_userfaultfd_open(void);
int nti_tcp_connect(const char *host,const char *service,int *gai_error);
int nti_http_fetch(const char *url,FILE *out,long *status);
int nti_vulkan_devices(uint32_t *count);
int nti_spirv_validate(const uint32_t *words,size_t n);
int nti_wayland_roundtrip(void);
int nti_sdl_joysticks(void);
const char *nti_pipewire_version(void);
int nti_faudio_create(void **out);
void nti_faudio_release(void *audio);
int nti_midi_note(const char *sf2,int note,float *stereo,int frames);
int nti_gst_has_element(const char *name);
int nti_ffmpeg_stream_count(const char *file);
int nti_font_glyph(const char *file,uint32_t codepoint);
int nti_shape_count(const char *file,const char *text);
int nti_font_match(const char *family,char *out,size_t cap);
int nti_usb_count(void);
int nti_printer_count(void);
#ifdef __cplusplus
}
#endif
#endif
