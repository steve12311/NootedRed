#pragma once
#include <RadeonImage.hpp>

namespace VCNRecovery
{
    void prepareFaultAccess(const RadeonImage::Resolver& resolver);
    void prepareReplayFlags(const RadeonImage::Resolver& resolver);
    void setHWLibs(RadeonImage image);
    void install(const RadeonImage::Resolver& resolver, mach_vm_address_t engineTable);
    void bind(void* engine, UInt32 size);
    void unbind(void* engine);
}
