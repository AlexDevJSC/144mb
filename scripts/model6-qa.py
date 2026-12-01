#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run Model 6 fixtures on the selected GPU; retain evidence, not game compatibility claims."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import time

ROOT = Path(__file__).resolve().parents[1]

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument("--gpu", choices=["amd", "intel", "nvidia", "cpu"], required=True)
    p.add_argument("--report", type=Path, required=True)
    p.add_argument("--render-node")
    p.add_argument("--jobs", type=int, default=2)
    p.add_argument("--repeat", type=int, default=3)
    p.add_argument("--ntsync", action="store_true")
    p.add_argument("--benchmark", action="store_true")
    a = p.parse_args()
    if os.geteuid() == 0 or not 1 <= a.jobs <= 16 or not 1 <= a.repeat <= 20:
        p.error("non-root; jobs 1..16; repeat 1..20")
    if a.render_node and (not re.fullmatch(r"renderD[0-9]{3}", a.render_node)
                          or not 128 <= int(a.render_node[7:]) <= 255 or a.gpu == "cpu"):
        p.error("invalid explicit DRM render node")
    a.report.mkdir(mode=0o700, exist_ok=False)
    report = a.report.resolve()
    env = dict(os.environ, NT_HOST_GPU_PREFERENCE=a.gpu, NT_HOST_PRESENT_MODE="direct")
    for key in ("NT_HOST_GPU_RENDER_NODE", "NT_HOST_GPU_SYNC"):
        env.pop(key, None)
    if a.render_node:
        env["NT_HOST_GPU_RENDER_NODE"] = a.render_node
    result = {"schema": 1, "utc": datetime.datetime.now(datetime.timezone.utc).isoformat(),
              "revision": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=ROOT, text=True).strip(),
              "dirty": bool(subprocess.check_output(["git", "status", "--porcelain"], cwd=ROOT, text=True).strip()),
              "kernel": platform.release(), "session": os.getenv("XDG_SESSION_TYPE"),
              "desktop": os.getenv("XDG_CURRENT_DESKTOP"), "gpu_request": a.gpu,
              "software_test": a.gpu == "cpu", "render_node": a.render_node, "tests": {},
              "games": {"Mines": "NOT_RUN", "Squadron121": "NOT_RUN", "WoW Forever": "NOT_RUN"},
              "physical_compatibility_certified": False}
    def save():
        tmp = report / "report.tmp"
        tmp.write_text(json.dumps(result, indent=2) + "\n")
        tmp.replace(report / "report.json")
    def run(name, args, extra=None, timeout=180, required=True):
        print(name, flush=True)
        log = report / (name + ".log")
        start = time.monotonic_ns()
        try:
            with log.open("w") as out:
                proc = subprocess.run(args, cwd=ROOT, env=dict(env, **(extra or {})),
                                      stdout=out, stderr=subprocess.STDOUT, timeout=timeout)
            code = proc.returncode
        except (OSError, subprocess.TimeoutExpired) as e:
            with log.open("a") as out:
                print(e, file=out)
            code = 124 if isinstance(e, subprocess.TimeoutExpired) else 127
        data = log.read_text(errors="replace")
        result["tests"][name] = {
            "exit": code, "required": required, "elapsed_ns": time.monotonic_ns()-start,
            "status": "FAIL" if code else "REVIEW_SKIP" if re.search(r"(?im)^.*\bSKIP(?:PED)?\b", data) else "PASS",
            "log": log.name, "sha256": hashlib.sha256(log.read_bytes()).hexdigest(),
            "graphics_telemetry": [line for line in data.splitlines() if "M6 " in line or "cpu_pixel_bytes=" in line]
        }
        save()
    for name,args in [("os", ["cat", "/etc/os-release"]), ("pci", ["lspci", "-nnk"]),
                      ("vulkan", ["vulkaninfo", "--summary"])]:
        run(name,args,required=False)
    run("build", ["make", "-j"+str(a.jobs), "build/nt-graphics-direct-probe", "build/pe-external-host",
                  "build/graphics-direct-wsi-fixture.exe", "build/graphics-fixture.exe", "build/pe-isolated-run"], timeout=1800)
    if result["tests"]["build"]["exit"] == 0:
        for i in range(a.repeat):
            run("host-direct-"+str(i), ["build/nt-graphics-direct-probe"])
            run("pe-direct-"+str(i), ["build/pe-external-host", "build/graphics-direct-wsi-fixture.exe"])
            run("pe-diagnostic-"+str(i), ["build/pe-external-host", "build/graphics-fixture.exe"],
                {"NT_HOST_PRESENT_MODE": "diagnostic-readback"})
        run("policy-and-transfer", ["make", "-j"+str(a.jobs), "check-host-profile-policy",
                                   "check-nt-application", "check-pe-graphics"], timeout=1800)
        if a.render_node:
            state, config = report / "state", report / "config"
            state.mkdir(mode=0o700)
            config.mkdir(mode=0o700)
            run("isolated-pe-direct", ["build/pe-isolated-run", "--", str(ROOT / "build/graphics-direct-wsi-fixture.exe")],
                {"XDG_STATE_HOME": str(state), "XDG_CONFIG_HOME": str(config)})
        run("vulkan-wsi", ["make", "check-pe-vulkan-wsi"])
        run("vulkan-compute", ["make", "check-pe-vulkan-compute"])
        if a.benchmark:
            run("matched-present-benchmark", ["python3", "scripts/model6-present-benchmark.py", "--gpu", a.gpu,
                "--report", str(report/"present-benchmark"), "--repeat", str(a.repeat)], timeout=1800)
        if a.ntsync:
            run("kernel-event-required", ["make", "check-nt-kernel-event-required"])
            run("pe-direct-ntsync", ["build/pe-external-host", "build/graphics-direct-wsi-fixture.exe"],
                {"NT_HOST_GPU_SYNC": "ntsync"})
    result["timing_limit"] = "Fixture process wall time, includes startup; not comparable game FPS or matched workload."
    result["windows_reference"] = "NOT_RUN"
    save()
    print(report / "report.json")
    return int(any(t["required"] and t["status"] != "PASS" for t in result["tests"].values()))

if __name__ == "__main__":
    raise SystemExit(main())
