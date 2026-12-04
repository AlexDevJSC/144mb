# M7.4.1 — external msibuild empty-stream investigation

Physical lab 7392916945: msibuild SIGSEGV on first import; standalone
reader and native engines PASS. Fedora uses libgsf 1.14.60. The tag
LIBGSF_1_14_60 in GNOME/libgsf gsf/gsf-infile-msole.c (lines 936–956)
allocates child->stream.buf_size bytes for a small-block child and
reports NULL as insufficient memory, including size zero. GLib
g_try_malloc(0) deliberately returns NULL. GNOME/msitools tools/msibuild.c
open_database commits the initially empty database before importing IDT.
This gives a specific causal hypothesis; physical reproduction required.

Angles:
1. Direct GSF child access to a valid synthetic CFB with one zero-length
   stream and one 1-byte stream (child process, real libgsf).
2. Original CLI creation, each of three variants, fresh paths; on failure
   independently inspect CFB directory stream sizes even when libgsf fails.
3. Seed a database with a nonempty placeholder File row. Run real
   /usr/bin/msibuild to replace it, import all other tables and add CAB.
   Validate actual table set, primary keys, exact rows and cabinet against
   authored inputs using real msiinfo. The seed contains no final payload.
4. Ubuntu and Fedora 45 CI; headless physical lab keeps both original
   failure and recovered-path result. No installation of modified system
   libraries, no LD_PRELOAD, no privilege or sandbox change.

The source-level candidate upstream fix is to handle a zero-size small
stream as a successful empty child, before attempting allocation, while
preserving bounds/chain validation. This is not a deployed upstream fix.
If the direct probe does not reproduce or the seed fails, investigate
other causes; never report native writer PASS as external msibuild PASS.
Run make check-msibuild-recovery. The required MSI gate now separately
requires the external seeded case; raw diagnostic remains visible.

Sources:
https://github.com/GNOME/libgsf/blob/LIBGSF_1_14_60/gsf/gsf-infile-msole.c
https://github.com/GNOME/glib/blob/main/glib/gmem.c
https://github.com/GNOME/msitools/blob/master/tools/msibuild.c
