"""从 ASIC 硬件描述读取 VCN2 设备及其 VA 解码分类。"""
from display_devices import asic_profiles


def devices():
    return [(device, family) for device, generation, family in asic_profiles() if generation == 'VCN22']
