#pragma once

#include <Headers/kern_patcher.hpp>

namespace UMA
{
    bool enabled();
    bool kernelReady();
    void init();
    void processKext(KernelPatcher& patcher, size_t id, mach_vm_address_t address, size_t size);
}
