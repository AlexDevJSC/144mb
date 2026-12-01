# M7.3 — Cierre de contratos Network y Registry
Base M7.2 fusionada: 59e1e3cdbb4510c33049d263bd1a63eda7a6e29e.
## Network
WSASocket A/W, WSAConnect, WSASend/Recv/SendTo/RecvFrom y WSAPoll
reutilizan la tabla de sockets existente y sendmsg/recvmsg/poll de Linux.
Sin copia intermedia de payload ni nuevo motor. ABI WSABUF/WSAPOLLFD
Win64, límite 64 vectores y 256 pollfds. TCP/UDP y IPv4/IPv6 según
backend existente. Sólo I/O síncrona (incluye sockets no bloqueantes);
operaciones OVERLAPPED, callback, QOS y proveedores alternativos se
rechazan. WSAPoll traduce eventos y handles inválidos; POLLWRBAND no
admitido. No se afirma IOCP de sockets ni conformidad Winsock completa.
Referencia: Wine 11.0 include/winsock2.h, dlls/ws2_32/ws2_32.spec.
Prueba PE: TCP y UDP loopback reales, vectores, truncado, poll,
invalidación, EOF y rechazo async. make check-pe-winsock2. CI pendiente.

## Registry
RegGetValue A/W, RegSetKeyValue A/W, RegDeleteKeyValue A/W use the
same W/A access gates and persistent hive. Typed reads take one guarded
snapshot, apply type/size restrictions, RRF_ZEROONFAILURE, and expand
REG_EXPAND_SZ using the existing guest environment (not host getenv).
Unknown variables remain literal, expansion bounded to 65537 UTF-16
units. WOW64 view requests explicitly refused; HKLM still read-only.
Wine 11.0 dlls/kernelbase/registry.c and include/winreg.h reference.
Native test verifies A/W, expansion, noexpand, sizing, zeroing, masks,
binary size restrictions, delete and access denials.
No claim of transactions, key deletion, notifications or remote FS4.

Additional acceptance: real PE imports for registry value helpers, and
Winsock nonblocking WSAEWOULDBLOCK plus mixed/all-invalid WSAPoll.
Windows expectations checked against Wine 11.0 dlls/ws2_32/tests/sock.c
(test_WSAPoll). Invalid descriptors are marked but not counted as ready;
all invalid returns WSAENOTSOCK. No full differential claim.

CI 46665011037: native registry regression and Winsock2 PE passed.
Registry PE returned successfully from its assertions but host cleanup
failed (empty directories remained). The fixture removes only its own
created directories before exit; no change to registry semantics or to
host verification. New HEAD requires CI.
