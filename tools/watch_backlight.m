// 独立记录通知到达的顺序，避免轮询漏掉同一毫秒内的多个中间值。
#import <CoreGraphics/CoreGraphics.h>
#import <Foundation/Foundation.h>
#import <dlfcn.h>
#import <mach/mach_time.h>

@protocol DisplayNotifications
- (void)registerDisplayNotificationCallbackBlock:(void (^)(NSString *, uint64_t, id))block;
- (void)registerNotificationForKey:(NSString *)key andDisplay:(uint64_t)display;
- (void)unregisterNotificationForKey:(NSString *)key andDisplay:(uint64_t)display;
- (void)unregisterDisplayNotificationBlock;
@end

int main(void)
{
    @autoreleasepool {
        const CGDirectDisplayID display = CGMainDisplayID();
        mach_timebase_info_data_t timebase;
        if (!CGDisplayIsBuiltin(display) || mach_timebase_info(&timebase) != KERN_SUCCESS ||
            timebase.numer != timebase.denom) return 1;
        if (!dlopen("/System/Library/PrivateFrameworks/CoreBrightness.framework/CoreBrightness", RTLD_LAZY)) return 1;

        Class cls = NSClassFromString(@"DisplayServicesClient");
        if (![cls instancesRespondToSelector:@selector(registerDisplayNotificationCallbackBlock:)] ||
            ![cls instancesRespondToSelector:@selector(unregisterDisplayNotificationBlock)] ||
            ![cls instancesRespondToSelector:@selector(registerNotificationForKey:andDisplay:)] ||
            ![cls instancesRespondToSelector:@selector(unregisterNotificationForKey:andDisplay:)]) return 1;
        id<DisplayNotifications> client = [[cls alloc] init];
        if (!client) return 1;

        NSString *key = @"DisplayServicesBrightness";
        [client registerDisplayNotificationCallbackBlock:^(NSString *name, uint64_t screen, id value) {
            if (screen != display || ![name isEqualToString:key] || ![value isKindOfClass:NSNumber.class]) return;
            printf("%llu %.7f\n", (mach_absolute_time() + 500000) / 1000000, [value doubleValue]);
        }];
        [client registerNotificationForKey:key andDisplay:display];
        [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:15]];
        [client unregisterNotificationForKey:key andDisplay:display];
        [client unregisterDisplayNotificationBlock];
    }
    return 0;
}
