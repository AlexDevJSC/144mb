#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run every required desktop diagnostic, preserve actual exit codes.
No shell expansion, hidden skip, or retry-to-pass."""
import argparse
import subprocess
from pathlib import Path

def run(name, argv):
    print("M752_START "+name, flush=True)
    try:
        code=subprocess.run(argv,timeout=30,check=False).returncode
    except subprocess.TimeoutExpired:
        code=124
    except OSError as exc:
        print("M752_EXEC_ERROR "+name+" "+type(exc).__name__,flush=True)
        code=126
    print(f"M752_STATUS {name}={code}",flush=True)
    return code

def main():
    parser=argparse.ArgumentParser()
    parser.add_argument("build_dir",type=Path)
    parser.add_argument("--diagnostics-only",action="store_true")
    args=parser.parse_args()
    base=args.build_dir.resolve()
    cases=[("standalone",[str(base/"sdl-wheel-abi-test")])]
    cases.extend((name,[str(base/"wheel-diagnostic-test"),name]) for name in ("coordinates","raw","queue"))
    if not args.diagnostics_only:
        cases.insert(0,("original",[str(base/"desktop-test")]))
        cases.extend((name,[str(base/binary)]) for name,binary in (("dialog","dialog-test"),("pe","pe-desktop-host")))
    results={name:run(name,argv) for name,argv in cases}
    print("M752_SUMMARY "+" ".join(f"{key}={value}" for key,value in results.items()),flush=True)
    return int(any(results.values()))

if __name__=="__main__":
    raise SystemExit(main())
