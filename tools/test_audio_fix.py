#!/usr/bin/env python3
"""Live-KC ABI and CEA-861 parser verification for X6000FB DCN2 audio fix."""

import re
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
X6000FB_CPP = ROOT / "NootedRed" / "X6000FB.cpp"
KC_PATH = Path("/System/Library/KernelCollections/SystemKernelExtensions.kc")


def extract_pattern_bytes(src: str, name: str) -> bytes:
    m = re.search(rf"{name}\[\]\s*=\s*\{{([^}}]+)\}}", src, re.S)
    assert m, f"Missing array {name}"
    vals = [int(tok, 16) for tok in re.findall(r"0x[0-9A-Fa-f]{2}", m.group(1))]
    assert vals, f"Empty array {name}"
    return bytes(vals)


def disasm_slice(blob: bytes, va: int, size: int) -> str:
    code = blob[va : va + size]
    hdr_sz = 32
    seg_sz = 72 + 80
    fileoff = 4096
    mh = struct.pack("<IIIIIIII", 0xFEEDFACF, 0x01000007, 3, 2, 1, seg_sz, 0, 0)
    seg = struct.pack(
        "<II16sQQQQIIII", 0x19, seg_sz, b"__TEXT", va, len(code), fileoff, len(code), 7, 5, 1, 0
    )
    sect = struct.pack(
        "<16s16sQQIIIIIIII",
        b"__text",
        b"__TEXT",
        va,
        len(code),
        fileoff,
        0,
        0,
        0,
        0x80000400,
        0,
        0,
        0,
    )
    macho = mh + seg + sect + b"\x00" * (fileoff - hdr_sz - seg_sz) + code
    with tempfile.NamedTemporaryFile(suffix=".macho") as tf:
        tf.write(macho)
        tf.flush()
        return subprocess.check_output(
            ["xcrun", "llvm-objdump", "-d", "--no-show-raw-insn", tf.name], text=True
        )


def test_live_kc_abi():
    src = X6000FB_CPP.read_text()
    pat = extract_pattern_bytes(src, "kResourceMapPoolResourcesPattern")
    assert len(pat) == 47, f"Expected 47-byte signature, got {len(pat)}"

    kc = KC_PATH.read_bytes()
    # Locate AMDRadeonX6000Framebuffer __TEXT segment
    ncmds = struct.unpack_from("<I", kc, 16)[0]
    off = 32
    fb_off = None
    for _ in range(ncmds):
        cmd, cmdsize = struct.unpack_from("<II", kc, off)
        if cmd == 0x80000035:
            vmaddr, fileoff, entry_id_off, _ = struct.unpack_from("<QQII", kc, off + 8)
            end = kc.find(b"\x00", off + entry_id_off)
            if "AMDRadeonX6000Framebuffer" in kc[off + entry_id_off : end].decode("latin1"):
                fb_off = fileoff
                break
        off += cmdsize
    assert fb_off is not None, "AMDRadeonX6000Framebuffer not found in live KC"

    fb_ncmds = struct.unpack_from("<I", kc, fb_off + 16)[0]
    cur = fb_off + 32
    text_va = text_sz = None
    for _ in range(fb_ncmds):
        cmd, cmdsize = struct.unpack_from("<II", kc, cur)
        if cmd == 0x19:
            segname, vmaddr, vmsize, fileoff, filesize = struct.unpack_from("<16sQQQQ", kc, cur + 8)
            if segname.split(b"\x00", 1)[0] == b"__TEXT":
                text_va, text_sz = vmaddr, vmsize
                break
        cur += cmdsize
    assert text_va is not None

    fb_text = kc[text_va : text_va + text_sz]
    hits = []
    pos = 0
    while True:
        idx = fb_text.find(pat, pos)
        if idx == -1:
            break
        hits.append(text_va + idx)
        pos = idx + 1
    assert len(hits) == 1, f"Expected unique match for resource_map_pool_resources, got {len(hits)}: {hits}"
    fn_va = hits[0]

    asm = disasm_slice(kc, fn_va, 0x3E0)
    # Verify key ABI instructions inside resource_map_pool_resources
    required = [
        "0x3e8(%rdi)",        # dc->res_pool
        "0x1e8(%r14)",        # context->res_ctx.pipe_ctx[0]
        "$0x530,",            # sizeof(struct pipe_ctx)
        "0x3a5(%rbx)",        # stream->converter_disable_audio
        "0x3ec(%r8)",         # stream->signal
        "0x24c(%rbx)",        # stream->audio_info.mode_count
        "0x218(%rbx)",        # stream->audio_info.flags.all
        "0x110(%rdi,%r13)",   # pipe_ctx->stream_res.audio
        "0x100(%rdi,%r13)",   # pipe_ctx->stream_res.stream_enc
        "0x400(%r15)",        # pool->audio_count
        "0x2a8(%r15)",        # pool->pipe_count
        "0x18(%r12)",         # stream_enc->id
    ]
    for needle in required:
        assert needle in asm, f"ABI check failed: '{needle}' missing in resource_map_pool_resources @ {hex(fn_va)}"

    print(f"[PASS] Live KC ABI verified: resource_map_pool_resources @ {hex(fn_va)} (unique 1/1, all 12 struct offsets matched)")

    # Verify exported reportCapabilities_LinkInfo symbol + audio-codec-info table
    cur = fb_off + 32
    rep_va = None
    for _ in range(fb_ncmds):
        cmd, cmdsize = struct.unpack_from("<II", kc, cur)
        if cmd == 0x2:
            symoff, nsyms, stroff, _ = struct.unpack_from("<IIII", kc, cur + 8)
            for i in range(nsyms):
                n_strx, _, _, _, n_value = struct.unpack_from("<IBBHQ", kc, symoff + i * 16)
                end = kc.find(b"\x00", stroff + n_strx)
                if kc[stroff + n_strx : end] == b"__ZN35AMDRadeonX6000_AmdRadeonFramebuffer27reportCapabilities_LinkInfoEv":
                    rep_va = n_value & 0xFFFFFFFF
                    break
        cur += cmdsize
    assert rep_va is not None, "reportCapabilities_LinkInfo exported symbol not found in live KC"
    rep_asm = disasm_slice(kc, rep_va, 0x260)
    assert "*0x230(%rax)" in rep_asm, "Missing link->vtable[0x230] call in reportCapabilities_LinkInfo"
    # Verify audio-codec-info table matches 0x00030100 + 0x00020000*i for i=0..5
    tbl_m = re.search(r"leaq\s+0x[0-9a-f]+\(%rip\),\s+%rcx\s+##\s+0x([0-9a-f]+)", rep_asm)
    assert tbl_m, "Could not locate audio-codec-info table in reportCapabilities_LinkInfo"
    tbl_va = int(tbl_m.group(1), 16)
    tbl = struct.unpack_from("<6I", kc, tbl_va)
    expected_tbl = tuple(0x00000100 | ((3 + 2 * i) << 16) for i in range(6))
    assert tbl == expected_tbl, f"audio-codec-info table mismatch: {tbl} != {expected_tbl}"
    print(f"[PASS] Live KC ABI verified: reportCapabilities_LinkInfo @ {hex(rep_va)} & audio-codec-info table @ {hex(tbl_va)}")


def test_cea_edid_logic_in_cpp():
    # Compile a tiny host C++ test harness verifying CEA-861 EDID parser & codec-info remap logic
    src = X6000FB_CPP.read_text()
    # Extract constants + DcAudioModeEntry + isExternalAudioSignal + decodeEncFromCodecInfo + codecInfoForAud + CEA parser
    m = re.search(r"constexpr UInt32 kDcSignalHdmiTypeA.*?return true;\n\s*\}", src, re.S)
    assert m, "Could not extract CEA EDID parser from X6000FB.cpp"
    snippet = re.sub(r"void applyCodecInfoFix\(.*?\n\s*\}\n", "", m.group(0), flags=re.S)

    harness = f"""
#include <cstdint>
#include <cstring>
#include <cassert>
#include <cstdio>
using UInt8 = uint8_t;
using UInt32 = uint32_t;
using SInt32 = int32_t;
template<typename T> T& getMember(void* p, size_t off) {{ return *reinterpret_cast<T*>(reinterpret_cast<UInt8*>(p) + off); }}
{snippet}

int main() {{
    assert(isExternalAudioSignal(kDcSignalHdmiTypeA));
    assert(isExternalAudioSignal(kDcSignalDp));
    assert(isExternalAudioSignal(kDcSignalDpMst));
    assert(!isExternalAudioSignal(0x80)); // eDP internal panel must never be touched
    assert(!isExternalAudioSignal(0x0));

    // Codec-info Pin NID <-> endpoint index mapping tests
    assert(decodeEncFromCodecInfo(0x00030100) == 0);
    assert(decodeEncFromCodecInfo(0x00050100) == 1);
    assert(decodeEncFromCodecInfo(0x00090100) == 3);
    assert(decodeEncFromCodecInfo(0x000D0100) == 5);
    assert(decodeEncFromCodecInfo(0x00040100) == -1);
    assert(decodeEncFromCodecInfo(0x00000000) == -1);
    assert(codecInfoForAud(0) == 0x00030100);
    assert(codecInfoForAud(1) == 0x00050100);
    assert(codecInfoForAud(3) == 0x00090100);
    // Build a 256-byte EDID with KOIOS K2719U CEA-861 extension (basic_audio=1, SAD=09 7f 07, speaker=01 00 00)
    UInt8 edid[256]{{}};
    UInt8* ext = edid + 128;
    ext[0] = 0x02; ext[1] = 0x03; ext[2] = 12; ext[3] = 0xF1;
    // Tag 1 (Audio Data Block), len 3: 09 7f 07
    ext[4] = (1 << 5) | 3; ext[5] = 0x09; ext[6] = 0x7F; ext[7] = 0x07;
    // Tag 4 (Speaker Allocation), len 3: 01 00 00
    ext[8] = (4 << 5) | 3; ext[9] = 0x01; ext[10] = 0x00; ext[11] = 0x00;
    unsigned sum = 0;
    for (int i = 0; i < 127; ++i) sum += ext[i];
    ext[127] = static_cast<UInt8>((256 - (sum & 0xFF)) & 0xFF);

    UInt8 stream[0x400]{{}};
    assert(populateAudioInfoFromCeaEdid(stream, edid, sizeof(edid)));
    assert(getMember<UInt8>(stream, kStreamAudioFlagsOff) == 0x81);
    assert(getMember<UInt32>(stream, kStreamAudioModeCntOff) == 1);
    auto* m = reinterpret_cast<DcAudioModeEntry*>(stream + kStreamAudioModesOff);
    assert(m[0].formatCode == 1);
    assert(m[0].channelCount == 2);
    assert(m[0].sampleRates == 0x7F);
    assert(m[0].sampleSize == 0x07);

    // Negative test: non-audio monitor (no CEA block) must return false and leave stream untouched
    UInt8 noAudioEdid[256]{{}};
    UInt8 stream2[0x400]{{}};
    assert(!populateAudioInfoFromCeaEdid(stream2, noAudioEdid, sizeof(noAudioEdid)));
    assert(getMember<UInt8>(stream2, kStreamAudioFlagsOff) == 0);
    assert(getMember<UInt32>(stream2, kStreamAudioModeCntOff) == 0);

    // Checksum failure must return false
    ext[127] ^= 0x01;
    UInt8 stream3[0x400]{{}};
    assert(!populateAudioInfoFromCeaEdid(stream3, edid, sizeof(edid)));

    std::puts("[PASS] CEA-861 EDID audio parser unit tests passed (positive, non-audio, bad checksum)");
    return 0;
}}
"""
    with tempfile.TemporaryDirectory() as td:
        cpp = Path(td) / "t.cpp"
        exe = Path(td) / "t"
        cpp.write_text(harness)
        subprocess.check_call(
            ["clang++", "-std=c++17", "-Wall", "-Wextra", "-Werror", "-Wno-unused-const-variable", str(cpp), "-o", str(exe)]
        )
        subprocess.check_call([str(exe)])


if __name__ == "__main__":
    test_live_kc_abi()
    test_cea_edid_logic_in_cpp()
