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
struct IOPCIDevice: IOService {};
struct IOMemoryMap: IOService {};
''')
    (work / 'probe.cpp').write_text(r'''
#include <GPUContext.hpp>
#include <cassert>
#include <initializer_list>
using namespace ASICProfile;
int main(){
    IOPCIDevice a,b,c;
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
''')
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', '-I', str(work), '-I', str(ROOT / 'NootedRed'),
                    str(work / 'probe.cpp'), '-o', str(work / 'probe')], check=True, timeout=60)
    subprocess.run([str(work / 'probe')], check=True, timeout=60)
    print('PASS Vega/Navi profiles, provider ownership, image isolation and lifetime')
