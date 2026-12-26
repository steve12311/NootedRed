#pragma once

#include <GPUContext.hpp>
#include <Headers/kern_patcher.hpp>

namespace Navi
{

    void registerKexts();
    void configure(const Targets& targets);
    void processVideo(const Targets& targets, KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size);
    void processKext(const Targets& targets, KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size);

}    // namespace Navi
