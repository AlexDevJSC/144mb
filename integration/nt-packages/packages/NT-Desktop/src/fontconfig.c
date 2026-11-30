/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <fontconfig/fontconfig.h>
#include <string.h>
int nti_font_match(const char *family,char *out,size_t cap){FcPattern *p=FcPatternCreate();if(!p)return -1;FcPatternAddString(p,FC_FAMILY,(const FcChar8 *)family);FcConfigSubstitute(NULL,p,FcMatchPattern);FcDefaultSubstitute(p);FcResult r;FcPattern *m=FcFontMatch(NULL,p,&r);FcPatternDestroy(p);if(!m)return -1;FcChar8 *s;int ok=-1;if(FcPatternGetString(m,FC_FILE,0,&s)==FcResultMatch&&strlen((char *)s)<cap){strcpy(out,(char *)s);ok=0;}FcPatternDestroy(m);return ok;}
