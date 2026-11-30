/* SPDX-License-Identifier: MIT */
/* Real runtime readback of provisioned hive; never executes a third-party PE. */
#include "ntnative/runtime.h"
#include "registry.h"
#include <stdio.h>
#include <string.h>
#include <uchar.h>

int main(int argc, char **argv)
{
    if (argc != 2 || !nt_runtime_set_file_root(argv[1])) return 2;
    uintptr_t key=0;
    uint32_t type=0, size=0;
    unsigned char data[32]={0};
    const char16_t expected[]=u"hola";
    if (nt_RegOpenKeyExW(0x80000001u,u"Software\\Demo",0,1,&key)!=0) return 3;
    if (nt_RegQueryValueExW(key,u"Text",NULL,&type,NULL,&size)!=0 || type!=1 || size!=sizeof(expected)) return 4;
    size=sizeof(data);
    if (nt_RegQueryValueExW(key,u"Text",NULL,&type,data,&size)!=0 || type!=1 || size!=sizeof(expected) || memcmp(data,expected,size)!=0) return 5;
    if (nt_RegCloseKey(key)!=0 || nt_RegOpenKeyExW(0x80000002u,u"Software",0,1,&key)!=0) return 6;
    size=sizeof(data);
    if (nt_RegQueryValueExW(key,u"Number",NULL,&type,data,&size)!=0 || type!=4 || size!=4 || memcmp(data,"\xff\xff\xff\xff",4)!=0) return 7;
    if (nt_RegCloseKey(key)!=0) return 8;
    size=sizeof(data);
    if (nt_RegQueryValueExW(0x80000001u,NULL,NULL,&type,data,&size)!=0 || type!=3 || size!=3 || memcmp(data,"\x00\xaa\xff",3)!=0) return 9;
    if (!nt_runtime_set_file_root(NULL)) return 10;
    puts("PASS actual NT registry provision readback");
    return 0;
}
