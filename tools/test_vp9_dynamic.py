"""VP9 动态配置：未知 UUID、函数和数据节重排、ABI 拒绝。"""
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/vp9/dynamic'


def main():
    stubs = WORK / 'stubs/IOKit'
    stubs.mkdir(parents=True, exist_ok=True)
    (stubs / 'IOTypes.h').write_text('#pragma once\n#include <cstdint>\nusing UInt8=uint8_t;using UInt32=uint32_t;using UInt64=uint64_t;\n')
    fixture = (ROOT / 'tools/fixtures/user-cache-dynamic.hpp').read_text()
    source = r'''
#include <cassert>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <UserVP9DecodeResolver.hpp>
static std::map<std::string,unsigned> properties;
''' + fixture + r'''
#include "vp9-cache-dynamic.hpp"
static bool probe(void*,uint64_t address,uint32_t,VPF::MappingInfo& info){
 for(unsigned i=0;i<imageAddresses.size();++i){
  auto start=imageAddresses[i]+0x1000,end=start+0x6f000;
  if(start<=address&&address<end){
   info={address,end-address,0,0x1234U+i,VPF::MappingShareTrueShared,0,false};return true;
  }
 }
 return false;
}
template<class Data>static void checkRDD(unsigned major){
 cache(Data::Images,Data::Functions,true,Data::Targets,std::size(Data::Targets));
 VPF::ResolutionDiagnostics::setEnabled(true);
 VPF::resolutionCache={};VPF::resolutionCache.init();
 VPF::FastResolution fast{};
 fast.begin(major,VPF::resolutionProfile(0x1638,major),0,probe,nullptr);
 UserVideoDecodeResolver::RDDPlan plan{};
 uint8_t scan[UserSharedCache::Input::ScanSize];
 const auto resolve=[&]{
  UserSharedCache::Input input{reader,{}};input.scanBuffer=scan;
  return UserVideoDecodeResolver::resolveRDD(input,base,plan,major,&fast);
 };
 assert(resolve()&&!fast.hot&&plan.count==std::size(Data::Sites));
 assert(resolve()&&fast.hot);
 for(auto& [name,symbol]:mockSymbols){
  assert(!symbol.slots.empty()&&symbol.reference!=symbol.address);
  word64(symbol.slots.back(),symbol.reference);
  assert(!resolve()&&!plan.count);
  word64(symbol.slots.back(),symbol.address);
  assert(resolve());
 }
 assert(writes==0&&protects==0);
 printf("PASS Darwin %u RDD cold/hot binding verification, %zu symbols\n",major,mockSymbols.size());
}
int main(){
 static UserVP9DecodeResolver::Plan plan;
 uint8_t scan[UserSharedCache::Input::ScanSize];
 const auto check=[&](unsigned major,const auto& images,const auto& functions,const auto& sections,
                     const auto& slots,const auto& patches,const auto& locations){
  const auto prepare=[&]{vp9Cache(images,functions,sections,slots);};
  prepare();auto original=blocks;
  UserSharedCache::Input input{reader,{}};input.scanBuffer=scan;
  assert(UserVP9DecodeResolver::resolve(input,base,plan,major));
  assert(blocks==original&&writes==0&&protects==0);
  assert(plan.count==std::size(patches));
  for(unsigned i=0;i<plan.count;i++){
   const auto& p=plan.patches[i];uint8_t bytes[MaxPatchSize];
   assert(reader(base+p.offset,bytes,p.size)==0&&!memcmp(bytes,p.original,p.size));
   const auto& location=locations[i];
   const auto& function=functions[location.function];
   for(unsigned r=0;r<function.patchedCount;++r){
    const auto& ref=function.patchedRefs[r];
    if(ref.indirect||ref.offset<location.offset||ref.offset+4>location.offset+p.size)continue;
    uint64_t target;
    assert(UserCacheResolver::relativeTarget(base+p.offset,ref.offset-location.offset,p.patched,target));
    assert(target==destination(ref,functions,std::size(functions)));
   }
  }
  // UUID 不参与放行，完整 ABI 及所有函数仍须匹配。
  uint8_t otherUUID[16]={};put(base+88,otherUUID,16);
  UserSharedCache::Input unknown{reader,{}};unknown.scanBuffer=scan;
  assert(UserVP9DecodeResolver::resolve(unknown,base,plan,major));
  if(major>=24){
   const auto& symbol=mockSymbols.at("_kCFAllocatorDefault");
   assert(!symbol.slots.empty()&&symbol.address!=symbol.reference);
   const auto verify=[&]{
    UserSharedCache::Input in{reader,{}};in.scanBuffer=scan;
    return UserVP9DecodeResolver::resolve(in,base,plan,major);
   };
   // 同一节内再次移动，GOT 和符号必须同时指向新位置。
   word64(symbol.entry+8,symbol.address+0x98-(base-unslid));
   assert(!verify()&&!plan.count);
   for(auto slot:symbol.slots)word64(slot,symbol.address+0x98);
   assert(verify());
   word64(symbol.slots.front(),symbol.reference);
   assert(!verify()&&!plan.count);
   blocks=original;
   word32(symbol.entry,0xffffffff);assert(!verify());
   blocks=original;
   word32(symbol.entry+4,0x0f);assert(!verify());
   blocks=original;
   word32(symbol.entry+16,1);assert(!verify());
   blocks=original;
   failedRead=symbol.entry;assert(!verify());failedRead=0;
   assert(verify()&&writes==0&&protects==0);
  }
  auto address=functionAddresses[slots[0].constructor]+slots[0].field;
  uint8_t field[4];uint64_t table;assert(reader(address,field,4)==0);
  assert(UserCacheResolver::relativeTarget(address,0,field,table));
  word64(table+slots[0].slot,0);
  UserSharedCache::Input badABI{reader,{}};badABI.scanBuffer=scan;
  assert(!UserVP9DecodeResolver::resolve(badABI,base,plan,major));
  prepare();uint8_t corrupt=0xCC;
  put(functionAddresses.back()+functions[std::size(functions)-1].size-1,&corrupt,1);
  UserSharedCache::Input badCode{reader,{}};badCode.scanBuffer=scan;
  assert(!UserVP9DecodeResolver::resolve(badCode,base,plan,major));
  printf("PASS VP9 dynamic Darwin %u dispatch: moved functions/sections, unknown UUID, ABI/code rejection\n",major);
 };
 namespace Sonoma=UserVP9DecodeSonomaData;
 namespace Sequoia=UserVP9DecodeSequoiaData;
 check(23,Sonoma::ResolverImages,Sonoma::ResolverFunctions,Sonoma::SectionTargets,Sonoma::ABISlots,Sonoma::Patches,Sonoma::ResolverLocations);
 check(24,Sequoia::ResolverImages,Sequoia::ResolverFunctions,Sequoia::SectionTargets,Sequoia::ABISlots,Sequoia::Patches,Sequoia::ResolverLocations);
 check(25,ResolverImages,ResolverFunctions,SectionTargets,ABISlots,Patches,ResolverLocations);
 checkRDD<UserPatchProfiles::Sonoma::VTRDD>(23);
 checkRDD<UserPatchProfiles::Sequoia::VTRDD>(24);
 checkRDD<UserPatchProfiles::Tahoe::VTRDD>(25);
 for(unsigned major:{22U,26U,27U}){
  UserSharedCache::Input input{reader,{}};input.scanBuffer=scan;
  assert(!UserVP9DecodeResolver::resolve(input,base,plan,major)&&input.reads==0);
 }
}
'''
    file, exe = WORK / 'test.cpp', WORK / 'test'
    file.write_text(source)
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-O1', '-fsanitize=address,undefined',
                    '-I' + str(WORK / 'stubs'), '-I' + str(ROOT / 'NootedRed'), '-I' + str(ROOT / 'tools/fixtures'), str(file), '-o', str(exe)],
                   check=True, timeout=60)
    subprocess.run([str(exe)], check=True, timeout=60)


if __name__ == '__main__':
    main()
