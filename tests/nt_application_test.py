#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Exercise the installed-layout launcher with an inert native runner, never a PE."""
import json
import hashlib
import struct
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

SOURCE = Path(sys.argv.pop(1)).resolve()
RUNNER = '''#!/usr/bin/env python3
import json, os, sys
print(json.dumps({"argv":sys.argv[1:],"state":os.getenv("XDG_STATE_HOME"),"config":os.getenv("XDG_CONFIG_HOME"),"performance":os.getenv("NT_HOST_PERFORMANCE"),"idle":os.getenv("NT_HOST_INHIBIT_IDLE"),"io":os.getenv("NT_HOST_IO_PRIORITY"),"provider_lock":os.getenv("NT_HOST_PROVIDER_LOCK"),"present_mode":os.getenv("NT_HOST_PRESENT_MODE"),"render_node":os.getenv("NT_HOST_GPU_RENDER_NODE"),"gpu_sync":os.getenv("NT_HOST_GPU_SYNC"),"experimental_swap":os.getenv("NT_VULKAN_EXPERIMENTAL_SWAPCHAIN")}))
sys.exit(37)
'''


class Launch(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.home = self.root / "home"
        self.home.mkdir()
        self.bin = self.root / "bin"
        self.bin.mkdir()
        self.launcher = self.bin / "ntnative-open"
        shutil.copyfile(SOURCE, self.launcher)
        self.launcher.chmod(0o755)
        self.runner = self.bin / "pe-isolated-run"
        self.make_runner(self.runner)
        self.exe = self.root / "game name.exe"
        self.exe.write_bytes(b"not executed")
        self.cfg = self.root / "profile.toml"
        self.env = {"HOME": str(self.home), "PATH": os.environ["PATH"], "LC_ALL": "C.UTF-8"}

    def make_runner(self, path):
        path.parent.mkdir(parents=True, exist_ok=True)
        path.write_text(RUNNER)
        path.chmod(0o755)

    def run_launcher(self, *args, env=None, expect=0):
        proc = subprocess.run([str(self.launcher), *map(str, args)], env=self.env if env is None else env,
                              cwd=self.root, text=True, capture_output=True, timeout=5)
        self.assertEqual(proc.returncode, expect, proc.stderr)
        return proc

    def config(self, extra="", ident="game-1"):
        self.cfg.write_text(f'[nt]\nexe = "game name.exe"\napp_id = "{ident}"\n' + extra)
        return self.cfg

    def test_direct_arguments_and_exit(self):
        result = json.loads(self.run_launcher(self.exe, "--worker", "a b", "", "$(touch bad)", expect=37).stdout)
        self.assertEqual(result["argv"], ["--", str(self.exe), "--worker", "a b", "", "$(touch bad)"])
        self.assertIsNone(result["state"])
        self.assertFalse((self.root / "bad").exists())

    def test_profile_config_and_plan(self):
        cfg = self.config('store = "gog"\nargs = ["a b", "", "--share", "foo"]\nperformance = true\ninhibit_idle = false\nio_priority = 2\n')
        p = json.loads(self.run_launcher("--plan", "--config", cfg).stdout)
        self.assertEqual(p["argument_count"], 4)
        self.assertNotIn("args", p)
        self.assertEqual(p["store"], "gog")
        self.assertFalse(Path(p["state_home"]).exists())
        r = json.loads(self.run_launcher("--config", cfg, expect=37).stdout)
        self.assertEqual(r["argv"], ["--", str(self.exe), "a b", "", "--share", "foo"])
        self.assertEqual((r["performance"], r["idle"], r["io"]), ("1", "0", "2"))
        for k in ("state", "config"):
            self.assertEqual(Path(r[k]).stat().st_mode & 0o777, 0o700)
        r2 = json.loads(self.run_launcher("--app-id", "other", self.exe, expect=37).stdout)
        self.assertNotEqual(r["state"], r2["state"])
        r3 = json.loads(self.run_launcher("--app-id", "game-1", self.exe, expect=37).stdout)
        self.assertEqual(r["state"], r3["state"])

    def test_model6_present_policy(self):
        plan=json.loads(self.run_launcher("--plan",self.exe).stdout)
        self.assertEqual(plan["present_mode"],"direct")
        self.assertFalse(plan["direct_dxgi_ready"])
        cfg=self.config('present_mode = "diagnostic-readback"\n')
        plan=json.loads(self.run_launcher("--plan","--config",cfg).stdout)
        self.assertEqual(plan["present_mode"],"diagnostic-readback")
        result=json.loads(self.run_launcher("--config",cfg,expect=37).stdout)
        self.assertEqual(result["present_mode"],"diagnostic-readback")
        for extra in ('present_mode = "auto"\n','present_mode = ""\n','present_mode = 1\n',
                      'present_mode = "direct"\nruntime = "'+"a"*40+'"\n'):
            self.run_launcher("--plan","--config",self.config(extra),expect=2)
        self.run_launcher("--plan",self.exe,env=dict(self.env,NT_HOST_PRESENT_MODE="auto"),expect=2)
        self.run_launcher("--plan",self.exe,env=dict(self.env,NT_HOST_PRESENT_MODE="diagnostic-readback",NT_FS_SERVICE="1"),expect=2)

    def test_model62_vulkan_swapchain_policy(self):
        plan=json.loads(self.run_launcher("--plan",self.exe).stdout)
        self.assertFalse(plan["vulkan_experimental_swapchain"])
        cfg=self.config("vulkan_experimental_swapchain = true\n")
        plan=json.loads(self.run_launcher("--plan","--config",cfg).stdout)
        self.assertTrue(plan["vulkan_experimental_swapchain"])
        result=json.loads(self.run_launcher("--config",cfg,expect=37).stdout)
        self.assertEqual(result["experimental_swap"],"1")
        self.run_launcher("--plan","--config",self.config('vulkan_experimental_swapchain = "true"\n'),expect=2)
        self.run_launcher("--plan",self.exe,env=dict(self.env,NT_VULKAN_EXPERIMENTAL_SWAPCHAIN="2"),expect=2)
        self.run_launcher("--plan",self.exe,env=dict(self.env,NT_VULKAN_EXPERIMENTAL_SWAPCHAIN="1",NT_FS_SERVICE="1"),expect=2)

    def test_model6_device_policy(self):
        cfg=self.config('gpu_preference = "amd"\ngpu_render_node = "renderD128"\ngpu_sync = "ntsync"\n')
        result=json.loads(self.run_launcher("--config",cfg,expect=37).stdout)
        self.assertEqual((result["render_node"],result["gpu_sync"]),("renderD128","ntsync"))
        for extra in ('gpu_render_node = "card0"\n','gpu_render_node = "../renderD128"\n',
                      'gpu_render_node = "renderD127"\n','gpu_sync = "auto"\n',
                      'gpu_render_node = "renderD128"\ngpu_preference = "cpu"\n'):
            self.run_launcher("--plan","--config",self.config(extra),expect=2)
        self.run_launcher("--plan",self.exe,env=dict(self.env,NT_HOST_GPU_RENDER_NODE="card0"),expect=2)
        self.run_launcher("--plan",self.exe,env=dict(self.env,NT_HOST_GPU_SYNC="ntsync",NT_FS_SERVICE="1"),expect=2)

    def test_provider_allowlist(self):
        cfg = self.config('dll_external_allow = ["guest_companion.dll"]\n')
        p = json.loads(self.run_launcher("--plan", "--config", cfg).stdout)
        self.assertEqual(p["dll_external_allow"], "guest_companion.dll")
        p = json.loads(self.run_launcher("--plan", "--config", self.config("dll_external_allow = []\n")).stdout)
        self.assertEqual(p["dll_external_allow"], "")
        for extra in ('dll_external_allow = ["../bad.dll"]\n',
                      'dll_external_allow = ["a.dll", "a.dll"]\n',
                      'dll_external_allow = ["A.dll"]\n',
                      'dll_external_allow = []\nruntime = "' + "a"*40 + '"\n'):
            self.run_launcher("--plan", "--config", self.config(extra), expect=2)
        self.run_launcher("--plan", self.exe, env=dict(self.env, NT_HOST_DLL_EXTERNAL_ALLOW="../bad.dll"), expect=2)
        self.run_launcher("--plan", self.exe, env=dict(self.env, NT_HOST_DLL_EXTERNAL_ALLOW="", NT_FS_SERVICE="1"), expect=2)

    def test_provider_lock(self):
        lock = "1:fixture:" + "a"*40 + ":guest_companion.dll=" + "b"*64
        cfg = self.config('provider_lock = "' + lock + '"\n')
        p = json.loads(self.run_launcher("--plan", "--config", cfg).stdout)
        self.assertEqual(p["provider_lock"], lock)
        r = json.loads(self.run_launcher("--config", cfg, expect=37).stdout)
        self.assertEqual(r["provider_lock"], lock)
        for bad in ("", lock.replace("1:", "2:", 1), lock + ",", lock.replace("guest_", "../"), lock + ",guest_companion.dll=" + "b"*64):
            self.run_launcher("--plan", self.exe, env=dict(self.env, NT_HOST_PROVIDER_LOCK=bad), expect=2)
        self.run_launcher("--plan", self.exe, env=dict(self.env, NT_HOST_PROVIDER_LOCK=lock, NT_FS_SERVICE="1"), expect=2)
        self.run_launcher("--plan", "--config", self.config('provider_lock = "' + lock + '"\nruntime = "' + "a"*40 + '"\n'), expect=2)

    def test_verify_provider_files(self):
        image=bytearray(512); image[:2]=b'MZ'; struct.pack_into('<I',image,60,64)
        image[64:68]=b'PE\0\0'; struct.pack_into('<HH',image,68,0x8664,1)
        struct.pack_into('<HHH',image,84,112,0x2002,0x20b)
        dll=self.root/'Guest.dll'; dll.write_bytes(image)
        digest=hashlib.sha256(image).hexdigest()
        cfg=self.config('provider_lock = "1:fixture:'+'a'*40+':guest.dll='+digest+'"\n')
        report=json.loads(self.run_launcher('--verify-providers','--config',cfg).stdout)
        self.assertEqual(report['files'][0]['sha256'],digest)
        self.assertFalse((self.home/'.local/state').exists())
        other=self.root/'guest.dll'; other.write_bytes(image)
        self.run_launcher('--verify-providers','--config',cfg,expect=2)
        other.unlink(); dll.write_bytes(image+b'x')
        self.run_launcher('--verify-providers','--config',cfg,expect=2)
        dll.unlink(); dll.symlink_to(self.exe)
        self.run_launcher('--verify-providers','--config',cfg,expect=2)

    def test_explicit_grants(self):
        r = json.loads(self.run_launcher("--share", "Documents=/a b", "--drive", "D=/d", "--unc", "srv/x=/u", self.exe, expect=37).stdout)
        self.assertEqual(r["argv"], ["--share", "Documents=/a b", "--drive", "D=/d", "--unc", "srv/x=/u", "--", str(self.exe)])

    def test_pin_and_offline(self):
        pin = "a" * 40
        base = self.home / ".local/share/nt-native-linux/versions"
        pinned = base / pin / "bin/pe-isolated-run"
        self.make_runner(pinned)
        self.assertEqual(self.run_launcher("--list-runtimes").stdout.strip(), pin)
        p = json.loads(self.run_launcher("--runtime", pin, "--plan", self.exe).stdout)
        self.assertEqual(p["runtime"], str(pinned))
        self.run_launcher("--runtime", "b" * 40, self.exe, expect=2)
        self.run_launcher("--runtime", pin, self.exe, env=dict(self.env, NT_FS_SERVICE="1"), expect=2)
        pinned.chmod(0o777)
        self.assertEqual(self.run_launcher("--list-runtimes").stdout, "")
        self.run_launcher("--runtime", pin, self.exe, expect=2)

    def test_invalid_and_supervised(self):
        for extra in ('args = "unsafe"\n', 'io_priority = true\n', 'io_priority = 8\n', 'performance = 1\n', 'runtime = "latest"\n', 'share = ["Documents=/"]\n', 'prefix = "/"\n'):
            self.run_launcher("--config", self.config(extra), expect=2)
        self.run_launcher("--config", self.config(ident="../bad"), expect=2)
        env = dict(self.env, NT_FS_SUPERVISED="1")
        self.run_launcher("--app-id", "game", self.exe, env=env, expect=2)
        self.run_launcher(self.exe, env=env, expect=37)
        self.cfg.write_bytes(b"x" * 65537)
        self.run_launcher("--config", self.cfg, expect=2)
        self.cfg.unlink()
        os.mkfifo(self.cfg)
        self.run_launcher("--config", self.cfg, expect=2)

    def test_profile_symlink_and_untrusted_runtime(self):
        state = self.home / ".local/state"
        state.mkdir(parents=True)
        (state / "nt-native-apps").mkdir(mode=0o700)
        (state / "nt-native-apps/game").symlink_to(self.root, target_is_directory=True)
        self.run_launcher("--app-id", "game", self.exe, expect=2)
        self.runner.unlink()
        self.runner.symlink_to("/bin/true")
        self.run_launcher(self.exe, expect=2)

    def test_catalog_and_store_alias(self):
        root = self.home / ".config/nt-native-linux/apps"
        root.mkdir(parents=True)
        profile = root / "game-1.toml"
        profile.write_text('[nt]\nexe = ' + json.dumps(str(self.exe)) + '\napp_id = "game-1"\nargs = ["--safe"]\n')
        (root / "aliases.toml").write_text('[aliases.gog]\n"Product 123" = "game-1"\n[aliases.egs]\ncatnip = "game-1"\n')
        self.assertEqual(self.run_launcher("--list-profiles").stdout.strip(), "game-1")
        x = json.loads(self.run_launcher("--profile", "game-1", expect=37).stdout)
        y = json.loads(self.run_launcher("--store", "gog", "--store-id", "Product 123", expect=37).stdout)
        self.assertEqual(x, y)
        self.run_launcher("--store", "gog", "--store-id", "unknown", expect=2)
        self.run_launcher("--store", "gog", expect=2)
        self.run_launcher("--profile", "game-1", "--config", profile, expect=2)
        profile.write_text(profile.read_text().replace('app_id = "game-1"', 'app_id = "other"'))
        self.run_launcher("--profile", "game-1", expect=2)

    def test_concurrent_profile_creation(self):
        command = [str(self.launcher), "--app-id", "parallel", str(self.exe)]
        procs = [subprocess.Popen(command, env=self.env, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True) for _ in range(8)]
        states = set()
        for proc in procs:
            out, err = proc.communicate(timeout=5)
            self.assertEqual(proc.returncode, 37, err)
            states.add(json.loads(out)["state"])
        self.assertEqual(len(states), 1)


if __name__ == "__main__":
    unittest.main()
