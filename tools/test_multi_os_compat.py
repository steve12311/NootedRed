"""验证三系统统一的设备准入、修复组和版本专属数据。"""
from pathlib import Path
import subprocess


ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/multi-os-compat'


def main():
    stubs = WORK / 'stubs/IOKit'
    stubs.mkdir(parents=True, exist_ok=True)
    (stubs / 'IOTypes.h').write_text('#pragma once\n#include <cstdint>\nusing UInt8=uint8_t;using UInt16=uint16_t;using UInt32=uint32_t;using UInt64=uint64_t;\n')
    util = WORK / 'stubs/Headers'
    util.mkdir(parents=True, exist_ok=True)
    (util / 'kern_util.hpp').write_text('#pragma once\n#include <IOKit/IOTypes.h>\n')
    src = r'''
#include <array>
#include <cassert>
#include <cstdio>
#include <map>
#include <vector>
#include <UserSurfaceSyncResolver.hpp>
#include <UserVideoDecodeResolver.hpp>
#include <VPF/DisplayDependencyPlanner.hpp>
#include <VPF/PatchManifestData.hpp>
#include <VCNCapabilities.hpp>

static void checkASICProfiles(){
 using namespace ASICProfile;
 for(const auto id:{0x15D8U,0x15DDU,0x15E7U,0x1636U,0x1638U,0x164CU}){
  const bool picasso=id==0x15D8U, modern=id!=0x15D8U&&id!=0x15DDU;
  const bool green=id==0x15E7U||id==0x1638U;
  const auto* hardware=find(id);
  assert(hardware&&hardware==VCNCapabilities::findDevice(id));
  assert(hardware->display==(modern?DisplayIP::DCN2:DisplayIP::DCN1));
  assert(hardware->video==(modern?VideoIP::VCN22:VideoIP::VCN1));
  assert(hardware->psp==(modern?SecurityProcessor::PSP12:SecurityProcessor::PSP10));
  assert(hardware->vaFamily==(modern?5U:0U));
  assert(hardware->initialRevision().enumerated==(modern?(green?0xA1:0x91):0));
  for(unsigned dev=0;dev<16;++dev)for(unsigned pci=0;pci<=0xff;++pci){
   const bool raven2=!modern&&dev>=8, renoirE=modern&&!green&&dev==0&&pci>=0x80&&pci<=0x84;
   const auto revision=hardware->resolveRevision(dev,pci);
   const auto graphics=modern?GraphicsIP::GC93:raven2?GraphicsIP::GC92:GraphicsIP::GC91;
   const auto enumerated=modern?(green?0xA1:0x91):raven2?0x79:picasso?0x41:dev==1?0x20:1;
   assert(revision.graphics==graphics&&revision.enumerated==enumerated&&revision.renoirE==renoirE);
   assert(revision.maxComputeUnits()==(modern?8U:raven2?3U:11U));
   assert(hardware->diagnosticBits(revision)==
          ((picasso?1U:0U)|(raven2?2U:0U)|(modern?4U:0U)|(renoirE?8U:0U)|(green?16U:0U)));
  }
 }
 assert(!find(0x6860)&&!find(0xFFFF1638));
}

int main(){
 checkASICProfiles();
 for(unsigned major:{23U,24U,25U})for(unsigned minor:{0U,1U,6U,99U}){
  const PenguinWizardry::KernelVersion v(major,minor);
  assert(VCNCapabilities::rejection(0x1638,v)==0);
  assert(VCNCapabilities::rejection(0x15DD,v)==5);
  assert(VCNCapabilities::rejection(0xFFFF1638,v)==3);
 }
 for(unsigned major:{22U,26U})assert(VCNCapabilities::rejection(0x1638,PenguinWizardry::KernelVersion(major,0))==4);
 for(unsigned major:{23U,24U,25U}){
  assert(VPF::requestedGroupsForDisplayFix(true,major)==VPF::requestedGroupsForDisplayFix(true,25));
  assert(!VPF::requestedGroupsForDisplayFix(false,major));
  for(unsigned device:{0x15E7U,0x1636U,0x1638U,0x164CU}){
   const auto* manifest=VPF::ManifestData::find(VPF::FeatureId::Vcn2Decode,VPF::displayOsMask(major),device);
   assert(manifest && manifest->resolver.siteCount==23 && manifest->resolver.functionCount==19);
   UserVideoDecodeResolver::DevicePayload payload;
   const auto* patches=payload.prepare(device,major);
   assert(patches);
   for(unsigned i=0;i<manifest->resolver.siteCount;++i){
    const auto& site=manifest->resolver.sites[i];
    for(unsigned byte=0;byte<site.size;++byte)assert(patches[i].patched[byte]==site.replacementByte(byte));
   }
  }
 }
 assert(!UserPCIPatch::supports(UserSonomaSurfaceData::DeviceIDs,0x6860));
 assert(!UserPCIPatch::supports(UserSonomaVideoData::DeviceIDs,0x15DD));
 puts("PASS: Darwin 23/24/25 version gates, common display groups, per-version full-function video data and device rejection");
}
'''
    source = WORK / 'test.cpp'
    source.write_text(src)
    exe = WORK / 'test'
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-O2', '-Wall', '-Wextra', '-Werror',
                    '-I'+str(WORK / 'stubs'), '-I'+str(ROOT / 'NootedRed'), str(source), '-o', str(exe)],
                   check=True, timeout=60)
    subprocess.run([str(exe)], check=True, timeout=60)


if __name__ == '__main__':
    main()
