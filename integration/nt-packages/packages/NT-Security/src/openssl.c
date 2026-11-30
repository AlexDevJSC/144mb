/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <openssl/evp.h>
#include <errno.h>
int nti_sha256(const void *p,size_t n,unsigned char out[32]){unsigned sz=0;if(!EVP_Digest(p,n,out,&sz,EVP_sha256(),NULL)||sz!=32){errno=EIO;return -1;}return 0;}
