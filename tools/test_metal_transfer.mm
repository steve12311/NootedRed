// 对照 CPU 检查原生 Metal Transfer；默认只读取拓扑，不提交 GPU 工作。
// 编译：clang++ -std=c++17 -fobjc-arc -I NootedRed -framework Foundation -framework Metal \
//       -framework VideoToolbox -framework CoreVideo -framework Accelerate \
//       tools/test_metal_transfer.mm -o /tmp/test-metal-transfer
#import <Foundation/Foundation.h>
#import <Accelerate/Accelerate.h>
#import <Metal/Metal.h>
#import <VideoToolbox/VideoToolbox.h>
#import <objc/message.h>
#import <objc/runtime.h>
#include <dlfcn.h>
#include <mach/mach_vm.h>
#include <cstring>
#include <initializer_list>
#include <utility>
#include <vector>

using CreateTransfer = OSStatus (*)(CFAllocatorRef, id, CFTypeRef*);
using TransferImage = OSStatus (*)(CFTypeRef, CVPixelBufferRef, CVPixelBufferRef, CFDictionaryRef);

struct Sessions {
    CFTypeRef metal{nullptr};
    ~Sessions() {
        if (metal) { CFRelease(metal); }
    }
};

struct Images {
    CVPixelBufferRef source{nullptr}, metal{nullptr}, software{nullptr};
    ~Images() {
        for (auto image : {source, metal, software}) { if (image) { CVPixelBufferRelease(image); } }
    }
};

static bool readBytes(uint64_t address, void* output, size_t size)
{
    mach_vm_size_t copied{0};
    return mach_vm_read_overwrite(mach_task_self(), address, size,
                                  reinterpret_cast<mach_vm_address_t>(output), &copied) == KERN_SUCCESS
        && copied == size;
}

static bool readTopology(id<MTLDevice> device, uint32_t& pci, uint32_t& engines, uint32_t& units)
{
    const auto major = NSProcessInfo.processInfo.operatingSystemVersion.majorVersion;
    if ((major != 14 && major != 15 && major != 26) || !device) { return false; }
    SEL infoSelector = sel_registerName("amdMtl_HWL_GetHwInfo");
    SEL sizeSelector = sel_registerName("amdMtl_HWL_GetHwInfoSize");
    if (![device respondsToSelector:infoSelector] || ![device respondsToSelector:sizeSelector]) { return false; }
    const auto size = reinterpret_cast<uint32_t (*)(id, SEL)>(objc_msgSend)(device, sizeSelector);
    const auto info = reinterpret_cast<const uint8_t* (*)(id, SEL)>(objc_msgSend)(device, infoSelector);
    const auto address = reinterpret_cast<uint64_t>(info);
    return size == 180 && address != 0 && readBytes(address + 0x0c, &pci, sizeof(pci))
        && readBytes(address + 0x78, &engines, sizeof(engines)) && readBytes(address + 0x64, &units, sizeof(units));
}

static bool runImage(Sessions& sessions, TransferImage transfer, int width, int height, int outWidth, int outHeight,
                     bool color)
{
    Images images;
    NSDictionary* attributes = @{(id)kCVPixelBufferIOSurfacePropertiesKey: @{},
                                  (id)kCVPixelBufferMetalCompatibilityKey: @YES};
    auto attrs = (__bridge CFDictionaryRef)attributes;
    if (CVPixelBufferCreate(nullptr, width, height, kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange, attrs,
                            &images.source)
        || CVPixelBufferCreate(nullptr, outWidth, outHeight, kCVPixelFormatType_32BGRA, attrs, &images.metal)
        || CVPixelBufferCreate(nullptr, outWidth, outHeight, kCVPixelFormatType_32BGRA, attrs, &images.software)) {
        fprintf(stderr, "创建测试图像失败\n"); return false;
    }
    CVBufferSetAttachment(images.source, kCVImageBufferYCbCrMatrixKey, kCVImageBufferYCbCrMatrix_ITU_R_601_4,
                          kCVAttachmentMode_ShouldPropagate);
    for (auto image : {images.source, images.metal, images.software}) {
        CVBufferSetAttachment(image, kCVImageBufferColorPrimariesKey, kCVImageBufferColorPrimaries_ITU_R_709_2,
                              kCVAttachmentMode_ShouldPropagate);
        CVBufferSetAttachment(image, kCVImageBufferTransferFunctionKey, kCVImageBufferTransferFunction_sRGB,
                              kCVAttachmentMode_ShouldPropagate);
    }
    if (CVPixelBufferLockBaseAddress(images.source, 0)) { return false; }
    for (size_t plane = 0; plane < 2; ++plane) {
        auto* bytes = static_cast<uint8_t*>(CVPixelBufferGetBaseAddressOfPlane(images.source, plane));
        auto stride = CVPixelBufferGetBytesPerRowOfPlane(images.source, plane);
        auto rows = CVPixelBufferGetHeightOfPlane(images.source, plane);
        for (size_t y = 0; y < rows; ++y) {
            memset(bytes + y * stride, plane ? 128 : 16 + (219 * y) / (rows - 1), stride);
            if (plane && color) {
                for (size_t x = 0; x + 1 < stride; x += 2) {
                    bytes[y * stride + x] = 96; bytes[y * stride + x + 1] = 160;
                }
            }
        }
    }
    CVPixelBufferUnlockBaseAddress(images.source, 0);
    // vImage 是独立的 CPU 参考，不依赖 VideoToolbox 私有的诊断属性。
    if (CVPixelBufferLockBaseAddress(images.source, kCVPixelBufferLock_ReadOnly)) { return false; }
    if (CVPixelBufferLockBaseAddress(images.software, 0)) {
        CVPixelBufferUnlockBaseAddress(images.source, kCVPixelBufferLock_ReadOnly); return false;
    }
    vImage_Buffer yp{CVPixelBufferGetBaseAddressOfPlane(images.source, 0), static_cast<size_t>(height),
                    static_cast<size_t>(width), CVPixelBufferGetBytesPerRowOfPlane(images.source, 0)};
    vImage_Buffer cbcr{CVPixelBufferGetBaseAddressOfPlane(images.source, 1), static_cast<size_t>((height + 1) / 2),
                      static_cast<size_t>((width + 1) / 2), CVPixelBufferGetBytesPerRowOfPlane(images.source, 1)};
    vImage_Buffer output{CVPixelBufferGetBaseAddress(images.software), static_cast<size_t>(outHeight),
                        static_cast<size_t>(outWidth), CVPixelBufferGetBytesPerRow(images.software)};
    std::vector<uint8_t> unscaled(static_cast<size_t>(width) * height * 4);
    vImage_Buffer temporary{unscaled.data(), static_cast<size_t>(height), static_cast<size_t>(width),
                           static_cast<size_t>(width) * 4};
    vImage_YpCbCrPixelRange range{16, 128, 235, 240, 255, 0, 255, 0};
    vImage_YpCbCrToARGB conversion;
    const uint8_t permute[] = {3, 2, 1, 0};
    auto cpuStatus = vImageConvert_YpCbCrToARGB_GenerateConversion(kvImage_YpCbCrToARGBMatrix_ITU_R_601_4, &range,
                                                               &conversion, kvImage420Yp8_CbCr8, kvImageARGB8888, 0);
    if (!cpuStatus) {
        cpuStatus = vImageConvert_420Yp8_CbCr8ToARGB8888(&yp, &cbcr, &temporary, &conversion, permute, 255, 0);
    }
    if (!cpuStatus) {
        if (width == outWidth && height == outHeight) {
            for (int y = 0; y < height; ++y) {
                memcpy(static_cast<uint8_t*>(output.data) + y * output.rowBytes,
                       unscaled.data() + y * temporary.rowBytes, temporary.rowBytes);
            }
        } else { cpuStatus = vImageScale_ARGB8888(&temporary, &output, nullptr, kvImageHighQualityResampling); }
    }
    CVPixelBufferUnlockBaseAddress(images.software, 0);
    CVPixelBufferUnlockBaseAddress(images.source, kCVPixelBufferLock_ReadOnly);
    if (cpuStatus) { printf("vImage=%ld\n", cpuStatus); return false; }
    printf("submit=%dx%d->%dx%d color=%d\n", width, height, outWidth, outHeight, color);
    auto status = transfer(sessions.metal, images.source, images.metal, nullptr);
    if (status) { printf("Metal Transfer=%d\n", status); return false; }
    if (CVPixelBufferLockBaseAddress(images.metal, kCVPixelBufferLock_ReadOnly)) { return false; }
    if (CVPixelBufferLockBaseAddress(images.software, kCVPixelBufferLock_ReadOnly)) {
        CVPixelBufferUnlockBaseAddress(images.metal, kCVPixelBufferLock_ReadOnly); return false;
    }
    auto* gpu = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(images.metal));
    auto* cpu = static_cast<uint8_t*>(CVPixelBufferGetBaseAddress(images.software));
    auto gpuStride = CVPixelBufferGetBytesPerRow(images.metal);
    auto cpuStride = CVPixelBufferGetBytesPerRow(images.software);
    unsigned maxDifference{0};
    size_t overTolerance{0};
    for (int y = 0; y < outHeight; ++y) {
        for (int x = 0; x < outWidth * 4; ++x) {
            auto difference = static_cast<unsigned>(abs(int(gpu[y * gpuStride + x]) - int(cpu[y * cpuStride + x])));
            maxDifference = MAX(maxDifference, difference);
            if (difference > 2) { ++overTolerance; }
        }
    }
    CVPixelBufferUnlockBaseAddress(images.software, kCVPixelBufferLock_ReadOnly);
    CVPixelBufferUnlockBaseAddress(images.metal, kCVPixelBufferLock_ReadOnly);
    printf("maxDifference=%u channelsOverTolerance=%zu\n", maxDifference, overTolerance);
    return overTolerance == 0;
}

int main(int argc, char** argv)
{
    @autoreleasepool {
        setbuf(stdout, nullptr);
        const bool render = argc == 2 && !strcmp(argv[1], "--render");
        if (argc > 1 && !render && !(argc == 2 && !strcmp(argv[1], "--inspect-only"))) {
            fprintf(stderr, "用法：%s [--inspect-only|--render]\n", argv[0]); return 2;
        }
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        uint32_t pci{}, engines{}, units{};
        if (!readTopology(device, pci, engines, units)) {
            fprintf(stderr, "无法读取 Metal 拓扑\n"); return 3;
        }
        printf("device=%s pci=0x%04x SE=%u CU=%u\n", device.name.UTF8String, pci, engines, units);
        if (!render) { return 0; }
        if (engines != 1 || units == 0) { return 5; }
        void* library = dlopen("/System/Library/Frameworks/VideoToolbox.framework/VideoToolbox", RTLD_NOW);
        if (!library) { return 4; }
        auto create = reinterpret_cast<CreateTransfer>(dlsym(library, "VTMetalTransferSessionCreate"));
        auto transfer = reinterpret_cast<TransferImage>(dlsym(library, "VTMetalTransferSessionTransferImageSync"));
        if (!create || !transfer) { return 6; }
        Sessions sessions;
        auto status = create(kCFAllocatorDefault, device, &sessions.metal);
        if (status || !sessions.metal) { return 6; }
        for (auto size : {std::pair{192, 128}, std::pair{320, 180}, std::pair{640, 360}, std::pair{1920, 1080},
                          std::pair{3072, 1728}, std::pair{258, 130}}) {
            for (bool color : {false, true}) {
                if (!runImage(sessions, transfer, size.first, size.second, size.first, size.second, color)) {
                    return 8;
                }
            }
        }
        // 缩放可能使用其他原生 kernel；单独记录，不把成功的 NV12 转换外推为所有格式支持。
        if (!runImage(sessions, transfer, 320, 180, 192, 128, false)) { return 8; }
        puts("PASS 13 Metal transfers; CPU differences <= 2; no software fallback in Metal test");
        return 0;
    }
}
