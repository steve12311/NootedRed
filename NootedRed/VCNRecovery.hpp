#pragma once
#include <RadeonImage.hpp>

namespace VCNRecovery
{
    using Restart = bool (*)(void*, UInt32);

    void prepareFaultAccess(const RadeonImage::Resolver& resolver);
    void setHWLibs(RadeonImage image);
    void install(const RadeonImage::Resolver& resolver, mach_vm_address_t engineTable, Restart restart);
    void bind(void* engine, UInt32 size);
    void unbind(void* engine);
}
