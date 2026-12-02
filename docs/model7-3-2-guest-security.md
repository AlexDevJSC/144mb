# M7.3.2 — Guest security: first process-local token and DACL contracts

Base: M7.3.1 PR #242, commit 98235115ac2c7dd14d2bb2247b4cd2effc46f109.
This is a stacked change, not a merge into main. The observed data comes
from NT-Windows-Probe 1.1, Windows build 26300 AMD64, both token contexts.
The two actual log headers report elevation type Limited=3 and Full=2;
integrity RID 8192 and 12288. The nine AccessCheck outcomes match exactly
across the contexts. AccessCheck returns success even for denied access,
with granted mask zero. The normal token has SeChangeNotifyPrivilege
attributes 3; elevated has four additional present privileges.

## Scope of the implementation
- A process-local, immutable guest token table, with a unique, monotonic
  handle namespace, locked allocation/snapshot/close, and 128 live entries.
  OpenProcessToken validates the self-process and supports QUERY/DUPLICATE
  only; DuplicateToken produces a separate query-only impersonation token
  at identification/impersonation level. No cross-process token open,
  impersonation of a thread, inheritance, or general DuplicateHandle.
- GetTokenInformation supports User, Groups, Privileges, Type,
  ImpersonationLevel, ElevationType, Elevation and IntegrityLevel.
  User/group/Everyone derive from the existing nt_acl_unix_token_init
  using process effective UID/GID, not guest-supplied identity. The
  standalone guest has medium integrity and elevation Default=1 (not
  Limited=3: no linked elevated token exists), even if Linux UID is 0.
  It reports a SeChangeNotifyPrivilege compatibility marker but never
  uses it to bypass Linux traversal, the FS4 service, or registry checks.
  This is a guest identity model, not a Windows domain/UAC implementation.
- LookupPrivilegeValue A/W resolves the eight observed names (local only).
  Resolving a LUID does not mean the privilege exists in the token.
  No privilege mutation or enablement API.
- AccessCheck uses the existing nt_acl_access_check_mapped engine; only
  self-relative, bounded revision-1 descriptors with owner/group, supported
  DACL ACEs, query-capable impersonation token and low concrete desired
  masks. Safe read snapshot through process_vm_readv; malformed/unreadable
  descriptors are rejected. Generic desired masks, MAXIMUM_ALLOWED,
  standard owner/SACL rights, and unsupported ACEs fail explicitly.
  The supplied privilege set is empty: no privilege-derived grant.
- SDDL constructor W supports O: then G: then D:, SY/WD/BA aliases,
  ordered allow/deny ACEs with hexadecimal rights and no flags, plus empty
  DACL. Returns LocalAlloc memory released by LocalFree. Not a general
  SDDL parser; no owner/group change or persistence is performed.
- advapi32 exports seven APIs. CloseHandle/NtClose and process handle
  count include tokens; GetHandleInformation reports noninheritable,
  unsupported handle operations fail rather than fabricating success.
- FS4 authenticated peer authorization, ACL persistence and HKLM
  read-only policy are unchanged. The elevated HKLM opening observation
  is not implemented by bypassing existing access gates. A future host
  policy must explicitly authorize virtual elevation, without Linux root.

## Validation
make check-pe-guest-security runs a genuine PE import fixture, included
in the CI gate alongside registry and Winsock. It asserts the normal
profile (with the stated elevation-type difference), privilege lookup
and absence, 3x3 ACL decisions from the two logs, denial via read-only
token, buffer sizing, wrong token type, malformed SDDL, close and count.
CI on the exact new commit and Fedora remain required; no passing result
is asserted merely because the fixture exists.

## Follow-on work
Trusted virtual elevated profile and linked tokens; precise privilege
adjustment; real token inheritance/impersonation and handle rights;
integrity policy and full security descriptor/SDDL semantics; integration
with registry security and storage broker using authenticated policy.
Until then M7.3.2 is a functional subset, not complete Windows security.
