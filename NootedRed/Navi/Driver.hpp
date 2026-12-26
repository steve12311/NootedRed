#pragma once

#include <GPUContext.hpp>
#include <Headers/kern_patcher.hpp>

namespace Navi
{

    void registerKexts();
    void configure(GPUContext& gpu);
    void processKext(GPUContext& gpu, KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size);

}    // namespace Navi
