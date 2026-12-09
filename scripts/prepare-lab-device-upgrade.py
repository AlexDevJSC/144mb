#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Prepare (never install) a minimal, locally reviewed Lab 1.0 upgrade."""
import argparse
import ast
import os
from pathlib import Path
import stat

NAMES = ("fuse", "ntsync")
AGENT = Path("/usr/local/lib/ntnative-lab/agent.py")


def replace_once(source, old, new):
    if source.count(old) != 1:
        raise ValueError("installed agent differs from Lab 1.0: " + old.splitlines()[0])
    return source.replace(old, new, 1)


def candidate(source, enabled, registered):
    enabled = tuple(name for name in NAMES if name in enabled)
    if not enabled:
        raise ValueError("no locally approved device")
    identities = {}
    for name in enabled:
        value = registered.get(name, "")
        parts = value.split(":")
        if len(parts) != 2 or not all(p.isascii() and p.isdecimal() for p in parts):
            raise ValueError(f"{name}: missing verified device identity")
        identities[name] = tuple(int(p) for p in parts)
    source = replace_once(source, "def sandbox(work):", "def sandbox(work, device_phase=False):")
    anchor = "    for path in ['/etc/ld.so.cache','/etc/nsswitch.conf','/etc/fonts','/etc/localtime','/etc/alternatives']:"
    extra = """    # M7513: fixed local allowlist, never derived from a repository request.
    if device_phase:
        import os as _ntlab_os
        import stat as _ntlab_stat
        for name, identity in """ + repr(identities) + """.items():
            path = '/dev/' + name
            status = 'ABSENT'
            try:
                info = pathlib.Path(path).lstat()
                if (_ntlab_stat.S_ISCHR(info.st_mode) and info.st_uid == 0
                        and (_ntlab_os.major(info.st_rdev), _ntlab_os.minor(info.st_rdev)) == identity):
                    a += ['--dev-bind', path, path]
                    status = 'PRESENT'
                else:
                    status = 'REJECTED'
            except FileNotFoundError:
                pass
            except OSError:
                status = 'REJECTED'
            a += ['--setenv', 'NTLAB_DEVICE_SERVICE_' + name.upper(), status]
"""
    source = replace_once(source, anchor, extra + anchor)
    source = replace_once(source, "def execute(work,args,logpath,seconds):",
                          "def execute(work,args,logpath,seconds,device_phase=False):")
    source = replace_once(source, "command=sandbox(work)+", "command=sandbox(work,device_phase)+")
    anchor = "SKIP = re.compile("
    source = replace_once(source, anchor,
                          "PROFILES['full'].append(('devices', ['check-lab-kernel-devices']))\n" + anchor)
    anchor = "                results[name]=execute(work,['make','-j'+str(cfg['jobs']),*targets],run/(name+'.log'),cfg['step_timeout'])"
    source = replace_once(source, anchor, """                # Older revisions retain their original test plan.
                device_phase = name == 'devices' and targets == ['check-lab-kernel-devices']
                if device_phase and not (work/'scripts/lab-kernel-devices.py').is_file():
                    continue
                results[name]=execute(work,['make','-j'+str(cfg['jobs']),*targets],run/(name+'.log'),cfg['step_timeout'],device_phase=device_phase)""")
    ast.parse(source)
    return source


def dropin(enabled):
    enabled = tuple(name for name in NAMES if name in enabled)
    if not enabled:
        raise ValueError("empty device allowlist")
    lines = ["[Service]", "PrivateDevices=yes", "DevicePolicy=closed",
             "NoNewPrivileges=yes"]
    for name in enabled:
        lines += [f"BindPaths=-/dev/{name}:/dev/{name}", f"DeviceAllow=/dev/{name} rw"]
    return "\n".join(lines) + "\n"


def host_node(name):
    if name not in NAMES:
        raise ValueError("unknown device")
    node = Path("/dev", name).lstat()
    if not stat.S_ISCHR(node.st_mode) or node.st_uid != 0:
        raise ValueError(f"{name}: not a root-owned character device")
    registered = Path("/sys/class/misc", name, "dev").read_text().strip()
    if registered != f"{os.major(node.st_rdev)}:{os.minor(node.st_rdev)}":
        raise ValueError(f"{name}: kernel registration mismatch")
    return registered


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--agent", type=Path, default=AGENT)
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--enable", choices=NAMES, action="append", required=True)
    args = parser.parse_args()
    if os.geteuid() == 0:
        parser.error("prepare as an ordinary user; this tool never installs")
    info = args.agent.lstat()
    if not stat.S_ISREG(info.st_mode) or info.st_uid != 0 or info.st_mode & 0o022:
        parser.error("agent must be a root-owned non-writable regular file")
    enabled = tuple(name for name in NAMES if name in args.enable)
    registered = {name: host_node(name) for name in enabled}
    for name, identity in registered.items():
        print(f"HOST {name} registered={identity}")
    modified = candidate(args.agent.read_text(), enabled, registered)
    args.output.mkdir(mode=0o700, parents=False, exist_ok=False)
    (args.output / "agent.py").write_text(modified)
    (args.output / "90-ntnative-devices.conf").write_text(dropin(enabled))
    print("Prepared local candidates only. Review both before privileged installation.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
