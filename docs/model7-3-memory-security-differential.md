# M7.3 — memory and security differential extension

Exact normal Windows Probe 1.1 source: SHA256
ab1f4f97686b90279cea679bc3a699e22ea8ffb1882c8c5f9ec0566420087a54.
Canonical sorted-key JSON lines, no final newline, FNV-1a64:
memory 29 rows = 3ae684b5eff70915; security 20 rows = 13d667b4cec5f49b.
These values were computed directly from the uploaded original and
verified against the pinned references. No hardware addresses or identity
names are included.

make check-pe-memory-differential emits and requires exact equality
of 29 original cases: reserve, commit, protect, decommit, shared view.
make report-pe-security-differential executes 20 original cases and
reports actual differences. This is intentionally a report, not a
claim of parity. The standalone guest has Default rather than Limited
token elevation type, as documented in M7.3.2. Do not fake a linked
elevated token. An absent synthetic HKLM SOFTWARE key is SKIP rather
than an invented successful read; actual write denial is measured.
The earlier check-pe-guest-security security gate remains mandatory.
No host privilege changes are introduced.

Coverage: 49 additional observation rows, potentially 250/414 including
the registry PR and existing mutant query fixture. Only actual PASS
rows count toward strict compatibility. Tests and Fedora validation
on the exact new revision are pending.
