/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_PE_IMPORTS_H
#define NTNATIVE_PE_IMPORTS_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

struct pe_import {
    const char *module;
    const char *name; /* NULL for an import by ordinal. */
    uint16_t ordinal;
};

typedef void (*pe_import_visitor)(const struct pe_import *, void *);

/* Walk direct PE32+ AMD64 imports without mapping any guest code for
 * execution. The strings borrow the input. Discard partial results if
 * the scan reports a malformed file.
 */
bool pe_scan_imports(const unsigned char *file, size_t length,
                     pe_import_visitor visit, void *context);

/* Enumerate the file-backed export table without loading a DLL.
 * Each nonempty ordinal is emitted once, followed by its named aliases.
 * Forwarders are distinguished from direct code/data RVAs.
 * Discard partial results on false, as for pe_scan_imports. */
struct pe_export {
    uint32_t ordinal;
    const char *name;
    const char *forwarder;
};
typedef void (*pe_export_visitor)(const struct pe_export *, void *);
bool pe_scan_exports(const unsigned char *file, size_t length,
                     pe_export_visitor visit, void *context);

#endif
