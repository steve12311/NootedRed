#pragma once
#include <GPUContext.hpp>
#include <RadeonImage.hpp>

namespace Navi::VCN3
{
    void setHWLibs(bool x6800, RadeonImage image);
    void install(const Targets& targets, const RadeonImage::Resolver& resolver);
}
