#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Test a manager-provisioned DLL through the existing native PE graph.
Only repo-generated MinGW fixtures are passed to the non-isolated test host.
"""
import hashlib
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

manager, auditor, host, exe, dll = (Path(s).resolve(strict=True) for s in sys.argv[1:])
with tempfile.TemporaryDirectory(prefix="nt-dependencies-pe-") as temp:
    root = Path(temp)
    env = dict(os.environ, HOME=temp, XDG_STATE_HOME=str(root / "state"),
               XDG_CACHE_HOME=str(root / "cache"), SDL_VIDEODRIVER="offscreen", SDL_FRAMEBUFFER_ACCELERATION="0")
    for key in ("NT_FS_SUPERVISED", "NT_FS_SERVICE", "NT_FS_LOWER", "NT_FS4_PE_SERVICE_SOCKET", "NT_FS4_HANDLE_SOCKET"):
        env.pop(key, None)
    manifest = root / "deps.toml"
    manifest.write_text('schema = 1\n[[packages]]\nid = "companion"\ndll = "guest_companion.dll"\n'
                        + 'sha256 = ' + json.dumps(hashlib.sha256(dll.read_bytes()).hexdigest()) + '\n'
                        + 'source = ' + json.dumps(str(dll)) + '\n')
    common = ["--app-id", "fixture", "--manifest", str(manifest)]
    subprocess.run([manager, "install", *common], env=env, check=True, timeout=30)
    subprocess.run([manager, "verify", *common], env=env, check=True, timeout=30)
    # Audit is native-only: the external import is expected to remain a
    # candidate until the PE graph resolves it at execution.
    output = subprocess.run([manager, "audit", str(exe), "--manifest", str(manifest)], env=env,
                            capture_output=True, text=True, timeout=30)
    assert output.returncode == 1, output.stderr
    result = json.loads(output.stdout)
    assert "companion" in result["candidate_recipes"], result
    drive = root / "state/nt-native-apps/fixture/nt-native-linux/C:"
    target = drive / exe.name
    shutil.copyfile(exe, target)
    subprocess.run([host, target], env=env, check=True, timeout=30)
    print("PASS NT dependency manager -> installed PE DLL -> native DLL graph fixture")
