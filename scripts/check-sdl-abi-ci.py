#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Fedora CI: distinguish the known system SDL defect from private acceptance."""
import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SONAME = "libSDL2-2.0.so.0"
KNOWN = {
    "c.seen==1 && same(&c.event,id,x,y,dir)",
    "same(&p,id,x,y,dir)",
    "got==1 && same(&out,id,x,y,dir)",
}
CASES = {(method, flip, iteration) for method in ("push", "peep_add")
         for flip in ("0", "1") for iteration in ("0", "1")}


def classify(code, log, *, system):
    """Only a complete, known semantic failure is an admissible control."""
    if re.search(r"AddressSanitizer|UndefinedBehaviorSanitizer|LeakSanitizer|runtime error:", log, re.I):
        raise ValueError("sanitizer diagnostic")
    cases = re.findall(r"^M752_CASE method=(\w+) flipped=(\d+) iteration=(\d+)$", log, re.M)
    if len(cases) != len(CASES) or set(cases) != CASES:
        raise ValueError("incomplete SDL cases")
    if re.findall(r"^M752_DRIVER (.+)$", log, re.M) != ["offscreen"]:
        raise ValueError("unexpected SDL driver")
    summaries = re.findall(r"^M752_RESULT standalone (PASS|FAIL) failures=(\d+)$", log, re.M)
    failures = [line for line in log.splitlines() if line.startswith("M752_FAIL")]
    if code == 0 and summaries == [("PASS", "0")] and not failures:
        return "PASS"
    if system and code == 1 and len(summaries) == 1 and summaries[0][0] == "FAIL":
        count = int(summaries[0][1])
        if count and count == len(failures):
            matches = [re.fullmatch(r"M752_FAIL line=\d+ (.*?) SDL=.*", line) for line in failures]
            if all(match and match[1] in KNOWN for match in matches):
                return "KNOWN_WHEEL_DEFECT"
    raise ValueError(f"unexpected SDL result (exit={code}, summaries={summaries})")


def clean_env():
    env = dict(os.environ)
    for key in ("LD_LIBRARY_PATH", "LD_PRELOAD", "LD_AUDIT", "SDL_DYNAMIC_API",
                "SDL3_DYNAMIC_API", "NTSDL25_PROVIDER_DIR"):
        env.pop(key, None)
    env.update(LC_ALL="C", SDL_VIDEODRIVER="offscreen", SDL_FRAMEBUFFER_ACCELERATION="0",
               ASAN_OPTIONS="halt_on_error=1:detect_leaks=0",
               UBSAN_OPTIONS="halt_on_error=1:print_stacktrace=1")
    return env


def resolved_provider(binary, env):
    log = subprocess.check_output(["ldd", str(binary)], env=env, text=True, timeout=30)
    paths = re.findall(r"^\s*libSDL2-2\.0\.so\.0\s+=>\s+(\S+)\s+\(", log, re.M)
    if len(paths) != 1 or not Path(paths[0]).is_absolute():
        raise ValueError("cannot identify SDL provider")
    return Path(paths[0]).resolve(strict=True)


def run_case(binary, env, expected, *, system, mode):
    actual = resolved_provider(binary, env)
    if actual != expected:
        raise ValueError(f"provider mismatch: {actual} != {expected}")
    label = "system" if system else "private"
    print(f"M759_PROVIDER {mode} {label}={actual}", flush=True)
    p = subprocess.run([str(binary)], env=env, stdout=subprocess.PIPE,
                       stderr=subprocess.STDOUT, text=True, timeout=30)
    print(p.stdout, end="", flush=True)
    result = classify(p.returncode, p.stdout, system=system)
    print(f"M759_RESULT {mode} {label}={result}", flush=True)
    return result


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--sanitizers", action="store_true")
    args = parser.parse_args()
    mode = "sanitizers" if args.sanitizers else "plain"
    flags = ("-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all "
             "-fno-omit-frame-pointer") if args.sanitizers else "-O2 -g"
    env = clean_env()
    with tempfile.TemporaryDirectory(prefix="m759-sdl-") as temp:
        work = Path(temp).resolve()
        build, provider = work / "build", work / "provider"
        binary = build / "sdl-wheel-abi-test"
        subprocess.run(["make", f"BUILD_DIR={build}", f"CFLAGS={flags}", str(binary)],
                       cwd=ROOT, env=env, check=True, timeout=120)
        baseline = resolved_provider(binary, env)
        digest = hashlib.sha256(baseline.read_bytes()).digest()
        system = run_case(binary, env, baseline, system=True, mode=mode)
        subprocess.run(["bash", str(ROOT / "scripts/prepare-nt-sdl25-offline.sh"), str(provider)],
                       cwd=ROOT, env=env, check=True, timeout=180)
        private = (provider / SONAME).resolve(strict=True)
        if private != provider / SONAME or private == baseline:
            raise ValueError("unexpected private provider path")
        run_case(binary, dict(env, LD_LIBRARY_PATH=str(provider)), private, system=False, mode=mode)
        if resolved_provider(binary, env) != baseline or hashlib.sha256(baseline.read_bytes()).digest() != digest:
            raise ValueError("system SDL changed")
        print(f"M759_SUMMARY {mode} system={system} private=PASS system_unchanged=1", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
