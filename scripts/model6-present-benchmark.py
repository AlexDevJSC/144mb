#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Compare the same PE clear/present fixture in both modes; not game FPS."""
import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import re
import subprocess

ROOT=Path(__file__).resolve().parents[1]
SAMPLE=re.compile(r"^NT-PRESENT-SAMPLE mode=(direct|diagnostic-readback) width=(\d+) height=(\d+) frame=(\d+) ns=(\d+)$",re.M)

def summarize(log,mode):
    rows=[(int(w),int(h),int(n),int(ns)) for m,w,h,n,ns in SAMPLE.findall(log) if m==mode]
    if len(rows)!=122 or [r[2] for r in rows]!=list(range(1,123)) or any(r[:2]!=(1280,720) or r[3]<=0 for r in rows):
        raise ValueError(f"{mode}: expected 122 matching successful Present samples at 720p")
    # Two frames precede the fixed 120-frame workload. Discard ten more
    # warm-up samples after the resize; use identical samples in both modes.
    data=sorted(r[3] for r in rows[12:])
    def percentile(p): return data[math.ceil(p*len(data))-1]/1e6
    return {"samples":len(data),"p50_ms":percentile(.50),"p95_ms":percentile(.95),
            "p99_ms":percentile(.99),"mean_ms":sum(data)/len(data)/1e6,
            "min_ms":data[0]/1e6,"max_ms":data[-1]/1e6}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--gpu",required=True,choices=["amd","intel","nvidia","cpu"])
    p.add_argument("--report",required=True,type=Path)
    p.add_argument("--repeat",type=int,default=3)
    a=p.parse_args()
    if os.geteuid()==0 or not 1<=a.repeat<=10: p.error("non-root; repeat 1..10")
    a.report.mkdir(mode=0o700,exist_ok=False)
    report=a.report.resolve()
    env=dict(os.environ,NT_HOST_GPU_PREFERENCE=a.gpu,NT_GRAPHICS_MEASURE="1")
    env.pop("NT_HOST_GPU_SYNC",None)
    env.pop("NT_HOST_PRESENT_MODE",None)
    result={"schema":1,"metric":"CPU wall duration of successful DXGI Present, including D3D12 ordering; not scanout latency",
        "warning":"FIFO presentation and diagnostic readback have different pacing; not a game FPS benchmark",
        "revision":subprocess.check_output(["git","rev-parse","HEAD"],cwd=ROOT,text=True).strip(),
        "kernel":platform.release(),"gpu_request":a.gpu,"software":a.gpu=="cpu",
        "session":os.environ.get("XDG_SESSION_TYPE"),"runs":[]}
    def save(): (report/"benchmark.json").write_text(json.dumps(result,indent=2)+"\n")
    save()
    subprocess.run(["make","-j2","build/pe-external-host","build/graphics-benchmark-fixture.exe"],cwd=ROOT,check=True)
    for n in range(a.repeat):
        modes=["direct","diagnostic-readback"] if n%2==0 else ["diagnostic-readback","direct"]
        for mode in modes:
            path=report/f"{n}-{mode}.log"
            with path.open("w") as out:
                proc=subprocess.run(["build/pe-external-host","build/graphics-benchmark-fixture.exe"],
                    cwd=ROOT,env=dict(env,NT_HOST_PRESENT_MODE=mode),stdout=out,stderr=subprocess.STDOUT,timeout=180)
            entry={"round":n,"mode":mode,"exit":proc.returncode,"log":path.name,
                "sha256":hashlib.sha256(path.read_bytes()).hexdigest()}
            result["runs"].append(entry)
            try:
                if proc.returncode: raise ValueError("fixture failed")
                entry["metrics"]=summarize(path.read_text(errors="replace"),mode)
            except ValueError as e:
                entry["error"]=str(e);save();return 1
            save()
    print(report/"benchmark.json")
    return 0
if __name__=="__main__":
    raise SystemExit(main())
