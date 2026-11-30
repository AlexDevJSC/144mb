/* SPDX-License-Identifier: MIT */
#define _GNU_SOURCE
#include "ntintegration.h"

#include <sqlite3.h>
#include <string.h>
int nti_registry_open(const char *file,void **out){if(!out)return SQLITE_MISUSE;*out=NULL;sqlite3 *db=NULL;int r=sqlite3_open_v2(file,&db,SQLITE_OPEN_READWRITE|SQLITE_OPEN_CREATE|SQLITE_OPEN_FULLMUTEX,NULL);if(!r){sqlite3_busy_timeout(db,2000);r=sqlite3_exec(db,"PRAGMA journal_mode=WAL; PRAGMA synchronous=FULL; CREATE TABLE IF NOT EXISTS nt_values(k TEXT NOT NULL,n TEXT NOT NULL,t INTEGER NOT NULL,v BLOB NOT NULL,PRIMARY KEY(k,n));",NULL,NULL,NULL);}if(r){sqlite3_close(db);return r;}*out=db;return 0;}
int nti_registry_set(void *db,const char *k,const char *n,int t,const void *v,int bytes){if(!db||!k||!n||bytes<0||(!v&&bytes))return SQLITE_MISUSE;sqlite3_stmt *s=NULL;int r=sqlite3_prepare_v2(db,"INSERT INTO nt_values VALUES(?,?,?,?) ON CONFLICT(k,n) DO UPDATE SET t=excluded.t,v=excluded.v",-1,&s,NULL);if(!r)r=sqlite3_bind_text(s,1,k,-1,SQLITE_TRANSIENT);if(!r)r=sqlite3_bind_text(s,2,n,-1,SQLITE_TRANSIENT);if(!r)r=sqlite3_bind_int(s,3,t);if(!r)r=sqlite3_bind_blob(s,4,v?v:"",bytes,SQLITE_TRANSIENT);if(!r)r=sqlite3_step(s)==SQLITE_DONE?0:sqlite3_errcode(db);sqlite3_finalize(s);return r;}
int nti_registry_get(void *db,const char *k,const char *n,int *t,void *buf,int *bytes){if(!db||!k||!n||!t||!bytes||*bytes<0)return SQLITE_MISUSE;sqlite3_stmt *s=NULL;int r=sqlite3_prepare_v2(db,"SELECT t,v FROM nt_values WHERE k=? AND n=?",-1,&s,NULL);if(!r)r=sqlite3_bind_text(s,1,k,-1,SQLITE_TRANSIENT);if(!r)r=sqlite3_bind_text(s,2,n,-1,SQLITE_TRANSIENT);if(!r){r=sqlite3_step(s);if(r==SQLITE_ROW){int need=sqlite3_column_bytes(s,1),cap=*bytes;*bytes=need;*t=sqlite3_column_int(s,0);if(buf&&cap<need)r=SQLITE_TOOBIG;else{if(buf&&need)memcpy(buf,sqlite3_column_blob(s,1),(size_t)need);r=0;}}else if(r==SQLITE_DONE)r=SQLITE_NOTFOUND;}sqlite3_finalize(s);return r;}
void nti_registry_close(void *db){sqlite3_close(db);}
