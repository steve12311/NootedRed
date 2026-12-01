// DVPF：OpenGL 已验证页后端；只读计划与页内最小写入分离。
// 本文件不解析 Mach-O、不读取文件、不跨页，也不申请 MapGate。
#pragma once
#include <VPF/DisplayPlan.hpp>

namespace VPF
{

    // 交付结果只描述当前 4 KiB 验证页，不等同于 Metal 的 per-map 安装状态。
    enum class PagePatchOutcome : UInt8
    {
        Invalid,
        AlreadyInstalled,
        Delivered,
        ChangedBeforeWrite,
        WriteFailed,
        RestoreFailed,
    };

    constexpr const char* pagePatchOutcomeName(const PagePatchOutcome outcome)
    {
        switch (outcome) {
            case PagePatchOutcome::AlreadyInstalled  : return "AlreadyInstalled";
            case PagePatchOutcome::Delivered         : return "Delivered";
            case PagePatchOutcome::ChangedBeforeWrite: return "ChangedBeforeWrite";
            case PagePatchOutcome::WriteFailed       : return "WriteFailed";
            case PagePatchOutcome::RestoreFailed     : return "RestoreFailed";
            default                                  : return "Invalid";
        }
    }

    // 计划引用 workspace.resolved；workspace 不得复制或越过当前页调用生命周期。
    // 只有解析成功后才读取 resolved。
    struct ValidatedPageWorkspace
    {
        UserOpenGLResolver::Resolved resolved;
        VerifiedPagePlan plan;
    };

    __attribute__((noinline)) inline bool inspectValidatedPage(const DisplayManifest& manifest,
                                                               const UserOpenGLResolver::Prepared& prepared,
                                                               const UInt32 kind, const UInt8* bytes,
                                                               const OpenGLPageContext& context,
                                                               ValidatedPageWorkspace& workspace)
    {
        return workspace.plan.reset(manifest, prepared, kind, bytes, workspace.resolved, context);
    }

    // 写入前重新核对当前字节；beginWrite/endWrite 由调用方提供真实的写保护与恢复语义。
    // 返回 ChangedBeforeWrite 时仍已调用 endWrite，且未写入任何字节。
    template<typename BeginWrite, typename EndWrite>
    __attribute__((noinline)) PagePatchOutcome applyValidatedPage(const ValidatedPageWorkspace& workspace, UInt8* bytes,
                                                                  BeginWrite&& beginWrite, EndWrite&& endWrite)
    {
        if (!workspace.plan.valid() || bytes == nullptr) { return PagePatchOutcome::Invalid; }
        if (workspace.plan.alreadyInstalled()) { return PagePatchOutcome::AlreadyInstalled; }
        if (!beginWrite()) { return PagePatchOutcome::WriteFailed; }
        const auto offset = workspace.resolved.offset;
        const auto size   = workspace.resolved.size;
        const bool fresh  = memcmp(bytes + offset, workspace.plan.original(), size) == 0;
        if (fresh) { memcpy(bytes + offset, workspace.plan.replacement(), size); }
        if (!endWrite()) { return PagePatchOutcome::RestoreFailed; }
        return fresh ? PagePatchOutcome::Delivered : PagePatchOutcome::ChangedBeforeWrite;
    }

}    // namespace VPF
