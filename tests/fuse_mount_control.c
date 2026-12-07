/* SPDX-License-Identifier: MIT */
/* Independent minimal FUSE3 mount control. No NT runtime or backing tree. */
#define _GNU_SOURCE
#define FUSE_USE_VERSION 35
#define _FILE_OFFSET_BITS 64
#include <fuse3/fuse.h>
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/stat.h>

static const char payload[] = "M7512-FUSE-CONTROL\n";

static int control_getattr(const char *path, struct stat *st,
                           struct fuse_file_info *fi)
{
    (void)fi;
    memset(st, 0, sizeof(*st));
    if (!strcmp(path, "/")) {
        st->st_mode = S_IFDIR | 0555;
        st->st_nlink = 2;
    } else if (!strcmp(path, "/probe")) {
        st->st_mode = S_IFREG | 0444;
        st->st_nlink = 1;
        st->st_size = sizeof(payload) - 1;
    } else return -ENOENT;
    return 0;
}

static int control_open(const char *path, struct fuse_file_info *fi)
{
    if (strcmp(path, "/probe")) return -ENOENT;
    if ((fi->flags & O_ACCMODE) != O_RDONLY) return -EACCES;
    return 0;
}

static int control_read(const char *path, char *buf, size_t size,
                        off_t offset, struct fuse_file_info *fi)
{
    (void)fi;
    if (strcmp(path, "/probe")) return -ENOENT;
    if (offset < 0) return -EINVAL;
    if ((size_t)offset >= sizeof(payload) - 1) return 0;
    size_t remaining = sizeof(payload) - 1 - (size_t)offset;
    if (size > remaining) size = remaining;
    memcpy(buf, payload + offset, size);
    return (int)size;
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2;
    char *args[] = {argv[0], argv[1], "-f", "-o",
                    "ro,default_permissions,fsname=nt-m7512-control,subtype=nt-m7512-control", NULL};
    const struct fuse_operations ops = {
        .getattr = control_getattr, .open = control_open, .read = control_read
    };
    return fuse_main(5, args, &ops, NULL);
}
