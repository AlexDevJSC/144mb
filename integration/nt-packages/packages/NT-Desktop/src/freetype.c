/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <ft2build.h>
#include FT_FREETYPE_H
int nti_font_glyph(const char *file,uint32_t cp){FT_Library l;FT_Face f;if(FT_Init_FreeType(&l))return -1;if(FT_New_Face(l,file,0,&f)){FT_Done_FreeType(l);return -1;}int r=(int)FT_Get_Char_Index(f,cp);FT_Done_Face(f);FT_Done_FreeType(l);return r;}
