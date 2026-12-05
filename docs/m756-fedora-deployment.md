# M7.5.6 — deployment and physical Fedora acceptance

Base: main be023f86afce8f4ff0606337eb651ec9f3aaa9fe.
Issue #239 comment 7428635716 proves that Lab 1.0 downloaded this commit,
compiled it and ran the full profile; audio-input still failed on wheel
conversion. A source build and a system-wide RPM installation are different.

## Existing agent boundary

The original instalar-ntnative-lab.sh installs an agent outside the repo.
It fetches a SHA, extracts git archive, and runs each make profile inside
Bubblewrap with read-only /usr, isolated network and HOME=/home/lab.
It does not install RPMs or update its own root-side dependencies.
No source download from inside this boundary is possible. No change to
the agent, host permissions, networking, credentials or system SDL is
authorized by a repository update.

## Provider integration

- M7.5.5 RPM ships the corrected Zlib sdl2-compat at
  /usr/lib64/ntnative/sdl25/libSDL2-2.0.so.0.
- Existing Lab 1.0 make profiles reuse that provider when the RPM is installed
  on the host. The private library is visible under the existing /usr mount.
  The desktop gate identifies Fedora from /usr/lib/os-release in Lab 1.0,
  checks provider resolution in all diagnostic binaries, and keeps all seven
  original cases. Without the host RPM, the offline lab reports BLOCKED;
  this is not an automatic installation of the RPM by the QA agent.
- The ordinary source installer prepares the same pinned upstream source
  and exact M7.5.5 patch, caches its digest and retains the upstream license.
  It builds and tests the private provider before installing a version.
  ELF DT_NEEDED contains literal $ORIGIN/../lib/nt-native-linux/sdl25/
  libSDL2-2.0.so.0 (single uninterrupted path in the binary). A missing
  private provider does not fall back to the system provider.
- The per-user runner preserves that relative directory layout in the
  sandbox by binding only the private file and executable read-only.
  Child launch uses the same worker path. The launcher checks SDL_GetVersion
  resolution and logs NTSDL25 worker-provider before guest execution.
  No arbitrary host library search paths are forwarded. The RPM path is
  reused by source-built lab workers only if already loaded in their parent.
- RPM CI builds PE fixtures in an independent directory, because rpmbuild
  removes its BUILD directory after successful packaging.

## Acceptance

1. Original sdl2-compat and patched comparison in M754 (unchanged assertions).
2. Verify RPM installation, provider path, unchanged system SDL and actual
   PE worker provider; a sandbox skip is explicitly BLOCKED.
3. Install the same SHA twice as an ordinary Fedora user, check the installed
   provider and execute isolated parent/child fixtures with it.
4. Only after an independently validated host RPM has been provisioned,
   run Lab 1.0 full on this SHA. Require evidence of private provider
   resolution and no mandatory omissions. If no host RPM is available,
   an offline Lab BLOCKED is an honest infrastructure limitation.
5. GPU/audio hardware and NTSYNC/FUSE capability tests still require separate
   physical evidence; synthetic CPU/dummy/offscreen does not establish parity.

Local synthetic ELF experiment (Linux x86_64, GCC): a shared object with
literal $ORIGIN DT_NEEDED was loaded correctly, relocated correctly, and
failed closed when missing despite a different library search path (3/3).
This is a test of the loader contract, not the real SDL library or sandbox.
Actual Fedora CI and hardware tests are pending on the candidate SHA.

Upstream source and licenses: same e4df8a55f20da762290a78c2bbe8f8d89d01486a
and patch as docs/m754-fedora-sdl25.md. No upstream source copied into MIT
modules, no new kernel changes, no relaxed assertions.
