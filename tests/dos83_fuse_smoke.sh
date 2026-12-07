#!/bin/sh
# SPDX-License-Identifier: MIT
# P2.3 tests use a disposable backing tree. A kernel FUSE mount is optional
# in CI, but this script never reports an absent mount as an integration PASS.
set -eu
export LC_ALL=C
daemon=$(realpath "$1")
physical_required=${NT_DOS83_REQUIRE_PHYSICAL:-0}
tmp=$(mktemp -d /tmp/nt-dos83-fuse.XXXXXX)
pid=""
active=""
# Read the kernel mount table without stat() on an unresponsive FUSE
# mount. Our mktemp paths contain no mountinfo escape characters.
# Return 0=mounted, 1=not mounted, 2=unknown (never delete on unknown).
mount_type() {
    table=$(cat /proc/self/mountinfo) || return 2
    printf '%s\n' "$table" | awk -v p="$1" '
        $5 == p { for (i=7; i<NF; i++) if ($i=="-") { print $(i+1); found++; break } }
        END { if(found==0) exit 1; if(found!=1) exit 2 }
    '
}
stop_mount() {
    if [ -n "$active" ]; then
        state=0
        actual=$(mount_type "$active") || state=$?
        if [ "$state" = 0 ]; then
            case "$actual" in
                fuse.nt-m7512-control|fuse.nt-dos83) ;;
                *) return 1 ;;
            esac
            timeout 10s fusermount3 -u "$active" || return 1
        elif [ "$state" != 1 ]; then return 1; fi
    fi
    if [ -n "$pid" ]; then
        kill "$pid" >/dev/null 2>&1 || :
        n=0
        while kill -0 "$pid" 2>/dev/null && [ "$n" -lt 40 ]; do
            sleep 0.05
            n=$((n + 1))
        done
        if kill -0 "$pid" 2>/dev/null; then kill -KILL "$pid" 2>/dev/null || :; fi
        wait "$pid" >/dev/null 2>&1 || :
        pid=""
    fi
    if [ -n "$active" ]; then
        state=0
        mount_type "$active" >/dev/null || state=$?
        [ "$state" = 1 ] || return 1
    fi
    active=""
}
cleanup() {
    status=$?
    trap - EXIT HUP INT TERM
    if ! stop_mount; then
        echo "FAIL M7512 FUSE cleanup: preserving mounted temporary directory $tmp" >&2
        exit 1
    fi
    # Never recursively remove a still-mounted view.
    for path in "$tmp/view" "$tmp/control"; do
        state=0
        mount_type "$path" >/dev/null || state=$?
        if [ "$state" != 1 ]; then
            echo "FAIL M7512 FUSE cleanup: mount remains or state unknown at $tmp" >&2
            exit 1
        fi
    done
    rm -rf -- "$tmp"
    exit "$status"
}
trap cleanup EXIT
trap 'exit 1' HUP INT TERM
mkdir "$tmp/lower" "$tmp/view" "$tmp/control"
printf X > "$tmp/lower/longOriginalFilename.txt"
ln -s /etc/passwd "$tmp/lower/hostile-link"
"$daemon" --selftest "$tmp/lower"
mediator=$(dirname "$daemon")/nt-dos83-mediator
"$mediator" --root "$tmp/lower" --refresh 'C:/longOriginalFilename.txt'
landlock=$(dirname "$daemon")/nt-dos83-landlock
"$landlock" --probe || echo "SKIP P2.3 Landlock ABI validation (kernel restriction)"
# A random existing directory must never be accepted as a mediated FUSE root.
if "$landlock" --view "$tmp/view" -- /bin/true 2>/dev/null; then
    echo "FAIL P2.3 Landlock accepted an ordinary unmounted directory" >&2
    exit 1
fi
echo "PASS P2.3 fail-closed unmounted-view validation"
preflight_rc=0
preflight=$(python3 scripts/fuse-preflight.py) || preflight_rc=$?
printf '%s\n' "$preflight"
if [ "$preflight_rc" = 77 ]; then
    echo "SKIP P2.3 mounted-FUSE integration ($preflight)"
    if [ "$physical_required" = 1 ]; then exit 3; fi
    exit 0
elif [ "$preflight_rc" != 0 ]; then
    echo "FAIL M7512 FUSE preflight exit=$preflight_rc" >&2
    exit 1
fi
case "$preflight" in
    *helper=HELPER_SYSTEM_PATH*) PATH="/usr/bin:/bin:$PATH"; export PATH ;;
esac
for cmd in awk timeout fusermount3; do
    command -v "$cmd" >/dev/null 2>&1 || { echo "FAIL M7512 missing test tool $cmd" >&2; exit 1; }
done
wait_mount() {
    expected=$1
    i=0
    while [ "$i" -lt 120 ]; do
        state=0
        type=$(mount_type "$active") || state=$?
        if [ "$state" = 0 ]; then
            [ "$type" = "$expected" ] || return 2
            return 0
        elif [ "$state" != 1 ]; then return 2; fi
        if ! kill -0 "$pid" 2>/dev/null; then return 1; fi
        sleep 0.05
        i=$((i + 1))
    done
    return 3
}
# Independent kernel/libfuse control, not a substitute for NT mediation.
control=$(dirname "$daemon")/fuse-mount-control
active="$tmp/control"
"$control" "$active" >"$tmp/control.log" 2>&1 &
pid=$!
mount_rc=0
wait_mount fuse.nt-m7512-control || mount_rc=$?
if [ "$mount_rc" != 0 ]; then
    cat "$tmp/control.log" >&2
    # Only an explicit helper denial in the independent control is a
    # known environment restriction. Unknown errors and timeouts fail.
    control_exit=0
    if [ "$mount_rc" = 1 ]; then
        wait "$pid" || control_exit=$?
        pid=""
    fi
    if [ "$mount_rc" = 1 ] && [ "$control_exit" -gt 0 ] && [ "$control_exit" -lt 128 ] &&
       grep -Eq '^fusermount3: (mount failed|failed to open /dev/fuse): (Operation not permitted|Permission denied)
        echo "SKIP P2.3 mounted-FUSE integration (independent control mount permission denied)"
        if [ "$physical_required" = 1 ]; then exit 3; fi
        exit 0
    fi
    echo "FAIL M7512 independent FUSE mount control exit=$mount_rc" >&2
    exit 1
fi
test "$(timeout 10s cat "$active/probe")" = "M7512-FUSE-CONTROL"
echo "M7512_FUSE_CONTROL PASS real mount and read"
stop_mount
active="$tmp/view"
"$daemon" "$tmp/lower" "$active" -f >"$tmp/fuse.log" 2>&1 &
pid=$!
if ! wait_mount fuse.nt-dos83; then
    cat "$tmp/fuse.log" >&2
    echo "FAIL M7512 NT-FS4 mount after successful independent control" >&2
    exit 1
fi
echo "M7512_FUSE_PROVIDER PASS real mount"
# A Linux application can mutate the FUSE view, but its operations execute
# through the broker first. The old DOS alias on the backing inode survives.
python3 - "$tmp/lower/longOriginalFilename.txt" "$tmp/view" <<'PY'
import os, sys
backing, view = sys.argv[1:]
def alias(path):
    values = [(n, os.getxattr(path,n)) for n in os.listxattr(path)
              if n.startswith("user.ntnative.dos83.")]
    assert len(values) == 1, values
    return values[0][1]
before = alias(backing)
os.rename(os.path.join(view, "longOriginalFilename.txt"),
          os.path.join(view, "hostRenamedFile.txt"))
assert not os.path.lexists(backing)
moved = os.path.join(os.path.dirname(backing), "hostRenamedFile.txt")
assert alias(moved) == before
with open(os.path.join(view, "nativeCreatedFile.txt"), "wb") as f:
    f.write(b"native")
assert alias(os.path.join(os.path.dirname(backing), "nativeCreatedFile.txt"))
try:
    with open(os.path.join(view, "hostile-link"), "rb") as f:
        f.read()
except OSError:
    pass
else:
    raise AssertionError("hostile symlink was followed")
try:
    os.setxattr(os.path.join(view, "hostRenamedFile.txt"),
                "user.ntnative.dos83.injected", b"BAD")
except OSError:
    pass
else:
    raise AssertionError("guest modified private alias xattr")
# Real concurrent Linux processes rename distinct files into a common
# directory. The broker must allocate unique aliases without double claims.
import concurrent.futures, subprocess
os.mkdir(os.path.join(view, "parallel"))
def move_one(i):
    old = os.path.join(view, f"ConcurrentLongFileName{i:02d}.txt")
    new = os.path.join(view, "parallel", f"FinalLongFileName{i:02d}.txt")
    with open(old, "wb") as stream:
        stream.write(bytes([65 + i]))
    subprocess.run(["/bin/mv", old, new], check=True)
    return new
with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
    outputs = list(pool.map(move_one, range(12)))
aliases = [alias(os.path.join(os.path.dirname(backing), "parallel",
                              os.path.basename(path))) for path in outputs]
assert len(set(aliases)) == len(aliases), aliases
print("PASS P2.3 real FUSE rename, create, xattr isolation, symlink denial and concurrent Linux writers")
PY
python3 tests/dos83_contract_matrix.py "$tmp/lower" "$tmp/view" "$mediator"
# This must go through a REAL mounted FUSE file descriptor. Without direct_io
# the second read can be satisfied from the Linux page cache, bypassing the
# Win32 OFD range-lock check in fs_read altogether.
printf 'CACHED' > "$tmp/lower/nt-marked-cache.dat"
"$mediator" --root "$tmp/lower" --mark 'C:/nt-marked-cache.dat'
python3 - "$tmp/lower/nt-marked-cache.dat" "$tmp/view/nt-marked-cache.dat" <<'PY'
import errno
import fcntl
import os
import struct
import sys

backing, view = sys.argv[1:]
lock_fd = os.open(backing, os.O_RDWR | os.O_CLOEXEC)
view_fd = os.open(view, os.O_RDONLY | os.O_CLOEXEC)

def set_lock(kind):
    # Linux x86_64 struct flock: short, short, 64-bit start/len, pid, pad.
    request = struct.pack("hhqqi4x", kind, os.SEEK_SET, 0, 1, 0)
    fcntl.fcntl(lock_fd, fcntl.F_OFD_SETLK, request)

try:
    assert os.pread(view_fd, 1, 0) == b"C"
    set_lock(fcntl.F_WRLCK)
    try:
        try:
            os.pread(view_fd, 1, 0)
        except OSError as failure:
            assert failure.errno in (errno.EAGAIN, errno.EACCES), failure
        else:
            raise AssertionError("marked cached read bypassed NT byte lock")
    finally:
        set_lock(fcntl.F_UNLCK)
    assert os.pread(view_fd, 1, 0) == b"C"
finally:
    os.close(view_fd)
    os.close(lock_fd)
print("PASS mounted marked-file read cache bypass and OFD byte-lock enforcement")
PY
# Stronger perimeter: even a Linux program that knows the lower path
# must be unable to rename, create or truncate it after the Landlock policy.
if "$landlock" --probe >/dev/null 2>&1; then
    "$landlock" --view "$tmp/view" -- /bin/sh -c '
        set -eu
        printf "allowed" > "$1/landlock-created.txt"
        if (printf "FORBIDDEN" > "$2/direct-bypass.txt") 2>/dev/null; then
            exit 91
        fi
        if (printf "TRUNCATE" > "$2/hostRenamedFile.txt") 2>/dev/null; then
            exit 92
        fi
        if (mv "$2/hostRenamedFile.txt" "$2/direct-rename.txt") 2>/dev/null; then
            exit 93
        fi
        if (rm "$2/hostRenamedFile.txt") 2>/dev/null; then
            exit 94
        fi
        if (ln "$2/hostRenamedFile.txt" "$1/hardlink-from-lower.txt") 2>/dev/null; then
            exit 95
        fi
    ' sh "$tmp/view" "$tmp/lower"
    test -f "$tmp/lower/landlock-created.txt"
    test ! -e "$tmp/lower/direct-bypass.txt"
    test ! -e "$tmp/lower/direct-rename.txt"
    test ! -e "$tmp/lower/hardlink-from-lower.txt"
    test "$(wc -c < "$tmp/lower/hostRenamedFile.txt")" -eq 1
    : >"$tmp/lower/inherited-fd.txt"
    if (
        exec 3>>"$tmp/lower/inherited-fd.txt"
        "$landlock" --view "$tmp/view" -- /bin/sh -c 'printf BYPASS >&3'
    ) 2>/dev/null; then
        echo "FAIL P2.3 inherited descriptor bypass" >&2
        exit 1
    fi
    test ! -s "$tmp/lower/inherited-fd.txt"
    echo "PASS P2.3 Landlock denies backing writes/truncate/rename/unlink/hardlink and closes inherited FDs"
else
    echo "SKIP P2.3 strong Landlock isolation (kernel Landlock ABI < 3)"
    if [ "$physical_required" = 1 ]; then exit 3; fi
fi
# Bubblewrap can additionally give read-only mounting, but CI may disable
# user namespaces. A failure to initialize bwrap is never a security PASS.
if command -v bwrap >/dev/null 2>&1; then
    if bash scripts/dos83-fuse-confined.sh \
        --lower "$tmp/lower" --view "$tmp/view" -- \
        /bin/sh -c 'printf BWRAP > "$1/probe-bwrap.txt"' sh "$tmp/view" 2>"$tmp/bwrap.log"; then
        test -f "$tmp/lower/probe-bwrap.txt"
        if bash scripts/dos83-fuse-confined.sh \
            --lower "$tmp/lower" --view "$tmp/view" -- \
            /bin/sh -c 'printf BAD > "$1/bypass-bwrap.txt"' sh "$tmp/lower"; then
            echo "FAIL P2.3 bwrap direct lower bypass" >&2
            exit 1
        fi
        test ! -e "$tmp/lower/bypass-bwrap.txt"
        echo "PASS P2.3 Bubblewrap writable-view confinement"
    else
        echo "SKIP P2.3 Bubblewrap confinement (user/mount namespaces denied)"
        if [ "$physical_required" = 1 ]; then exit 3; fi
    fi
fi

# A missing Bubblewrap is not evidence of confinement.
if ! command -v bwrap >/dev/null 2>&1; then
    echo "SKIP P2.3 Bubblewrap confinement (helper unavailable)"
    if [ "$physical_required" = 1 ]; then exit 3; fi
fi
stop_mount
echo "M7512_FUSE_CLEANUP PASS unmounted"
 "$tmp/control.log"; then
        echo "SKIP P2.3 mounted-FUSE integration (independent control mount permission denied)"
        if [ "$physical_required" = 1 ]; then exit 3; fi
        exit 0
    fi
    echo "FAIL M7512 independent FUSE mount control exit=$mount_rc" >&2
    exit 1
fi
test "$(timeout 10s cat "$active/probe")" = "M7512-FUSE-CONTROL"
echo "M7512_FUSE_CONTROL PASS real mount and read"
stop_mount
active="$tmp/view"
"$daemon" "$tmp/lower" "$active" -f >"$tmp/fuse.log" 2>&1 &
pid=$!
if ! wait_mount fuse.nt-dos83; then
    cat "$tmp/fuse.log" >&2
    echo "FAIL M7512 NT-FS4 mount after successful independent control" >&2
    exit 1
fi
echo "M7512_FUSE_PROVIDER PASS real mount"
# A Linux application can mutate the FUSE view, but its operations execute
# through the broker first. The old DOS alias on the backing inode survives.
python3 - "$tmp/lower/longOriginalFilename.txt" "$tmp/view" <<'PY'
import os, sys
backing, view = sys.argv[1:]
def alias(path):
    values = [(n, os.getxattr(path,n)) for n in os.listxattr(path)
              if n.startswith("user.ntnative.dos83.")]
    assert len(values) == 1, values
    return values[0][1]
before = alias(backing)
os.rename(os.path.join(view, "longOriginalFilename.txt"),
          os.path.join(view, "hostRenamedFile.txt"))
assert not os.path.lexists(backing)
moved = os.path.join(os.path.dirname(backing), "hostRenamedFile.txt")
assert alias(moved) == before
with open(os.path.join(view, "nativeCreatedFile.txt"), "wb") as f:
    f.write(b"native")
assert alias(os.path.join(os.path.dirname(backing), "nativeCreatedFile.txt"))
try:
    with open(os.path.join(view, "hostile-link"), "rb") as f:
        f.read()
except OSError:
    pass
else:
    raise AssertionError("hostile symlink was followed")
try:
    os.setxattr(os.path.join(view, "hostRenamedFile.txt"),
                "user.ntnative.dos83.injected", b"BAD")
except OSError:
    pass
else:
    raise AssertionError("guest modified private alias xattr")
# Real concurrent Linux processes rename distinct files into a common
# directory. The broker must allocate unique aliases without double claims.
import concurrent.futures, subprocess
os.mkdir(os.path.join(view, "parallel"))
def move_one(i):
    old = os.path.join(view, f"ConcurrentLongFileName{i:02d}.txt")
    new = os.path.join(view, "parallel", f"FinalLongFileName{i:02d}.txt")
    with open(old, "wb") as stream:
        stream.write(bytes([65 + i]))
    subprocess.run(["/bin/mv", old, new], check=True)
    return new
with concurrent.futures.ThreadPoolExecutor(max_workers=8) as pool:
    outputs = list(pool.map(move_one, range(12)))
aliases = [alias(os.path.join(os.path.dirname(backing), "parallel",
                              os.path.basename(path))) for path in outputs]
assert len(set(aliases)) == len(aliases), aliases
print("PASS P2.3 real FUSE rename, create, xattr isolation, symlink denial and concurrent Linux writers")
PY
python3 tests/dos83_contract_matrix.py "$tmp/lower" "$tmp/view" "$mediator"
# This must go through a REAL mounted FUSE file descriptor. Without direct_io
# the second read can be satisfied from the Linux page cache, bypassing the
# Win32 OFD range-lock check in fs_read altogether.
printf 'CACHED' > "$tmp/lower/nt-marked-cache.dat"
"$mediator" --root "$tmp/lower" --mark 'C:/nt-marked-cache.dat'
python3 - "$tmp/lower/nt-marked-cache.dat" "$tmp/view/nt-marked-cache.dat" <<'PY'
import errno
import fcntl
import os
import struct
import sys

backing, view = sys.argv[1:]
lock_fd = os.open(backing, os.O_RDWR | os.O_CLOEXEC)
view_fd = os.open(view, os.O_RDONLY | os.O_CLOEXEC)

def set_lock(kind):
    # Linux x86_64 struct flock: short, short, 64-bit start/len, pid, pad.
    request = struct.pack("hhqqi4x", kind, os.SEEK_SET, 0, 1, 0)
    fcntl.fcntl(lock_fd, fcntl.F_OFD_SETLK, request)

try:
    assert os.pread(view_fd, 1, 0) == b"C"
    set_lock(fcntl.F_WRLCK)
    try:
        try:
            os.pread(view_fd, 1, 0)
        except OSError as failure:
            assert failure.errno in (errno.EAGAIN, errno.EACCES), failure
        else:
            raise AssertionError("marked cached read bypassed NT byte lock")
    finally:
        set_lock(fcntl.F_UNLCK)
    assert os.pread(view_fd, 1, 0) == b"C"
finally:
    os.close(view_fd)
    os.close(lock_fd)
print("PASS mounted marked-file read cache bypass and OFD byte-lock enforcement")
PY
# Stronger perimeter: even a Linux program that knows the lower path
# must be unable to rename, create or truncate it after the Landlock policy.
if "$landlock" --probe >/dev/null 2>&1; then
    "$landlock" --view "$tmp/view" -- /bin/sh -c '
        set -eu
        printf "allowed" > "$1/landlock-created.txt"
        if (printf "FORBIDDEN" > "$2/direct-bypass.txt") 2>/dev/null; then
            exit 91
        fi
        if (printf "TRUNCATE" > "$2/hostRenamedFile.txt") 2>/dev/null; then
            exit 92
        fi
        if (mv "$2/hostRenamedFile.txt" "$2/direct-rename.txt") 2>/dev/null; then
            exit 93
        fi
        if (rm "$2/hostRenamedFile.txt") 2>/dev/null; then
            exit 94
        fi
        if (ln "$2/hostRenamedFile.txt" "$1/hardlink-from-lower.txt") 2>/dev/null; then
            exit 95
        fi
    ' sh "$tmp/view" "$tmp/lower"
    test -f "$tmp/lower/landlock-created.txt"
    test ! -e "$tmp/lower/direct-bypass.txt"
    test ! -e "$tmp/lower/direct-rename.txt"
    test ! -e "$tmp/lower/hardlink-from-lower.txt"
    test "$(wc -c < "$tmp/lower/hostRenamedFile.txt")" -eq 1
    : >"$tmp/lower/inherited-fd.txt"
    if (
        exec 3>>"$tmp/lower/inherited-fd.txt"
        "$landlock" --view "$tmp/view" -- /bin/sh -c 'printf BYPASS >&3'
    ) 2>/dev/null; then
        echo "FAIL P2.3 inherited descriptor bypass" >&2
        exit 1
    fi
    test ! -s "$tmp/lower/inherited-fd.txt"
    echo "PASS P2.3 Landlock denies backing writes/truncate/rename/unlink/hardlink and closes inherited FDs"
else
    echo "SKIP P2.3 strong Landlock isolation (kernel Landlock ABI < 3)"
    if [ "$physical_required" = 1 ]; then exit 3; fi
fi
# Bubblewrap can additionally give read-only mounting, but CI may disable
# user namespaces. A failure to initialize bwrap is never a security PASS.
if command -v bwrap >/dev/null 2>&1; then
    if bash scripts/dos83-fuse-confined.sh \
        --lower "$tmp/lower" --view "$tmp/view" -- \
        /bin/sh -c 'printf BWRAP > "$1/probe-bwrap.txt"' sh "$tmp/view" 2>"$tmp/bwrap.log"; then
        test -f "$tmp/lower/probe-bwrap.txt"
        if bash scripts/dos83-fuse-confined.sh \
            --lower "$tmp/lower" --view "$tmp/view" -- \
            /bin/sh -c 'printf BAD > "$1/bypass-bwrap.txt"' sh "$tmp/lower"; then
            echo "FAIL P2.3 bwrap direct lower bypass" >&2
            exit 1
        fi
        test ! -e "$tmp/lower/bypass-bwrap.txt"
        echo "PASS P2.3 Bubblewrap writable-view confinement"
    else
        echo "SKIP P2.3 Bubblewrap confinement (user/mount namespaces denied)"
        if [ "$physical_required" = 1 ]; then exit 3; fi
    fi
fi

# A missing Bubblewrap is not evidence of confinement.
if ! command -v bwrap >/dev/null 2>&1; then
    echo "SKIP P2.3 Bubblewrap confinement (helper unavailable)"
    if [ "$physical_required" = 1 ]; then exit 3; fi
fi
stop_mount
echo "M7512_FUSE_CLEANUP PASS unmounted"
