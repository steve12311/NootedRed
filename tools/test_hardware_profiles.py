"""执行公共 GC、DMCU 固件选择，并核对两代 DCN 的寄存器布局。"""
from pathlib import Path
import re
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]


def firmware_stubs(source, kind, pattern):
    declarations = []
    for name in sorted(set(re.findall(pattern, source))):
        declarations.append(f'static constexpr char rom_{name}[] = "{name}";')
        version = '.version = "123", ' if kind == 'GCFirmwareConstant' else ''
        declarations.append(f'static constexpr {kind} {name}{{{version}.romSize = sizeof(rom_{name}), .rom = rom_{name}}};')
    return '\n'.join(declarations)


def main():
    source = (ROOT / 'NootedRed/HWLibs.cpp').read_text()
    start = source.index('static inline void setGCFWData')
    end = source.index('static bool sdma41GetFWConstants', start)
    firmware = source[start:end]
    stubs = firmware_stubs(firmware, 'GCFirmwareConstant', r'\bgc_9_[123]_\w+')
    stubs += '\n' + firmware_stubs(firmware, 'DMCUFirmwareConstant', r'\bdmcu_(?:eram|intvectors)_dcn\w+')
    test = r'''
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <ASICCaps.hpp>
#include <GPUDriversAMD/TTL/SWIP/DMCU.hpp>
#include <GPUDriversAMD/TTL/SWIP/GC.hpp>
#include <GPUDriversAMD/TTL/SWIP/IPVersion.hpp>
#include <Regs/DCN1.hpp>
#include <Regs/DCN2.hpp>

template<class T> static T& getMember(void* storage, size_t offset){
 return *reinterpret_cast<T*>(static_cast<char*>(storage)+offset);
}
template<class T,size_t N> static constexpr size_t arrsize(T (&)[N]){return N;}
static void* allocMemHandle(){static char handles[256];static size_t next;return &handles[next++];}
struct Context {
 char padding[24];void* handles[kGCFirmwareTypeCount];GCFirmwareInfo gc;
 UInt32 psp,abm;
};
struct Output {char padding[16];UInt32 count;UInt32 align;GCFirmwareEntry entries[kGCFirmwareTypeCount];};
static_assert(offsetof(Context,handles)==0x18&&offsetof(Output,count)==0x10&&offsetof(Output,entries)==0x18);
struct NRed {
 const ASICProfile::Hardware& getASICProfile()const{return *ASICProfile::find(0x15D8);}
 UInt8 pci{};
 UInt8 getPciRevision()const{return pci;}
 static NRed& singleton(){static NRed instance;return instance;}
};
using CAILResult=int;
constexpr CAILResult kCAILResultOK=0;
#define FunctionCast(wrapper,target) target
#define assertf(condition, ...) assert(condition)
#define SYSLOG(tag,fmt,...) std::snprintf(logLine,sizeof(logLine),fmt,__VA_ARGS__)
static char logLine[80];
struct X5000HWLibs {
 struct DMCUFirmwarePair;
 static X5000HWLibs& singleton(){static X5000HWLibs instance;return instance;}
 GCFirmwareInfo& gcSwFirmwareField(void* ctx){return static_cast<Context*>(ctx)->gc;}
 UInt32 dmcuEnablePSPFWLoadField(void* ctx){return static_cast<Context*>(ctx)->psp;}
 UInt32 dmcuABMLevelField(void* ctx){return static_cast<Context*>(ctx)->abm;}
 CAILResult (*orgGcSetFwEntryInfo)(void*,SWIPIPVersion,void*)=[](void* ctx,SWIPIPVersion ip,void*){
  assert(static_cast<Context*>(ctx)->gc.count==0&&ip.patch==1);return 17;
 };
 static CAILResult wrapGcSetFwEntryInfo(void*,SWIPIPVersion,void*);
 static void processGCFWEntries(void*,void*);
 static bool loadDMCUFirmware(void*,DMCUFirmwareInfo*,const DMCUFirmwarePair*,UInt32,const char*);
 static bool getDcn1FwConstants(void*,DMCUFirmwareInfo*);
 static bool getDcn21FwConstants(void*,DMCUFirmwareInfo*);
};
STUBS
FIRMWARE

static void checkGC(){
 const char* suffixes[]={"rlc_srlist_cntl","rlc_srlist_gpm_mem","rlc_srlist_srm_mem","rlc_ucode",
                         "me_ucode","ce_ucode","pfp_ucode","mec_ucode","mec_jt_ucode","mec_jt_ucode","rlcv_ucode"};
 for(UInt32 ip=1;ip<=3;++ip)for(UInt8 pci:{0xC7,0xC8,0xCF,0xD0,0xD7,0xD8,0xDF,0xE0}){
  NRed::singleton().pci=pci;
  Context ctx{};Output out{};
  assert(X5000HWLibs::wrapGcSetFwEntryInfo(&ctx,{9,ip,0},&out)==0);
  assert(out.count==(ip==3?9U:11U)&&ctx.gc.count==out.count);
  for(UInt32 i=0;i<out.count;++i){
   const auto& entry=out.entries[i];
   const auto slot=GCFirmwareType(i+(i>=kGCFirmwareTypeMEC2));
   const bool a0=ip==1&&slot==kGCFirmwareTypeRLC&&((pci>=0xC8&&pci<=0xCF)||(pci>=0xD8&&pci<=0xDF));
   char expected[64];std::snprintf(expected,sizeof(expected),"gc_9_%u_%s%s",ip,suffixes[i],a0?"_a0":"");
   assert(entry.id==slot&&entry.valid&&std::strcmp(static_cast<const char*>(entry.rom),expected)==0);
   assert(entry.handle==ctx.gc.handle[slot]);
   if(slot==kGCFirmwareTypeMECJT2)assert(entry.handle==ctx.gc.handle[kGCFirmwareTypeMECJT1]&&!ctx.handles[slot]);
   else assert(entry.handle&&entry.handle==ctx.handles[slot]);
  }
  assert(!ctx.gc.entry[kGCFirmwareTypeMEC2]);
  assert(X5000HWLibs::wrapGcSetFwEntryInfo(&ctx,{9,ip,1},&out)==17);
 }
}

static void checkDmcu(){
 for(UInt32 gen:{10U,21U})for(UInt32 abm=0;abm<=4;++abm){
  auto load=gen==10?X5000HWLibs::getDcn1FwConstants:X5000HWLibs::getDcn21FwConstants;
  Context ctx{};ctx.abm=abm;DMCUFirmwareInfo out{};out.count=7;ctx.psp=2;
  assert(load(&ctx,&out)&&out.count==7&&!ctx.handles[0]&&!ctx.handles[1]);
  ctx.psp=0;const bool valid=abm<(gen==10?3U:4U);
  assert(load(&ctx,&out)==valid&&out.count==(valid?2U:0U));
  if(valid){
   for(UInt32 i=0;i<2;++i){
    char expected[64];std::snprintf(expected,sizeof(expected),"dmcu_%s_dcn%u_abm_2_%u",i?"intvectors":"eram",gen,abm+1);
    assert(std::strcmp(static_cast<const char*>(out.entry[i].rom),expected)==0);
    assert(out.entry[i].handle&&out.entry[i].handle==ctx.handles[i]);
   }
  }else assert(!ctx.handles[0]&&!ctx.handles[1]);
 }
}

static void checkDcn(){
 constexpr std::array<UInt32,14> dcn1{0x5E0,0x559,0x55A,0x55B,0x55C,0x55D,0x57B,0x57D,0x57E,0x58E,0x597,0x598,0x1B41,0x1B44};
 constexpr std::array<UInt32,14> dcn2{0x66C,0x5E5,0x5E6,0x5E7,0x5E9,0x5EA,0x607,0x60A,0x60B,0x61B,0x625,0x626,0x1B41,0x1B44};
 for(bool modern:{false,true})for(UInt32 pipe=0;pipe<4;++pipe){
  const auto& layout=modern?DCN2Registers:DCN1Registers;
  const auto regs=layout.forPipe(pipe);
  const UInt32 values[]={regs.hubpretControl,regs.hubpSurfaceConfig,regs.hubpAddrConfig,regs.hubpTilingConfig,
   regs.hubpPriViewportStart,regs.hubpPriViewportDimension,regs.hubpreqSurfacePitch,regs.hubpreqPrimarySurfaceAddress,
   regs.hubpreqPrimarySurfaceAddressHigh,regs.hubpreqFlipControl,regs.hubpreqSurfaceEarliestInuse,
   regs.hubpreqSurfaceEarliestInuseHigh,regs.otgControl,regs.otgInterlaceControl};
  assert(regs.isValid);
  for(UInt32 i=0;i<14;++i)
   assert(values[i]==0x34C0+(modern?dcn2:dcn1)[i]+pipe*(i>=12?0x80:modern?0xDC:0xC4));
 }
 constexpr auto masks=DCNRegisterLayout::masks;
 static_assert(masks.isValid&&masks.viewportYStartMask==0x3FFF0000&&masks.viewportHeightMask==0x3FFF0000);
 static_assert(masks.viewportYStartShift==16&&masks.viewportHeightShift==16&&masks.primarySurfaceHi==0xFFFF);
 static_assert(masks.otgEnable==1&&masks.otgInterlaceEnable==1);
}
int main(){
 checkGC();checkDmcu();checkDcn();
 for(const auto& hw:ASICProfile::Devices)for(UInt8 pci:{0x7F,0x80,0x84,0x85}){
  const auto revision=hw.resolveRevision(0,pci);
  const auto* expected=revision.renoirE?ddiCapsRenoirE:hw.display==ASICProfile::DisplayIP::DCN2?ddiCapsRenoir:ddiCapsRaven;
  assert(ddiCapsFor(revision)==expected);
 }
 puts("PASS GC/DMCU firmware, ABI fallback, and DCN1/DCN2 register layouts");
}
'''
    with tempfile.TemporaryDirectory(prefix='nootedred-hardware-') as folder:
        work = Path(folder)
        iokit = work / 'IOKit'
        iokit.mkdir()
        (iokit / 'IOTypes.h').write_text('#pragma once\n#include <cstdint>\n'
            'using UInt8=uint8_t;using UInt16=uint16_t;using UInt32=uint32_t;using UInt64=uint64_t;\n')
        harness, binary = work / 'test.cpp', work / 'test'
        harness.write_text(test.replace('STUBS', stubs).replace('FIRMWARE', firmware))
        subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                        '-fsanitize=address,undefined', '-I', str(work), '-I', str(ROOT / 'NootedRed'),
                        str(harness), '-o', str(binary)], check=True, timeout=60)
        subprocess.run([str(binary)], check=True, timeout=60)


if __name__ == '__main__':
    main()
