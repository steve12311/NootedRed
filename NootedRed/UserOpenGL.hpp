// OpenGL 在硬件拓扑初始化时采用匹配核显的物理 SE 数。
#pragma once
#include <Headers/kern_patcher.hpp>

namespace UserOpenGL
{

    void registerKext();
    void init(KernelPatcher& patcher);
    void processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size);

}    // namespace UserOpenGL
