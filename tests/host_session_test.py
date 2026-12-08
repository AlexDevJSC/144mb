#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise real fork/pidfd lifetime; simulate only external bus replies."""
import os
import pathlib
import subprocess
import sys
import tempfile
import time

binary, library = map(lambda p: str(pathlib.Path(p).resolve()), sys.argv[1:])
subprocess.run([binary], check=True)
if os.geteuid() == 0:
    if os.environ.get("NT_REQUIRE_HOST_LEASE") == "1":
        sys.exit("FAIL required host lease lifecycle: nonroot identity required")
    print('SKIP host lease lifecycle: run as unprivileged user (root intentionally rejected)')
    sys.exit(0)

def check(mode, options, expected, acquired, killed=False):
    with tempfile.TemporaryDirectory() as d:
        log = pathlib.Path(d) / 'events'
        env = dict(os.environ, LD_LIBRARY_PATH=library, NT_TEST_BUS_MODE=mode, NT_TEST_BUS_LOG=str(log))
        p = subprocess.Popen([binary, *options], env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE, text=True)
        try:
            assert p.stdout.readline().strip() == f'MASK {expected}', (mode, expected)
            if acquired:
                current = log.read_text()
                for name in acquired:
                    assert f'HOLD_{name}' in current and f'RELEASE_{name}' not in current
            if killed:
                p.kill()
            else:
                p.stdin.close()
            p.wait(timeout=10)
            if acquired:
                deadline = time.monotonic() + 4
                while time.monotonic() < deadline:
                    current = log.read_text()
                    if all(f'RELEASE_{name}' in current and f'CLOSE_{name}' in current for name in acquired):
                        break
                    time.sleep(.025)
                else:
                    raise AssertionError(current)
            elif mode == 'fail':
                assert 'HOLD_' not in log.read_text()
            elif mode == 'ok':
                assert not log.exists()
        finally:
            if p.poll() is None:
                p.kill(); p.wait()
            if not p.stdin.closed: p.stdin.close()
            p.stdout.close()

check('ok', ('0', '0'), 0, [])
check('ok', ('1', '1', 'exec'), 3, ['POWER', 'IDLE'])
check('legacy', ('1', '0'), 1, ['POWER'], killed=True)
check('ok', ('0', '1'), 2, ['IDLE'], killed=True)
check('fail', ('1', '1'), 0, [])
check('slow', ('1', '0'), -1, [])
print('PASS host lease parser, real pidfd/fork lifecycle, descriptor isolation, simulated D-Bus acquire/release, fallback, denial and timeout')
