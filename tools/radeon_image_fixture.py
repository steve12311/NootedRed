"""为内核补丁离线测试提供 Lilu 符号和模式查找接口。"""


def prepare(stubs, source):
    for name in ('Headers/kern_mach.hpp', 'PenguinWizardry/PatcherPlus.hpp'):
        (stubs / name).parent.mkdir(parents=True, exist_ok=True)
        (stubs / name).write_text('#pragma once\n')
    search = '''
    static bool findPattern(const void* pattern, const void* mask, size_t n, const void* data, size_t size, size_t* pos) {
        auto bytes = static_cast<const UInt8*>(data);
        auto wanted = static_cast<const UInt8*>(pattern);
        auto bits = static_cast<const UInt8*>(mask);
        for (size_t i = *pos; n && i + n <= size; ++i) {
            size_t j = 0;
            while (j < n && (bytes[i + j] & (bits ? bits[j] : 255)) == wanted[j]) { ++j; }
            if (j == n) { *pos = i; return true; }
        }
        return false;
    }
'''
    request = '''
namespace PenguinWizardry {
    struct PatternSolveRequest {
        const char* name;
        mach_vm_address_t& address;
        bool solve(KernelPatcher& k, size_t id, mach_vm_address_t start, size_t size) {
            address = k.solveSymbol(id, name, start, size, true);
            return address != 0;
        }
    };
}
#include <RadeonImage.hpp>
'''
    return source.replace('struct KernelPatcher{', 'struct KernelPatcher {').replace(
        'struct KernelPatcher {', 'struct KernelPatcher {' + search).replace('RADEON_IMAGE', request)
