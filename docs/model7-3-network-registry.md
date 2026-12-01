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
