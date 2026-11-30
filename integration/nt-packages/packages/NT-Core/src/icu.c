/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <unicode/ustring.h>
int nti_utf16_to_utf8(const uint16_t *s,int n,char *d,int c,int *w){UErrorCode e=U_ZERO_ERROR;u_strToUTF8(d,c,w,(const UChar *)s,n,&e);return (int)e;}
