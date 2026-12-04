#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Deterministic CFB v3 writer for bounded synthetic MSI fixture tables.
Not an installer, not a general MSI authoring utility."""
import struct

END=0xfffffffe
FREE=0xffffffff
FAT=0xfffffffd
ALPHABET='0123456789ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz._'
CLSID=bytes.fromhex('84100c0000000000c000000000000046')
# Fixed synthetic SummaryInformation property set (no executable data).
SUMMARY=bytes.fromhex(
    'feff0000050002000000000000000000000000000000000001000000e0859ff2f94f6810ab9108002b27b3d930000000'
    'f00000000800000002000000480000000500000068000000070000008000000009000000900000000e000000c0000000'
    '0f000000c800000010000000d000000012000000d80000001e00000016000000496e7374616c6c6174696f6e2044617461'
    '626173650000001e0000000f000000496e7374616c6c65722c204d534900001e000000060000003b313033330000001e00'
    '0000270000007b30383331423039412d423936352d343131452d414533352d3431314136414245364146327d0000030000'
    '00c8000000030000000000000003000000000000001e000000100000006c69626d7369206d73696275696c6400')


def encoded(name,table=True):
    out='\u4840' if table else ''
    i=0
    while i<len(name):
        a=ALPHABET.index(name[i])
        if i+1<len(name):
            out+=chr(0x3800+a+64*ALPHABET.index(name[i+1]));i+=2
        else: out+=chr(0x4800+a);i+=1
    return out


def database(idts,cabinets):
    refs={};strings=[];counts=[]
    def ref(s):
        if not s:return 0
        if s not in refs:
            refs[s]=len(strings)+1;strings.append(s.encode('ascii'));counts.append(0)
        i=refs[s];counts[i-1]+=1;return i
    def integer(v,w):
        return (int(v)+(1<<(w*8-1)) if v else 0).to_bytes(w,'little')
    def string(v):
        return struct.pack('<H',ref(v))
    def transposed(rows):
        return b''.join(b''.join(col) for col in zip(*rows)) if rows else b''
    streams={}
    table_rows=[];column_rows=[]
    for path in idts:
        lines=path.read_text().splitlines()
        cols=lines[0].split('\t');types=lines[1].split('\t')
        name,*keys=lines[2].split('\t')
        if len(cols)!=len(types) or name in streams:raise ValueError('invalid fixture IDT')
        table_rows.append((string(name),))
        specs=[]
        for i,(col,t) in enumerate(zip(cols,types),1):
            tag=t[0];width=int(t[1:])
            if tag.lower() in ('s','l'):
                typ=(0xf00 if tag.lower()=='l' else 0xd00)|width
            elif tag.lower()=='i' and width in (2,4):
                typ=(0x500 if width==2 else 0x100)|width
            else:raise ValueError('invalid fixture column')
            if tag.isupper():typ|=0x1000
            if col in keys:typ|=0x2000
            column_rows.append((string(name),integer(str(i),2),string(col),integer(str(typ),2)))
            specs.append((tag.lower()!='i',width))
        rows=[]
        for line in lines[3:]:
            values=line.split('\t')
            if len(values)!=len(cols):raise ValueError('invalid fixture row')
            rows.append(tuple(string(v) if isstr else integer(v,w) for v,(isstr,w) in zip(values,specs)))
        streams[encoded(name)]=transposed(rows)
    streams[encoded('_Tables')]=transposed(table_rows)
    streams[encoded('_Columns')]=transposed(column_rows)
    streams[encoded('_StringPool')]=b'\0'*4+b''.join(struct.pack('<HH',len(s),n) for s,n in zip(strings,counts))
    streams[encoded('_StringData')]=b''.join(strings)
    streams['\x05SummaryInformation']=SUMMARY
    for name,data in cabinets.items():streams[encoded(name,False)]=data
    return compound(streams)


def compound(streams,*,allow_empty=False):
    # All fixture streams fit mini sectors; one FAT and mini FAT suffice.
    # Directory sorted in CFB order, balanced tree with red deepest leaves.
    names=sorted(streams,key=lambda s:(len(s),s.upper()))
    if len(names)>31:raise ValueError('fixture directory bound')
    mini=bytearray();mf=[];extents={}
    for name in names:
        data=streams[name]
        if not data and allow_empty:
            extents[name]=(END,0);continue
        if not 0<len(data)<4096:raise ValueError('fixture mini stream bound')
        first=len(mf);n=(len(data)+63)//64
        mf.extend([first+i+1 for i in range(n-1)]+[END])
        mini.extend(data.ljust(n*64,b'\0'));extents[name]=(first,len(data))
    if not mf or len(mf)>128:raise ValueError('fixture mini FAT bound')
    children={};depths={}
    def tree(lo,hi,depth):
        if lo>=hi:return FREE
        mid=(lo+hi)//2;i=mid+1
        depths[i]=depth
        children[i]=(tree(lo,mid,depth+1),tree(mid+1,hi,depth+1))
        return i
    child=tree(0,len(names),0);max_depth=max(depths.values())
    def entry(name,kind,color,left,right,sub,start,size,clsid=b'\0'*16):
        e=bytearray(128);n=(name+'\0').encode('utf-16le')
        if len(n)>64:raise ValueError('fixture stream name bound')
        e[:len(n)]=n
        struct.pack_into('<HBBIII',e,64,len(n),kind,color,left,right,sub)
        e[80:96]=clsid;struct.pack_into('<IQ',e,116,start,size)
        return bytes(e)
    directory=entry('Root Entry',5,1,FREE,FREE,child,0,len(mini),CLSID)
    for i,name in enumerate(names,1):
        left,right=children[i]
        directory+=entry(name,2,0 if depths[i]==max_depth and max_depth else 1,left,right,FREE,*extents[name])
    sectors=[];fat=[]
    def allocate(data):
        first=len(sectors);n=(len(data)+511)//512
        for i in range(n):
            sectors.append(data[i*512:(i+1)*512].ljust(512,b'\0'))
            fat.append(first+i+1 if i+1<n else END)
        return first,n
    allocate(bytes(mini))
    mf_start,mf_count=allocate(struct.pack('<128I',*(mf+[FREE]*(128-len(mf)))))
    dir_start,_=allocate(directory)
    fat_id=len(sectors);fat.append(FAT)
    if len(fat)>128:raise ValueError('fixture FAT bound')
    sectors.append(struct.pack('<128I',*(fat+[FREE]*(128-len(fat)))))
    header=bytearray(512);header[:8]=bytes.fromhex('d0cf11e0a1b11ae1')
    struct.pack_into('<5H',header,24,0x3e,3,0xfffe,9,6)
    struct.pack_into('<9I',header,40,0,1,dir_start,0,4096,mf_start,mf_count,END,0)
    struct.pack_into('<109I',header,76,fat_id,*([FREE]*108))
    return bytes(header)+b''.join(sectors)
