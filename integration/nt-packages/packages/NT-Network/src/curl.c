/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <curl/curl.h>
static size_t receive(char *p,size_t s,size_t n,void *u){return fwrite(p,1,s*n,(FILE *)u);}
int nti_http_fetch(const char *url,FILE *out,long *status){if(!url||!out)return CURLE_BAD_FUNCTION_ARGUMENT;CURL *c=curl_easy_init();if(!c)return CURLE_FAILED_INIT;curl_easy_setopt(c,CURLOPT_URL,url);curl_easy_setopt(c,CURLOPT_PROTOCOLS_STR,"http,https");curl_easy_setopt(c,CURLOPT_FOLLOWLOCATION,0L);curl_easy_setopt(c,CURLOPT_CONNECTTIMEOUT_MS,5000L);curl_easy_setopt(c,CURLOPT_TIMEOUT_MS,30000L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYPEER,1L);curl_easy_setopt(c,CURLOPT_SSL_VERIFYHOST,2L);curl_easy_setopt(c,CURLOPT_WRITEFUNCTION,receive);curl_easy_setopt(c,CURLOPT_WRITEDATA,out);CURLcode r=curl_easy_perform(c);if(status)curl_easy_getinfo(c,CURLINFO_RESPONSE_CODE,status);curl_easy_cleanup(c);return (int)r;}
