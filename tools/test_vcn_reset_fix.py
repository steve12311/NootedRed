"""验证 VCN Reset 恢复补丁与 MMHUB 诊断探针的逻辑、边界条件及原生驱动 ABI。"""
from pathlib import Path
import re
import struct
import subprocess

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / 'build/vcn/reset-fix'
KC_PATH = Path('/System/Library/KernelCollections/SystemKernelExtensions.kc')


def load_kc_bytes():
    """从本机 SystemKernelExtensions.kc 读取实际驱动字节，做真实 ABI 回归校验。"""
    if not KC_PATH.exists():
        return None
    f = KC_PATH.open('rb')
    magic, _, _, _, ncmds, _, _, _ = struct.unpack('<IIIIIIII', f.read(32))
    if magic != 0xFEEDFACF:
        return None
    entries = {}
    for _ in range(ncmds):
        pos = f.tell()
        cmd, cmdsize = struct.unpack('<II', f.read(8))
        if cmd == 0x80000035:
            vmaddr, fileoff, stroff, _ = struct.unpack('<QQII', f.read(24))
            f.seek(pos + stroff)
            name = bytearray()
            while (c := f.read(1)) and c != b'\x00':
                name.extend(c)
            entries[name.decode()] = (vmaddr, fileoff)
        f.seek(pos + cmdsize)

    def read_kext(bundle_id):
        _, base_off = entries[bundle_id]
        f.seek(base_off)
        _, _, _, _, nc, _, _, _ = struct.unpack('<IIIIIIII', f.read(32))
        segs = []
        symtab = None
        for _ in range(nc):
            pos = f.tell()
            cmd, cmdsize = struct.unpack('<II', f.read(8))
            if cmd == 0x19:
                segname, vmaddr, vmsize, fileoff, filesize, _, _, _, _ = struct.unpack('<16sQQQQIIII', f.read(64))
                segs.append((vmaddr, fileoff, filesize))
            elif cmd == 0x2:
                symtab = struct.unpack('<IIII', f.read(16))
            f.seek(pos + cmdsize)
        symoff, nsyms, stroff, strsize = symtab
        f.seek(stroff)
        strbuf = f.read(strsize)
        f.seek(symoff)
        syms = {}
        for _ in range(nsyms):
            n_strx, _, _, _, n_value = struct.unpack('<IBBHQ', f.read(16))
            if n_value:
                end = strbuf.find(b'\x00', n_strx)
                syms[strbuf[n_strx:end].decode('utf-8', errors='replace')] = n_value

        def read_va(va, length):
            for vmaddr, fileoff, filesize in segs:
                if vmaddr <= va < vmaddr + filesize:
                    f.seek(fileoff + (va - vmaddr))
                    return f.read(length)
            raise RuntimeError(f'VA 0x{va:x} not mapped')

        return syms, read_va

    syms5, read5 = read_kext('com.apple.kext.AMDRadeonX5000')
    syms6, read6 = read_kext('com.apple.kext.AMDRadeonX6000')
    hw_vt = syms5['__ZTV30AMDRadeonX5000_AMDGFX9Hardware']
    getter_va = struct.unpack('<Q', read5(hw_vt + 16 + 0x2E8, 8))[0] & 0x3FFFFFFF
    getter_bytes = read5(getter_va, 13)
    inv_bytes = read5(syms5['__ZN25AMDRadeonX5000_AMDGFX9VMM22programAndInvalidateVMEPK22AMD_VM_INVALIDATE_INFO'], 0xEE)
    sdma_init_bytes = read5(
        syms5['__ZN33AMDRadeonX5000_AMDGFX9SDMAChannel27initializeVMInvalidateFrameEv'],
        0x45B,
    )
    sdma_vt = syms5['__ZTV33AMDRadeonX5000_AMDGFX9SDMAChannel']
    sdma_slot_va = struct.unpack('<Q', read5(sdma_vt + 16 + 0x370, 8))[0] & 0x3FFFFFFF
    assert sdma_slot_va == (syms5['__ZN33AMDRadeonX5000_AMDGFX9SDMAChannel27initializeVMInvalidateFrameEv'] & 0x3FFFFFFF)
    replay_buffers_bytes = read5(
        syms5['__ZN30AMDRadeonX5000_AMDAccelChannel13replayBuffersEP11IOAccelTask'],
        0x280,
    )
    assert '__ZN30AMDRadeonX5000_AMDAccelChannel16waitForTimestampEj' in syms5
    assert '__ZN30AMDRadeonX6000_AMDAccelChannel16waitForTimestampEj' in syms6
    reset_bytes = read6(syms6['__ZN26AMDRadeonX6000_AMDHWEngine5resetE18_eAMD_HW_RING_TYPEPj'], 0x68)
    enable_irq_bytes = read6(syms6['__ZN29AMDRadeonX6000_AMDVCNHWEngine24enableTimestampInterruptEv'], 0x40)
    stop_queue_bytes = read6(syms6['__ZN29AMDRadeonX6000_AMDVCNHWEngine9stopQueueE21eAMDAccelVideoChannel'], 0x100)
    dec_commit_bytes = read6(
        syms6['__ZN32AMDRadeonX6000_AMDVCN2DecChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO'],
        0x1A0,
    )
    enc_commit_bytes = read6(
        syms6['__ZN32AMDRadeonX6000_AMDVCN2EncChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO'],
        0x1A0,
    )
    dec_init_bytes = read6(
        syms6['__ZN32AMDRadeonX6000_AMDVCN2DecChannel36initializeIndirectCommandBufferFrameEv'],
        0x90,
    )
    enc_init_bytes = read6(
        syms6['__ZN32AMDRadeonX6000_AMDVCN2EncChannel36initializeIndirectCommandBufferFrameEv'],
        0x90,
    )
    # 校验真实虚表槽位指向
    eng_vt = syms6['__ZTV30AMDRadeonX6000_AMDVCN2HWEngine']
    dec_vt = syms6['__ZTV32AMDRadeonX6000_AMDVCN2DecChannel']
    enc_vt = syms6['__ZTV32AMDRadeonX6000_AMDVCN2EncChannel']
    llq_vt = syms6['__ZTV35AMDRadeonX6000_AMDVCN2EncLLQChannel']
    assert (struct.unpack('<Q', read6(eng_vt + 16 + 0x2A8, 8))[0] & 0x3FFFFFFF) == syms6[
        '__ZN29AMDRadeonX6000_AMDVCNHWEngine24enableTimestampInterruptEv'
    ]
    assert (struct.unpack('<Q', read6(dec_vt + 16 + 0x2F8, 8))[0] & 0x3FFFFFFF) == syms6[
        '__ZN32AMDRadeonX6000_AMDVCN2DecChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO'
    ]
    assert (struct.unpack('<Q', read6(enc_vt + 16 + 0x2F8, 8))[0] & 0x3FFFFFFF) == syms6[
        '__ZN32AMDRadeonX6000_AMDVCN2EncChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO'
    ]
    assert (struct.unpack('<Q', read6(llq_vt + 16 + 0x2F8, 8))[0] & 0x3FFFFFFF) == syms6[
        '__ZN32AMDRadeonX6000_AMDVCN2EncChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO'
    ]
    return (
        getter_bytes,
        inv_bytes,
        sdma_init_bytes,
        replay_buffers_bytes,
        reset_bytes,
        enable_irq_bytes,
        stop_queue_bytes,
        dec_commit_bytes,
        enc_commit_bytes,
        dec_init_bytes,
        enc_init_bytes,
    )


HARNESS = r'''
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <string>
#include <vector>

using UInt8 = uint8_t;
using UInt32 = uint32_t;
using SInt32 = int32_t;
using UInt64 = uint64_t;
using mach_vm_address_t = uintptr_t;

#define SYSLOG(...) ((void)0)
constexpr int KERN_SUCCESS = 0;
constexpr char StopQueueSymbol[] = "__ZN29AMDRadeonX6000_AMDVCNHWEngine9stopQueueE21eAMDAccelVideoChannel";

VCN_QUEUE_DRAIN_CODE

static UInt64 fakeClockNs = 1000000000ULL;
static UInt64 nowNs() { return fakeClockNs; }

template<typename T>
const T& queueField(const void* object, size_t offset) {
    return *reinterpret_cast<const T*>(static_cast<const UInt8*>(object) + offset);
}
static mach_vm_address_t queueSlot(const void* object, size_t slot) {
    return queueField<mach_vm_address_t>(queueField<void*>(object, 0), slot);
}

struct NRed {
    std::map<std::string, UInt32> props;
    static NRed& singleton() { static NRed n; return n; }
    void setProp32(const char* k, UInt32 v) { props[k] = v; }
};

struct KernelPatcher {
    static constexpr int kernelWriteLock = 0;
    std::map<std::string, mach_vm_address_t> symbols;
    bool routeOK = true;
    struct RouteRequest {
        const char* sym;
        void* repl;
        mach_vm_address_t& orig;
        template<typename T>
        RouteRequest(const char* s, T r, mach_vm_address_t& o)
            : sym(s), repl(reinterpret_cast<void*>(r)), orig(o) {}
    };
    mach_vm_address_t solveSymbol(size_t, const char* name, mach_vm_address_t, size_t, bool) {
        auto it = symbols.find(name);
        return it == symbols.end() ? 0 : it->second;
    }
    void clearError() {}
    bool routeMultiple(size_t, RouteRequest* reqs, size_t count, mach_vm_address_t, size_t) {
        if (!routeOK) return false;
        for (size_t i = 0; i < count; ++i) {
            reqs[i].orig = symbols[reqs[i].sym];
        }
        return true;
    }
};

static bool writable = false;
struct MachInfo {
    static int setKernelWriting(bool v, int) {
        assert(writable != v);
        writable = v;
        return KERN_SUCCESS;
    }
};

using HardwareAction = bool (*)(void*, UInt32);
static HardwareAction initHardwareOriginal = nullptr;
static mach_vm_address_t engineVtable = 0;
static void* bridgedEngine = nullptr;
static UInt64 lastHardwareInit = 0;

RESOLVE_FN
RESET_CODE

// Mock hardware, VMM, and Engine
static std::vector<std::string> trace;
static bool mockHasFault = false;
static VMFaultInfo mockFault{};
static bool mockHasCtx = true;
static bool mockResetRet = true;
static UInt32 mockResetMask = 0x1000;
static UInt32 mockResetMasks[3] = {1U << 12, 1U << 13, 1U << 14};
static bool mockUsePerRingMask = false;
static bool mockRestartRet = true;
static UInt32 mockFailInitChannel = 0xFFFFFFFFU;
static bool mockEnableIrqRet = true;

static void* mockVmmPtr = reinterpret_cast<void*>(0x12345678ULL);
static void* mockGetVmm(void*) { return mockVmmPtr; }
static bool mockGetVMFaultInfo(void* vmm, UInt32 hub, VMFaultInfo* out) {
    assert(vmm == mockVmmPtr && hub == 1);
    trace.push_back("getVMFaultInfo");
    if (!mockHasFault) return false;
    *out = mockFault;
    return true;
}
static void mockClearVMFault(void* vmm, UInt32 hub) {
    assert(vmm == mockVmmPtr && hub == 1);
    trace.push_back("clearVMFault");
}
static void* mockGetCtx(void* vmm, UInt32 vmid, UInt32 hub) {
    assert(vmm == mockVmmPtr && hub == 1 && vmid < 16);
    trace.push_back("getCtx");
    return mockHasCtx ? reinterpret_cast<void*>(0xDEADULL) : nullptr;
}
static bool mockResetOrig(void*, UInt32 ringType, UInt32* outMask) {
    trace.push_back("resetOrig:" + std::to_string(ringType));
    if (outMask) {
        *outMask = (mockUsePerRingMask && ringType < 3) ? mockResetMasks[ringType] : mockResetMask;
    }
    return mockResetRet;
}
static bool mockInitHwOrig(void*, UInt32 ch) {
    trace.push_back("initHw:" + std::to_string(ch));
    if (ch == mockFailInitChannel) return false;
    return mockRestartRet;
}
static bool mockEnableIrqOrig(void*) {
    trace.push_back("enableIrq");
    return mockEnableIrqRet;
}

// Mock VCN2 channel + IPI for fence-only replay tests
static UInt32 mockCommitOrigCalls = 0;
static UInt32 mockCommitOrig(void*, void* info) {
    ++mockCommitOrigCalls;
    trace.push_back("commitOrig");
    return info ? queueField<UInt32>(info, SubmitTimestampOffset) : 0;
}
static UInt32 lastIpiQType = 0xFFFFFFFFU;
static UInt32 lastIpiInst = 0xFFFFFFFFU;
static UInt32 lastIpiCmd = 0xFFFFFFFFU;
static UInt32 lastBuildArg[8]{};
static std::vector<UInt8> lastSubmittedFrame;
static size_t lastSubmittedSize = 0;

static UInt32 mockIpiGetCmdInfo(void*, UInt32 qType, UInt32 inst, UInt32 cmd, UInt32* out) {
    trace.push_back("ipiGetCmdInfo:" + std::to_string(cmd));
    lastIpiQType = qType;
    lastIpiInst = inst;
    lastIpiCmd = cmd;
    out[0] = 0xA000U + cmd;
    out[1] = 0;
    out[2] = 0;
    return 0;
}
static UInt32 mockIpiBuildCmd(void*, UInt32 qType, UInt32 inst, const void* arg, void* dst) {
    assert(qType == lastIpiQType && inst == lastIpiInst);
    trace.push_back("ipiBuildCmd");
    memcpy(lastBuildArg, arg, sizeof(lastBuildArg));
    // Write timestamp into dst+8 to simulate fence packet patching
    const UInt32 ts = lastBuildArg[4];
    memcpy(static_cast<UInt8*>(dst) + 8, &ts, sizeof(ts));
    return 0;
}
static UInt32 mockIpiSubmitFrame(void*, UInt32 qType, UInt32 inst, void* frame) {
    assert(qType == lastIpiQType && inst == lastIpiInst);
    trace.push_back("ipiSubmitFrame");
    lastSubmittedFrame.assign(static_cast<UInt8*>(frame), static_cast<UInt8*>(frame) + lastSubmittedSize);
    return 0;
}

int main() {
    // 1. Test real KC ABI bytes if available
    KC_TEST

    // 2. Test resetEngine behavior with MMHUB fault
    std::vector<mach_vm_address_t> hwVt(0x400 / 8, 0);
    hwVt[VmmGetterSlot / 8] = reinterpret_cast<mach_vm_address_t>(mockGetVmm);
    struct MockHW { mach_vm_address_t* vt; } hw{hwVt.data()};

    alignas(16) UInt8 engineBuf[0x300]{};
    int dummyRing = 1;
    *reinterpret_cast<void**>(engineBuf + ResetHardwareOffset) = &hw;
    *reinterpret_cast<void**>(engineBuf + ResetRingBase + 0) = &dummyRing;
    *reinterpret_cast<UInt32*>(engineBuf + ResetQueueTypeBase + 0) = 0; // VCN0Dec
    *reinterpret_cast<void**>(engineBuf + ResetRingBase + 16) = &dummyRing;
    *reinterpret_cast<UInt32*>(engineBuf + ResetQueueTypeBase + 16) = 2; // VCN0EncLLQ

    bridgedEngine = engineBuf;
    resetEngineOriginal = mockResetOrig;
    initHardwareOriginal = mockInitHwOrig;
    enableTimestampInterruptOriginal = mockEnableIrqOrig;
    vmmGetterVerified = true;
    getVMFaultInfo5000 = mockGetVMFaultInfo;
    clearVMFault5000 = mockClearVMFault;
    getContextForVMID5000 = mockGetCtx;

    // Case A: MMHUB fault present -> getVMFaultInfo -> getCtx -> resetOrig -> clearVMFault -> initHw(8) -> enableIrq
    trace.clear();
    NRed::singleton().props.clear();
    mockHasFault = true;
    mockHasCtx = true;
    mockFault = {0x400C0C000ULL, 7, 1, {}, 29, 0x00743A71U};
    mockResetRet = true;
    mockResetMask = 1U << 12;
    mockRestartRet = true;
    mockEnableIrqRet = true;
    fakeClockNs = 5000000000ULL;
    lastHardwareInit = 0;

    UInt32 mask = 0;
    assert(resetEngine(engineBuf, 0, &mask) == true);
    assert(mask == (1U << 12));
    assert(lastHardwareInit == 5000000000ULL);
    assert((trace == std::vector<std::string>{"getVMFaultInfo", "getCtx", "resetOrig:0", "clearVMFault", "initHw:8", "enableIrq"}));
    assert(NRed::singleton().props["NRedVCNFaultCount"] == 1);
    assert(NRed::singleton().props["NRedVCNFaultClient"] == 29);
    assert(NRed::singleton().props["NRedVCNFaultVMID"] == 7);
    assert(NRed::singleton().props["NRedVCNFaultRW"] == 1);
    assert(NRed::singleton().props["NRedVCNFaultAddrLow"] == 0x00C0C000U);
    assert(NRed::singleton().props["NRedVCNFaultAddrHigh"] == 0x4U);
    assert(NRed::singleton().props["NRedVCNFaultHasContext"] == 1);
    assert(NRed::singleton().props["NRedVCNFaultCleared"] == 1);
    assert(NRed::singleton().props["NRedVCNResetRestarted"] == 1);
    assert(NRed::singleton().props["NRedVCNResets"] == 1);

    // Case B: Non-fault hang on VCN0EncLLQ (ring 2, queueType 2 -> channel 10), irq returns false -> still succeeds + counts
    trace.clear();
    mockHasFault = false;
    mockEnableIrqRet = false;
    mask = 0;
    assert(resetEngine(engineBuf, 2, &mask) == true);
    assert((trace == std::vector<std::string>{"getVMFaultInfo", "resetOrig:2", "initHw:10", "enableIrq"}));
    assert(NRed::singleton().props["NRedVCNResetRestarted"] == 2);
    assert(NRed::singleton().props["NRedVCNResetIrqFailed"] == 1);

    // Case C: initHardware restart fails -> returns false, clears outMask, does NOT call enableIrq
    trace.clear();
    mockRestartRet = false;
    mockEnableIrqRet = true;
    mask = 0;
    assert(resetEngine(engineBuf, 0, &mask) == false);
    assert(mask == 0);
    assert((trace == std::vector<std::string>{"getVMFaultInfo", "resetOrig:0", "initHw:8"}));
    assert(NRed::singleton().props["NRedVCNResetFailed"] == 1);

    // Case D: Unmapped ring (ring 1 has nullptr ring) -> direct passthrough
    trace.clear();
    mockRestartRet = true;
    mask = 0;
    assert(resetEngine(engineBuf, 1, &mask) == true);
    assert((trace == std::vector<std::string>{"resetOrig:1"}));

    // Case E: Non-bridged engine -> direct passthrough
    trace.clear();
    UInt8 otherBuf[0x300]{};
    assert(resetEngine(otherBuf, 0, &mask) == true);
    assert((trace == std::vector<std::string>{"resetOrig:0"}));

    // Case E2: Multi-queue group reset when VCN0Dec hangs while VCN0Enc/VCN0EncLLQ are active (exact 22:25:27 scenario)
    *reinterpret_cast<UInt8*>(engineBuf + EngineEnabledOffset) = 1;
    *reinterpret_cast<void**>(engineBuf + ResetRingBase + 8) = &dummyRing;
    *reinterpret_cast<UInt32*>(engineBuf + ResetQueueTypeBase + 8) = 1; // VCN0Enc
    resetDecUsersOffset = 0x2B8;
    resetEncUsersOffset = 0x2BC;
    resetUsersVerified = true;
    resetGroupReady = true;
    *reinterpret_cast<UInt32*>(engineBuf + resetDecUsersOffset) = 1;
    *reinterpret_cast<UInt32*>(engineBuf + resetEncUsersOffset) = 2;
    mockUsePerRingMask = true;
    mockHasFault = true;
    mockHasCtx = true;
    mockFault = {0x400030000ULL, 4, 0, {}, 29, 0x00000001U};
    mockResetRet = true;
    mockRestartRet = true;
    mockFailInitChannel = 0xFFFFFFFFU;
    mockEnableIrqRet = true;
    trace.clear();
    mask = 0;
    assert(resetEngine(engineBuf, 0, &mask) == true);
    assert(mask == ((1U << 12) | (1U << 13) | (1U << 14)));
    assert((trace == std::vector<std::string>{
        "getVMFaultInfo", "getCtx",
        "resetOrig:0", "resetOrig:1", "resetOrig:2",
        "clearVMFault",
        "initHw:8", "initHw:9", "initHw:10",
        "enableIrq"
    }));
    assert(NRed::singleton().props["NRedVCNResetGroupCount"] == 1);
    assert(groupReplayUntilNs == fakeClockNs + GroupReplayWindowNs);

    // Case E3: Encode-only hang on VCN0EncLLQ (decUsers == 0, encUsers == 1) -> resets both EncLLQ(2) and companion Enc(1), skips idle Dec(0)
    *reinterpret_cast<UInt32*>(engineBuf + resetDecUsersOffset) = 0;
    *reinterpret_cast<UInt32*>(engineBuf + resetEncUsersOffset) = 1;
    mockHasFault = false;
    trace.clear();
    mask = 0;
    assert(resetEngine(engineBuf, 2, &mask) == true);
    assert(mask == ((1U << 13) | (1U << 14)));
    assert((trace == std::vector<std::string>{
        "getVMFaultInfo",
        "resetOrig:2", "resetOrig:1",
        "initHw:9", "initHw:10",
        "enableIrq"
    }));
    assert(NRed::singleton().props["NRedVCNResetGroupCount"] == 2);

    // Case E4: Decode-only hang (decUsers == 1, encUsers == 0) -> resets ONLY Dec(0), does NOT touch Enc/EncLLQ
    *reinterpret_cast<UInt32*>(engineBuf + resetDecUsersOffset) = 1;
    *reinterpret_cast<UInt32*>(engineBuf + resetEncUsersOffset) = 0;
    trace.clear();
    mask = 0;
    assert(resetEngine(engineBuf, 0, &mask) == true);
    assert(mask == (1U << 12));
    assert((trace == std::vector<std::string>{"getVMFaultInfo", "resetOrig:0", "initHw:8", "enableIrq"}));
    assert(NRed::singleton().props["NRedVCNResetGroupCount"] == 2);
    assert(groupReplayUntilNs == 0);

    // Case E5: Companion ring restart fails -> fails closed, clears outMask, skips enableIrq
    *reinterpret_cast<UInt32*>(engineBuf + resetDecUsersOffset) = 1;
    *reinterpret_cast<UInt32*>(engineBuf + resetEncUsersOffset) = 1;
    groupReplayUntilNs = fakeClockNs + GroupReplayWindowNs;
    mockFailInitChannel = 10;
    trace.clear();
    mask = 0xFFFF;
    assert(resetEngine(engineBuf, 0, &mask) == false);
    assert(mask == 0);
    assert(groupReplayUntilNs == 0);
    assert((trace == std::vector<std::string>{
        "getVMFaultInfo",
        "resetOrig:0", "resetOrig:1", "resetOrig:2",
        "initHw:8", "initHw:9", "initHw:10"
    }));
    mockFailInitChannel = 0xFFFFFFFFU;
    mockUsePerRingMask = false;
    resetGroupReady = false;

    // Case F: SDMA0 MMHUB REQ readback template fix (initSDMAVMInvalidateFrame)
    {
        static UInt32 mockSdmaNopVal = 0x00050000U;
        static int mockSdmaInitCalls = 0;
        initSDMAVMInvFrameOriginal = +[](void* self) {
            ++mockSdmaInitCalls;
            auto* b = static_cast<UInt8*>(self);
            memset(b + 0x380, 0, 0x400);
            // GFXHUB readback packet at +0x440..+0x457 (6 DWORDs)
            *reinterpret_cast<UInt32*>(b + SdmaGfxReadbackOffset + 0x00) = 0x00000008U; // POLL_REGMEM (ALWAYS)
            *reinterpret_cast<UInt32*>(b + SdmaGfxReadbackOffset + 0x04) = 0x00029B84U; // GFX ENG6_REQ << 2
            *reinterpret_cast<UInt32*>(b + SdmaGfxReadbackOffset + 0x08) = 0x00000000U;
            *reinterpret_cast<UInt32*>(b + SdmaGfxReadbackOffset + 0x0C) = 0x00000000U;
            *reinterpret_cast<UInt32*>(b + SdmaGfxReadbackOffset + 0x10) = 0x00000000U;
            *reinterpret_cast<UInt32*>(b + SdmaGfxReadbackOffset + 0x14) = 0x0FFF0004U;
            // MMHUB REQ write + NOP slot + ACK poll
            *reinterpret_cast<UInt32*>(b + SdmaMMHubReqWriteHdrOffset) = 0xF000000EU;   // SRBM_WRITE
            *reinterpret_cast<UInt32*>(b + SdmaMMHubReqRegOffset)      = 0x0001A6E9U;   // MMHUB ENG6_REQ
            *reinterpret_cast<UInt32*>(b + SdmaMMHubReadbackOffset)    = mockSdmaNopVal;
            *reinterpret_cast<UInt32*>(b + SdmaMMHubAckPollHdrOffset)  = 0x30000008U;   // POLL_REGMEM (EQUAL)
        };

        alignas(16) UInt8 sdmaBuf[0x800]{};
        mmhubReadbackFix = 1U;
        NRed::singleton().props["NRedMMHubReadbackFix"] = 1U;

        // Fail-closed: corrupted NOP slot must NOT be modified
        mockSdmaNopVal = 0xDEADBEEFU;
        initSDMAVMInvalidateFrame(sdmaBuf);
        assert(mockSdmaInitCalls == 1);
        assert(*reinterpret_cast<UInt32*>(sdmaBuf + SdmaMMHubReadbackOffset) == 0xDEADBEEFU);
        assert(NRed::singleton().props["NRedMMHubReadbackFix"] == 1U);

        // Valid template: replaces 6-DWORD NOP with POLL_REGMEM reading MMHUB ENG6_REQ << 2
        mockSdmaNopVal = 0x00050000U;
        initSDMAVMInvalidateFrame(sdmaBuf);
        assert(mockSdmaInitCalls == 2);
        assert(*reinterpret_cast<UInt32*>(sdmaBuf + SdmaMMHubReadbackOffset + 0x00) == 0x00000008U);
        assert(*reinterpret_cast<UInt32*>(sdmaBuf + SdmaMMHubReadbackOffset + 0x04) == (0x0001A6E9U << 2));
        assert(*reinterpret_cast<UInt32*>(sdmaBuf + SdmaMMHubReadbackOffset + 0x08) == 0x00000000U);
        assert(*reinterpret_cast<UInt32*>(sdmaBuf + SdmaMMHubReadbackOffset + 0x0C) == 0x00000000U);
        assert(*reinterpret_cast<UInt32*>(sdmaBuf + SdmaMMHubReadbackOffset + 0x10) == 0x00000000U);
        assert(*reinterpret_cast<UInt32*>(sdmaBuf + SdmaMMHubReadbackOffset + 0x14) == 0x0FFF0004U);
        assert(*reinterpret_cast<UInt32*>(sdmaBuf + SdmaMMHubReqWriteHdrOffset) == 0xF000000EU);
        assert(*reinterpret_cast<UInt32*>(sdmaBuf + SdmaMMHubAckPollHdrOffset) == 0x30000008U);
        assert(NRed::singleton().props["NRedMMHubReadbackFix"] == 3U);
    }

    // Case G: VCN2 fence-only replay fix (Enc/EncLLQ & Dec)
    std::vector<mach_vm_address_t> ipiVt(0x100 / 8, 0);
    ipiVt[IpiGetCmdInfoSlot / 8] = reinterpret_cast<mach_vm_address_t>(mockIpiGetCmdInfo);
    ipiVt[IpiBuildCmdSlot / 8] = reinterpret_cast<mach_vm_address_t>(mockIpiBuildCmd);
    ipiVt[IpiSubmitFrameSlot / 8] = reinterpret_cast<mach_vm_address_t>(mockIpiSubmitFrame);
    struct MockIPI { mach_vm_address_t* vt; } ipi{ipiVt.data()};

    commitEncOriginal = mockCommitOrig;
    commitDecOriginal = mockCommitOrig;

    alignas(16) UInt8 encTmpl[EncFrameSize]{};
    memset(encTmpl + EncIBOffset, 0xBB, EncIBSize);      // IB placeholder
    memset(encTmpl + EncFenceOffset, 0xCC, 0x10);        // Fence template
    memset(encTmpl + 0x24, 0xDD, 0x4);                   // Trap
    memset(encTmpl + 0x28, 0xEE, 0x4);                   // End
    memset(encTmpl + EncNopSrcOffset, 0x99, EncFrameSize - EncNopSrcOffset); // Enc NOPs

    alignas(16) UInt8 encChan[0x200]{};
    *reinterpret_cast<UInt32*>(encChan + ChannelInstOffset) = 0;
    *reinterpret_cast<void**>(encChan + ChannelIpiOffset) = &ipi;
    *reinterpret_cast<UInt32*>(encChan + ChannelQueueTypeOffset) = 2; // EncLLQ
    *reinterpret_cast<const void**>(encChan + ChannelTemplateOffset) = encTmpl;

    alignas(16) UInt8 submitInfo[0x80]{};
    // G1: Normal submit -> passthrough to original
    trace.clear();
    mockCommitOrigCalls = 0;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitFlagsOffset) = 0;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitTimestampOffset) = 0x4405;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitIBSizeOffset) = 0x40;
    assert(commitVCN2Enc(encChan, submitInfo) == 0x4405);
    assert(mockCommitOrigCalls == 1 && trace == std::vector<std::string>{"commitOrig"});

    // G2: EncLLQ SKIP_IB replay (flags & 2, ibSize = 0) -> NOPs IB, patches Fence cmd 0x15 with ts=0x4406, submits frame
    trace.clear();
    lastSubmittedSize = EncFrameSize;
    lastSubmittedFrame.clear();
    *reinterpret_cast<UInt32*>(submitInfo + SubmitFlagsOffset) = SubmitFlagSkipIB;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitTimestampOffset) = 0x4406;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitIBSizeOffset) = 0;
    assert(commitVCN2Enc(encChan, submitInfo) == 0x4406);
    assert(mockCommitOrigCalls == 1); // original NOT called
    assert((trace == std::vector<std::string>{"ipiGetCmdInfo:21", "ipiBuildCmd", "ipiSubmitFrame"}));
    assert(lastIpiQType == 2 && lastIpiInst == 0 && lastIpiCmd == EncFenceCmd);
    assert(lastBuildArg[0] == 0xA015U && lastBuildArg[2] == 4U && lastBuildArg[4] == 0x4406U);
    assert(lastSubmittedFrame.size() == EncFrameSize);
    for (size_t i = 0; i < EncIBSize; ++i) assert(lastSubmittedFrame[EncIBOffset + i] == 0x99);
    UInt32 patchedTs = 0;
    memcpy(&patchedTs, lastSubmittedFrame.data() + EncFenceOffset + 8, sizeof(patchedTs));
    assert(patchedTs == 0x4406U);
    assert(lastSubmittedFrame[0x24] == 0xDD && lastSubmittedFrame[0x28] == 0xEE && lastSubmittedFrame[0x2C] == 0x99);
    assert(NRed::singleton().props["NRedVCNFenceReplayCount"] == 1);

    // G3: Enc zero-IB submit (flags = 0, ibSize = 0) -> also takes fence-only path
    trace.clear();
    *reinterpret_cast<UInt32*>(submitInfo + SubmitFlagsOffset) = 0;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitTimestampOffset) = 0x4407;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitIBSizeOffset) = 0;
    assert(commitVCN2Enc(encChan, submitInfo) == 0x4407);
    assert(NRed::singleton().props["NRedVCNFenceReplayCount"] == 2);

    // G4: Dec SKIP_IB replay -> preserves Start, NOPs IB [0x10..0x47], patches Fence [0x48..0x67] cmd 0x2, submits frame
    alignas(16) UInt8 decTmpl[DecFrameSize]{};
    memset(decTmpl + 0x00, 0xAA, 0x10);                  // Start
    memset(decTmpl + DecIBOffset, 0xBB, DecIBSize);      // IB placeholder
    memset(decTmpl + DecFenceOffset, 0xCC, 0x20);        // Fence template
    memset(decTmpl + 0x68, 0xDD, 0x8);                   // Trap
    memset(decTmpl + 0x70, 0xEE, 0x8);                   // End
    memset(decTmpl + DecNopSrcOffset, 0x77, DecFrameSize - DecNopSrcOffset); // Dec NOPs

    alignas(16) UInt8 decChan[0x200]{};
    *reinterpret_cast<UInt32*>(decChan + ChannelInstOffset) = 0;
    *reinterpret_cast<void**>(decChan + ChannelIpiOffset) = &ipi;
    *reinterpret_cast<UInt32*>(decChan + ChannelQueueTypeOffset) = 0; // Dec
    *reinterpret_cast<const void**>(decChan + ChannelTemplateOffset) = decTmpl;

    trace.clear();
    lastSubmittedSize = DecFrameSize;
    lastSubmittedFrame.clear();
    *reinterpret_cast<UInt32*>(submitInfo + SubmitFlagsOffset) = SubmitFlagSkipIB;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitTimestampOffset) = 0x1234;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitIBSizeOffset) = 0;
    assert(commitVCN2Dec(decChan, submitInfo) == 0x1234);
    assert((trace == std::vector<std::string>{"ipiGetCmdInfo:2", "ipiBuildCmd", "ipiSubmitFrame"}));
    assert(lastIpiQType == 0 && lastIpiCmd == DecFenceCmd);
    assert(lastBuildArg[0] == 0xA002U && lastBuildArg[2] == 4U && lastBuildArg[4] == 0x1234U);
    for (size_t i = 0; i < 0x10; ++i) assert(lastSubmittedFrame[i] == 0xAA);
    for (size_t i = 0; i < DecIBSize; ++i) assert(lastSubmittedFrame[DecIBOffset + i] == 0x77);
    memcpy(&patchedTs, lastSubmittedFrame.data() + DecFenceOffset + 8, sizeof(patchedTs));
    assert(patchedTs == 0x1234U);
    assert(lastSubmittedFrame[0x68] == 0xDD && lastSubmittedFrame[0x70] == 0xEE && lastSubmittedFrame[0x78] == 0x77);
    assert(NRed::singleton().props["NRedVCNFenceReplayCount"] == 3);

    // G5: Missing template -> increments fail counter and falls back to original cleanly
    trace.clear();
    *reinterpret_cast<const void**>(decChan + ChannelTemplateOffset) = nullptr;
    assert(commitVCN2Dec(decChan, submitInfo) == 0x1234);
    assert(trace == std::vector<std::string>{"commitOrig"});
    assert(NRed::singleton().props["NRedVCNFenceReplayFail"] == 1);
    assert(NRed::singleton().props["NRedVCNFenceReplayDec"] == 1);
    assert(NRed::singleton().props["NRedVCNFenceReplayEnc"] == 2);
    assert(NRed::singleton().props.count("NRedVCNGroupReplaySkipped") == 0);

    // G6: Group-reset companion replay (flags = SubmitFlagReplay 0x20, ibSize > 0) within 5s window -> fence-only skip
    *reinterpret_cast<const void**>(decChan + ChannelTemplateOffset) = decTmpl;
    replayFlagVerified = true;
    fakeClockNs = 20000000000ULL;
    groupReplayUntilNs = fakeClockNs + GroupReplayWindowNs;
    trace.clear();
    lastSubmittedSize = DecFrameSize;
    lastSubmittedFrame.clear();
    *reinterpret_cast<UInt32*>(submitInfo + SubmitFlagsOffset) = SubmitFlagReplay;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitTimestampOffset) = 0x4E60;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitIBSizeOffset) = 0x100;
    assert(commitVCN2Dec(decChan, submitInfo) == 0x4E60);
    assert((trace == std::vector<std::string>{"ipiGetCmdInfo:2", "ipiBuildCmd", "ipiSubmitFrame"}));
    assert(NRed::singleton().props["NRedVCNFenceReplayDec"] == 2);
    assert(NRed::singleton().props["NRedVCNGroupReplaySkipped"] == 1);

    trace.clear();
    lastSubmittedSize = EncFrameSize;
    lastSubmittedFrame.clear();
    *reinterpret_cast<UInt32*>(submitInfo + SubmitFlagsOffset) = SubmitFlagReplay;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitTimestampOffset) = 0x410D;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitIBSizeOffset) = 0x80;
    assert(commitVCN2Enc(encChan, submitInfo) == 0x410D);
    assert((trace == std::vector<std::string>{"ipiGetCmdInfo:21", "ipiBuildCmd", "ipiSubmitFrame"}));
    assert(NRed::singleton().props["NRedVCNFenceReplayEnc"] == 3);
    assert(NRed::singleton().props["NRedVCNGroupReplaySkipped"] == 2);

    // G7: Normal non-replay submit (flags = 0, ibSize > 0) during group window -> must NEVER be skipped
    trace.clear();
    *reinterpret_cast<UInt32*>(submitInfo + SubmitFlagsOffset) = 0;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitTimestampOffset) = 0x410E;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitIBSizeOffset) = 0x80;
    assert(commitVCN2Enc(encChan, submitInfo) == 0x410E);
    assert(trace == std::vector<std::string>{"commitOrig"});
    assert(NRed::singleton().props["NRedVCNGroupReplaySkipped"] == 2);

    // G8: Expired window -> SubmitFlagReplay falls back to original
    fakeClockNs = groupReplayUntilNs + 1;
    trace.clear();
    *reinterpret_cast<UInt32*>(submitInfo + SubmitFlagsOffset) = SubmitFlagReplay;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitTimestampOffset) = 0x410F;
    *reinterpret_cast<UInt32*>(submitInfo + SubmitIBSizeOffset) = 0x80;
    assert(commitVCN2Enc(encChan, submitInfo) == 0x410F);
    assert(trace == std::vector<std::string>{"commitOrig"});

    // G9: Fail-closed when replayFlagVerified is false even inside window
    fakeClockNs = groupReplayUntilNs - 1;
    replayFlagVerified = false;
    trace.clear();
    assert(commitVCN2Enc(encChan, submitInfo) == 0x410F);
    assert(trace == std::vector<std::string>{"commitOrig"});

    puts("PASS VCN reset recovery, VCN2 fence-only & group-replay fix, MMHUB readback barrier fix, and live KC ABI checks");
    return 0;
}
'''


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    source = (ROOT / 'NootedRed/VCN.cpp').read_text()
    resolve_start = source.index('    template<typename T>\n    bool resolve(')
    resolve_end = source.index('\n    OSMetaClassBase* safeCast(', resolve_start)
    resolve_fn = source[resolve_start:resolve_end]

    reset_start = source.index('    // VCN Reset 恢复、VCN2 仅 Fence 重放修复与 MMHUB 诊断探针。')
    reset_end = source.index('\n}    // namespace', reset_start)
    reset_code = source[reset_start:reset_end]

    kc = load_kc_bytes()
    kc_test = ''
    if kc:
        (
            getter_b,
            inv_b,
            sdma_init_b,
            replay_buf_b,
            reset_b,
            enable_irq_b,
            stop_queue_b,
            dec_commit_b,
            enc_commit_b,
            dec_init_b,
            enc_init_b,
        ) = kc
        def arr(name, b):
            return f'UInt8 {name}[] = {{{", ".join(f"0x{x:02X}" for x in b)}}};'
        kc_test = f'''
        {{
            // Validate installResetFix, installFenceReplayFix & prepareResetProbe5000 against live macOS SystemKernelExtensions.kc bytes
            std::vector<UInt8> img5(0x5000, 0), img6(0x8000, 0);
            const auto base5 = reinterpret_cast<mach_vm_address_t>(img5.data());
            const auto base6 = reinterpret_cast<mach_vm_address_t>(img6.data());
            {arr("getterBytes", getter_b)}
            {arr("invBytes", inv_b)}
            {arr("sdmaInitBytes", sdma_init_b)}
            {arr("replayBufBytes", replay_buf_b)}
            {arr("resetBytes", reset_b)}
            {arr("enableIrqBytes", enable_irq_b)}
            {arr("stopQueueBytes", stop_queue_b)}
            {arr("decCommitBytes", dec_commit_b)}
            {arr("encCommitBytes", enc_commit_b)}
            {arr("decInitBytes", dec_init_b)}
            {arr("encInitBytes", enc_init_b)}
            memcpy(img5.data() + 0x1000, getterBytes, sizeof(getterBytes));
            memcpy(img5.data() + 0x1200, invBytes, sizeof(invBytes));
            memcpy(img5.data() + 0x1800, sdmaInitBytes, sizeof(sdmaInitBytes));
            memcpy(img5.data() + 0x4000, replayBufBytes, sizeof(replayBufBytes));
            const auto hwVtOff = 0x2000;
            const auto sdmaVtOff = 0x3000;
            const auto getterAddr = base5 + 0x1000;
            const auto sdmaInitAddr = base5 + 0x1800;
            const auto replayBufAddr = base5 + 0x4000;
            memcpy(img5.data() + hwVtOff + 16 + VmmGetterSlot, &getterAddr, sizeof(getterAddr));
            memcpy(img5.data() + sdmaVtOff + 16 + SdmaInitVMInvSlot, &sdmaInitAddr, sizeof(sdmaInitAddr));

            KernelPatcher kp5;
            kp5.symbols["__ZTV30AMDRadeonX5000_AMDGFX9Hardware"] = base5 + hwVtOff;
            kp5.symbols["__ZTV33AMDRadeonX5000_AMDGFX9SDMAChannel"] = base5 + sdmaVtOff;
            kp5.symbols["__ZN33AMDRadeonX5000_AMDGFX9SDMAChannel27initializeVMInvalidateFrameEv"] = sdmaInitAddr;
            kp5.symbols["__ZN30AMDRadeonX5000_AMDAccelChannel13replayBuffersEP11IOAccelTask"] = replayBufAddr;
            kp5.symbols["__ZN25AMDRadeonX5000_AMDGFX9VMM14getVMFaultInfoE16eAMD_VM_HUB_TYPEPN23AMDRadeonX5000_AMDHWVMM13VM_FAULT_INFOE"] = base5 + 0x1400;
            kp5.symbols["__ZN25AMDRadeonX5000_AMDGFX9VMM12clearVMFaultE16eAMD_VM_HUB_TYPE"] = base5 + 0x1500;
            kp5.symbols["__ZN23AMDRadeonX5000_AMDHWVMM17getContextForVMIDEj16eAMD_VM_HUB_TYPE"] = base5 + 0x1600;
            kp5.symbols["__ZN25AMDRadeonX5000_AMDGFX9VMM22programAndInvalidateVMEPK22AMD_VM_INVALIDATE_INFO"] = base5 + 0x1200;

            prepareResetProbe5000(kp5, 0, base5, img5.size(), true);
            assert(NRed::singleton().props["NRedMMHubReadbackFix"] == 0 && !vmmGetterVerified);
            assert(NRed::singleton().props["NRedVCNReplayFlagVerified"] == 0 && !replayFlagVerified);

            // Corrupt invReadback, sdmaInit and replayBuffers bytes -> must fail closed and leave all untouched
            img5[0x1200 + InvReadbackCheckOffset] ^= 1;
            img5[0x1800 + SdmaInitCheck2Offset] ^= 1;
            img5[0x4000 + ReplayBuffersFlag20Offset] ^= 1;
            prepareResetProbe5000(kp5, 0, base5, img5.size(), false);
            assert(vmmGetterVerified && NRed::singleton().props["NRedMMHubReadbackFix"] == 0);
            assert(!replayFlagVerified && NRed::singleton().props["NRedVCNReplayFlagVerified"] == 0);
            assert(img5[0x1200 + InvReadbackJneOffset] == 0x75 && img5[0x1200 + InvReadbackJneOffset + 1] == 0x0F);
            assert(*reinterpret_cast<mach_vm_address_t*>(base5 + sdmaVtOff + 16 + SdmaInitVMInvSlot) == sdmaInitAddr);
            img5[0x1200 + InvReadbackCheckOffset] ^= 1;
            img5[0x1800 + SdmaInitCheck2Offset] ^= 1;
            img5[0x4000 + ReplayBuffersFlag20Offset] ^= 1;

            // Exact live KC bytes -> patches MMIO jne->nop, hooks SDMA vtable, and verifies replayBuffers 0x20/0x02 flags
            prepareResetProbe5000(kp5, 0, base5, img5.size(), false);
            assert(vmmGetterVerified && NRed::singleton().props["NRedMMHubReadbackFix"] == 1);
            assert(replayFlagVerified && NRed::singleton().props["NRedVCNReplayFlagVerified"] == 1);
            assert(img5[0x1200 + InvReadbackJneOffset] == 0x90 && img5[0x1200 + InvReadbackJneOffset + 1] == 0x90);
            assert(*reinterpret_cast<mach_vm_address_t*>(base5 + sdmaVtOff + 16 + SdmaInitVMInvSlot) == reinterpret_cast<mach_vm_address_t>(initSDMAVMInvalidateFrame));
            assert(initSDMAVMInvFrameOriginal == reinterpret_cast<InitSDMAVMInvFrameFn>(sdmaInitAddr));
            // Reset replayFlagVerified before synthetic unit tests below
            replayFlagVerified = false;

            memcpy(img6.data() + 0x1000, resetBytes, sizeof(resetBytes));
            memcpy(img6.data() + 0x1200, enableIrqBytes, sizeof(enableIrqBytes));
            memcpy(img6.data() + 0x1300, stopQueueBytes, sizeof(stopQueueBytes));
            memcpy(img6.data() + 0x1400, decCommitBytes, sizeof(decCommitBytes));
            memcpy(img6.data() + 0x1800, encCommitBytes, sizeof(encCommitBytes));
            memcpy(img6.data() + 0x1C00, decInitBytes, sizeof(decInitBytes));
            memcpy(img6.data() + 0x1E00, encInitBytes, sizeof(encInitBytes));

            const auto resetAddr     = base6 + 0x1000;
            const auto enableIrqAddr = base6 + 0x1200;
            const auto stopQueueAddr = base6 + 0x1300;
            const auto decCommitAddr = base6 + 0x1400;
            const auto encCommitAddr = base6 + 0x1800;
            const auto decInitAddr   = base6 + 0x1C00;
            const auto encInitAddr   = base6 + 0x1E00;
            const auto engVtAddr     = base6 + 0x2000;
            const auto decVtAddr     = base6 + 0x3000;
            const auto encVtAddr     = base6 + 0x4000;
            const auto llqVtAddr     = base6 + 0x5000;

            memcpy(img6.data() + 0x2000 + ResetSlot, &resetAddr, sizeof(resetAddr));
            memcpy(img6.data() + 0x2000 + EnableTimestampInterruptSlot, &enableIrqAddr, sizeof(enableIrqAddr));
            memcpy(img6.data() + 0x3000 + 16 + CommitIndirectBufferSlot, &decCommitAddr, sizeof(decCommitAddr));
            memcpy(img6.data() + 0x4000 + 16 + CommitIndirectBufferSlot, &encCommitAddr, sizeof(encCommitAddr));
            memcpy(img6.data() + 0x5000 + 16 + CommitIndirectBufferSlot, &encCommitAddr, sizeof(encCommitAddr));
            engineVtable = engVtAddr;
            initHardwareOriginal = mockInitHwOrig;

            KernelPatcher kp6;
            kp6.symbols["__ZN26AMDRadeonX6000_AMDHWEngine5resetE18_eAMD_HW_RING_TYPEPj"] = resetAddr;
            kp6.symbols["__ZN29AMDRadeonX6000_AMDVCNHWEngine24enableTimestampInterruptEv"] = enableIrqAddr;
            kp6.symbols[StopQueueSymbol] = stopQueueAddr;
            kp6.symbols["__ZTV32AMDRadeonX6000_AMDVCN2DecChannel"] = decVtAddr;
            kp6.symbols["__ZTV32AMDRadeonX6000_AMDVCN2EncChannel"] = encVtAddr;
            kp6.symbols["__ZTV35AMDRadeonX6000_AMDVCN2EncLLQChannel"] = llqVtAddr;
            kp6.symbols["__ZN32AMDRadeonX6000_AMDVCN2DecChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO"] = decCommitAddr;
            kp6.symbols["__ZN32AMDRadeonX6000_AMDVCN2EncChannel27commitIndirectCommandBufferEP30AMD_SUBMIT_COMMAND_BUFFER_INFO"] = encCommitAddr;
            kp6.symbols["__ZN32AMDRadeonX6000_AMDVCN2DecChannel36initializeIndirectCommandBufferFrameEv"] = decInitAddr;
            kp6.symbols["__ZN32AMDRadeonX6000_AMDVCN2EncChannel36initializeIndirectCommandBufferFrameEv"] = encInitAddr;

            assert(installResetFix(kp6, 1, base6, img6.size(), true) == 0);
            // Corrupt reset byte -> must fail closed with 2
            img6[0x1000 + 0x1A] ^= 1;
            assert(installResetFix(kp6, 1, base6, img6.size(), false) == 2);
            img6[0x1000 + 0x1A] ^= 1;
            // Corrupt enableTimestampInterrupt byte -> must fail closed with 2
            img6[0x1200 + 0x1B] ^= 1;
            assert(installResetFix(kp6, 1, base6, img6.size(), false) == 2);
            img6[0x1200 + 0x1B] ^= 1;
            // Exact live KC bytes -> must succeed with 1, replace slot, and verify stopQueue user-count offsets
            assert(installResetFix(kp6, 1, base6, img6.size(), false) == 1);
            assert(*reinterpret_cast<mach_vm_address_t*>(engVtAddr + ResetSlot) == reinterpret_cast<mach_vm_address_t>(resetEngine));
            assert(resetEngineOriginal == reinterpret_cast<ResetEngineAction>(resetAddr));
            assert(enableTimestampInterruptOriginal == reinterpret_cast<EnableTimestampInterruptFn>(enableIrqAddr));
            assert(resetUsersVerified && resetDecUsersOffset == 0x2B8 && resetEncUsersOffset == 0x2BC);

            // Validate installFenceReplayFix against live KC bytes
            assert(installFenceReplayFix(kp6, 1, base6, img6.size(), true) == 0);
            // Corrupt Enc commit byte -> must fail closed with 2 and leave all 3 vtables untouched
            img6[0x1800 + 0x3E] ^= 1;
            assert(installFenceReplayFix(kp6, 1, base6, img6.size(), false) == 2);
            assert(*reinterpret_cast<mach_vm_address_t*>(decVtAddr + 16 + CommitIndirectBufferSlot) == decCommitAddr);
            assert(*reinterpret_cast<mach_vm_address_t*>(encVtAddr + 16 + CommitIndirectBufferSlot) == encCommitAddr);
            assert(*reinterpret_cast<mach_vm_address_t*>(llqVtAddr + 16 + CommitIndirectBufferSlot) == encCommitAddr);
            img6[0x1800 + 0x3E] ^= 1;
            // Corrupt Dec initFrame byte -> must fail closed with 2
            img6[0x1C00 + 0x62] ^= 1;
            assert(installFenceReplayFix(kp6, 1, base6, img6.size(), false) == 2);
            img6[0x1C00 + 0x62] ^= 1;
            // Exact live KC bytes -> must succeed with 1 and patch all 3 vtable slots
            assert(installFenceReplayFix(kp6, 1, base6, img6.size(), false) == 1);
            assert(*reinterpret_cast<mach_vm_address_t*>(decVtAddr + 16 + CommitIndirectBufferSlot) == reinterpret_cast<mach_vm_address_t>(commitVCN2Dec));
            assert(*reinterpret_cast<mach_vm_address_t*>(encVtAddr + 16 + CommitIndirectBufferSlot) == reinterpret_cast<mach_vm_address_t>(commitVCN2Enc));
            assert(*reinterpret_cast<mach_vm_address_t*>(llqVtAddr + 16 + CommitIndirectBufferSlot) == reinterpret_cast<mach_vm_address_t>(commitVCN2Enc));
            assert(commitDecOriginal == reinterpret_cast<CommitIndirectBufferFn>(decCommitAddr));
            assert(commitEncOriginal == reinterpret_cast<CommitIndirectBufferFn>(encCommitAddr));
        }}
        '''

    qd_source = (ROOT / 'NootedRed/VCNQueueDrain.hpp').read_text()
    qd_code = qd_source[qd_source.index('namespace VCNQueueDrain'):]

    cpp = WORK / 'test.cpp'
    exe = WORK / 'test'
    cpp.write_text(
        HARNESS.replace('VCN_QUEUE_DRAIN_CODE', qd_code)
               .replace('RESOLVE_FN', resolve_fn)
               .replace('RESET_CODE', reset_code)
               .replace('KC_TEST', kc_test)
    )
    subprocess.run(['xcrun', 'clang++', '-std=c++23', '-Wall', '-Wextra', '-Werror',
                    '-fsanitize=address,undefined', str(cpp), '-o', str(exe)], check=True, timeout=60)
    subprocess.run([str(exe)], check=True, timeout=60)


if __name__ == '__main__':
    main()
