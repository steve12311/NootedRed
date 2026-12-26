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
struct IOService { int refs=0; void retain(){++refs;} void release(){--refs;} };
constexpr unsigned kIOPCIConfigBaseAddress5=5, kIOMapInhibitCache=1, kIOMapAnywhere=2;
struct IOMemoryMap: IOService {
    UInt32 words[0x3000]{};
    unsigned length=sizeof(words);
    UInt32* getVirtualAddress(){return words;}
    unsigned getLength(){return length;}
};
struct IOPCIDevice: IOService {
    IOMemoryMap* bar{};
    void setMemoryEnable(bool){}
    void setBusMasterEnable(bool){}
    IOMemoryMap* mapDeviceMemoryWithRegister(unsigned reg, unsigned flags){
        if(reg!=5 || flags!=3 || !bar)return nullptr;
        bar->retain();return bar;
    }
};
''')
    nred = (ROOT / 'NootedRed/NRed.cpp').read_text()
    mmio = nred[nred.index('bool GPUContext::mapRegisters()'):nred.index('void NRed::hwLateInit()')]
    (work / 'probe.cpp').write_text(r'''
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
MMIO_METHODS
using namespace ASICProfile;
int main(){
    IOPCIDevice a,b,c;
    IOMemoryMap vega,navi;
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
    }
    assert(!a.refs && !c.refs);
    for(auto id:{0x73A2,0x73A3,0x73A5,0x73AB,0x73AF,0x73BF,0x73DF,0x73E0,0x73E1,0x73E3,0x73EF,0x73FF}){
        GPURegistry reg;
        assert(!reg.exclusive() && !find(id));
        reg.observe(&a,0x1002,id,0xC1,false);
        auto* first=reg.exclusive();
        assert(first && first->getDeviceID()==id);
        const auto& hw=first->getASICProfile();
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
        assert(!reg.find(&b) && reg.find(&a) && !reg.exclusive());
    }
    assert(!a.refs && !b.refs && !c.refs);
}
'''.replace('MMIO_METHODS', mmio))
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I', str(work), '-I', str(ROOT / 'NootedRed'),
                    str(work / 'probe.cpp'), '-o', str(work / 'probe')], check=True, timeout=60)
    subprocess.run([str(work / 'probe')], check=True, timeout=60)
    print('PASS Vega/Navi profiles, provider ownership, image isolation and lifetime')
