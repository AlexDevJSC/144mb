#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Explicit, non-root Model 5 acceptance runner. No application is launched automatically."""
import argparse
import datetime
import hashlib
import json
import os
from pathlib import Path
import platform
import re
import subprocess
import sys

ROOT=Path(__file__).resolve().parents[1]
GROUPS={
    "loader":["check-host-profile-policy","check-nt-provider-lock","check-nt-loader-ownership","check-pe-dll-graph"],
    "filesystem":["check-fs4-snapshot","check-fs4-handle-broker","check-fs4-acl-policy","check-fs4-hardlink-wal","check-fs4-security-metadata","check-fs4-reparse-wal"],
    "registry":["check-nt-registry-mutation"],
    "components":["check-pe-platform"],
    "graphics":["check-pe-graphics","check-pe-shaders"],
    "application":["check-nt-verified-installer","check-nt-msi-payload","check-nt-application","check-nt-profiles","check-nt-environment","check-nt-bottles-lifecycle"],
    "services":["check-pe-native","check-audio-required"],
}

def command(args,log,timeout):
    try:
        with log.open("w",encoding="utf-8") as out:
            p=subprocess.run(args,cwd=ROOT,stdout=out,stderr=subprocess.STDOUT,timeout=timeout)
        status=p.returncode
    except subprocess.TimeoutExpired: status=124
    except OSError as e:
        with log.open("a",encoding="utf-8") as out: print(e,file=out)
        status=127
    skipped=bool(re.search(r"(?im)^.*(?:\bSKIP(?:PED)?\b|\bskipped=\d+).*$",log.read_text(errors="replace")))
    with log.open("rb") as stream:
        digest=hashlib.file_digest(stream,"sha256").hexdigest()
    return {"command":args,"exit":status,"status":"FAIL" if status else "REVIEW_SKIP" if skipped else "PASS","log":log.name,"sha256":digest}

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument("--report",type=Path,required=True,help="new report directory")
    p.add_argument("--group",choices=list(GROUPS),action="append")
    p.add_argument("--jobs",type=int,default=2)
    a=p.parse_args()
    if os.geteuid()==0 or not 1<=a.jobs<=16: p.error("run as normal user; jobs must be 1..16")
    rev=subprocess.check_output(["git","rev-parse","HEAD"],cwd=ROOT,text=True).strip()
    dirty=bool(subprocess.check_output(["git","status","--porcelain"],cwd=ROOT,text=True).strip())
    a.report.mkdir(mode=0o700,parents=False,exist_ok=False)
    report=a.report.resolve()
    result={"schema":2,"revision":rev,"dirty":dirty,"utc":datetime.datetime.now(datetime.timezone.utc).isoformat(),
            "kernel":platform.release(),"machine":platform.machine(),
            "session":os.environ.get("XDG_SESSION_TYPE"),"desktop":os.environ.get("XDG_CURRENT_DESKTOP"),
            "tests":{},"manual":{"Mines":"NOT_RUN","Squadron":"NOT_RUN","WoW Forever":"NOT_RUN","EXE/MSI installation":"NOT_RUN"}}
    def save():
        temp=report/".report.tmp"
        with temp.open("w",encoding="utf-8") as stream:
            stream.write(json.dumps(result,indent=2)+"\n"); stream.flush(); os.fsync(stream.fileno())
        os.replace(temp,report/"report.json")
        fd=os.open(report,os.O_RDONLY|os.O_DIRECTORY|os.O_CLOEXEC)
        try: os.fsync(fd)
        finally: os.close(fd)
    save()
    for name,args in (("os",["cat","/etc/os-release"]),("gpu",["lspci","-nnk"]),("vulkan",["vulkaninfo","--summary"])):
        result[name]=command(args,report/(name+".log"),30)
    for group in dict.fromkeys(a.group or GROUPS):
        for target in GROUPS[group]:
            if target in result["tests"]: continue
            print(target,flush=True)
            result["tests"][target]=command(["make","-j"+str(a.jobs),target],report/(target+".log"),1800)
            save()
    result["coverage"]={"requested_groups":a.group or list(GROUPS),
                        "complete_automatic_matrix":set(a.group or GROUPS)==set(GROUPS),
                        "physical_compatibility_verified":False}
    save()
    print(report/"report.json")
    return 0 if all(x["status"]=="PASS" for x in result["tests"].values()) else 1

if __name__=="__main__": sys.exit(main())
