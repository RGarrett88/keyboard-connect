"""Check the USB descriptors actually embedded in a Pico 2 W UF2 image."""
import argparse
from pathlib import Path
import struct


def verify(path: Path, keyboard_only: bool, mouse: bool = False) -> None:
    uf2 = path.read_bytes()
    assert len(uf2) % 512 == 0, "Truncated UF2"
    chunks = {}
    for start in range(0, len(uf2), 512):
        block = uf2[start:start + 512]
        magic1, magic2, flags, address, length, _, _, family = struct.unpack_from("<8I", block)
        assert (magic1, magic2) == (0x0A324655, 0x9E5D5157), "Invalid UF2 header"
        assert struct.unpack_from("<I", block, 508)[0] == 0x0AB16F30
        # Picotool prepends an absolute-address block with the bootrom's IGNORE
        # extension. It is metadata, not firmware written to that address.
        if flags & 0x8000 and family == 0xE48BFF57:
            assert struct.unpack_from("<I", block, 32 + length)[0] == 0x9957E304
            continue
        assert flags & 0x2000 and family == 0xE48BFF59, "Not RP2350 ARM Secure firmware"
        assert 0 < length <= 476
        # SDK reserves the final three sectors for Bluetooth banks and RP2350-E10.
        assert 0x10000000 <= address < address + length <= 0x103FD000, "Image overlaps saved pairings"
        chunks[address] = block[32:32 + length]
    base = min(chunks)
    image = bytearray(max(a + len(b) for a, b in chunks.items()) - base)
    for address, data in chunks.items():
        image[address - base:address - base + len(data)] = data

    device = bytes([18, 1, 0, 2, 0 if keyboard_only else 0xEF,
                    0 if keyboard_only else 2, 0 if keyboard_only else 1, 8,
                    0xFE, 0xCA, 0x11 if keyboard_only else 0x10, 0x40,
                    0, 1, 1, 2, 3, 1])
    assert image.count(device) == 1, "Expected device descriptor with eight-byte EP0"
    total, interfaces = (34, 1) if keyboard_only else (100, 3)
    if mouse:
        total += 25
        interfaces += 1
    header = bytes([9, 2, total, 0, interfaces, 1, 0, 0xA0, 50])
    offset = image.find(header)
    assert offset >= 0, "Expected configuration descriptor missing"
    config = image[offset:offset + total]
    actual_interfaces, endpoints = [], []
    pos = 0
    while pos < len(config):
        size, kind = config[pos:pos + 2]
        assert size >= 2 and pos + size <= total
        data = config[pos:pos + size]
        if kind == 4:
            actual_interfaces.append((data[2], data[5], data[6], data[7]))
        if kind == 5:
            endpoints.append((data[2], data[3], int.from_bytes(data[4:6], "little"), data[6]))
        pos += size
    assert pos == total
    assert len(actual_interfaces) == interfaces
    assert actual_interfaces[0] == (0, 3, 1, 1), "Interface 0 must be a boot keyboard"
    assert (0x81, 3, 8, 10) in endpoints, "Keyboard interrupt endpoint must be eight bytes"
    cdc_start = 2 if mouse else 1
    if mouse:
        assert actual_interfaces[1] == (1, 3, 0, 0), "Expected separate mouse report interface"
        assert (0x84, 3, 8, 1) in endpoints, "Expected mouse interrupt endpoint"
    if keyboard_only:
        expected = [(0x81, 3, 8, 10)] + ([(0x84, 3, 8, 1)] if mouse else [])
        assert endpoints == expected, "Unexpected extra interface or endpoint"
    else:
        assert actual_interfaces[cdc_start][1] == 2 and actual_interfaces[cdc_start + 1][1] == 10, "CDC interfaces missing"
    print(f"PASS: {path.name}: RP2350, EP0=8, boot keyboard on interface 0, {interfaces} interface(s), saved flash preserved")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("image", type=Path)
    parser.add_argument("--keyboard-only", action="store_true")
    parser.add_argument("--mouse", action="store_true", help="Expect the separate Kanata mouse interface")
    args = parser.parse_args()
    verify(args.image, args.keyboard_only, args.mouse)
