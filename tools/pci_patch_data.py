def device_table(devices, site, offset):
    ids = ', '.join(f'0x{device:04X}' for device in devices)
    return (f'inline constexpr UInt32 PCISite[] = {{{site}, {offset}}};\n'
            f'inline constexpr UInt32 DeviceIDs[] = {{{ids}}};\n')


def pci_offset(payload, prefix):
    guard = prefix + bytes.fromhex('3816')
    if payload.count(guard) != 1:
        raise ValueError('PCI ID 比较指令未核实')
    return payload.index(guard) + len(prefix)
