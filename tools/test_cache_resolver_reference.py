"""只读参考缓存，验证完整扫描预算和真实合并 GOT 的解码，不修改系统文件。"""
from pathlib import Path
import argparse
import json
import struct
import subprocess
from metal_cache import CacheReader

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/dynamic-cache/reference'


def main():
    global WORK
    parser = argparse.ArgumentParser(description=__doc__)
    cache_args = parser.add_mutually_exclusive_group()
    cache_args.add_argument('--sequoia-cache', type=Path)
    cache_args.add_argument('--sonoma-cache', type=Path)
    args = parser.parse_args()
    directory = args.sonoma_cache or args.sequoia_cache
    system = 'sonoma' if args.sonoma_cache else 'sequoia'
    if directory:
        WORK = ROOT / f'build/dynamic-cache/{system}-reference'
    WORK.mkdir(parents=True, exist_ok=True)
    profile_name = 'sonoma-compat.json' if args.sonoma_cache else 'sequoia-surface-15.8.3.json'
    profile = json.loads((ROOT / 'tools/fixtures' / profile_name).read_text()) if directory else None
    cache = CacheReader(directory, profile['uuid']) if profile else CacheReader()
    mappings = []
    try:
        for start, end, offset, handle in cache.mappings:
            handle.seek(312)
            pos, count = struct.unpack('<II', handle.read(8))
            handle.seek(pos)
            records = handle.read(count*56)
            mask = add = 0
            for i in range(count):
                address, _, _, slide, size, *_ = struct.unpack_from('<QQQQQQII', records, i*56)
                if address == start and size:
                    handle.seek(slide)
                    info = handle.read(40)
                    if struct.unpack_from('<I', info)[0] != 2:
                        raise ValueError('需 slide_info2 参考数据')
                    mask, add = struct.unpack_from('<QQ', info, 24)
            mappings.append(f'{{0x{start:X}ULL,0x{end:X}ULL,{offset},0x{mask:X}ULL,0x{add:X}ULL,"{handle.name}"}}')
    finally:
        cache.close()
    stub = WORK/'stubs/IOKit'
    stub.mkdir(parents=True, exist_ok=True)
    (stub/'IOTypes.h').write_text('#pragma once\n#include <cstdint>\nusing UInt8=uint8_t;using UInt32=uint32_t;using UInt64=uint64_t;\n')
    harness = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <unistd.h>
#include <UserVideoDecodeResolver.hpp>
#include <UserSurfaceSyncResolver.hpp>
struct Mapping{uint64_t start,end,offset,mask,add;const char* path;int fd=-1;};
static Mapping mappings[]={MAPPINGS};
static int reader(uint64_t address,void* bytes,size_t length){
 for(auto& m:mappings)if(m.start<=address&&address<m.end&&length<=m.end-address){
  if(m.fd<0)m.fd=open(m.path,O_RDONLY);if(m.fd<0)return 1;
  if(pread(m.fd,bytes,length,m.offset+address-m.start)!=ssize_t(length))return 1;
  if(length==8&&m.mask){uint64_t raw;memcpy(&raw,bytes,8);raw&=~m.mask;if(raw)raw+=m.add;memcpy(bytes,&raw,8);}
  return 0;
 }
 return 1;
}
int main(){
 for(auto deviceID:UserVideoDecodeData::DeviceIDs){
  UserVideoDecodeResolver::Plan plan;
  UserVideoDecodeResolver::DevicePayload payload;
  const auto* patches=payload.prepare(deviceID,OS_MAJOR);
  assert(UserVideoDecodeResolver::resolve(reader,UserVideoDecodeData::CacheBase,patches,plan,OS_MAJOR));
  for(unsigned i=0;i<sizeof(plan.patches)/sizeof(plan.patches[0]);i++){
   assert(plan.patches[i].offset==patches[i].offset);
   assert(memcmp(plan.patches[i].original,patches[i].original,plan.patches[i].size)==0);
   assert(memcmp(plan.patches[i].patched,patches[i].patched,plan.patches[i].size)==0);
  }
  printf("PASS real video cache device=%x reads=%u\n",deviceID,plan.reads);
 }
 for(auto deviceID:UserSurfaceSyncData::DeviceIDs){
  UserSurfaceSyncResolver::Plan plan;
  plan.input={reader,{}};plan.input.scanBuffer=plan.scan;
  assert(UserSurfaceSyncResolver::resolveMetal(plan.input,UserSurfaceSyncData::CacheBase,deviceID,plan,OS_MAJOR));
  const auto& patches=SURFACE_BASE;
  for(unsigned i=0;i<2;i++){
   assert(plan.patches[i].offset==patches[i].offset);
   assert(memcmp(plan.patches[i].original,patches[i].original,plan.patches[i].size)==0);
   uint8_t replacement[UserSurfaceSyncResolver::Plan::BufferSize];
   memcpy(replacement,patches[i].patched,patches[i].size);
   if(i==0)UserPCIPatch::bind(replacement,SURFACE_DATA::PCISite[1],deviceID);
   assert(memcmp(plan.patches[i].patched,replacement,plan.patches[i].size)==0);
  }
  printf("PASS real SRD cache device=%x reads=%u\n",deviceID,plan.reads);
 }
 for(auto& m:mappings)if(m.fd>=0)close(m.fd);
}
'''.replace('MAPPINGS', ',\n'.join(mappings))
    major = 23 if args.sonoma_cache else 24 if profile else 25
    surface = {23: 'UserSonomaSurfaceData', 24: 'UserSequoiaSurfaceData', 25: 'UserSurfaceSyncData'}[major]
    video = {23: 'UserSonomaVideoData', 24: 'UserSequoiaVideoData', 25: 'UserVideoDecodeData'}[major]
    surface_table = 'Patches' if profile else 'SrdSharedPatches'
    harness = harness.replace('UserVideoDecodeData::DeviceIDs', f'{video}::DeviceIDs')
    harness = harness.replace('UserSurfaceSyncData::DeviceIDs', f'{surface}::DeviceIDs')
    harness = harness.replace('SURFACE_BASE', f'{surface}::{surface_table}').replace('SURFACE_DATA', surface)
    harness = harness.replace('OS_MAJOR', str(major))
    source, exe = WORK/'test.cpp', WORK/'test'
    source.write_text(harness)
    subprocess.run(['clang++','-std=c++23','-O2','-I'+str(WORK/'stubs'),'-I'+str(ROOT/'NootedRed'),
                    str(source),'-o',str(exe)],check=True,timeout=60)
    subprocess.run([str(exe)],check=True,timeout=60)


if __name__ == '__main__':
    main()
