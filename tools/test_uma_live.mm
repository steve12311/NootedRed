#define GL_SILENCE_DEPRECATION
#import <Foundation/Foundation.h>
#import <IOKit/IOKitLib.h>
#import <IOSurface/IOSurface.h>
#import <Metal/Metal.h>
#import <OpenGL/OpenGL.h>
#import <OpenGL/gl3.h>
#import <objc/runtime.h>
#include <cstdio>
#include <cstring>
#include <vector>

static constexpr size_t Side = 4096;
static constexpr size_t Chunk = Side * Side * 4;

static uint64_t sample(io_service_t service, id<MTLDevice> device, const char* phase)
{
    NSDictionary* stats = CFBridgingRelease(IORegistryEntryCreateCFProperty(
        service, CFSTR("PerformanceStatistics"), kCFAllocatorDefault, 0));
    const uint64_t allocated = device.currentAllocatedSize;
    printf("%s metal=%llu", phase, (unsigned long long)allocated);
    for (NSString* key in @[@"inUseSysMemoryBytes", @"inUseVidMemoryBytes", @"vramFreeBytes",
                             @"orphanedReusableSysMemoryBytes", @"gartCacheBytes", @"recoveryCount"]) {
        NSNumber* value = stats[key];
        if (value) { printf(" %s=%llu", key.UTF8String, value.unsignedLongLongValue); }
    }
    NSNumber* gart = stats[@"gartUsedBytes"];
    if (gart) { printf(" gartUsedBytes=%lld", gart.longLongValue); }
    puts("");
    fflush(stdout);
    return allocated;
}

static bool complete(id<MTLCommandBuffer> command)
{
    [command commit];
    [command waitUntilCompleted];
    if (command.status == MTLCommandBufferStatusCompleted) { return true; }
    fprintf(stderr, "Metal: %s\n", command.error.localizedDescription.UTF8String ?: "command failed");
    return false;
}

static uint8_t pattern(size_t index) { return 1 + index % 251; }

static uint64_t metalBudget(id<MTLDevice> device, const char* name)
{
    const Class cls = object_getClass(device);
    const Ivar field = class_getInstanceVariable(cls, name);
    if (!field || strcmp(ivar_getTypeEncoding(field), "Q") != 0) { return 0; }
    const auto offset = ivar_getOffset(field);
    if (offset < 0 || static_cast<size_t>(offset) + sizeof(uint64_t) > class_getInstanceSize(cls)) { return 0; }
    uint64_t value;
    memcpy(&value, static_cast<const UInt8*>((__bridge const void*)device) + offset, sizeof(value));
    return value;
}

static bool metal(id<MTLDevice> device, io_service_t service, const char* mode, size_t count, uint64_t& resident)
{
    id<MTLCommandQueue> queue = [device newCommandQueue];
    id<MTLBuffer> readback = [device newBufferWithLength:512 options:MTLResourceStorageModeShared];
    if (!queue || !readback) { return false; }
    NSMutableArray<id<MTLResource>>* resources = [NSMutableArray arrayWithCapacity:count];
    NSMutableArray* surfaces = [NSMutableArray array];
    const bool surface = strcmp(mode, "iosurface") == 0;
    const bool texture = surface || strcmp(mode, "texture") == 0;
    for (size_t index = 0; index < count; ++index) {
        @autoreleasepool {
            id<MTLCommandBuffer> command = [queue commandBuffer];
            if (!command) { return false; }
            if (texture) {
                MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                            width:Side height:Side mipmapped:NO];
                desc.storageMode = surface ? MTLStorageModeManaged : MTLStorageModePrivate;
                desc.usage = MTLTextureUsageRenderTarget | MTLTextureUsageShaderRead;
                id<MTLTexture> image;
                if (surface) {
                    IOSurfaceRef backing = IOSurfaceCreate((__bridge CFDictionaryRef)@{
                        (id)kIOSurfaceWidth: @(Side), (id)kIOSurfaceHeight: @(Side),
                        (id)kIOSurfaceBytesPerElement: @4, (id)kIOSurfaceBytesPerRow: @(Side * 4),
                        (id)kIOSurfaceAllocSize: @(Chunk), (id)kIOSurfacePixelFormat: @0x42475241U});
                    if (!backing) { return false; }
                    image = [device newTextureWithDescriptor:desc iosurface:backing plane:0];
                    [surfaces addObject:CFBridgingRelease(backing)];
                } else {
                    image = [device newTextureWithDescriptor:desc];
                }
                if (!image) { return false; }
                MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
                pass.colorAttachments[0].texture = image;
                pass.colorAttachments[0].loadAction = MTLLoadActionClear;
                pass.colorAttachments[0].storeAction = MTLStoreActionStore;
                pass.colorAttachments[0].clearColor = MTLClearColorMake(pattern(index) / 255.0, 0, 0, 1);
                id<MTLRenderCommandEncoder> encoder = [command renderCommandEncoderWithDescriptor:pass];
                if (!encoder) { return false; }
                [encoder endEncoding];
                [resources addObject:image];
            } else {
                const auto storage = strcmp(mode, "shared") == 0 ? MTLResourceStorageModeShared : MTLResourceStorageModePrivate;
                id<MTLBuffer> buffer = [device newBufferWithLength:Chunk options:storage];
                id<MTLBlitCommandEncoder> encoder = [command blitCommandEncoder];
                if (!buffer || !encoder) { return false; }
                [encoder fillBuffer:buffer range:NSMakeRange(0, Chunk) value:pattern(index)];
                [encoder endEncoding];
                [resources addObject:buffer];
            }
            if (!complete(command)) { return false; }
        }
    }
    resident = sample(service, device, "resident");
    for (size_t index = 0; index < count; ++index) {
        @autoreleasepool {
            id<MTLResource> resource = resources[index];
            id<MTLCommandBuffer> command = [queue commandBuffer];
            id<MTLBlitCommandEncoder> encoder = [command blitCommandEncoder];
            if (!encoder) { return false; }
            if (texture) {
                id<MTLTexture> image = (id<MTLTexture>)resource;
                if (surface) { [encoder synchronizeResource:image]; }
                [encoder copyFromTexture:image sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(Side - 1, Side - 1, 0)
                              sourceSize:MTLSizeMake(1, 1, 1) toBuffer:readback destinationOffset:0
                    destinationBytesPerRow:256 destinationBytesPerImage:256];
            } else {
                [encoder copyFromBuffer:(id<MTLBuffer>)resource sourceOffset:Chunk - 4 toBuffer:readback destinationOffset:0 size:4];
            }
            [encoder endEncoding];
            if (!complete(command) || static_cast<const uint8_t*>(readback.contents)[texture ? 2 : 0] != pattern(index)) {
                fprintf(stderr, "GPU readback mismatch at resource %zu\n", index);
                return false;
            }
            if (surface) {
                IOSurfaceRef backing = (__bridge IOSurfaceRef)surfaces[index];
                if (IOSurfaceLock(backing, kIOSurfaceLockReadOnly, nullptr) != kIOReturnSuccess) { return false; }
                const auto* bytes = static_cast<const uint8_t*>(IOSurfaceGetBaseAddress(backing));
                const bool matches = bytes && bytes[Chunk - 2] == pattern(index);
                IOSurfaceUnlock(backing, kIOSurfaceLockReadOnly, nullptr);
                if (!matches) { return false; }
            }
        }
    }
    sample(service, device, "readback");
    return true;
}

static bool openGL(id<MTLDevice> device, io_service_t service, size_t count)
{
    const CGLPixelFormatAttribute attributes[] = {kCGLPFAAccelerated, kCGLPFAAllowOfflineRenderers,
        kCGLPFAOpenGLProfile, static_cast<CGLPixelFormatAttribute>(kCGLOGLPVersion_3_2_Core),
        static_cast<CGLPixelFormatAttribute>(0)};
    CGLPixelFormatObj format = nullptr;
    GLint renderers = 0;
    if (CGLChoosePixelFormat(attributes, &format, &renderers) != kCGLNoError || !format) { return false; }
    CGLContextObj context = nullptr;
    const auto error = CGLCreateContext(format, nullptr, &context);
    CGLReleasePixelFormat(format);
    if (error != kCGLNoError || !context) { return false; }
    bool ok = false;
    for (GLint index = 0; index < renderers; ++index) {
        if (CGLSetVirtualScreen(context, index) != kCGLNoError || CGLSetCurrentContext(context) != kCGLNoError) { continue; }
        const auto* name = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
        if (name && strstr(name, device.name.UTF8String)) {
            printf("OpenGL renderer=%s\n", name);
            ok = true;
            break;
        }
    }
    if (ok) {
        std::vector<GLuint> textures(count);
        GLuint fb = 0;
        glGenFramebuffers(1, &fb);
        glBindFramebuffer(GL_FRAMEBUFFER, fb);
        glGenTextures(static_cast<GLsizei>(count), textures.data());
        for (size_t index = 0; index < count && ok; ++index) {
            glBindTexture(GL_TEXTURE_2D, textures[index]);
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, Side, Side, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[index], 0);
            glClearColor(pattern(index) / 255.0f, 0, 0, 1);
            glClear(GL_COLOR_BUFFER_BIT);
            glFinish();
            ok = glGetError() == GL_NO_ERROR && glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
        }
        sample(service, device, "resident");
        for (size_t index = 0; index < count && ok; ++index) {
            uint8_t pixel[4]{};
            glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, textures[index], 0);
            glReadPixels(Side - 1, Side - 1, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
            ok = glGetError() == GL_NO_ERROR && pixel[0] == pattern(index);
        }
        sample(service, device, "readback");
        glDeleteFramebuffers(1, &fb);
        glDeleteTextures(static_cast<GLsizei>(count), textures.data());
        glFinish();
    }
    CGLSetCurrentContext(nullptr);
    CGLReleaseContext(context);
    return ok;
}

int main(int argc, const char** argv)
{
    @autoreleasepool {
        if ((argc != 3 && (argc != 4 || strcmp(argv[3], "--require-uma")))
            || (strcmp(argv[1], "shared") && strcmp(argv[1], "private") && strcmp(argv[1], "texture")
                && strcmp(argv[1], "iosurface") && strcmp(argv[1], "gl"))) {
            fprintf(stderr, "usage: %s shared|private|texture|iosurface|gl MiB (positive multiple of 64) [--require-uma]\n", argv[0]);
            return 2;
        }
        char* end;
        const unsigned long mib = strtoul(argv[2], &end, 10);
        if (!mib || *end || mib % 64 || mib > 16384) { return 2; }
        for (id<MTLDevice> device in MTLCopyAllDevices()) {
            io_service_t service = IOServiceGetMatchingService(kIOMainPortDefault, IORegistryEntryIDMatching(device.registryID));
            if (!service) { continue; }
            id nred = CFBridgingRelease(IORegistryEntrySearchCFProperty(service, kIOServicePlane,
                CFSTR("NRedKernelGFX9Attributes"), kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents));
            if (!IOObjectConformsTo(service, "AMDRadeonX5000_AMDVega10GraphicsAccelerator") || !nred) {
                IOObjectRelease(service);
                continue;
            }
            printf("device=%s registry=%llu unified=%d lowPower=%d workingSet=%llu maxBufferLength=%llu requestedMiB=%lu\n",
                device.name.UTF8String, (unsigned long long)device.registryID, device.hasUnifiedMemory, device.isLowPower,
                (unsigned long long)device.recommendedMaxWorkingSetSize, (unsigned long long)device.maxBufferLength, mib);
            NSNumber* state = CFBridgingRelease(IORegistryEntrySearchCFProperty(service, kIOServicePlane,
                CFSTR("NRedUMAState"), kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents));
            NSNumber* published = CFBridgingRelease(IORegistryEntryCreateCFProperty(
                service, CFSTR("NRedUMATextureBudgetBytes"), kCFAllocatorDefault, 0));
            NSNumber* vramMiB = CFBridgingRelease(IORegistryEntrySearchCFProperty(service, kIOServicePlane,
                CFSTR("VRAM,totalMB"), kCFAllocatorDefault, kIORegistryIterateRecursively | kIORegistryIterateParents));
            const auto textureBudget = metalBudget(device, "_textureRam");
            const auto sharedBudget = metalBudget(device, "_sharedMemorySize");
            const auto dedicated = metalBudget(device, "_videoRam");
            const auto segmentThreshold = metalBudget(device, "_segmentByteThreshold");
            const auto registryVRAM = vramMiB.unsignedLongLongValue << 20;
            printf("umaState=%u textureBudget=%llu sharedBudget=%llu dedicated=%llu segmentThreshold=%llu "
                   "reportedTextureBudget=%llu registryVRAM=%llu\n",
                state.unsignedIntValue, (unsigned long long)textureBudget, (unsigned long long)sharedBudget,
                (unsigned long long)dedicated, (unsigned long long)segmentThreshold, published.unsignedLongLongValue,
                registryVRAM);
            const bool requireUMA = argc == 4;
            if (requireUMA && (state.unsignedIntValue != 5 || !device.hasUnifiedMemory || !device.isLowPower || !sharedBudget
                               || device.recommendedMaxWorkingSetSize != sharedBudget || textureBudget < sharedBudget
                               || published.unsignedLongLongValue != textureBudget || !dedicated || segmentThreshold != dedicated
                               || (registryVRAM && dedicated != registryVRAM) || !device.maxBufferLength)) {
                IOObjectRelease(service);
                fputs("Metal UMA properties, native command buffer threshold or memory budgets do not match\n", stderr);
                return 1;
            }
            sample(service, device, "baseline");
            bool passed;
            uint64_t resident = 0;
            @autoreleasepool {
                passed = strcmp(argv[1], "gl") == 0 ? openGL(device, service, mib / 64)
                                                     : metal(device, service, argv[1], mib / 64, resident);
            }
            [NSThread sleepForTimeInterval:5];
            const auto released = sample(service, device, "released");
            if (passed && requireUMA && (!strcmp(argv[1], "shared") || !strcmp(argv[1], "private"))
                && (resident < (mib << 20) || released >= resident)) {
                fputs("Metal allocation counter did not cover the live buffers and fall after release\n", stderr);
                passed = false;
            }
            IOObjectRelease(service);
            puts(passed ? "PASS: GPU data verified" : "FAIL: allocation, GPU command or data verification failed");
            return passed ? 0 : 1;
        }
        fprintf(stderr, "NootedRed Metal device unavailable\n");
        return 2;
    }
}
