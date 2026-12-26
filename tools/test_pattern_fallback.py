"""用非零栈填充验证 framebuffer 在缺少符号时能从映像起点搜索。"""
from pathlib import Path
import subprocess
import tempfile

from radeon_image_fixture import prepare

ROOT = Path(__file__).resolve().parents[1]
source = r'''
#include <cassert>
#include <cstdint>
#include <cstring>
using UInt8=uint8_t;
using UInt64=uint64_t;
using SInt8=int8_t;
using SInt32=int32_t;
using SInt64=int64_t;
using mach_vm_address_t=uintptr_t;
#define assertf(condition, ...) assert(condition)
#define DBGLOG(...)
#define SYSLOG(...)
struct KernelPatcher {
    struct SolveRequest { const char* symbol; uintptr_t* address;
        SolveRequest(const char* name,uintptr_t& result):symbol(name),address(&result){} };
    struct RouteRequest { const char* symbol; uintptr_t from=0,to,*org;
        RouteRequest(const char* name,uintptr_t callback,uintptr_t& result):symbol(name),to(callback),org(&result){} };
    struct KextInfo {};
    struct LookupPatch { KextInfo* kext; const UInt8* find; const UInt8* replace; size_t size,count; };
    void clearError(){}
    uintptr_t solveSymbol(size_t,const char*,uintptr_t=0,size_t=0,bool=false){return 0;}
    uintptr_t routeFunction(uintptr_t from,uintptr_t,bool){return from;}
};
#include <PenguinWizardry/PatcherPlus.hpp>
METHODS
int main(){
    using namespace PenguinWizardry;
    KernelPatcher patcher;
    alignas(8) UInt8 data[]={0x55,0x48,0x89,0xE8,1,0,0,0,0x90,0xC3};
    const UInt8 pattern[]={0x55,0x48,0x89,0xE8};
    const auto p=reinterpret_cast<uintptr_t>(data);
    uintptr_t table=0,target=0,original=0;
    PatternSolveRequest a{"table",table,pattern};
    JumpPatternSolveRequest b{"callee",target,pattern,3};
    JumpPatternRouteRequest c{"callee",p+8,original,pattern,3};
    assert(a.solve(patcher,1,p,sizeof(data)) && table==p);
    assert(b.solve(patcher,1,p,sizeof(data)) && target==p+9);
    assert(c.route(patcher,1,p,sizeof(data)) && original==p+9);
    data[0]^=1;
    assert(!a.solve(patcher,1,p,sizeof(data)));
    assert(!b.solve(patcher,1,p,sizeof(data)));
}
'''
patcher = (ROOT / 'NootedRed/PenguinWizardry/PatcherPlus.cpp').read_text()
methods = []
for name in ('PatternSolveRequest::solve', 'JumpPatternSolveRequest::solve',
             'jumpInstDestination', 'JumpPatternRouteRequest::route'):
    start = patcher.index('PenguinWizardry::' + name + '(')
    methods.append(patcher[patcher.rindex('\n', 0, start):patcher.index('\n}', start) + 2])

with tempfile.TemporaryDirectory() as tmp:
    work = Path(tmp)
    harness = prepare(work, source.replace('METHODS', '\n'.join(methods)))
    (work / 'Headers/kern_patcher.hpp').write_text('#pragma once\n')
    (work / 'test.cpp').write_text(harness)
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                    '-ftrivial-auto-var-init=pattern', '-fsanitize=address,undefined',
                    '-I', str(ROOT / 'NootedRed'), '-I', str(work),
                    str(work / 'test.cpp'), '-o', str(work / 'test')], check=True, timeout=60)
    subprocess.run([str(work / 'test')], check=True, timeout=60)
    print('PASS framebuffer symbol fallback with nonzero stack initialization')
