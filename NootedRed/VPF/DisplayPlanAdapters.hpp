// DVPF：将显示计划转换为统一的只读视图；不改变旧执行路径。
#pragma once
#include <VPF/DisplayPlan.hpp>

namespace VPF
{

    // 共享缓存计划已由 adaptSurface/adaptPatches 核验站点；这里只核对显示清单绑定。
    inline bool adaptDisplayShared(DisplayPlanView& out, const DisplayManifest& manifest, const VerifiedPatchPlan& plan)
    {
        out          = {};
        out.manifest = &manifest;
        out.shared   = &plan;
        return out.valid();
    }

    inline bool adaptDisplayPage(DisplayPlanView& out, const VerifiedPagePlan& page)
    {
        out          = {};
        out.manifest = page.manifest();
        out.page     = &page;
        return out.valid();
    }

}    // namespace VPF
