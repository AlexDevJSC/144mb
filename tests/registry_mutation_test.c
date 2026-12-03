/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntnative/runtime.h"
#include "registry.h"
#include "winbase.h"
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <uchar.h>
#include <unistd.h>

int main(void)
{
    char root[]="/tmp/nt-registry-write-XXXXXX";
    assert(mkdtemp(root));
    assert(nt_runtime_set_file_root(root));
    const uintptr_t hkcu=0x80000001u,hklm=0x80000002u;
    uintptr_t key=0,read_only=0,child=0; uint32_t disp=0;
    assert(nt_RegCreateKeyExW(hklm,u"Software",0,NULL,0,3,NULL,&key,&disp)==5);
    assert(nt_RegCreateKeyExW(hkcu,u"..\\Escape",0,NULL,0,3,NULL,&key,&disp)==123);
    assert(nt_RegCreateKeyExW(hkcu,u"Software\\Demo",0,NULL,0,15,NULL,&key,&disp)==0 && disp==1);
    assert(nt_RegCreateKeyExW(key,u"Child",0,NULL,0,1,NULL,&child,&disp)==0 && disp==1);
    assert(nt_RegCloseKey(child)==0);
    uint32_t v=42,type=0,size=4,out=0;
    assert(nt_RegSetValueExW(key,u"Number",0,4,(const unsigned char*)&v,4)==0);
    assert(nt_RegQueryValueExW(key,u"Number",NULL,&type,(unsigned char*)&out,&size)==0 && type==4 && size==4 && out==42);
    v=99;
    assert(nt_RegSetValueExW(key,u"Number",0,4,(const unsigned char*)&v,4)==0);
    assert(nt_RegSetValueExW(key,u"Number",0,3,(const unsigned char*)&v,4)==50);
    const char16_t greeting[]=u"hola";
    assert(nt_RegSetValueExW(key,NULL,0,1,(const unsigned char*)greeting,sizeof(greeting))==0);
    assert(nt_RegOpenKeyExW(hkcu,u"Software\\Demo",0,1,&read_only)==0);
    assert(nt_RegSetValueExW(read_only,u"Number",0,4,(const unsigned char*)&v,4)==5);
    assert(nt_RegDeleteValueW(read_only,u"Number")==5);
    assert(nt_RegCloseKey(read_only)==0);
    uint16_t name[32];uint32_t count=32;
    assert(nt_RegEnumKeyExW(key,0,name,&count,NULL,NULL,NULL,NULL)==0 && count==5 && !memcmp(name,u"Child",12));
    count=32;assert(nt_RegEnumKeyExW(key,1,name,&count,NULL,NULL,NULL,NULL)==259);
    unsigned seen=0;
    for(uint32_t i=0;i<2;++i) {
        count=32;size=0;
        assert(nt_RegEnumValueW(key,i,name,&count,NULL,&type,NULL,&size)==0);
        if(type==4 && count==6 && size==4) seen|=1;
        if(type==1 && count==0 && size==sizeof(greeting)) seen|=2;
    }
    assert(seen==3);
    count=32;assert(nt_RegEnumValueW(key,2,name,&count,NULL,NULL,NULL,NULL)==259);
    /* The ANSI and Unicode entry points must share handles and on-disk
     * values, including CP1252 bytes and size-query/MORE_DATA semantics. */
    uintptr_t ansi=0;
    assert(nt_RegOpenKeyExA(hkcu,"Software\\Demo",0,15,&ansi)==0);
    const unsigned char latin[]={ 'c','a','f',0xe9,0 };
    assert(nt_RegSetValueExA(ansi,"Caf\xe9",0,1,latin,sizeof(latin))==0);
    uint16_t wtext[16]; size=sizeof(wtext);
    assert(nt_RegQueryValueExW(key,u"Caf\u00e9",NULL,&type,(unsigned char*)wtext,&size)==0 &&
           type==1 && size==10 && !memcmp(wtext,u"caf\u00e9",10));
    size=0;
    assert(nt_RegQueryValueExA(key,"Caf\xe9",NULL,&type,NULL,&size)==0 && type==1 && size==5);
    unsigned char ansi_data[16]={0x77};
    size=4;
    assert(nt_RegQueryValueExA(ansi,"Caf\xe9",NULL,&type,ansi_data,&size)==234 &&
           size==5 && ansi_data[0]==0x77);
    size=sizeof(ansi_data);
    assert(nt_RegQueryValueExA(key,"Caf\xe9",NULL,&type,ansi_data,&size)==0 &&
           size==5 && !memcmp(ansi_data,latin,5));
    /* Probe 1.1: missing final NUL in REG_SZ is accepted, canonicalized. */
    assert(nt_RegSetValueExA(ansi,"Bad",0,1,latin,4)==0);
    size=sizeof(ansi_data);
    assert(nt_RegQueryValueExA(ansi,"Bad",NULL,&type,ansi_data,&size)==0 &&
           size==5 && !memcmp(ansi_data,latin,5));
    assert(nt_RegDeleteValueA(ansi,"Bad")==0);
    assert(nt_RegCreateKeyExA(hklm,"Denied",0,NULL,0,3,NULL,&child,&disp)==5);
    assert(nt_RegCreateKeyExA(ansi,"Ansi",0,NULL,0,1,NULL,&child,&disp)==0 && disp==1);
    assert(nt_RegSetValueExA(child,"X",0,4,(const unsigned char*)&v,4)==5);
    assert(nt_RegCloseKey(child)==0);
    char aname[32]; unsigned found=0;
    for(uint32_t i=0;i<2;++i) {
        count=sizeof(aname);
        assert(nt_RegEnumKeyExA(ansi,i,aname,&count,NULL,NULL,NULL,NULL)==0);
        if(!strcmp(aname,"Ansi")) found|=1;
        if(!strcmp(aname,"Child")) found|=2;
    }
    assert(found==3);
    found=0;
    for(uint32_t i=0;i<3;++i) {
        count=sizeof(aname);size=sizeof(ansi_data);
        assert(nt_RegEnumValueA(ansi,i,aname,&count,NULL,&type,ansi_data,&size)==0);
        if(!strcmp(aname,"Caf\xe9")) {
            assert(type==1 && size==5 && !memcmp(ansi_data,latin,5)); found|=1;
        }
    }
    assert(found==1);
    assert(nt_RegDeleteValueA(ansi,"Caf\xe9")==0);
    assert(nt_RegQueryValueExW(key,u"Caf\u00e9",NULL,NULL,NULL,NULL)==2);
    uint64_t q=UINT64_C(0xfedcba9876543210),qout=0;
    assert(nt_RegSetValueExW(key,u"Qword",0,11,(const unsigned char*)&q,7)==87);
    assert(nt_RegSetValueExW(key,u"Qword",0,11,(const unsigned char*)&q,8)==0);
    size=8;
    assert(nt_RegQueryValueExA(ansi,"Qword",NULL,&type,(unsigned char*)&qout,&size)==0 && type==11 && size==8 && q==qout);
    const unsigned char expand[]="%TEMP%";
    assert(nt_RegSetValueExA(ansi,"Expand",0,2,expand,sizeof(expand))==0);
    size=sizeof(wtext);
    assert(nt_RegQueryValueExW(key,u"Expand",NULL,&type,(unsigned char*)wtext,&size)==0 && type==2 && size==14 && !memcmp(wtext,u"%TEMP%",14));
    const unsigned char multia[]={'a',0,'b',0,0};
    const uint16_t multiw[]={'a',0,'b',0,0};
    assert(nt_RegSetValueExA(ansi,"Multi",0,7,multia,sizeof(multia))==0);
    size=sizeof(wtext);
    assert(nt_RegQueryValueExW(key,u"Multi",NULL,&type,(unsigned char*)wtext,&size)==0 &&
           type==7 && size==sizeof(multiw) && !memcmp(wtext,multiw,size));
    size=sizeof(ansi_data);
    assert(nt_RegQueryValueExA(ansi,"Multi",NULL,&type,ansi_data,&size)==0 &&
           type==7 && size==sizeof(multia) && !memcmp(ansi_data,multia,size));
    assert(nt_RegSetValueExA(ansi,"BadMulti",0,7,multia,sizeof(multia)-1)==87);
    const unsigned char big[]={0xde,0xad,0xbe,0xef};
    assert(nt_RegSetValueExW(key,u"Big",0,5,big,sizeof(big))==0);
    size=sizeof(ansi_data);
    assert(nt_RegQueryValueExA(ansi,"Big",NULL,&type,ansi_data,&size)==0 &&
           type==5 && size==4 && !memcmp(ansi_data,big,4));
    assert(nt_RegSetValueExW(key,u"None",0,0,NULL,0)==0);
    size=10; type=99;
    assert(nt_RegQueryValueExW(key,u"None",NULL,&type,NULL,&size)==0 && type==0 && size==0);
    assert(nt_RegSetValueExW(key,u"None",0,0,big,4)==0);
    size=sizeof(ansi_data);
    assert(nt_RegQueryValueExA(ansi,"None",NULL,&type,ansi_data,&size)==0 &&
           type==0 && size==4 && !memcmp(ansi_data,big,4));
    assert(nt_RegDeleteValueA(ansi,"None")==0);
    assert(nt_RegQueryValueExA(ansi,"None",NULL,NULL,NULL,NULL)==2);
    /* Value-level helpers reuse the same persistent hive and access checks. */
    assert(nt_SetEnvironmentVariableW(u"M73_TEST",u"expanded"));
    assert(nt_RegSetKeyValueW(key,u"Child",u"Env",2,u"%M73_TEST%/%M73_UNKNOWN%",sizeof(u"%M73_TEST%/%M73_UNKNOWN%"))==0);
    uint16_t expanded[64];size=sizeof(expanded);
    assert(nt_RegGetValueW(key,u"Child",u"Env",2,&type,expanded,&size)==0&&type==1&&
           size==sizeof(u"expanded/%M73_UNKNOWN%")&&!memcmp(expanded,u"expanded/%M73_UNKNOWN%",size));
    size=0;assert(nt_RegGetValueA(key,"Child","Env",0xffff,&type,NULL,&size)==0&&type==1&&size==sizeof("expanded/%M73_UNKNOWN%"));
    size=sizeof(expanded);
    assert(nt_RegGetValueW(key,u"Child",u"Env",0x10000004,&type,expanded,&size)==0&&type==2&&
           size==sizeof(u"%M73_TEST%/%M73_UNKNOWN%"));
    memset(expanded,0x55,sizeof(expanded));size=4;
    assert(nt_RegGetValueW(key,u"Child",u"Env",0x20000002,&type,expanded,&size)==234&&
           size==sizeof(u"expanded/%M73_UNKNOWN%")&&expanded[0]==0&&expanded[1]==0&&expanded[2]==0x5555);
    /* Differential contracts: NT-Windows-Probe 1.0, build 26300.
     * QueryValueEx preserves the whole buffer on ERROR_MORE_DATA and
     * only writes the actual DWORD on success. */
    uint32_t probe_value=42;
    assert(nt_RegSetKeyValueW(key,u"Child",u"ProbeNumber",4,&probe_value,4)==0);
    uintptr_t probe_key=0;
    assert(nt_RegOpenKeyExW(key,u"Child",0,1,&probe_key)==0);
    size=0;type=0;
    assert(nt_RegQueryValueExW(probe_key,u"ProbeNumber",NULL,&type,NULL,&size)==0&&type==4&&size==4);
    for(uint32_t cap=0;cap<=8;++cap){
        unsigned char probe[9];memset(probe,0xa5,sizeof(probe));
        size=cap;type=0;
        assert(nt_RegQueryValueExW(probe_key,u"ProbeNumber",NULL,&type,probe,&size)==(cap<4?234:0));
        assert(type==4&&size==4);
        for(unsigned j=0;j<sizeof(probe);++j)
            assert(probe[j]==(cap>=4&&j<4?(j==0?42:0):0xa5));
    }
    assert(nt_RegCloseKey(probe_key)==0);
    const uint32_t probe_masks[]={16,2,0x20000002,0xffff};
    for(unsigned i=0;i<4;++i){
        uint32_t probe[2]={0xa5a5a5a5,0xa5a5a5a5};size=4;type=0;
        int32_t expected=(i==1||i==2)?1630:0;
        assert(nt_RegGetValueW(key,u"Child",u"ProbeNumber",probe_masks[i],&type,probe,&size)==expected);
        assert(type==4&&size==4&&probe[0]==(i==2?0:42)&&probe[1]==0xa5a5a5a5);
        probe[0]=0xa5a5a5a5;size=4;type=0;
        assert(nt_RegGetValueA(key,"Child","ProbeNumber",probe_masks[i],&type,probe,&size)==expected);
        assert(type==4&&size==4&&probe[0]==(i==2?0:42)&&probe[1]==0xa5a5a5a5);
    }
    assert(nt_RegDeleteKeyValueW(key,u"Child",u"ProbeNumber")==0);
    /* Exact probe 1.1 plain REG_SZ cases, both APIs and encodings. */
    const uint16_t probe_w[]=u"NTProbe";
    const char probe_a[]="NTProbe";
    for(unsigned a=0;a<2;++a)for(unsigned term=0;term<2;++term){
        uint32_t len=a?sizeof(probe_a):sizeof(probe_w);
        uint32_t unit=a?1:2;
        const void *payload=a?(const void *)probe_a:(const void *)probe_w;
        assert((a?nt_RegSetValueExA(key,"ProbeString",0,1,payload,len-(term?0:unit)):
                  nt_RegSetValueExW(key,u"ProbeString",0,1,payload,len-(term?0:unit)))==0);
        for(unsigned get=0;get<2;++get){
            size=0;type=0;
            int32_t rc=get?(a?nt_RegGetValueA(key,NULL,"ProbeString",2,&type,NULL,&size):
                             nt_RegGetValueW(key,NULL,u"ProbeString",2,&type,NULL,&size)):
                            (a?nt_RegQueryValueExA(key,"ProbeString",NULL,&type,NULL,&size):
                             nt_RegQueryValueExW(key,u"ProbeString",NULL,&type,NULL,&size));
            assert(rc==0&&type==1&&size==len+(get?unit:0));
            for(uint32_t cap=0;cap<=(a?10u:20u);++cap){
                unsigned char buf[32];memset(buf,0xa5,sizeof(buf));size=cap;type=0;
                rc=get?(a?nt_RegGetValueA(key,NULL,"ProbeString",2,&type,buf,&size):
                          nt_RegGetValueW(key,NULL,u"ProbeString",2,&type,buf,&size)):
                         (a?nt_RegQueryValueExA(key,"ProbeString",NULL,&type,buf,&size):
                          nt_RegQueryValueExW(key,u"ProbeString",NULL,&type,buf,&size));
                assert(rc==(cap<len?234:0)&&type==1&&size==len+(get&&cap<len?unit:0));
                for(unsigned j=0;j<sizeof(buf);++j)
                    assert(buf[j]==(cap>=len&&j<len?((const unsigned char*)payload)[j]:0xa5));
            }
        }
        assert(nt_RegDeleteValueW(key,u"ProbeString")==0);
    }
    const unsigned char probe_bin[]={1,2,3,4,5,6,7,8};
    const uint32_t probe_lens[]={3,4,8},probe_types[]={24,72,8,2};
    for(unsigned i=0;i<3;++i){
        uint32_t len=probe_lens[i];
        assert(nt_RegSetValueExW(key,u"ProbeBinary",0,3,probe_bin,len)==0);
        for(unsigned j=0;j<4;++j){
            unsigned char buf[12];memset(buf,0xa5,sizeof(buf));size=8;type=0;
            int32_t expected=j==3?1630:(i==2&&j==0?1629:0);
            assert(nt_RegGetValueW(key,NULL,u"ProbeBinary",probe_types[j],&type,buf,&size)==expected);
            assert(type==3&&size==len&&!memcmp(buf,probe_bin,len));
            for(unsigned k=len;k<sizeof(buf);++k)assert(buf[k]==0xa5);
        }
    }
    assert(nt_RegDeleteValueW(key,u"ProbeBinary")==0);

    assert(nt_RegSetKeyValueA(key,"Child","Binary",3,big,4)==0);
    size=sizeof(ansi_data);
    assert(nt_RegGetValueA(key,"Child","Binary",24,&type,ansi_data,&size)==0&&type==3&&size==4&&!memcmp(ansi_data,big,4));
    /* Probe 1.1: binary four bytes under RRF_RT_DWORD and QWORD accepted. */
    assert(nt_RegGetValueA(key,"Child","Binary",72,&type,ansi_data,&size)==0 && size==4);
    assert(nt_RegGetValueA(key,"Child","Binary",2,&type,ansi_data,&size)==1630);
    assert(nt_RegDeleteKeyValueA(key,"Child","Binary")==0);
    assert(nt_RegGetValueA(key,"Child","Binary",0xffff,NULL,NULL,NULL)==2);
    assert(nt_RegSetKeyValueW(hklm,u"Denied",u"X",4,&v,4)==5);
    assert(nt_RegOpenKeyExW(key,u"Child",0,1,&read_only)==0);
    assert(nt_RegSetKeyValueA(read_only,NULL,"Denied",4,&v,4)==5);
    assert(nt_RegDeleteKeyValueA(read_only,NULL,"Env")==5);
    assert(nt_RegCloseKey(read_only)==0);
    assert(nt_RegDeleteKeyValueW(key,u"Child",u"Env")==0);
    assert(nt_SetEnvironmentVariableW(u"M73_TEST",NULL));
    /* Deleting a closed empty key uses the same hive and preserves
     * unrelated values, parent keys and the restricted HKLM boundary. */
    uintptr_t leaf_key=0,stale=0;
    assert(nt_RegCreateKeyExW(key,u"DeleteLeaf",0,NULL,0,15,NULL,&leaf_key,&disp)==0 && disp==1);
    assert(nt_RegDeleteKeyW(key,u"DeleteLeaf")==50); /* live handle */
    assert(nt_RegCloseKey(leaf_key)==0);
    assert(nt_RegDeleteKeyA(key,"DeleteLeaf")==0);
    assert(nt_RegOpenKeyExW(key,u"DeleteLeaf",0,1,&stale)==2);
    assert(nt_RegDeleteKeyW(key,u"DeleteLeaf")==2);
    assert(nt_RegCreateKeyExA(key,"DeleteLeaf",0,NULL,0,15,NULL,&leaf_key,&disp)==0 && disp==1);
    assert(nt_RegSetValueExW(leaf_key,u"Keep",0,4,(const unsigned char*)&v,4)==0);
    assert(nt_RegCloseKey(leaf_key)==0);
    assert(nt_RegDeleteKeyW(key,u"DeleteLeaf")==5); /* not empty */
    assert(nt_RegOpenKeyExW(key,u"DeleteLeaf",0,3,&leaf_key)==0);
    assert(nt_RegQueryValueExW(leaf_key,u"Keep",NULL,NULL,NULL,NULL)==0);
    assert(nt_RegDeleteValueW(leaf_key,u"Keep")==0);
    assert(nt_RegCloseKey(leaf_key)==0);
    assert(nt_RegOpenKeyExW(hkcu,u"Software\\Demo",0,1,&read_only)==0);
    assert(nt_RegDeleteKeyW(read_only,u"DeleteLeaf")==5);
    assert(nt_RegCloseKey(read_only)==0);
    assert(nt_RegDeleteKeyW(key,u"DeleteLeaf")==0);
    assert(nt_RegDeleteKeyW(hklm,u"Software")==5);
    assert(nt_RegDeleteKeyW(hkcu,u"..\\Escape")==123);
    assert(nt_RegDeleteKeyA(key,"")==87);
    assert(nt_RegFlushKey(ansi)==0);
    assert(nt_RegCloseKey(ansi)==0);
    assert(nt_RegDeleteValueW(key,u"Number")==0);
    assert(nt_RegQueryValueExW(key,u"Number",NULL,NULL,NULL,NULL)==2);
    assert(nt_RegCloseKey(key)==0);
    assert(nt_runtime_set_file_root(NULL));
    /* New process-independent handle state; reopen the same on-disk hive. */
    assert(nt_runtime_set_file_root(root));
    assert(nt_RegOpenKeyExW(hkcu,u"Software\\Demo",0,1,&key)==0);
    uint16_t text[16]; size=sizeof(text);
    assert(nt_RegQueryValueExW(key,NULL,NULL,&type,(unsigned char*)text,&size)==0 && type==1 && size==sizeof(greeting) && !memcmp(text,greeting,size));
    size=8; qout=0;
    assert(nt_RegQueryValueExW(key,u"Qword",NULL,&type,(unsigned char*)&qout,&size)==0 && type==11 && q==qout);
    assert(nt_RegCloseKey(key)==0);
    assert(nt_runtime_set_file_root(NULL));
    puts("PASS HKCU registry create/set/delete/enumerate/reopen; HKLM and read-only handles denied");
    return 0;
}
