"""生成经过版本与机器码核对的 Metal 修复数据，不写系统缓存。"""
from pathlib import Path
import hashlib
import json
import struct
import subprocess
from metal_cache import CacheReader, macho, array, IMAGE
from display_devices import supported_devices
from cache_resolver_data import ResolverData

ROOT = Path(__file__).resolve().parents[1]
WORK = ROOT / "build/user-surface-sync"
FUNCTIONS = {
    "init": ("__Z29amdMtl_HWL_InitDeviceSettingsP18AMD_DeviceSettingsP18AMDCommonHwInfoRec",
             "886322b1d50af710d30ed4354c9b3000fee462c86e7c6ac0300ba88c4b3321e4"),
    "override": ("__Z33amdMtl_HWL_OverrideDeviceSettingsP18AMD_DeviceSettingsP18AMDCommonHwInfoRec",
                 "8944785f90985578b38c777def41df74dd6028f0eac779cdf396a17dc104cc8b"),
}


def for_device(records, device_id):
    # 完整 32 位比较只作用于本机核显，保留同进程中的独显原生初始化。
    guard = bytes.fromhex("817e0c38160000")
    payload = bytes.fromhex(records[0]["patched"])
    if payload.count(guard) != 1:
        raise ValueError("初始化设备比较指令未核实")
    result = [dict(record) for record in records]
    result[0]["patched"] = payload.replace(guard, guard[:3] + struct.pack("<I", device_id)).hex()
    return result


def relocation_fields(cache, code, address, targets, label):
    # 渲染专属目标编号保留；指令／数据分界与 rel32 解码复用公共生成器。
    resolver = ResolverData(cache, WORK)
    fields = []
    for offset, image, rva, indirect in resolver.references(code, address, label):
        target = resolver.images[image][1]+rva
        if indirect or target not in targets:
            raise ValueError(f'未核实的渲染重定位目标：{target:#x}')
        fields.append((offset, targets.index(target)))
    if sorted(kind for _, kind in fields) != [0, 1, 2]:
        raise ValueError('初始化外部引用不完整')
    return fields


def main():
    WORK.mkdir(parents=True, exist_ok=True)
    cache = CacheReader()
    try:
        originals = {}
        for label, (name, digest) in FUNCTIONS.items():
            address, code = cache.function(name)
            if hashlib.sha256(code).hexdigest() != digest:
                raise ValueError(f"{label} 未核实，拒绝生成")
            originals[label] = {"address": address, "code": code.hex()}
        if cache.read(0x7FFB10FC1DE8, 4) != struct.pack("<f", 3.0):
            raise ValueError("原生常量不匹配")
        candidate_obj = WORK / "srd-shared-init.o"
        subprocess.run(["clang", "-c", str(ROOT / "tools/surface_sync_srd_shared_init.s"),
                        "-o", str(candidate_obj)], check=True, timeout=60)
        candidate_data = candidate_obj.read_bytes()
        _, candidate_sections, _ = macho(lambda a, n: candidate_data[a:a+n], 0)
        candidate_text = next(s for s in candidate_sections if s[0] == "__text")
        candidate_payload = candidate_data[candidate_text[3]:candidate_text[3]+candidate_text[2]]
        if len(candidate_payload) != 215:
            raise ValueError("共享 SRD 的补丁长度错误")
        records = []
        for label in FUNCTIONS:
            item = originals[label]
            patched = candidate_payload if label == "init" else b"\xe9" + struct.pack(
                "<i", originals["init"]["address"] + 166 - item["address"] - 5) + b"\x90" * 5
            if len(patched) != len(bytes.fromhex(item["code"])):
                raise ValueError("补丁越界")
            records.append({"label": label, "address": item["address"],
                            "original": item["code"], "patched": patched.hex()})
        device_records = [{"device_id": device, "srd_shared_records": for_device(records, device)}
                          for device in supported_devices()]
        header = "// 由 tools/build_surface_sync_patch.py 生成，不手工编辑。\n#pragma once\n#include <IOKit/IOTypes.h>\n#include <UserCacheResolver.hpp>\n"
        header += "namespace UserSurfaceSyncData {\n" + array("CacheMagic", cache.magic) + array("CacheUUID", cache.uuid)
        header += f"inline constexpr UInt64 CacheBase = 0x{cache.base:X}ULL;\n"
        header += "struct Patch { UInt64 offset; const UInt8* original; const UInt8* patched; UInt32 size; };\n"
        for i, r in enumerate(records):
            patched_name = "SrdSharedPatched0" if i == 0 else f"Patched{i}"
            header += array(f"Original{i}", bytes.fromhex(r["original"])) + array(patched_name, bytes.fromhex(r["patched"]))

        header += "inline constexpr Patch SrdSharedPatches[] = {\n" + ",\n".join(
            f"    {{0x{r['address']-cache.base:X}ULL, Original{i}, {'SrdSharedPatched0' if i == 0 else 'Patched1'}, sizeof(Original{i})}}"
            for i, r in enumerate(records)) + "\n};\n"
        for entry in device_records[1:]:
            suffix = f"{entry['device_id']:04X}"
            header += array(f"SharedInit{suffix}", bytes.fromhex(entry["srd_shared_records"][0]["patched"]))
            header += f"inline constexpr Patch SharedPatches{suffix}[] = {{\n"
            header += (f"    {{SrdSharedPatches[0].offset, Original0, SharedInit{suffix}, sizeof(Original0)}},\n"
                       f"    SrdSharedPatches[1]\n}};\n")
        header += "struct DevicePatchSet { UInt32 deviceID; const Patch* shared; };\n"
        header += "inline constexpr DevicePatchSet DevicePatches[] = {\n"
        header += "    {0x1638, SrdSharedPatches},\n"
        header += ",\n".join(f"    {{0x{e['device_id']:04X}, SharedPatches{e['device_id']:04X}}}"
                             for e in device_records[1:]) + "\n};\n"
        header += ("inline constexpr const DevicePatchSet* findDevice(UInt32 deviceID) {\n"
                   "    for (const auto& entry : DevicePatches) { if (entry.deviceID == deviceID) { return &entry; } }\n"
                   "    return nullptr;\n}\n")
        # 动态缓存解析只接受相同实现的完整函数；UUID 不参与兼容判定。
        targets = [0x7FFB10FC1DE8, 0x7FFB10C5622B, 0x7FFB10C565C6]
        init_address = originals['init']['address']
        variants = [('OriginalInitLinks', bytes.fromhex(records[0]['original'])),
                    ('SharedInitLinks', candidate_payload)]
        header += 'struct RelativeField { UInt32 offset; UInt32 target; };\n'
        for name, code in variants:
            fields = relocation_fields(cache, code, init_address, targets, name)
            header += f'inline constexpr RelativeField {name}[] = {{\n'
            header += ',\n'.join(f'    {{{offset}, {kind}}}' for offset, kind in fields) + '\n};\n'
        for name, address, size in [('NativeOverride', targets[1], 923), ('NativeDump', targets[2], 6)]:
            native = cache.read(address, size)
            if name == 'NativeOverride' and hashlib.sha256(native).hexdigest() != '9f4d151c607e74ed7710e81d437013fef73afe83bbbbd94179d2d429ca611ea6':
                raise ValueError('原生配置函数未核实')
            if name == 'NativeDump' and native.hex() != '554889e55dc3':
                raise ValueError('原生调试函数未核实')
            header += array(name, native)
        header += f'inline constexpr UInt32 OverrideEntryInInit = 166;\n'
        header += f'inline constexpr char DriverPath[] = "{IMAGE}";\n'
        for name, address in [('InitRVA', init_address), ('OverrideRVA', originals['override']['address']),
                              ('NativeOverrideRVA', targets[1])]:
            header += f'inline constexpr UInt64 {name} = 0x{address-cache.image_base:X}ULL;\n'
        header += "inline constexpr UInt32 MaxPatchSize = 215;\n}\n"
        (WORK / "UserSurfaceSyncData.hpp").write_text(header)
        (ROOT / "NootedRed/UserSurfaceSyncData.hpp").write_text(header)
        (WORK / "patch-data.json").write_text(json.dumps({"originals": originals,
                                                         "srd_shared_records": records,
                                                         "device_records": device_records,
                                                         "cache_base": cache.base}, indent=2) + "\n")
        print(f"Generated render patches for {len(device_records)} NRed PCI IDs")
    finally:
        cache.close()


if __name__ == "__main__":
    main()
