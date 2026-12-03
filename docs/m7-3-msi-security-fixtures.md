# M7.3 — MSI fixture stability and security differential
Baseline main 14ed28955e1117895359b7526818c65fcb4bd15d.
Fedora physical report issue 239 comment 7380059884: build and
regression exit 0; application exit 2. All three MSI acceptance tests
failed in fixture setup because msibuild died with SIGSEGV in the combined
File/Media import and cabinet stream operation. Root cause inside the
distribution tool is not yet demonstrated. Separate the three transactions,
with a clean environment and stage-specific errors; do not skip the
required MSI tests, change cabinet bytes or weaken installer validation.
If Fedora still crashes in an isolated stage, investigate that tool's
version/diagnostic; a pinned real fixture generated on a working host
can decouple fixture generation from installer acceptance, but requires
independent generation and validation evidence.

Security: the previous HKLM SOFTWARE read was untested because the
private PE host's synthetic hive was empty. Seed an actual empty key
only in the disposable host with an explicit fixture option. Exercise
both read and denied write through the same guest registry runtime.
Teardown removes only the known empty directories using pinned
non-symlink parents. No system hive, real Windows data or host privilege
change. The strict comparison must still report the original elevation
difference (Windows Limited=3 versus guest Default=1). A standalone
non-elevated token does not have a linked elevated UAC token; inventing
one or returning 3 just to pass would be incorrect. The policy gate
requires exactly 19/20 PASS and that single recorded FAIL, with no SKIP.
For strict parity of all 20 against a matching account topology, obtain
a separate actual Windows Probe 1.1 reference from a standard account
without a linked administrator token. Do not edit the existing reference.
The full Windows UAC linked-token model remains future work.
