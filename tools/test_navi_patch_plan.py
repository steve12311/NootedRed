"""在内存副本中验证 Navi 补丁。--native 额外检查本机 Darwin 25 驱动。"""
import argparse
from pathlib import Path
import subprocess
import tempfile

from radeon_image_fixture import prepare

ROOT = Path(__file__).resolve().parents[1]
parser = argparse.ArgumentParser()
parser.add_argument('--native', action='store_true')
args = parser.parse_args()
framebuffer = (ROOT / 'NootedRed/X6000FB.cpp').read_text()
pattern = framebuffer[framebuffer.index('static const UInt8 kCailAsicCapsTablePattern'):framebuffer.index('static const UInt8 kPopulateVramInfoPattern')]
install = framebuffer[framebuffer.index('static CAILAsicCapsEntry fbCaps'):framebuffer.index('void X6000FB::processKext')]
source = r'''
#include <cassert>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>
#include <GPUDriversAMD/Family.hpp>
#include <Navi/Firmware.hpp>
using mach_vm_address_t = uintptr_t;
using SInt32 = int32_t;
constexpr int KERN_SUCCESS=0;
template<typename T,size_t N> constexpr size_t arrsize(const T(&)[N]){return N;}
struct KernelPatcher {
    using Callback=bool(*)(void*);
    struct RouteRequest { const char* name; Callback callback; Callback& original; uintptr_t from=0; };
    static inline unsigned calls=0;
    static bool original(void*){++calls;return false;}
    Callback routed=nullptr;
    uintptr_t destination=0;
    bool routeMultipleShort(size_t,RouteRequest* request,size_t count,uintptr_t,size_t){
        assert(count==1 && request->from);
        destination=request->from;
        request->original=original;
        routed=request->callback;
        return true;
    }
    static constexpr int kernelWriteLock=0;
    uintptr_t solveSymbol(size_t,const char*,uintptr_t,size_t,bool){ return 0; }
    void clearError(){}
};
struct MachInfo { static int setKernelWriting(bool,int){return 0;} };
RADEON_IMAGE
#include <Navi/PatchPlan.hpp>
#include <FramebufferCaps.hpp>
using namespace Navi;
struct X6000FB {
    static bool installCaps(KernelPatcher&,size_t,uintptr_t,size_t,CAILAsicCapsEntry*,
                            const CAILAsicCapsEntry&,const CAILAsicCapsEntry*,bool);
};
struct NRed {
    static inline bool recovery = false;
    static bool isRecovery() { return recovery; }
};
INSTALL_CAPS
static RadeonImage image(std::vector<UInt8>& data){
    return {reinterpret_cast<uintptr_t>(data.data()),data.size()};
}
static void video(){
    std::vector<UInt8> code{0x48,0x85,0xf6,0x0f,0x84,6,0,0,0,0x55,0x48,0x89,0xe5,0x41,0x57,
                           0xb8,0xc2,2,0,0xe0,0xc3};
    const auto mapped=image(code);
    assert(videoInfoEntry(mapped,mapped.start)==code.data()+9);
    assert(!videoInfoEntry(mapped,mapped.start+10));
    for(unsigned off:{0,5,9,13,16}){
        code[off]^=1;
        assert(!videoInfoEntry(mapped,mapped.start));
        code[off]^=1;
    }
}
static void callbacks(){
    const UInt32 vega[]={1}, navi[]={2}, original[]={3};
    const CAILAsicCapsEntry first{0x8e,0x1636,1,0x92,0x80,vega,nullptr};
    const CAILAsicCapsEntry second{0x8f,0x73ff,0,0x3c,0xc1,navi,nullptr};
    KernelPatcher patcher;
    CAILAsicCapsEntry table{};
    memcpy(&table,kCailAsicCapsTableHWLibsPattern,sizeof(kCailAsicCapsTableHWLibsPattern));
    table.ddiCaps=table.skeleton=original;
    const auto start=reinterpret_cast<uintptr_t>(&table);
    assert(!X6000FB::installCaps(patcher,1,start,sizeof(table),&table,first,&second,false));
    assert(!X6000FB::installCaps(patcher,1,start,sizeof(table),&table,first,nullptr,false));
    assert(!X6000FB::installCaps(patcher,1,start,sizeof(table)-1,&table,first,nullptr,true));
    assert(table.deviceId==0x6798 && table.ddiCaps==original && !patcher.routed);
    assert(X6000FB::installCaps(patcher,1,start,sizeof(table),&table,first,nullptr,true));
    assert(table.deviceId==first.deviceId && table.ddiCaps==vega && table.skeleton==original);
    assert(!X6000FB::installCaps(patcher,1,start,sizeof(table),&table,second,nullptr,true));
    for(const auto& entry:{first,second}){
        UInt8 data[0x2c]{};
        const UInt32 fields[]={entry.deviceId,entry.revision,entry.familyId,entry.extRevision};
        memcpy(data+0x18,fields,sizeof(fields));
        data[0x2b]=entry.pciRevision;
        const UInt32* initial=original;
        memcpy(data+0x10,&initial,sizeof(initial));
        for(auto off:{0x18,0x1c,0x20,0x24,0x2b}){
            data[off]^=1;
            assert(!FramebufferCaps::assign(data,first) && !FramebufferCaps::assign(data,second));
            assert(RadeonImage::read<const UInt32*>(data,0x10)==original);
            data[off]^=1;
        }
        assert(FramebufferCaps::assign(data,first) || FramebufferCaps::assign(data,second));
        assert(RadeonImage::read<const UInt32*>(data,0x10)==entry.ddiCaps);
        assert(!FramebufferCaps::assign(nullptr,entry) && !FramebufferCaps::assign(data,{}));
    }
}
static void checkLookup(std::vector<UInt8>& fb){
    RadeonImage::Window view{fb.data(),fb.size()};
    auto* table=reinterpret_cast<CAILAsicCapsEntry*>(view.find(kCailAsicCapsTableHWLibsPattern));
    const auto snapshot=fb;
    auto* method=FramebufferCaps::lookup(view,table);
    assert(method && snapshot==fb);
    KernelPatcher patcher;
    static const UInt32 n21[]={1},n23[]={2};
    const CAILAsicCapsEntry first{0x8f,0x73a5,0,0x28,0x21,n21,nullptr};
    const CAILAsicCapsEntry second{0x8f,0x73e3,1,0x3d,0x23,n23,nullptr};
    assert(!X6000FB::installCaps(patcher,1,image(fb).start,fb.size(),table,first,&first,false));
    assert(X6000FB::installCaps(patcher,1,image(fb).start,fb.size(),table,first,&second,false));
    assert(patcher.destination==reinterpret_cast<uintptr_t>(method) && patcher.routed && snapshot==fb);
    UInt8 data[0x2c]{};
    assert(!patcher.routed(data) && KernelPatcher::calls==1);
    for(const auto& entry:{second,first,second}){
        const UInt32 fields[]={entry.deviceId,entry.revision,entry.familyId,entry.extRevision};
        memcpy(data+0x18,fields,sizeof(fields));
        data[0x2b]=entry.pciRevision;
        assert(patcher.routed(data) && RadeonImage::read<const UInt32*>(data,0x10)==entry.ddiCaps);
    }
    assert(KernelPatcher::calls==1 && snapshot==fb);

    const auto original = *table;
    NRed::recovery = true;
    for (const UInt32 device : {0x15D8U, 0x15DDU, 0x15E7U, 0x1636U, 0x1638U, 0x164CU}) {
        KernelPatcher recoveryPatcher;
        const CAILAsicCapsEntry apu{AMD_FAMILY_RAVEN,device,1,0xA2,0xC1,n21,nullptr};
        assert(X6000FB::installCaps(recoveryPatcher,1,image(fb).start,fb.size(),table,apu,nullptr,true));
        assert(!recoveryPatcher.routed && table->deviceId==device && table->ddiCaps==n21);
        assert(table->skeleton==original.skeleton);
        *table = original;
        assert(snapshot==fb);
    }
    KernelPatcher naviRecoveryPatcher;
    assert(X6000FB::installCaps(naviRecoveryPatcher,1,image(fb).start,fb.size(),table,first,nullptr,true));
    assert(naviRecoveryPatcher.routed && snapshot==fb);
    NRed::recovery = false;

    for(unsigned off:{0,14,0x27,0x38,0x41,0x4a,0x5a,0x68}){
        method[off]^=1;
        assert(!FramebufferCaps::lookup(view,table));
        method[off]^=1;
    }
    assert(!FramebufferCaps::lookup(view,table+1));
    const auto end=reinterpret_cast<const UInt8*>(table)-fb.data()+RadeonImage::read<UInt32>(method,0x27);
    view.size=end-1;
    assert(!FramebufferCaps::lookup(view,table));
    const auto tableOffset=reinterpret_cast<const UInt8*>(table)-fb.data();
    fb.insert(fb.end(),snapshot.begin(),snapshot.end());
    view={fb.data(),fb.size()};
    table=reinterpret_cast<CAILAsicCapsEntry*>(fb.data()+tableOffset);
    assert(!FramebufferCaps::lookup(view,table));
}
static void synthetic(Family family, unsigned version){
    std::vector<UInt8> data;
    auto append=[&](const auto& pattern){
        data.insert(data.end(),pattern,pattern+sizeof(pattern));
        data.insert(data.end(),32,0xCC);
    };
    if(family==Family::Navi21){
        if(version==20)append(kSmu1107CheckFwVersionNavi21Original);
        else append(kSmu1107CheckFwVersionNavi21Original_12);
    }else append(kSmu1107CheckFwVersionOriginal);
    if(family==Family::Navi22){
        append(kGcSwInitOriginal);
        if(version>=24){
            append(kGcSetFwEntryInfoOriginal14_4);append(kPspSwInit1Original14_4);
            append(kPspSwInit2Original14_4);append(kPspSwInit3Original14_4);append(kSdmaInitFunctionPointerOriginal14_4);
        }else{
            append(kGcSetFwEntryInfoOriginal);append(kPspSwInit1Original);
            append(kPspSwInit2Original);append(kPspSwInit3Original);
            if(version>=22)append(kSdmaInitFunctionPointerOriginal);
        }
    }
    const auto original=data;
    PatchPlan plan(image(data));
    assert(planHWLibs(plan,family,version==20,version>=22,version>=24));
    assert(plan.verify() && data==original);
    data[0]^=1;
    assert(!plan.verify());
    data[0]^=1;
    assert(plan.verify());
    plan.apply();
    assert(data!=original && !plan.verify());
    data=original;
    data.insert(data.end(),original.begin(),original.end());
    PatchPlan duplicate(image(data));
    assert(!planHWLibs(duplicate,family,version==20,version>=22,version>=24));
}
static void copies(){
    std::vector<UInt8> data(512,0xCC);
    UInt8 copy[]={0x4C,0x8B,0xBF,0x48,0x0B,0,0,
        0x48,0x8D,0x35,0,0,0,0,0xBA,0x70,0x10,0,0,0x4C,0x89,0xFF,0xE8,0,0,0,0};
    memcpy(data.data(),copy,sizeof(copy));
    PatchPlan plan(image(data));
    assert(!plan.redirectFirmware(0x1070,~0U,data.data()+64,0x11C0,0xB48,0));
    assert(!plan.redirectFirmware(0x1070,~0U,data.data()+64,0x11C0,0xAF8,0x100000));
    assert(plan.redirectFirmware(0x1070,~0U,data.data()+64,0x11C0,0xB48,0x100000));
    assert(!plan.redirectFirmware(0x1070,~0U,data.data()+64,0x11C0,0xB48,0x100000));
    data[21]^=1;
    assert(!plan.verify());
    data[21]^=1;
    plan.apply();
    assert(RadeonImage::read<UInt32>(data.data(),15)==0x11C0);
    assert(RadeonImage::read<SInt32>(data.data(),10)==64-14);
    data.resize(20);
    PatchPlan truncated(image(data));
    assert(!truncated.redirectFirmware(0x11C0,~0U,data.data(),4,0xB48,0));
}
static std::vector<UInt8> readFile(const char* path){
    std::ifstream file(path,std::ios::binary);
    assert(file.good());
    return {std::istreambuf_iterator<char>(file),{}};
}
static void native(const char* path, Family family, size_t allocOffset){
    auto data=readFile(path);
    const auto n21=family==Family::Navi21;
    const UInt32 offset=n21?0xAF8:0xB48;
    const auto boot=bootFirmware(family);
    const auto size=data.size();
    data.resize(size+0x100000);
    RadeonImage::Window view{data.data(),size};
    const auto* alloc=view.find(kCailAsicCapsTableHWLibsPattern);
    assert(alloc && view.find(kDeviceCapabilityTblPattern) && view.find(kDeviceTypeTablePattern));
    assert(view.unique(kPspCmdKmSubmitPattern14_4,sizeof(kPspCmdKmSubmitPattern14_4),kPspCmdKmSubmitMask14_4));
    assert(view.unique(kSmu1107SendMessageWithParameterPattern14_4,sizeof(kSmu1107SendMessageWithParameterPattern14_4),
        kSmu1107SendMessageWithParameterPatternMask14_4));
    auto mapped=image(data);
    assert(allocOffset<size);
    const auto method=mapped.method(mapped.start+allocOffset,0x100);
    const auto capacity=pspCapacity(method,offset);
    assert(capacity==0x100000);
    assert(!pspCapacity(method,n21?0xB48:0xAF8));
    PatchPlan plan({reinterpret_cast<uintptr_t>(data.data()),size});
    assert(planHWLibs(plan,family,false,true,true));
    size_t cursor=size;
    auto redirect=[&](Blob blob,UInt32 length, UInt32 mask=~0U){
        assert(cursor+blob.size<=data.size());
        memcpy(data.data()+cursor,blob.data,blob.size);
        const auto result=plan.redirectFirmware(length,mask,data.data()+cursor,blob.size,offset,capacity);
        cursor+=blob.size;
        return result;
    };
    assert(redirect(boot.keyDatabase,n21?0x1310:0x1070));
    assert(redirect(boot.sos,0x14350));
    assert(redirect(boot.systemDriver,n21?0x770:0x10790,n21?0xFFFC0FFF:0xFFFF0FFF));
    assert(redirect(boot.tos,0x3A0));
    assert(plan.verify());
    plan.apply();
    assert(!plan.verify());
}
int main(int argc,char** argv){
    for(auto family:{Family::Navi21,Family::Navi22,Family::Navi23})
        for(unsigned version=family==Family::Navi21?20:21;version<=25;++version)synthetic(family,version);
    video();
    callbacks();
    copies();
    if(argc==8){
        native(argv[1],Family::Navi21,std::stoul(argv[5]));
        native(argv[2],Family::Navi22,std::stoul(argv[6]));
        native(argv[2],Family::Navi23,std::stoul(argv[6]));
        auto accelerator=readFile(argv[3]);PatchPlan plan(image(accelerator));
        assert(plan.add(kHwlConvertChipFamilyOriginal,kHwlConvertChipFamilyPatched,kHwlConvertChipFamilyOriginalMask));
        auto mapped=image(accelerator);
        const auto hwInfo=mapped.start+std::stoul(argv[7]);
        auto* entry=videoInfoEntry(mapped,hwInfo);
        assert(entry && reinterpret_cast<uintptr_t>(entry)==hwInfo+9);
        assert(mapped.method(hwInfo+9).find("\x41\x0F\xB7\x07\x89\x43\x04"));
        auto fb=readFile(argv[4]);checkLookup(fb);
        puts("PASS native X6800/X6810, PSP allocation and four boot images per ASIC, X6000 and framebuffer");
    }
    puts("PASS Navi patch selection, ambiguity, capacity, bounds and revalidation");
}
'''
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / 'IOKit').mkdir()
    (work / 'IOKit/IOTypes.h').write_text('''#pragma once
#include <cstdint>
using UInt8=uint8_t; using UInt16=uint16_t; using UInt32=uint32_t; using UInt64=uint64_t;
''')
    (work / 'test.cpp').write_text(prepare(work, source.replace('INSTALL_CAPS', pattern + install)))
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-O1', '-Wall', '-Wextra', '-Werror',
                    '-Wno-c23-extensions', '-fsanitize=address,undefined', '-I', str(work),
                    '-I', str(ROOT / 'NootedRed'), str(work / 'test.cpp'), '-o', str(work / 'test')],
                   check=True, timeout=60)
    paths = []
    if args.native:
        from kext_binary import driver
        paths = [driver('AMDRadeonX' + name) for name in ('6800HWLibs', '6810HWLibs', '6000', '6000Framebuffer')]
        from test_vcn_recovery import image
        for path in paths[:3]:
            names, _, read = image(path)
            name = ('__ZN35AMDRadeonX6000_AMDAccelVideoContext9getHWInfoEP13sHardwareInfo'
                    if path == paths[2] else '_psp_allocate_private_mem')
            method = read(names[name], 0x100)
            binary = path.read_bytes()
            assert binary.count(method) == 1
            paths.append(str(binary.index(method)))
    subprocess.run([work / 'test', *paths], check=True, timeout=60)
