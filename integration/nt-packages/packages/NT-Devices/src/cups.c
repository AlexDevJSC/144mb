/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <cups/cups.h>
int nti_printer_count(void){cups_dest_t *d=NULL;int n=cupsGetDests(&d);cupsFreeDests(n,d);return n;}
