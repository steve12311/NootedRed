// DCN Display implementation for GFX9
// Derivative of AMDRadeonX5000 and AMDRadeonX6000 decompilation
//
// Copyright © 2025 ChefKiss. Licensed under the Thou Shalt Not Profit License version 1.5.
// See LICENSE for details.

#pragma once
#include <GPUDriversAMD/Accel/HWAlignManager.hpp>
#include <GPUDriversAMD/Accel/HWDisplay.hpp>
#include <GPUDriversAMD/FB/FramebufferInfo.hpp>
#include <PenguinWizardry/RuntimeMC.hpp>
#include <Regs/DCNRegisterLayout.hpp>

class AMDRadeonX5000_AMDGFX9DCNDisplay : public AMDRadeonX5000_AMDHWDisplay
{
    void initDCNRegOffs();

    static void   initialiseRegisters(AMDRadeonX5000_AMDHWDisplay* _self);
    static void   restoreRegisters(AMDRadeonX5000_AMDHWDisplay* _self);
    static bool   getDisplayInfo(AMDRadeonX5000_AMDHWDisplay* _self, UInt32 fbIndex, bool isCRTEnabled,
                                 bool ignoreCRTOffsetCheck, IOFramebuffer* fb, FramebufferInfo* framebufferInfo);
    static UInt64 getCurrentDisplayOffset(AMDRadeonX5000_AMDHWDisplay* _self, UInt32 fbIndex);
    static void   setCurrentDisplayOffset(AMDRadeonX5000_AMDHWDisplay* _self, UInt32 fbIndex, UInt64 value);
    static UInt32 writeWaitForVLine(AMDRadeonX5000_AMDHWDisplay* _self, UInt32*, UInt32, SInt32&, SInt32&, bool, bool);
    static void   setFlipControlRegister(AMDRadeonX5000_AMDHWDisplay* _self, UInt32 fbIndex,
                                         AMDSwapInterval swapInterval);
    static bool   init(AMDRadeonX5000_AMDHWDisplay* _self, void* hwInterface, void* fbParams);
    static ATIPixelMode getPixelMode(AMDRadeonX5000_AMDHWDisplay* _self, CRTHWDepth depth, CRTHWFormat format);
    static ATIFormat    getPixelFormat(AMDRadeonX5000_AMDHWDisplay* _self, ATIPixelMode pixelMode);
    void                fillFlipTilingParameters(AMDFlipParam* flipParam, UInt32 swizzleMode);
    static bool         writeFlipParameters(AMDRadeonX5000_AMDHWDisplay* _self, AMDPipeFlip* pFlip, UInt32 fbIndex,
                                            UInt64 grphOffsetLeft, UInt64 grphOffsetRight, AMDSwapInterval swapInterval,
                                            UInt32 grphPitch, const AMDTilingInfo* pTileInfo, ATIFormat atiFormat,
                                            UInt32 pixelBytes, AMDHWRotationAngle* hwRotate, AMDPipeFlip* pSavedFlip);
    static void         getDisplayModeViewportSpecificInfo(AMDRadeonX5000_AMDHWDisplay* _self, UInt32 fbIndex,
                                                           UInt32* viewportYStart, UInt32* viewportHeight);
    static UInt32       writeFlipControlRegisters(AMDRadeonX5000_AMDHWDisplay* _self, UInt32 fbIndex, UInt32* buffer,
                                                  AMDSwapInterval swapInterval, UInt64 offsetLeft, UInt64 offsetRight);
    static bool         isDisplayControlEnabled(AMDRadeonX5000_AMDHWDisplay* _self, UInt32 fbIndex);
    static bool         isDisplayInterlaceEnabled(AMDRadeonX5000_AMDHWDisplay* _self, UInt32 fbIndex);
    static bool         isFlipPending(AMDRadeonX5000_AMDHWDisplay* _self, UInt32 fbIndex);
    static AMDFlipOption getFlipOption(AMDRadeonX5000_AMDHWDisplay*);
    static UInt32        getNumberOfSupportedDisplays(AMDRadeonX5000_AMDHWDisplay*);

    struct AMDDCNDisplaySavedState
    {
        UInt32             hubpreqflipControl;
        UInt32             hubpSurfaceConfig;
        UInt32             hubpControl;
        UInt32             hubpAddrConfig;
        UInt32             hubpTilingConfig;
        AMDHWRotationAngle hwRotation;
        AMDFlipParam       flipParam;
    };

protected:
    static constexpr UInt32 MAX_SUPPORTED_DISPLAYS_RV = 4;

    struct Expansion
    {
        DCNRegisterLayout::Offsets     regOffs[MAX_SUPPORTED_DISPLAYS_RV];
        DCNRegisterLayout::ShiftsMasks regShiftsMasks;
        AMDDCNDisplaySavedState          savedState[MAX_SUPPORTED_DISPLAYS_RV];
        UInt64                           lastSubmitFlipOffset;
    };

    void applyRegisterLayout(const DCNRegisterLayout& layout)
    {
        auto& expansion = getExpansion();
        for (UInt32 i = 0; i < MAX_SUPPORTED_DISPLAYS_RV; ++i) {
            expansion.regOffs[i] = layout.forPipe(i);
        }
        expansion.regShiftsMasks = DCNRegisterLayout::masks;
    }

    PWDeclareAbstractRuntimeMCWithExpansion(AMDRadeonX5000_AMDGFX9DCNDisplay, Expansion)

    using VFT = RuntimeVFT<1>;

    static void populateVFT(VFT& vft);

public:
    static void registerMC(const char* kext, KernelPatcher& patcher, size_t id, mach_vm_address_t slide, size_t size);
};
