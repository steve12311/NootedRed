"""从生成头和固定夹具构建 DVPF 显示清单；不读取系统缓存或驱动文件。"""
from __future__ import annotations

import json
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'vpf'))
from build_opengl_patch import payload
import generate_manifest
import schema as vpf_schema

import display_schema as schema

ROOT = Path(__file__).resolve().parents[2]
OPENGL_HEADER = ROOT / 'NootedRed/UserOpenGLData.hpp'
OPENGL_FIXTURE = ROOT / 'tools/fixtures/opengl-compat.json'
NRed_SOURCE = ROOT / 'NootedRed/NRed.cpp'

OPENGL_DRIVER_NAME = 'AMDRadeonX5000GLDriver'
METAL_DRIVER_PATH = ('/System/Library/Extensions/AMDRadeonX5000MTLDriver.bundle/Contents/MacOS/'
                     'AMDRadeonX5000MTLDriver')
USER_LIMIT = 0x0000800000000000

_BYTE_ARRAY = re.compile(r'inline constexpr UInt8 ([A-Za-z_]\w*)\[\] = \{(.*?)\};', re.S)
_REF_ARRAY = re.compile(
    r'inline constexpr\s+UserCacheResolver::Reference\s+([A-Za-z_]\w*)\[\]\s*=\s*\{(.*?)\};', re.S
)
_SCALAR = re.compile(r'inline constexpr\s+(?:UInt8|UInt32|UInt64)\s+([A-Za-z_]\w*)\s*=\s*([^;]+);')


def _number(token: str) -> int:
    token = token.strip()
    if not re.fullmatch(r'(0x[0-9A-Fa-f]+|\d+)(?:ULL|UL|U|L)?', token):
        raise ValueError(f'无法解析的常量: {token!r}')
    return int(re.sub(r'(?:ULL|UL|U|L)$', '', token), 0)


def byte_arrays(path: Path) -> dict[str, bytes]:
    text = path.read_text()
    result = {}
    for name, body in _BYTE_ARRAY.findall(text):
        values = [int(token, 0) for token in body.replace('\n', ' ').split(',') if token.strip()]
        result[name] = bytes(values)
    return result


def reference_arrays(path: Path) -> dict[str, list[dict]]:
    text = path.read_text()
    result = {}
    for name, body in _REF_ARRAY.findall(text):
        rows = []
        for row in re.findall(r'\{([^{}]*)\}', body):
            values = [_number(field) for field in row.split(',')]
            if len(values) != 4:
                raise ValueError(f'{path.name}: {name} 引用行格式非法')
            rows.append({'offset': values[0], 'image': values[1], 'rva': values[2], 'indirect': values[3]})
        result[name] = rows
    return result


def scalars(path: Path) -> dict[str, int]:
    text = path.read_text()
    return {name: _number(value) for name, value in _SCALAR.findall(text)}


def supported_devices() -> list[int]:
    """与 NRed.cpp 的 APU 白名单保持一致；不引入第二份设备列表。"""
    source = NRed_SOURCE.read_text()
    start = source.index('switch (this->deviceID)')
    end = source.index('default: PANIC', start)
    devices = [int(value, 16) for value in re.findall(r'case (0x[0-9A-Fa-f]+):', source[start:end])]
    if not devices or len(devices) != len(set(devices)) or 0x1638 not in devices:
        raise ValueError('NRed PCI 分类未核实')
    return [0x1638] + sorted(set(devices) - {0x1638})


def _feature(**values) -> dict:
    values.setdefault('sharedFeature', None)
    values.setdefault('requiredGroupMask', 0)
    values.setdefault('conflictGroupMask', 0)
    values.setdefault('pageLocalFallback', False)
    values.setdefault('installable', True)
    values.setdefault('cacheUUID', None)
    values.setdefault('sites', [])
    values.setdefault('sharedSites', [])
    values.setdefault('refs', {})
    return values


def load_opengl() -> list[dict]:
    fixture = json.loads(OPENGL_FIXTURE.read_text())
    arrays = byte_arrays(OPENGL_HEADER)
    refs = reference_arrays(OPENGL_HEADER)
    result = []
    for profile in fixture['profiles']:
        major = profile['major']
        page = bytes.fromhex(profile['pages'][0]['bytes'])
        hw = profile['hw']
        instruction = 0x10f
        size = len(arrays[f'NativeHw{major}']) - instruction
        page_offset = hw['tailOffset'] - (0x128 - instruction)
        offset = hw['address'] + instruction
        page_address = offset - page_offset
        original = page[page_offset:page_offset + size]
        if (arrays[f'Page{major}_0'] != page or arrays[f'NativeHw{major}'][instruction:] != original
                or page_address & 4095):
            raise ValueError(f'Darwin{major} OpenGL 参考数据不匹配')
        for device in supported_devices():
            replacement = payload(offset, tuple(hw['constants']), device)
            if len(replacement) != size:
                raise ValueError(f'Darwin{major} PCI {device:#x} OpenGL 拓扑载荷长度不符')
            result.append(_feature(
                key=f'OpenGLHwInfo_Darwin{major}_{device:04X}',
                feature='OpenGLHwInfo', domain='OpenGLValidatedPage', group='GLHwInfo',
                os=[f'Darwin{major}'], osMask=schema.OS_BITS[f'Darwin{major}'], deviceID=device,
                evidence='FullPageLocalBlock', maxSites=1, maxPatchedBytes=size, pageLocalFallback=True,
                imagePath=OPENGL_DRIVER_NAME, source='UserOpenGLData.hpp',
                sites=[dict(offset=offset, size=size, original=original, replacement=replacement,
                            dynamicOffset=0, dynamicSize=0, functionIndex=0, instructionOffset=instruction,
                            functionRVA=hw['address'], functionSize=len(arrays[f'NativeHw{major}']),
                            pageFileOffset=page_address, pageOffset=page_offset, pageHash=schema.format_digest(page),
                            cppPatch=f'UserOpenGLData::OS{major}Patches[0]',
                            cppLocation=f'UserOpenGLData::Resolver{major}.locations[0].offset')],
                refs={'original': refs[f'OriginalHwRefs{major}'], 'patched': refs[f'PatchedHwRefs{major}']},
            ))

    return result


_METAL = {
    'DisplaySRD': ('MetalSrdShared', 'MetalRenderCore'),
    'DisplayMetalTopology': ('MetalTopology', 'MetalTopology'),
}


def load_metal() -> list[dict]:
    result = []
    for feature in generate_manifest.build_all():
        if feature['feature'] not in _METAL:
            continue
        display_feature, group = _METAL[feature['feature']]
        if feature['evidence'] == 'ExactValidatedBuild':
            evidence = 'ExactStaticPayload'
        else:
            evidence = 'FullFunctionWithRefs'
        shared_sites = []
        for patch in feature['patches']:
            shared_sites.append(
                {
                    'offset': patch['referenceOffset'],
                    'size': patch['size'],
                    'original': patch['_original'],
                    'replacement': patch['_patched'],
                    'functionIndex': patch['function'] if patch['function'] is not None else 0xFFFFFFFF,
                    'instructionOffset': patch['instructionOffset'] or 0,
                    'dynamicOffset': 0,
                    'dynamicSize': 0,
                }
            )
        if shared_sites:
            max_sites = len(shared_sites)
            max_bytes = max(site['size'] for site in shared_sites)
        else:
            max_sites = len(feature['locations'])
            max_bytes = max(feature['functions'][loc['function']]['size'] - loc['offset']
                            for loc in feature['locations'])
        image = feature['images'][0]['path'] if feature['images'] else METAL_DRIVER_PATH
        result.append(
            _feature(
                key=feature['key'],
                feature=display_feature,
                domain='MetalSharedCache',
                group=group,
                os=feature['os'],
                osMask=schema.os_mask(feature['os']),
                deviceID=feature['deviceID'],
                evidence=evidence,
                sharedFeature=feature['feature'],
                maxSites=max_sites,
                maxPatchedBytes=max_bytes,
                pageLocalFallback=False,
                installable=True,
                imagePath=image,
                source=feature['source'],
                cacheUUID=feature['cacheUUID'],
                sharedSites=shared_sites,
            )
        )
    return result


def load_kernel() -> list[dict]:
    common = {
        'os': ['Darwin23', 'Darwin24', 'Darwin25'],
        'osMask': schema.os_mask(['Darwin23', 'Darwin24', 'Darwin25']),
        'deviceID': 0,
        'maxSites': 0,
        'maxPatchedBytes': 0,
        'installable': False,
    }
    return [
        _feature(
            key='KernelGFX9Capabilities',
            feature='KernelGFX9Capabilities',
            domain='KernelGraphics',
            group='KernelGFX9',
            evidence='KernelSymbolAndABI',
            imagePath='AMDRadeonX5000',
            source='X5000.cpp',
            **common,
        ),
        _feature(
            key='KernelDCNScanout',
            feature='KernelDCNScanout',
            domain='KernelFramebuffer',
            group='KernelScanout',
            evidence='KernelSymbolAndABI',
            imagePath='AMDRadeonX6000Framebuffer',
            source='X6000FB.cpp',
            **common,
        ),
        _feature(
            key='KernelFramebuffer',
            feature='KernelFramebuffer',
            domain='KernelFramebuffer',
            group='KernelScanout',
            evidence='KernelSymbolAndABI',
            imagePath='AMDRadeonX5000',
            source='AMDGFX9DCNDisplay.cpp',
            **common,
        ),
    ]


def validate(features: list[dict]) -> None:
    keys = set()
    for feature in features:
        key = (feature['feature'], tuple(feature['os']), feature['deviceID'])
        if key in keys:
            raise ValueError(f'显示功能重复: {key}')
        keys.add(key)
        allowed = {
            'feature': schema.FEATURES,
            'domain': schema.DOMAINS,
            'group': schema.GROUPS,
            'evidence': schema.EVIDENCE,
        }
        for name, values in allowed.items():
            if feature[name] not in values:
                raise ValueError(f'{feature["key"]}: 未知 {name} {feature[name]}')
        if feature['feature'] not in schema.GROUP_MEMBERS[feature['group']]:
            raise ValueError(f'{feature["key"]}: 功能不属于组 {feature["group"]}')
        if feature['osMask'] != schema.os_mask(feature['os']):
            raise ValueError(f'{feature["key"]}: Darwin 掩码不一致')
        if not 0 <= feature['deviceID'] <= 0xFFFF:
            raise ValueError(f'{feature["key"]}: 设备 ID 非法')
        if not feature['os'] or not feature['imagePath'] or not feature['source']:
            raise ValueError(f'{feature["key"]}: Darwin/映像/来源声明不完整')
        group_bits = (1 << len(schema.GROUPS)) - 1
        if feature['requiredGroupMask'] & ~group_bits or feature['conflictGroupMask'] & ~group_bits:
            raise ValueError(f'{feature["key"]}: 组掩码越界')
        if len(feature['sharedSites']) > feature['maxSites'] or len(feature['sites']) > feature['maxSites']:
            raise ValueError(f'{feature["key"]}: 站点预算超限')
        if feature['domain'] == 'OpenGLValidatedPage':
            if feature['deviceID'] == 0 or len(feature['sites']) != 1 or not feature['pageLocalFallback']:
                raise ValueError(f'{feature["key"]}: OpenGL 设备/页内声明不完整')
        if feature['domain'] == 'MetalSharedCache':
            if feature['sharedFeature'] is None:
                raise ValueError(f'{feature["key"]}: Metal 缺少共享功能绑定')
            if not feature['sharedSites'] and (feature['evidence'] != 'FullFunctionWithRefs'
                                               or not 0 < feature['maxSites'] <= 32
                                               or not 0 < feature['maxPatchedBytes'] <= 512):
                raise ValueError(f'{feature["key"]}: Metal 缺少运行时站点约束')
        if feature['domain'] in ('KernelGraphics', 'KernelFramebuffer', 'GPUObservation'):
            if feature['sites'] or feature['sharedSites'] or feature['installable']:
                raise ValueError(f'{feature["key"]}: 内核/观测条目不得携带用户态站点或标为可安装')
        for site in feature['sites'] + feature['sharedSites']:
            if not 0 < site['size'] <= feature['maxPatchedBytes']:
                raise ValueError(f'{feature["key"]}: 站点长度越界')
            if len(site['original']) != site['size'] or len(site['replacement']) != site['size']:
                raise ValueError(f'{feature["key"]}: 原始/替换字节长度不符')
            if site['dynamicOffset'] < 0 or site['dynamicSize'] < 0 or site['dynamicOffset'] + site[
                    'dynamicSize'] > site['size']:
                raise ValueError(f'{feature["key"]}: 动态范围越界')
            if site['offset'] < 0 or site['offset'] >= USER_LIMIT or site['size'] > USER_LIMIT - site['offset']:
                raise ValueError(f'{feature["key"]}: 站点地址越界')
        for site in feature['sites']:
            if feature['domain'] == 'OpenGLValidatedPage':
                if (site['offset'] & 4095) + site['size'] > 4096:
                    raise ValueError(f'{feature["key"]}: 页内站点跨页')
                if site['functionIndex'] not in (0, 1):
                    raise ValueError(f'{feature["key"]}: OpenGL 函数索引非法')
    features.sort(key=lambda item: (schema.FEATURE_ORDER[item['feature']], item['osMask'], item['deviceID']))
    if len(features) != len(keys):
        raise ValueError('显示功能键重复')


def build_all() -> list[dict]:
    features = load_opengl() + load_metal() + load_kernel()
    validate(features)
    # 排序后再次校验唯一性；validate 已保证无重复。
    features.sort(key=lambda item: (schema.FEATURE_ORDER[item['feature']], item['osMask'], item['deviceID']))
    return features


def strip(feature: dict) -> dict:
    def clean(value):
        if isinstance(value, bytes):
            return value.hex()
        if isinstance(value, dict):
            return {key: clean(item) for key, item in value.items()
                if not key.startswith('_') and not key.startswith('cpp')}
        if isinstance(value, list):
            return [clean(item) for item in value]
        return value

    return clean(feature)
