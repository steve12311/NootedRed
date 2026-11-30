from pathlib import Path
import re
import struct
import subprocess
import tempfile

ROOT = Path(__file__).resolve().parents[1]
CACHE = Path("/System/Volumes/Preboot/Cryptexes/OS/System/Library/dyld")
BASE = 0x7FF800000000
INITIALIZER = BASE + 0x310C55FE0
UUID = bytes.fromhex("5a3da575f02e33dc9b14f663050011e6")


def read_cache(address, size):
    main = CACHE / "dyld_shared_cache_x86_64h"
    with main.open("rb") as file:
        header = file.read(104)
    assert header[88:104] == UUID, "需要 25G342 的 x86_64h 缓存"
    for path in sorted(CACHE.glob(main.name + "*")):
        if path.suffix in {".map", ".atlas"}:
            continue
        with path.open("rb") as file:
            header = file.read(104)
            if not header.startswith(b"dyld_v1"):
                continue
            offset, count = struct.unpack_from("<II", header, 16)
            file.seek(offset)
            for start, length, position, _, _ in struct.iter_unpack("<QQQII", file.read(count * 32)):
                if start <= address and address + size <= start + length:
                    file.seek(position + address - start)
                    result = file.read(size)
                    assert len(result) == size
                    return result
    raise AssertionError(f"未找到缓存地址 {address:#x}")


PROBE = r'''
#include <array>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <sys/mman.h>

extern "C" const uint8_t metalTopology[], metalTopologyPCI[], metalTopologyEnd[];
constexpr size_t PatchOffset = 0x10f, InitializerSize = 0x228, MemorySize = 0x372000;
const uint8_t native[] = { INITIALIZER_BYTES };
const uint8_t vectors[] = { VECTOR_BYTES };
const uint8_t scratch[] = { SCRATCH_BYTES };

uint32_t word(const uint8_t* bytes, size_t offset) {
    uint32_t result;
    std::memcpy(&result, bytes + offset, sizeof(result));
    return result;
}

void put(uint8_t* bytes, size_t offset, uint32_t value) {
    std::memcpy(bytes + offset, &value, sizeof(value));
}

uint8_t* mapCode() {
    auto* p = static_cast<uint8_t*>(mmap(nullptr, MemorySize, PROT_READ | PROT_WRITE,
                                         MAP_PRIVATE | MAP_ANON, -1, 0));
    assert(p != MAP_FAILED);
    std::memcpy(p, native, sizeof(native));
    std::memcpy(p + 0x371a30, vectors, sizeof(vectors));
    return p;
}

void executable(uint8_t* memory) {
    assert(mprotect(memory, MemorySize, PROT_READ | PROT_EXEC) == 0);
}

int main() {
    static_assert(sizeof(native) == InitializerSize && sizeof(vectors) == 32);
    const auto start = reinterpret_cast<uintptr_t>(metalTopology);
    const auto target = reinterpret_cast<uintptr_t>(metalTopologyPCI) - start;
    assert(target == 9 && metalTopologyPCI[0] == 0 && metalTopologyPCI[1] == 0);
    assert(reinterpret_cast<uintptr_t>(metalTopologyEnd) - start == InitializerSize - PatchOffset);

    auto* original = mapCode();
    constexpr size_t ScratchTestOffset = 0x1000;
    std::memcpy(original + ScratchTestOffset, scratch, sizeof(scratch));
    executable(original);
    const auto nativeInit = reinterpret_cast<void (*)(void*, const void*, uint32_t)>(original);
    const auto nativeScratch = reinterpret_cast<uint32_t (*)(const void*)>(original + ScratchTestOffset);

    constexpr uint16_t devices[] = {0x15d8, 0x15dd, 0x15e7, 0x1636, 0x1638, 0x164c};
    constexpr uint32_t revisions[] = {0, 1, 2, 0x13, 0x14, 0x27, 0x28, 0x31, 0x32, UINT32_MAX};
    unsigned cases = 0;
    for (auto device : devices) {
        auto* patched = mapCode();
        std::memcpy(patched + PatchOffset, metalTopology, InitializerSize - PatchOffset);
        std::memcpy(patched + PatchOffset + target, &device, sizeof(device));
        executable(patched);
        const auto correctedInit = reinterpret_cast<void (*)(void*, const void*, uint32_t)>(patched);
        for (uint16_t pci : {device, uint16_t{0x6863}, uint16_t{0x1636}, uint16_t{0x1638}}) {
            for (uint32_t revision : revisions) {
                for (uint32_t variant = 0; variant < 16; ++variant) {
                    for (uint32_t se : {0U, 1U, 2U, 4U, UINT32_MAX}) {
                        for (uint32_t sa : {0U, 1U, 2U}) {
                            std::array<uint8_t, 0x204> abi{};
                            std::array<uint8_t, 0x200> expected{}, observed{};
                            for (size_t i = 0; i < abi.size(); ++i) { abi[i] = (i * 31 + cases * 17) & 255; }
                            for (size_t i = 0; i < expected.size(); ++i) { expected[i] = (i * 17 + cases * 37) & 255; }
                            observed = expected;
                            put(abi.data(), 0, pci | 0xabcd0000U);
                            put(abi.data(), 8, revision);
                            put(abi.data(), 0x20, 3 + cases % 9);
                            put(abi.data(), 0x88, se);
                            put(abi.data(), 0x90, sa);
                            const uint32_t flags = variant << 16;
                            nativeInit(expected.data(), abi.data(), flags);
                            correctedInit(observed.data(), abi.data(), flags);
                            if (pci == device && se == 1 && sa == 1 && (variant & 7) && revision <= 0x31) {
                                assert(word(expected.data(), 0x78) == 4);
                                assert(word(observed.data(), 0x78) == 1);
                                put(expected.data(), 0x78, 1);
                                put(expected.data(), 0x64, word(abi.data(), 0x20));
                                assert(nativeScratch(observed.data()) == word(abi.data(), 0x20));
                            }
                            assert(expected == observed);
                            ++cases;
                        }
                    }
                }
            }
        }
        munmap(patched, MemorySize);
    }
    munmap(original, MemorySize);
    printf("PASS %u 25G342 native/patched initializers and unchanged Scratch instructions\n", cases);
}
'''


def main():
    native = read_cache(INITIALIZER, 0x228)
    recorded = (ROOT / "NootedRed/MetalTopologyOriginal.inc").read_text()
    assert bytes(int(value, 16) for value in re.findall(r"0x([0-9a-f]{2})", recorded)) == native
    vectors = read_cache(INITIALIZER + 0x371A30, 32)
    scratch = (bytes.fromhex("415541564989fe4531ed")
               + read_cache(BASE + 0x310CFD11E + 0x55, 0x69 - 0x55)
               + bytes.fromhex("415e415dc3"))
    source = PROBE
    for marker, blob in [("INITIALIZER_BYTES", native), ("VECTOR_BYTES", vectors), ("SCRATCH_BYTES", scratch)]:
        source = source.replace(marker, ",".join(map(str, blob)))
    with tempfile.TemporaryDirectory(prefix="nred-metal-topology-") as tmp:
        path = Path(tmp)
        (path / "probe.cpp").write_text(source)
        subprocess.run(["xcrun", "clang++", "-arch", "x86_64", "-std=c++17", "-O2", "-Wall", "-Wextra", "-Werror",
                        str(path / "probe.cpp"), str(ROOT / "NootedRed/MetalTopologyPayload.s"),
                        "-o", str(path / "probe")], timeout=60, check=True)
        subprocess.run([str(path / "probe")], timeout=60, check=True)


if __name__ == "__main__":
    main()
