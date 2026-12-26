"""核对设备归属、修订号、共享补丁隔离和 PCI 引用寿命。"""
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / 'IOKit/pci').mkdir(parents=True)
    (work / 'IOKit/IOTypes.h').write_text('''#pragma once
#include <cstdint>
using UInt8=uint8_t; using UInt16=uint16_t; using UInt32=uint32_t; using UInt64=uint64_t;
''')
    (work / 'IOKit/pci/IOPCIDevice.h').write_text('''#pragma once
struct IOService {
    int refs=0;
    IOService* parent=nullptr;
    IOService* getProvider(){return parent;}
    void retain(){++refs;}
    void release(){--refs;}
};
constexpr unsigned kIOPCIConfigBaseAddress5=5, kIOMapInhibitCache=1, kIOMapAnywhere=2;
struct IOMemoryMap: IOService {
    UInt32 words[0x3000]{};
    unsigned length=sizeof(words);
    UInt32* getVirtualAddress(){return words;}
    unsigned getLength(){return length;}
};
struct IOPCIDevice: IOService {
    IOMemoryMap* bar{};
    UInt32 code=0x030000,vendor=0x1002;
    bool inactive=false;
    bool isInactive() const{return inactive;}
    void setMemoryEnable(bool){}
    void setBusMasterEnable(bool){}
    IOMemoryMap* mapDeviceMemoryWithRegister(unsigned reg, unsigned flags){
        if(reg!=5 || flags!=3 || !bar)return nullptr;
        bar->retain();return bar;
    }
};
''')
    driver = (ROOT / 'NootedRed/Navi/NaviDriver.cpp').read_text()
    callbacks = driver[driver.index('    struct LibState'):driver.index('    template<typename T>')]
    nred = (ROOT / 'NootedRed/NRed.cpp').read_text()
    inventory = nred[nred.index('bool GPURegistry::matchesDeviceTree()'):nred.index('void NRed::processPatcher()')]
    injector = (ROOT / 'NootedRed/DriverInjector.cpp').read_text()
    match = injector[injector.index('UInt8 Navi::Targets::pciMatch'):injector.index('void DriverInjector::processPatcher')]
    mmio = nred[nred.index('bool GPUContext::mapRegisters()'):nred.index('void NRed::hwLateInit()')]
    (work / 'probe.cpp').write_text(r'''
#include <cstdio>
#include <cstring>
#include <GPUContext.hpp>
#include <GPUDriversAMD/RavenIPOffset.hpp>
#include <Regs/GC.hpp>
#include <Regs/NBIO.hpp>
#include <cassert>
#include <initializer_list>
namespace KernelDisplayEvidence {
    unsigned published=0;
    void recordGFX9(UInt16 id,UInt8,UInt16 rev,UInt16,UInt8,UInt64 fb){
        assert(id==0x15DD && rev==9 && fb==0xAB000000ULL);
    }
    void publish(){++published;}
}
#define OSDynamicCast(type, obj) static_cast<type*>(obj)
constexpr int gIODTPlane=1, kIORegistryIterateRecursively=2;
struct IORegistryIterator {
    IOPCIDevice* items[5]{};
    unsigned index=0, releases=0;
    bool valid=true;
    static IORegistryIterator* iterateOver(int,int);
    IOPCIDevice* getNextObject(){return items[index++];}
    bool isValid() const{return valid;}
    void release(){++releases;}
};
static IORegistryIterator* tree;
IORegistryIterator* IORegistryIterator::iterateOver(int,int){
    if(tree)tree->index=0;
    return tree;
}
namespace WIOKit {
    enum VendorID { ATIAMD=0x1002 };
    bool getOSDataValue(IOPCIDevice* pci,const char* name,UInt32& value){
        value=!strcmp(name,"vendor-id")?pci->vendor:pci->code;
        return value!=0xffffffff;
    }
}
MMIO_METHODS
using namespace ASICProfile;
#include <GPUDriversAMD/CAIL/Result.hpp>
#include <Navi/Firmware.hpp>
#include <vector>
using mach_vm_address_t=uintptr_t;
using IOReturn=unsigned;
constexpr IOReturn kIOReturnSuccess=0;
constexpr int MACOS_13=22;
int currentKernelVersion(){return 25;}
template<typename T> T FunctionCast(T,uintptr_t address){return reinterpret_cast<T>(address);}
template<typename T> T& getMember(void* ctx,size_t offset){
    return *reinterpret_cast<T*>(static_cast<UInt8*>(ctx)+offset);
}
struct NRed {
    Navi::Targets selected;
    static NRed& singleton(){static NRed instance;return instance;}
    auto& naviTargets(){return selected;}
};
namespace Navi {
CALLBACKS
    static CAILResult original21(void*,void*,void*,void*){return kCAILResultOK;}
    static CAILResult original23(void*,void*,void*,void*){return kCAILResultUnsupported;}
    static const char* nativeMatch(IOService*){return "native";}
    static IOReturn nativeInfo(IOService* ctx,void*){return ctx?0:1;}
    static CAILResult originalSMU(void*,UInt32,UInt32){return kCAILResultFailed;}
    void run(){
        IOPCIDevice a,b,c;
        GPURegistry registry;
        registry.observe(&a,0x1002,0x73A5,1,false);
        registry.observe(&b,0x1002,0x73E3,2,false);
        NRed::singleton().selected=registry.selectNavi(25,true);
        orgMatch=reinterpret_cast<uintptr_t>(nativeMatch);
        IOService service;
        service.parent=&b;
        assert(!strcmp(matchProperty(&service),"Load6810"));
        service.parent=&a;
        assert(!strcmp(matchProperty(&service),"Load6800"));
        service.parent=&c;
        assert(!strcmp(matchProperty(&service),"native"));
        service.parent=nullptr;
        assert(!strcmp(matchProperty(&service),"native"));
        assert(enumeratedRevision(nullptr)==0x3C);
        orgHWInfo=reinterpret_cast<uintptr_t>(nativeInfo);
        for(auto id:{0x73A5U,0x73E3U,0x731FU}){
            UInt32 info[3]={0x8888,id,0xDDDD};
            accelReady=false;
            assert(!getHWInfo(&service,info) && info[1]==id);
            accelReady=true;
            assert(getHWInfo(nullptr,info)==1 && info[1]==id);
            assert(!getHWInfo(&service,info) && info[0]==0x8888 && info[2]==0xDDDD);
            assert(info[1]==(id==0x73A5?donorID(Family::Navi21):id==0x73E3?donorID(Family::Navi23):id));
        }

        constexpr UInt32 capacity=0x100000;
        state6800={reinterpret_cast<uintptr_t>(original21),0,capacity,Family::Navi21,true};
        state6810={reinterpret_cast<uintptr_t>(original23),reinterpret_cast<uintptr_t>(originalSMU),
                   capacity,Family::Navi23,false};
        alignas(8) UInt8 ctx[0xB50]{};
        std::vector<UInt8> left(capacity,0),right(capacity,0);
        getMember<UInt8*>(ctx,0xAF8)=left.data();
        getMember<UInt8*>(ctx,0xB48)=right.data();
        getMember<UInt64>(ctx,0xAD8)=capacity;
        getMember<UInt64>(ctx,0xB28)=capacity;
        UInt32 cmd[]={kPSPCommandLoadIPFW,0,0,0,2};
        assert(submit<state6810>(ctx,cmd,nullptr,nullptr)==kCAILResultUnsupported && !cmd[3]);
        assert(submit<state6800>(ctx,cmd,nullptr,nullptr)==kCAILResultOK);
        assert(cmd[3]==sizeof(gc_10_3_ce_ucode) && !memcmp(left.data(),gc_10_3_ce_ucode,cmd[3]));
        state6810.ready=true;
        const auto saved=left;
        assert(submit<state6810>(ctx,cmd,nullptr,nullptr)==kCAILResultUnsupported);
        assert(cmd[3]==sizeof(gc_10_3_4_ce_ucode) && !memcmp(right.data(),gc_10_3_4_ce_ucode,cmd[3]) && saved==left);
        state6800.ready=false;
        cmd[3]=0;
        assert(submit<state6800>(ctx,cmd,nullptr,nullptr)==kCAILResultOK && !cmd[3]);
        getMember<UInt64>(ctx,0xB28)=capacity-1;
        assert(submit<state6810>(ctx,cmd,nullptr,nullptr)==kCAILResultUnsupported && !cmd[3]);
        getMember<UInt64>(ctx,0xB28)=capacity;
        cmd[3]=capacity+1;
        assert(submit<state6810>(ctx,cmd,nullptr,nullptr)==kCAILResultUnsupported && cmd[3]==capacity+1);
        state6810.family=Family::Navi22;
        assert(sendSMU<state6810>(ctx,0x2a,0x10000)==kCAILResultOK);
        assert(sendSMU<state6810>(ctx,0x2a,0)==kCAILResultFailed);
        NRed::singleton().selected={};
    }
}
int main(){
    Navi::run();
    IOPCIDevice a,b,c;
    IOMemoryMap vega,navi;
    {
        GPURegistry reg;
        reg.observe(&a,0x1002,0x73A2,1,false);
        assert(!reg.matchesDeviceTree());
        IORegistryIterator it{{&a,&b,&c}};
        tree=&it;
        c.vendor=0x8086;
        assert(!reg.matchesDeviceTree() && it.releases==1);
        b.inactive=true;
        assert(reg.matchesDeviceTree());
        b.inactive=false;
        b.code=0x040300;
        assert(reg.matchesDeviceTree());
        b.code=0x030200;
        assert(!reg.matchesDeviceTree());
        reg.observe(&b,0x1002,0x73E1,1,false);
        assert(reg.matchesDeviceTree());
        it.valid=false;
        assert(!reg.matchesDeviceTree());
        it.valid=true;
        c.vendor=0xffffffff;
        assert(!reg.matchesDeviceTree());
        c.vendor=0x1002;
        it.items[1]=nullptr;
        assert(!reg.matchesDeviceTree() && it.releases==8);
        it.items[1]=&a;
        it.items[2]=nullptr;
        assert(!reg.matchesDeviceTree());
        it.items[1]=&b;
        it.items[2]=&c;
        c.code=0xffffffff;
        assert(!reg.matchesDeviceTree());
        c.code=0x030000;
        tree=nullptr;
    }
    {
        GPURegistry reg;
        reg.observe(&a,0x1002,0x15DD,1,true);
        reg.observe(&b,0x1002,0x73DF,2,false);
        auto* igpu=reg.find(&a);
        auto* dgpu=reg.find(&b);
        assert(igpu && dgpu && !igpu->mapRegisters() && !dgpu->mapRegisters());
        a.bar=&vega;b.bar=&navi;
        vega.words[NBIO_BASE_2+RCC_DEV0_EPF0_STRAP0]=9U<<24;
        vega.words[GC_BASE_0+MC_VM_FB_OFFSET]=0xAB;
        navi.words[0xD31]=3U<<24;
        navi.words[GC_BASE_0+MC_VM_FB_OFFSET]=0xDEAD;
        navi.length=PCIE_DATA2*sizeof(UInt32);
        assert(!dgpu->mapRegisters() && !navi.refs);
        navi.length=sizeof(navi.words);
        assert(dgpu->mapRegisters() && igpu->mapRegisters() && igpu->mapRegisters());
        assert(vega.refs==1 && navi.refs==1 && KernelDisplayEvidence::published==1);
        assert(igpu->getDevRevision()==9 && igpu->getEnumRevision()==0x79);
        assert(dgpu->getDevRevision()==3 && dgpu->getEnumRevision()==0x32 && !dgpu->getFbOffset());
        navi.words[PCIE_DATA2]=0xA5;
        assert(dgpu->readReg32(0x3000)==0xA5 && navi.words[PCIE_INDEX2]==0x3000 && !vega.words[PCIE_INDEX2]);
    }
    assert(!vega.refs && !navi.refs && !a.refs && !b.refs);
    for(bool reverse:{true,false}){
        for(const auto& left:NaviDevices){
            for(const auto& right:NaviDevices){
                GPURegistry reg;
                reg.observe(&a,0x1002,reverse?right.deviceID:left.deviceID,1,false);
                reg.observe(&b,0x1002,reverse?left.deviceID:right.deviceID,2,false);
                const bool allowed=(left.family==Family::Navi21 && right.family==Family::Navi23) ||
                                   (right.family==Family::Navi21 && left.family==Family::Navi23);
                const auto targets=reg.selectNavi(25,true);
                assert(!reg.selectNavi(24,true) && !reg.selectNavi(25,false));
                assert(bool(targets)==allowed && targets.paired()==allowed && !targets.exclusive);
                if(!allowed)continue;
                assert(targets.x6800->getASICProfile().family==Family::Navi21);
                assert(targets.x6810->getASICProfile().family==Family::Navi23);
                assert(targets.forProvider(&a)==reg.find(&a) && targets.forProvider(&b)==reg.find(&b));
                assert(!targets.forProvider(&c) && !targets.forProvider(nullptr));
                assert(targets.videoDeviceID(targets.x6800->getDeviceID())==0x73BF);
                assert(targets.videoDeviceID(targets.x6810->getDeviceID())==0x73FF);
                assert(targets.videoDeviceID(0x173E0)==0x173E0 && targets.videoDeviceID(0x731F)==0x731F);
                char match[22], ids[22];
                snprintf(ids,sizeof(ids),"0x%04X1002 0x%04X1002",targets.x6800->getDeviceID(),targets.x6810->getDeviceID());
                assert(targets.pciMatch(ids,match)==3 && !strcmp(ids,match));
                assert(targets.pciMatch(ids+11,match)==2 && !strcmp(ids+11,match));
                ids[10]=0;
                assert(targets.pciMatch(ids,match)==1 && !strcmp(ids,match));
                assert(!targets.pciMatch(nullptr,match) && !targets.pciMatch("0x73A210020 10x73E01002",match));
                reg.observe(&c,0x1002,0x1636,0,true);
                assert(!reg.selectNavi(25,true));
            }
        }
    }
    {
        GPURegistry reg;
        reg.observe(&a,0x1002,0x73A2,0,false);
        reg.observe(&b,0x1002,0x73FF,0xDF,false);
        assert(!reg.selectNavi(25,true));
    }
    for(const auto& hw:Devices){
        GPURegistry reg;
        reg.observe(&a,0x1002,hw.deviceID,0x80,true);
        reg.observe(&a,0x1002,hw.deviceID,0x80,true);
        reg.observe(&b,0x8086,0x73DF,0,false);
        assert(reg.exclusive()==reg.find(&a) && !reg.find(&b) && a.refs==1);
        assert(reg.exclusive()->getASICProfile().memory()==Memory::UMA);
        assert(!reg.exclusive()->getASICProfile().allowsNavi(25,true));
        reg.observe(&c,0x1002,0x73FF,0,false);
        assert(!reg.exclusive() && reg.find(&a)!=reg.find(&c));
        auto targets=reg.selectNavi(25,true);
        assert(!targets.exclusive && !targets.paired() && targets.first()==reg.find(&c));
        assert(!targets.forProvider(&a) && !reg.selectNavi(25,false) && !reg.selectNavi(24,true));
    }
    assert(!a.refs && !c.refs);
    for(auto id:{0x73A2,0x73A3,0x73A5,0x73AB,0x73AF,0x73BF,0x73DF,0x73E0,0x73E1,0x73E3,0x73EF,0x73FF}){
        GPURegistry reg;
        assert(!reg.exclusive() && !find(id));
        reg.observe(&a,0x1002,id,0xC1,false);
        auto* first=reg.exclusive();
        assert(first && first->getDeviceID()==id);
        const auto& hw=first->getASICProfile();
        const auto selected=reg.selectNavi(25,true);
        assert(selected.first()==first && selected.exclusive && !selected.paired());
        assert(!hw.allowsNavi(25,false) && !hw.allowsNavi(26,true) && !hw.allowsNavi(19,true));
        assert(hw.allowsNavi(20,true)==(id<0x73DF) && hw.allowsNavi(21,true) && hw.allowsNavi(25,true));
        assert(hw.video==VideoIP::VCN3 && hw.memory()==Memory::VRAM);
        assert(hw.family==(id<0x73DF?Family::Navi21:id==0x73DF?Family::Navi22:Family::Navi23));
        assert(hw.resolveRevision(9,0xDF).enumerated==(id<0x73DF?0x28:id==0x73DF?0x32:0x3C));
        reg.observe(&b,0x1002,id,0xDF,false);
        auto* second=reg.find(&b);
        assert(!reg.exclusive() && first!=second && first==reg.find(&a));
        assert(second->getEnumRevision()==(id<0x73DF?0x28:0x32));
        assert(second->getPciRevision()==0xDF && first->getPciRevision()==0xC1);
    }
    for(auto id:{0,0x731F,0x7422,0xFFFF,0x1636}){
        GPURegistry reg;
        reg.observe(&b,0x1002,id,0,false);
        reg.observe(&a,0x1002,0x1638,0,true);
        assert(!reg.find(&b) && reg.find(&a) && !reg.exclusive() && !reg.selectNavi(25,true));
        GPURegistry unknown;
        unknown.observe(&a,0x1002,0x73E0,0,false);
        unknown.observe(&b,0x1002,id,0,false);
        assert(!unknown.selectNavi(25,true));
    }
    assert(!a.refs && !b.refs && !c.refs);
}
'''.replace('MMIO_METHODS', mmio + match + inventory).replace('CALLBACKS', callbacks))
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror', '-Wno-c23-extensions',
                    '-fsanitize=address,undefined', '-I', str(work), '-I', str(ROOT / 'NootedRed'),
                    str(work / 'probe.cpp'), '-o', str(work / 'probe')], check=True, timeout=60)
    subprocess.run([str(work / 'probe')], check=True, timeout=60)
    print('PASS Vega/Navi profiles, provider ownership, PCI matching, X6000 callbacks, independent PSP buffers and lifetime')
