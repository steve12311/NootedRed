import re

from metal_cache import array


def reusable_payloads(path, namespace):
    payloads = {}
    for name, block in re.findall(r'inline constexpr UInt8 (Patched\d+)\[\] = \{(.*?)\n\};', path.read_text(), re.S):
        payload = bytes(int(value, 16) for value in re.findall(r'0x([0-9A-Fa-f]{2})', block))
        payloads.setdefault(payload, f'{namespace}::{name}')
    return payloads


def replacement_array(name, payload, reusable):
    if payload in reusable:
        return '', reusable[payload]
    return array(name, payload), name


def clear_relative_fields(payload, refs, site_offset):
    result = bytearray(payload)
    for field, *_ in refs:
        offset = field - site_offset
        if 0 <= offset and offset + 4 <= len(result):
            result[offset:offset + 4] = bytes(4)
    return bytes(result)
