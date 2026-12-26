"""核对 NootRX 的 PCI 匹配、固件选择及驱动 ABI。"""
import plistlib
from pathlib import Path
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
SRC = ROOT / 'NootedRed'
N21 = {0x73A2, 0x73A3, 0x73A5, 0x73AB, 0x73AF, 0x73BF}
N23 = {0x73DF, 0x73E0, 0x73E1, 0x73E3, 0x73EF, 0x73FF}

for suffix in ('', 'Framebuffer', 'Framebuffer_BigSur', 'HWServices'):
    bundle = 'com.apple.kext.AMDRadeonX6000' + suffix
    xml = (SRC / 'Personalities/Navi' / (bundle + '.xml')).read_bytes()
    groups = {}
    for personality in plistlib.loads(b'<plist version="1.0">' + xml + b'</plist>'):
        assert personality['CFBundleIdentifier'] == bundle.removesuffix('_BigSur')
        ids = set()
        for raw in personality['IOPCIMatch'].split():
            assert int(raw, 16) & 0xffff == 0x1002
            ids.add(int(raw, 16) >> 16)
        if 'Navi21' in personality['IOClass']:
            assert ids == N21
        if 'Navi23' in personality['IOClass']:
            assert ids == N23
        groups.setdefault(personality['IOMatchCategory'], set()).update(ids)
    assert groups and all(ids == (N21 if suffix.endswith('_BigSur') else N21 | N23) for ids in groups.values())

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    (work / 'IOKit').mkdir()
    (work / 'IOKit/IOTypes.h').write_text('''#pragma once
#include <cstddef>
#include <cstdint>
#include <cstring>
using UInt8=uint8_t; using UInt16=uint16_t; using UInt32=uint32_t; using UInt64=uint64_t;
''')
    (work / 'test.cpp').write_text(r'''
#include <cassert>
#include <initializer_list>
#include <Navi/Firmware.hpp>
#include <Navi/GoldenSettings.hpp>
#include <GPUDriversAMD/CAIL/ASICCaps.hpp>
#include <GPUDriversAMD/CAIL/DevCaps.hpp>
using namespace Navi;
static_assert(sizeof(CAILAsicCapsEntry)==40 && offsetof(CAILAsicCapsEntry,ddiCaps)==24);
static_assert(sizeof(CAILAsicCapsInitEntry)==56 && sizeof(AMDDeviceCapabilities)==80);
static_assert(sizeof(CAILIPGoldenRegisters)==16 && kCAILHWBlockGC==11);
static_assert(kPSPFirmwareVCN1==0x2A && kPSPFirmwareDMCUB==0x23);
int main(){
    for(auto family:{Family::Navi21, Family::Navi22, Family::Navi23}){
        const auto boot=bootFirmware(family);
        assert(boot.keyDatabase.size && boot.sos.size && boot.systemDriver.size && boot.tos.size);
        for(unsigned id=0;id<=0xff;++id){
            const auto blob=ipFirmware(family,id);
            const bool needed=(id>=1 && id<=8)||id==11||id==12||id==14||(id>=22 && id<=27)||
                (id>=30 && id<=32)||((id==33||id==34)&&family==Family::Navi21)||id==35||id==42;
            assert(needed==bool(blob.size) && needed==bool(blob.data));
        }
        assert(ipFirmware(family,14).data==ipFirmware(family,42).data);
        assert(ipFirmware(family,5).data==ipFirmware(family,6).data);
        assert(ipFirmware(family,7).data==ipFirmware(family,8).data);
    }
    assert(ipFirmware(Family::Navi21,2).data==gc_10_3_ce_ucode);
    assert(ipFirmware(Family::Navi22,2).data==gc_10_3_2_ce_ucode);
    assert(ipFirmware(Family::Navi23,2).data==gc_10_3_4_ce_ucode);
    assert(!ipFirmware(Family::Renoir,1).data && !bootFirmware(Family::Raven).sos.data);
    UInt8 data[0x900]{};
    memcpy(data+0x8DB,"AMD RAP Application",20);
    assert(applicationFirmware(data,sizeof(data)).data==psp_rap);
    assert(!applicationFirmware(data,0x8DB+19).data);
    data[0x8DB]='?';
    assert(!applicationFirmware(data,sizeof(data)).data);
}
''')
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror', '-Wno-c23-extensions',
                    '-fsanitize=address,undefined', '-I', str(work), '-I', str(SRC),
                    str(work / 'test.cpp'), '-o', str(work / 'test')], check=True, timeout=60)
    subprocess.run([str(work / 'test')], check=True, timeout=60)
    print('PASS Navi personalities, firmware selection and CAIL layouts')
