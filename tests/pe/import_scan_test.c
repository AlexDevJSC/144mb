/* SPDX-License-Identifier: MIT */
#include "imports.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum {
    PE_OFFSET = 0x80,
    OPTIONAL = PE_OFFSET + 24,
    SECTIONS = OPTIONAL + 240,
    RAW = 0x200,
    SECTION_RVA = 0x1000,
    FILE_SIZE = 0x400
};

static void check(bool condition, const char *label)
{
    if (!condition) {
        fprintf(stderr, "FAIL %s\n", label);
        exit(EXIT_FAILURE);
    }
}

static void write_u32(unsigned char *field, uint32_t value)
{
    for (size_t i = 0; i < 4; ++i)
        field[i] = (unsigned char)(value >> (8 * i));
}

static void build_image(unsigned char file[FILE_SIZE])
{
    memcpy(file, "MZ", 2);
    write_u32(file + 0x3c, PE_OFFSET);
    memcpy(file + PE_OFFSET, "PE\0\0", 4);
    write_u32(file + PE_OFFSET + 4, UINT32_C(0x00018664));
    file[PE_OFFSET + 20] = 240;
    file[OPTIONAL] = 0x0b;
    file[OPTIONAL + 1] = 2;
    write_u32(file + OPTIONAL + 56, 0x2000);
    write_u32(file + OPTIONAL + 60, RAW);
    write_u32(file + OPTIONAL + 108, 16);
    write_u32(file + OPTIONAL + 120, SECTION_RVA);
    write_u32(file + OPTIONAL + 124, 60);
    memcpy(file + SECTIONS, ".rdata", 6);
    write_u32(file + SECTIONS + 8, 0x200);
    write_u32(file + SECTIONS + 12, SECTION_RVA);
    write_u32(file + SECTIONS + 16, 0x200);
    write_u32(file + SECTIONS + 20, RAW);

    /* Two descriptors, then the zero terminator. Each descriptor has
     * a separate lookup table and address table in the same section.
     */
    unsigned char *data = file + RAW;
    write_u32(data, SECTION_RVA + 0x40);
    write_u32(data + 12, SECTION_RVA + 0x80);
    write_u32(data + 16, SECTION_RVA + 0x50);
    write_u32(data + 20, SECTION_RVA + 0x60);
    write_u32(data + 32, SECTION_RVA + 0xa0);
    write_u32(data + 36, SECTION_RVA + 0x70);
    write_u32(data + 0x40, SECTION_RVA + 0xc0);
    write_u32(data + 0x50, SECTION_RVA + 0xc0);
    data[0x60] = data[0x70] = 17;
    data[0x67] = data[0x77] = 0x80;
    memcpy(data + 0x80, "KERNEL32.dll", sizeof("KERNEL32.dll"));
    memcpy(data + 0xa0, "COMCTL32.dll", sizeof("COMCTL32.dll"));
    memcpy(data + 0xc2, "QueryPerformanceCounter", sizeof("QueryPerformanceCounter"));
}

struct imports_seen {
    size_t total;
    bool named;
    bool ordinal;
};

static void collect(const struct pe_import *import, void *context)
{
    struct imports_seen *seen = context;
    ++seen->total;
    if (import->name == NULL) {
        seen->ordinal = strcmp(import->module, "COMCTL32.dll") == 0 && import->ordinal == 17;
    } else {
        seen->named = strcmp(import->module, "KERNEL32.dll") == 0 &&
                      strcmp(import->name, "QueryPerformanceCounter") == 0;
    }
}

struct exports_seen {
    size_t total;
    bool direct, forwarded, ordinal;
};
static void collect_export(const struct pe_export *entry, void *context)
{
    struct exports_seen *seen = context;
    ++seen->total;
    if (!entry->name && entry->ordinal == 9 && !entry->forwarder) seen->ordinal = true;
    if (entry->name && !strcmp(entry->name, "Direct") && entry->ordinal == 7 &&
        !entry->forwarder) seen->direct = true;
    if (entry->name && !strcmp(entry->name, "Forward") && entry->ordinal == 10 &&
        entry->forwarder && !strcmp(entry->forwarder, "OTHER.Target")) seen->forwarded = true;
}
static void test_exports(void)
{
    unsigned char file[FILE_SIZE] = {0};
    build_image(file);
    unsigned char *data = file + RAW + 0x100;
    uint32_t rva = SECTION_RVA + 0x100;
    write_u32(file + OPTIONAL + 112, rva);
    write_u32(file + OPTIONAL + 116, 0x80);
    write_u32(data + 16, 7); /* ordinal base */
    write_u32(data + 20, 4);
    write_u32(data + 24, 2);
    write_u32(data + 28, rva + 0x28);
    write_u32(data + 32, rva + 0x38);
    write_u32(data + 36, rva + 0x40);
    write_u32(data + 0x28, SECTION_RVA + 0x190);
    /* ordinal 8 is a hole */
    write_u32(data + 0x30, SECTION_RVA + 0x194);
    write_u32(data + 0x34, rva + 0x60);
    write_u32(data + 0x38, rva + 0x48);
    write_u32(data + 0x3c, rva + 0x50);
    data[0x42] = 3;
    memcpy(data + 0x48, "Direct", sizeof("Direct"));
    memcpy(data + 0x50, "Forward", sizeof("Forward"));
    memcpy(data + 0x60, "OTHER.Target", sizeof("OTHER.Target"));
    struct exports_seen seen = {0};
    check(pe_scan_exports(file, sizeof(file), collect_export, &seen) &&
        seen.total == 5 && seen.direct && seen.forwarded && seen.ordinal,
        "named, ordinal-only, sparse and forwarded PE exports");
    data[0x42] = 1;
    check(!pe_scan_exports(file, sizeof(file), collect_export, &seen), "named ordinal hole");
    data[0x42] = 4;
    check(!pe_scan_exports(file, sizeof(file), collect_export, &seen), "name ordinal out of bounds");
    data[0x42] = 3;
    write_u32(data + 0x34, rva + 0x7f);
    data[0x7f] = 'X';
    check(!pe_scan_exports(file, sizeof(file), collect_export, &seen), "unterminated forwarder");
    write_u32(data + 0x34, 0xfffffff0);
    check(!pe_scan_exports(file, sizeof(file), collect_export, &seen), "unmapped export target");
    puts("PASS static PE export audit");
}

int main(void)
{
    unsigned char file[FILE_SIZE] = {0};
    build_image(file);
    struct imports_seen seen = {0};
    check(pe_scan_imports(file, sizeof(file), collect, &seen) &&
              seen.total == 2 && seen.named && seen.ordinal,
          "two DLLs in .rdata with a named import and ordinal 17");

    for (size_t length = 0; length < sizeof(file); ++length)
        check(!pe_scan_imports(file, length, collect, &seen), "truncated file");

    const struct {
        size_t offset;
        unsigned char value;
        const char *label;
    } bad[] = {
        {OPTIONAL + 123, 0xff, "import directory RVA out of range"},
        {RAW + 40, 1, "missing zero import descriptor"},
        {RAW + 16, 0x51, "unaligned IAT"},
        {RAW + 0x42, 1, "symbol RVA out of range"},
        {RAW + 0x62, 1, "ordinal with reserved bits"},
        {RAW + 0x58, 1, "missing IAT terminator"},
        {RAW + 0xc2, 0x1b, "invalid name byte"}
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        const unsigned char before = file[bad[i].offset];
        file[bad[i].offset] = bad[i].value;
        seen = (struct imports_seen){0};
        check(!pe_scan_imports(file, sizeof(file), collect, &seen), bad[i].label);
        file[bad[i].offset] = before;
    }
    puts("PASS AMD64 direct imports by name and ordinal and malformed import checks");
    test_exports();
    return EXIT_SUCCESS;
}
