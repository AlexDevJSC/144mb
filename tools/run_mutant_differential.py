#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run the controlled PE with the existing host and preserve actual observations."""
import argparse
import hashlib
import json
import os
from pathlib import Path
import platform
import subprocess
import sys
from nt_differential import compare

def sha(path):
    return hashlib.sha256(Path(path).read_bytes()).hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("host")
    p.add_argument("fixture")
    p.add_argument("reference")
    p.add_argument("outdir")
    p.add_argument("--require-all",action="store_true")
    args=p.parse_args()
    out=Path(args.outdir)
    out.mkdir(parents=True,exist_ok=True)
    env=dict(os.environ,SDL_VIDEODRIVER="offscreen",SDL_FRAMEBUFFER_ACCELERATION="0")
    result=subprocess.run([str(Path(args.host).resolve()),str(Path(args.fixture).resolve())],
                          env=env,capture_output=True,text=True,timeout=30)
    (out/"host.stdout.txt").write_text(result.stdout,encoding="utf-8")
    (out/"host.stderr.txt").write_text(result.stderr,encoding="utf-8")
    if result.returncode:
        print(result.stderr,file=sys.stderr)
        print(f"PE observation failed: {result.returncode}",file=sys.stderr)
        return 2
    lines=[line for line in result.stdout.splitlines()
           if line!="PASS trusted external PE32+ fixture mapped and executed on Linux"]
    if not lines:
        raise ValueError("no PE observations")
    header=json.loads(lines[0])
    if header.get("tool")!="NT-Native-Differential":
        raise ValueError("unexpected PE output")
    revision=subprocess.run(["git","rev-parse","HEAD"],capture_output=True,text=True)
    header["commit"]=revision.stdout.strip() if revision.returncode==0 else None
    header["host_kernel"]=platform.release()
    header["host_sha256"]=sha(args.host)
    header["fixture_sha256"]=sha(args.fixture)
    lines[0]=json.dumps(header,separators=(",",":"))
    candidate=out/"linux.jsonl"
    candidate.write_text("\n".join(lines)+"\n",encoding="utf-8")
    report=compare(args.reference,candidate)
    (out/"report.json").write_text(json.dumps(report,indent=2)+"\n",encoding="utf-8")
    print(json.dumps({k:v for k,v in report.items() if k!="cases"}))
    # A report with divergences is not a PASS of the Windows contracts.
    # Print bounded case details so the remote lab tail is actionable.
    differences=[case for case in report["cases"] if case["result"]!="PASS"]
    for case in differences[:12]:
        print("DIFFERENTIAL "+json.dumps(case,ensure_ascii=False))
    if len(differences)>12:
        print(f"Additional non-PASS cases: {len(differences)-12} (see report.json)")
    return 1 if args.require_all and report["counts"]["PASS"]!=report["total"] else 0
if __name__=="__main__":
    try:
        sys.exit(main())
    except (OSError,ValueError,TypeError,subprocess.TimeoutExpired) as e:
        print(e,file=sys.stderr)
        sys.exit(2)
