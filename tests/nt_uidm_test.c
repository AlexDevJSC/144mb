/* SPDX-License-Identifier: MIT */
#include "nt_uidm.h"
#include "nt_acl_engine.h"
#include <stdio.h>
#include <stdlib.h>
#define CHECK(x) do { if(!(x)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);return EXIT_FAILURE;} } while(0)
int main(void)
{
    struct nt_uidm_map u={0},g={0},saved;
    struct nt_uidm_identity identity;
    uint32_t value=123,kind=0;
    CHECK(nt_uidm_parse_map("       971          0          1\n",&u));
    CHECK(nt_uidm_parse_map("       970          0          1\n",&g));
    nt_uidm_init(&identity,971,970,&u,&g);
    CHECK(identity.local_uid==971&&identity.local_gid==970);
    CHECK(identity.parent_uid_known&&identity.parent_uid==0);
    CHECK(identity.parent_gid_known&&identity.parent_gid==0);
    CHECK(!identity.namespace_known);
    CHECK(nt_uidm_decode_sid(identity.user_sid,16,&kind,&value)&&kind==NT_UIDM_USER&&value==971);
    CHECK(nt_uidm_decode_sid(identity.group_sid,16,&kind,&value)&&kind==NT_UIDM_GROUP&&value==970);
    struct nt_acl_unix_token acl;
    CHECK(nt_acl_unix_token_init(&acl,971,970));
    CHECK(!memcmp(acl.token.sid[0],identity.user_sid,16));
    CHECK(!memcmp(acl.token.sid[1],identity.group_sid,16));
    CHECK(nt_uidm_translate(&u,0,false,&value)&&value==971);
    CHECK(!nt_uidm_translate(&u,65534,true,&value)&&value==971);
    CHECK(!nt_uidm_translate(&u,0,true,&value));
    nt_uidm_init(&identity,65534,65534,&u,&g);
    CHECK(!identity.parent_uid_known&&!identity.parent_gid_known);
    nt_uidm_init(&identity,1000,1000,NULL,NULL);
    CHECK(!identity.parent_uid_known&&!identity.parent_gid_known);
    CHECK(nt_uidm_parse_map("0 1000 100\n100 2000 100\n",&u));
    CHECK(nt_uidm_translate(&u,99,true,&value)&&value==1099);
    CHECK(nt_uidm_translate(&u,100,true,&value)&&value==2000);
    CHECK(nt_uidm_translate(&u,2099,false,&value)&&value==199);
    CHECK(!nt_uidm_translate(&u,200,true,&value));
    saved=u;
    const char *invalid[]={"","0 0 0\n","0 0 2\n1 10 1\n","0 0 2\n9 1 1\n",
      "4294967295 0 1\n","0 4294967295 1\n","0 0 4294967296\n",
      "0 0 1 extra\n","0 -1 1\n","0 0\n","0 0 1\n\n"};
    for(size_t i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++){
        CHECK(!nt_uidm_parse_map(invalid[i],&u));
        CHECK(u.count==saved.count&&!memcmp(u.range,saved.range,u.count*sizeof(u.range[0])));
    }
    CHECK(nt_uidm_parse_map("0 0 4294967295\n",&u));
    CHECK(nt_uidm_translate(&u,4294967294u,true,&value)&&value==4294967294u);
    CHECK(!nt_uidm_translate(&u,UINT32_MAX,true,&value));
    const uint8_t system[12]={1,1,0,0,0,0,0,5,18,0,0,0};
    const uint8_t admin[16]={1,2,0,0,0,0,0,5,32,0,0,0,0x20,2,0,0};
    CHECK(!nt_uidm_decode_sid(system,sizeof(system),&kind,&value));
    CHECK(!nt_uidm_decode_sid(admin,sizeof(admin),&kind,&value));
    CHECK(!nt_uidm_decode_sid(identity.user_sid,15,&kind,&value));
    nt_uidm_make_sid(identity.user_sid,3,0);
    CHECK(!nt_uidm_decode_sid(identity.user_sid,16,&kind,&value));
    puts("PASS UIDM namespace translation, strict SID roundtrip, ACL compatibility, malformed maps and non-elevation");
    return EXIT_SUCCESS;
}
