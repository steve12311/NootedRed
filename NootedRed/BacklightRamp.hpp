// Licensed under the Thou Shalt Not Profit License version 1.5. See LICENSE for details.
#pragma once
#include <IOKit/IOTimerEventSource.h>
#include <kern/clock.h>

// 每个后端只在自己的工作循环中推进。系统回读始终使用 Backlight::currentRequest()。
struct BacklightRamp
{
    static constexpr UInt32 interval = 16;
    static constexpr UInt32 shortest = 3 * interval;
    static constexpr UInt32 longest  = 6 * interval;
    UInt32 applied{0};
    UInt32 target{0};
    UInt32 origin{0};
    UInt32 duration{longest};
    UInt64 started{0};

    static UInt64 now()
    {
        UInt64 ns;
        absolutetime_to_nanoseconds(mach_absolute_time(), &ns);
        return ns / 1000000;
    }

    // 只替换目标，保留已排定的下一次写入，避免连续拖动推迟整段过渡。
    bool retarget(UInt32 level)
    {
        const bool running = applied != target;
        if (target == level) { return running; }
        const auto time = now();
        const auto gap  = time - started;
        // 连调时给下一次请求留一个采样周期。换向缩短到三个周期，避免追赶旧方向。
        duration = longest;
        if (started && gap < longest) {
            const bool reversed = (target > origin) != (level > target);
            duration = reversed || gap <= shortest + interval ? shortest : static_cast<UInt32>(gap) - interval;
        }
        origin  = applied;
        target  = level;
        started = time;
        return running && target && target != applied;
    }

    UInt32 next(IOTimerEventSource* timer) const
    {
        const auto elapsed = now() - started;
        const auto delta   = origin < target ? target - origin : origin - target;
        if (applied == target || !origin || !target || delta < 2 || elapsed >= duration) { return target; }
        const auto left = static_cast<UInt32>(duration - elapsed);
        // 均分末尾两个周期，避免在端点前一两毫秒额外调用固件。
        if (left < interval / 2) { return target; }
        auto delay = left;
        if (left > interval) { delay = left < 2 * interval ? (left + 1) / 2 : interval; }
        if (timer->setTimeoutMS(delay) != kIOReturnSuccess) { return target; }
        // 第一个样本随请求下发，工作循环延迟时跳过已错过的样本。
        const auto offset = static_cast<UInt32>(delta * (elapsed + interval) / (duration + interval));
        return origin < target ? origin + offset : origin - offset;
    }
};
