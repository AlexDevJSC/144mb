#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Dependency tests with synthetic PE DLL, real files, inert runner and auditor double."""
import hashlib
import http.server
import json
import os
from pathlib import Path
import shutil
import subprocess
import struct
import ssl
import threading
import sys
import tempfile
import unittest
import zipfile

DEPS = Path(sys.argv.pop(1)).resolve()
OPEN = Path(sys.argv.pop(1)).resolve()


def digest(data):
    return hashlib.sha256(data).hexdigest()


class Dependencies(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        temp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(temp.cleanup)
        folder = Path(temp.name)
        source = folder / "dll.s"
        source.write_text(".text\n.globl nt_dummy\nnt_dummy:\n mov $1, %eax\n ret\n")
        subprocess.run(["as", "--64", source, "-o", folder / "dll.o"], check=True)
        subprocess.run(["objcopy", "-O", "pe-x86-64", folder / "dll.o", folder / "dll.obj"], check=True)
        subprocess.run(["ld", "-mi386pep", "--dll", "--entry=nt_dummy", folder / "dll.obj", "-o", folder / "dll.dll"], check=True)
        cls.payload = (folder / "dll.dll").read_bytes()

    def setUp(self):
        temp = tempfile.TemporaryDirectory(); self.addCleanup(temp.cleanup)
        self.root = Path(temp.name); self.home = self.root / "home"; self.home.mkdir()
        self.bin = self.root / "bin"; self.bin.mkdir()
        for path in (DEPS, OPEN):
            target = self.bin / path.name; shutil.copyfile(path, target); target.chmod(0o755)
        self.deps = self.bin / "ntnative-deps"; self.launcher = self.bin / "ntnative-open"
        self.runner = self.bin / "pe-isolated-run"
        self.runner.write_text("#!/bin/sh\nexit 37\n"); self.runner.chmod(0o755)
        self.exe = self.root / "game.exe"; self.exe.write_bytes(b"not executed")
        self.source = self.root / "source.dll"; self.source.write_bytes(self.payload)
        self.manifest = self.root / "deps.toml"; self.recipe(self.entry())
        self.env = {"HOME": str(self.home), "PATH": os.environ["PATH"], "LC_ALL": "C.UTF-8"}
        self.drive = self.home / ".local/state/nt-native-apps/demo/nt-native-linux/C:"
        self.cache = self.home / ".cache/nt-native-linux/dependencies" / digest(self.payload)

    def test_winetricks_reviewed_selection(self):
        import runpy
        api=runpy.run_path(str(self.deps))
        packages=[{"id":"base","dll":"example.dll"},
                  {"id":"dx","dll":"d3dx9_43.dll","requires":["base"]},
                  {"id":"other","dll":"d3dx11_43.dll"}]
        select=api["winetricks_selection"]
        self.assertEqual([p["id"] for p in select(packages,["d3dx9_43"])],["base","dx"])
        self.assertEqual([p["id"] for p in select(packages,["d3dx11_43"])],["other"])
        for verbs in (["d3dx9"],["vcrun2010"],["d3dx9_43","d3dx9_43"]):
            with self.assertRaises(ValueError):select(packages,verbs)

    def entry(self, name="first", dll="example.dll", extra="", source='source = "source.dll"', h=None):
        return f'[[packages]]\nid = "{name}"\ndll = "{dll}"\nsha256 = "{h or digest(self.payload)}"\n{source}\n{extra}\n'

    def recipe(self, *entries):
        self.manifest.write_text("schema = 1\n" + "\n".join(entries))

    def cmd(self, program, *args, expected=0, env=None):
        p = subprocess.run([str(program), *map(str, args)], cwd=self.root, env=env or self.env, text=True, capture_output=True, timeout=15)
        self.assertEqual(p.returncode, expected, p.stderr + p.stdout)
        return p.stdout

    def run_deps(self, action, expected=0, env=None, extra=()):
        args = [action, "--manifest", self.manifest]
        if action != "fetch": args += ["--app-id", "demo"]
        return self.cmd(self.deps, *args, *extra, expected=expected, env=env)

    def test_offline_plan_and_launch_gate(self):
        data = json.loads(self.run_deps("plan"))
        self.assertEqual(data, [{"id":"first","dll":"example.dll","installed":False,"cached":False}])
        self.assertFalse(self.drive.exists()); self.assertFalse(self.cache.exists())
        self.run_deps("verify", expected=1)
        self.cmd(self.launcher, "--app-id", "demo", "--deps", self.manifest, self.exe, expected=2)
        p = json.loads(self.cmd(self.launcher, "--plan", "--app-id", "demo", "--deps", self.manifest, self.exe))
        self.assertFalse(p["dependencies"][0]["installed"]); self.assertFalse(self.drive.exists())
        self.run_deps("install")
        self.assertEqual((self.drive / "example.dll").read_bytes(), self.payload)
        self.assertEqual(self.cache.read_bytes(), self.payload)
        self.run_deps("verify")
        self.cmd(self.launcher, "--app-id", "demo", "--deps", self.manifest, self.exe, expected=37)
        cfg = self.root / "app.toml"
        cfg.write_text('[nt]\napp_id="demo"\nexe="game.exe"\ndependencies="deps.toml"\n')
        self.cmd(self.launcher, "--config", cfg, expected=37)
        (self.drive / "example.dll").write_bytes(b"corrupt")
        self.cmd(self.launcher, "--config", cfg, expected=2)

    def test_cache_and_idempotence(self):
        self.run_deps("fetch"); self.assertFalse(self.drive.exists())
        self.source.unlink(); self.run_deps("install")
        installed = self.drive / "example.dll"; ino = installed.stat().st_ino
        self.cache.unlink(); self.run_deps("install"); self.assertEqual(installed.stat().st_ino, ino)
        self.run_deps("verify")
        installed.unlink(); self.run_deps("verify", expected=1)
        self.run_deps("install", expected=2)

    def test_graph_cycle_duplicate_and_native_override(self):
        self.recipe(self.entry("b", "b.dll", 'requires = ["a"]'), self.entry("a", "a.dll"))
        self.assertEqual([x["id"] for x in json.loads(self.run_deps("plan"))], ["a","b"])
        self.run_deps("install"); self.assertTrue((self.drive / "b.dll").exists())
        for entries in [(self.entry("a","a.dll",'requires=["b"]'),self.entry("b","b.dll",'requires=["a"]')),
                        (self.entry(extra='requires=["missing"]'),), (self.entry(), self.entry("second")),
                        (self.entry(dll="kernel32.dll"),), (self.entry(dll="dxgi.dll"),), (self.entry(dll="../evil.dll"),)]:
            self.recipe(*entries); self.run_deps("plan", expected=2)

    def test_checksum_arch_and_all_payloads_before_publish(self):
        self.recipe(self.entry(), self.entry("b","b.dll",h="0"*64))
        self.run_deps("install", expected=2); self.assertFalse((self.drive/"example.dll").exists())
        data = bytearray(self.payload); off = int.from_bytes(data[60:64], "little"); data[off+4:off+6] = b"\x4c\x01"
        self.source.write_bytes(data); self.recipe(self.entry(h=digest(data)))
        self.run_deps("install", expected=2)
        self.assertFalse((self.drive/"example.dll").exists())

    def test_zip_single_member_and_traversal(self):
        archive = self.root / "bundle.zip"
        with zipfile.ZipFile(archive, "w") as z:
            z.writestr("lib/example.dll", self.payload); z.writestr("../../escape", b"bad")
        extra = f'archive_sha256="{digest(archive.read_bytes())}"\nmember="lib/example.dll"'
        self.recipe(self.entry(extra=extra, source='source="bundle.zip"'))
        self.run_deps("install"); self.assertFalse((self.root/"escape").exists())
        self.recipe(self.entry(extra=extra.replace("lib/example.dll","../../escape"), source='source="bundle.zip"'))
        self.run_deps("plan", expected=2)

    def test_cab_member(self):
        # Microsoft CAB public format, one uncompressed folder and file.
        name = b"example.dll\0"
        file_entry = struct.pack("<IIHHHH", len(self.payload), 0, 0, 0, 0, 0x20) + name
        data_offset = 36 + 8 + len(file_entry)
        block = struct.pack("<IHH", 0, len(self.payload), len(self.payload)) + self.payload
        header = struct.pack("<4sIIIIIBBHHHHH", b"MSCF", 0, data_offset + len(block), 0, 44, 0, 3, 1, 1, 1, 0, 0, 0)
        cabinet = header + struct.pack("<IHH", data_offset, 1, 0) + file_entry + block
        (self.root / "bundle.cab").write_bytes(cabinet)
        extra = f'archive_sha256="{digest(cabinet)}"\nmember="example.dll"\narchive_format="cab"'
        self.recipe(self.entry(extra=extra, source='source="bundle.cab"'))
        self.run_deps("install")
        self.assertEqual((self.drive / "example.dll").read_bytes(), self.payload)

    def test_no_overwrite_symlink_case_and_acl(self):
        self.drive.mkdir(parents=True, mode=0o700)
        # mkdir(parents=True) creates parents 0755, which the manager must reject.
        for path in (self.drive.parent, self.drive.parent.parent, self.drive.parent.parent.parent): path.chmod(0o700)
        f = self.drive / "example.dll"; f.symlink_to(self.source)
        self.run_deps("install", expected=2); self.assertTrue(f.is_symlink()); f.unlink()
        f = self.drive / "Example.DLL"; f.write_bytes(self.payload); f.chmod(0o600)
        self.run_deps("install", expected=2); self.assertTrue(f.exists()); f.unlink()
        f = self.drive / "example.dll"; f.write_bytes(b"keep"); f.chmod(0o600)
        self.run_deps("install", expected=2); self.assertEqual(f.read_bytes(), b"keep"); f.unlink()
        os.setxattr(self.drive, "user.ntnative.security.sd", b"managed")
        self.run_deps("install", expected=2); self.assertFalse(f.exists())

    def test_supervisor_offline_and_https_policy(self):
        env = dict(self.env, NT_FS4_PE_SERVICE_SOCKET="/tmp/test.sock")
        self.run_deps("install", expected=2, env=env); self.assertFalse(self.drive.exists())
        self.recipe(self.entry(source='url="https://example.invalid/a.dll"'))
        self.run_deps("fetch", expected=2); self.assertFalse(self.cache.exists())
        self.recipe(self.entry(source='url="http://example.invalid/a.dll"'))
        self.run_deps("plan", expected=2)

    def test_https_pinned_download_and_downgrade(self):
        cert, key = self.root / "cert.pem", self.root / "key.pem"
        # This certificate is a disposable localhost test fixture, not a
        # system identity. Do not depend on distro-specific req/DN sections
        # (which may not be mounted inside the lab sandbox). Global provider
        # initialization and host crypto restrictions remain in force.
        config = self.root / "localhost-req.cnf"
        config.write_text("[req]\nprompt = no\ndistinguished_name = dn\n"
                          "[dn]\nCN = localhost\n", encoding="ascii")
        command = ["openssl", "req", "-config", str(config), "-x509", "-newkey", "rsa:2048",
                   "-nodes", "-days", "1", "-sha256", "-subj", "/CN=localhost",
                   "-addext", "subjectAltName=DNS:localhost", "-keyout", key, "-out", cert]
        result = subprocess.run(command, text=True, capture_output=True, timeout=30)
        if result.returncode:
            version = subprocess.run(["openssl", "version", "-a"], text=True,
                                     capture_output=True, timeout=10)
            # Do not publish host paths/config contents or private key material.
            diagnostic = result.stderr.replace(str(self.root), "<fixture>")
            self.fail(f"localhost RSA/SHA256 certificate generation failed ({result.returncode}): "
                      f"{diagnostic[-3000:]}\n"
                      f"OpenSSL: {version.stdout.splitlines()[0] if version.stdout else 'unknown'}")
        self.assertTrue(cert.is_file() and key.is_file())
        payload = self.payload
        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                if self.path == "/redirect":
                    self.send_response(302); self.send_header("Location", "http://localhost:1/unsafe"); self.end_headers(); return
                self.send_response(200); self.send_header("Content-Length", str(len(payload))); self.end_headers(); self.wfile.write(payload)
            def log_message(self, *_): pass
        server = http.server.ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER); context.load_cert_chain(cert, key)
        server.socket = context.wrap_socket(server.socket, server_side=True)
        thread = threading.Thread(target=server.serve_forever, daemon=True); thread.start()
        try:
            base = f"https://localhost:{server.server_port}"
            env = dict(self.env, SSL_CERT_FILE=str(cert))
            self.recipe(self.entry(source=f'url="{base}/redirect"'))
            self.run_deps("fetch", expected=2, env=env, extra=("--online",))
            self.assertFalse(self.cache.exists())
            self.recipe(self.entry(source=f'url="{base}/payload"'))
            self.run_deps("fetch", expected=2, env=self.env, extra=("--online",))
            self.assertFalse(self.cache.exists())
            # Trusted CA but mismatched server identity (DNS SAN localhost).
            self.recipe(self.entry(source=f'url="https://127.0.0.1:{server.server_port}/payload"'))
            self.run_deps("fetch", expected=2, env=env, extra=("--online",))
            self.assertFalse(self.cache.exists())
            # Trusted server, wrong artifact digest: no publication under either key.
            wrong='0'*64
            self.recipe(self.entry(source=f'url="{base}/payload"',h=wrong))
            self.run_deps("fetch", expected=2, env=env, extra=("--online",))
            self.assertFalse((self.cache.parent/wrong).exists())
            self.assertFalse(self.cache.exists())
            self.recipe(self.entry(source=f'url="{base}/payload"'))
            self.run_deps("fetch", env=env, extra=("--online",))
            self.assertEqual(self.cache.read_bytes(), self.payload)
            self.run_deps("install")  # offline from cache
        finally:
            server.shutdown(); server.server_close(); thread.join(timeout=5)

    def test_audit_recipe_suggestions(self):
        tool = self.bin / "pe-import-audit"; tool.write_text("#!/bin/sh\nprintf 'unresolved\\texample.dll\\tentry\\nunresolved\\tmscoree.dll\\t_CorExeMain\\n'\nexit 1\n"); tool.chmod(0o755)
        self.recipe(self.entry("first",extra='requires=["base"]'),self.entry("base","base.dll"))
        result = json.loads(self.cmd(self.deps,"audit",self.exe,"--manifest",self.manifest,expected=1))
        self.assertEqual(result["candidate_recipes"],["base","first"])
        self.assertEqual(result["unresolved"][1]["family"],"dotnet")
        self.assertIsNone(result["compatible"])

    def test_concurrent_install(self):
        args=[str(self.deps),"install","--manifest",str(self.manifest),"--app-id","demo"]
        workers=[subprocess.Popen(args,env=self.env,stdout=subprocess.PIPE,stderr=subprocess.PIPE) for _ in range(3)]
        for proc in workers:
            out,err=proc.communicate(timeout=15); self.assertEqual(proc.returncode,0,err)
        self.run_deps("verify")
        self.assertEqual((self.drive/"example.dll").stat().st_nlink,1)


if __name__ == "__main__": unittest.main()
