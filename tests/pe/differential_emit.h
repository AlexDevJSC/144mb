/* SPDX-License-Identifier: MIT */
/* Shared freestanding observation encoder, not a Windows implementation. */
#ifndef NTNATIVE_DIFF_EMIT_H
#define NTNATIVE_DIFF_EMIT_H
#include <windows.h>
#include <stdint.h>
static char diff_line[1024];
static unsigned diff_used,diff_cases,diff_observed,diff_errors,diff_skips;
static int diff_failed;
static inline void diff_char(char c)
{
    if(diff_used==sizeof(diff_line))diff_failed=1;
    else diff_line[diff_used++]=c;
}
static inline void diff_text(const char *s){while(*s)diff_char(*s++);}
static inline void diff_number(uint64_t value)
{
    char digits[20];unsigned i=0;
    do{digits[i++]=(char)('0'+value%10);value/=10;}while(value);
    while(i)diff_char(digits[--i]);
}
static inline void diff_field(const char *name,uint64_t value)
{
    diff_text(",\"");diff_text(name);diff_text("\":");diff_number(value);
}
/* All strings are fixed ASCII literals in the controlled fixtures. */
static inline void diff_string(const char *name,const char *value)
{
    diff_text(",\"");diff_text(name);diff_text("\":\"");diff_text(value);diff_char('"');
}
static inline void diff_emit(void)
{
    diff_char('\n');DWORD n=0;
    if(diff_failed||!WriteFile(GetStdHandle(STD_OUTPUT_HANDLE),diff_line,diff_used,&n,NULL)||n!=diff_used)diff_failed=1;
    diff_used=0;
}
static inline void diff_header(void)
{
    diff_text("{\"kind\":\"header\",\"schema\":2,\"tool\":\"NT-Native-Differential\","
              "\"reference_version\":\"1.1\",\"architecture\":\"AMD64\","
              "\"reference_windows_build\":26300,\"reference_token_elevated\":0}");
    diff_emit();
}
static inline void diff_begin(const char *id,unsigned occurrence,const char *status)
{
    diff_text("{\"kind\":\"case\",\"id\":\"");diff_text(id);diff_char('"');
    diff_string("status",status);diff_field("occurrence",occurrence);
    if(status[0]=='O')++diff_observed;
    else if(status[0]=='E')++diff_errors;
    else ++diff_skips;
    ++diff_cases;
}
static inline void diff_end(void){diff_char('}');diff_emit();}
static inline void diff_problem(const char *id,unsigned occurrence,const char *status,DWORD error)
{
    diff_begin(id,occurrence,status);diff_field("prerequisite_error",error);diff_end();
}
static inline int diff_finish(unsigned expected)
{
    diff_text("{\"kind\":\"summary\"");diff_field("cases",diff_cases);
    diff_field("observed",diff_observed);diff_field("errors",diff_errors);
    diff_field("skips",diff_skips);diff_field("missing",0);diff_end();
    return diff_failed||diff_cases!=expected?1:0;
}
#endif
