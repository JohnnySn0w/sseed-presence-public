"""Add SDK-native OTA loaders to an OEM-preserving H01 candidate; no device access."""
import argparse
import hashlib
import json
from pathlib import Path
import struct
import sys


def require(value, message):
    if not value:
        raise ValueError(message)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--harness', type=Path, required=True)
    ap.add_argument('--candidate', type=Path, required=True)
    ap.add_argument('--sdk-ufw', type=Path, required=True)
    ap.add_argument('--output', type=Path, required=True)
    args = ap.parse_args()
    require(not args.output.exists() and not args.output.with_suffix('.json').exists(), 'Output exists')
    sys.path.insert(0, str(args.harness.resolve() / 'tools/ufw-repack'))
    from repack_ufw import parse_ufw, _decrypt_block, jl_crc16, jl_enc_cipher
    candidate = args.candidate.read_bytes()
    provenance = json.loads(args.candidate.with_suffix('.json').read_text())
    require(hashlib.sha256(candidate).hexdigest() == provenance['output_sha256'], 'Candidate hash mismatch')
    before = parse_ufw(candidate)
    require(before.chipkey == 0x9847 and b'AC707N' in before.header_plain, 'Wrong target')
    inner = candidate[before.inner_offset:]
    sdk = args.sdk_ufw.read_bytes()
    sdk_layout = parse_ufw(candidate[:27] + sdk)
    require(sdk_layout.chipkey == before.chipkey, 'SDK loader source chipkey mismatch')
    sdk_header = bytes(_decrypt_block(sdk[:64], 0xffff))
    require(jl_crc16(sdk_header[2:]) == int.from_bytes(sdk_header[:2], 'little'), 'SDK header CRC')
    require(b'AC707N' in sdk_header, 'Wrong SDK target')
    count = int.from_bytes(sdk_header[8:10], 'little')
    require(jl_crc16(sdk[64:64 + count * 80]) == int.from_bytes(sdk_header[2:4], 'little'), 'SDK list CRC')
    replacements = {}
    for i in range(count):
        ph = bytes(_decrypt_block(sdk[64+i*80:144+i*80], 0xffff))
        ty, ix, crc, _, off, size, _, _, name = struct.unpack('<HHHHIII44s16s', ph)
        name = name.rstrip(b'\0').decode('ascii')
        if name in ('ota.bin', 'v_ota.bin'):
            payload = sdk[off:off+size]
            require(len(payload) == size, 'Truncated SDK loader')
            if name == 'ota.bin':
                require(jl_crc16(payload) == crc, 'SDK OTA data CRC')
            replacements[name] = (payload, crc)
    require(set(replacements) == {'ota.bin', 'v_ota.bin'}, 'Missing SDK loader entries')
    ota = replacements['ota.bin'][0]
    # Validate the loader directory, all loader bodies, and their own headers.
    cursor = 0
    found_ble = False
    first_data_offset = struct.unpack_from('<I', ota, 4)[0]
    while True:
        header = ota[cursor:cursor+32]
        require(len(header) == 32, 'Truncated loader directory')
        hc, dc, off, size, flags, _, idx, name = struct.unpack('<HHIIBBH16s', header)
        require(jl_crc16(header[2:]) == hc, 'Loader directory header CRC')
        body = ota[off:off+size]
        require(len(body) == size and jl_crc16(body) == dc, 'Loader body CRC')
        require(jl_crc16(body[2:32]) == int.from_bytes(body[:2], 'little'), 'Loader own header CRC')
        found_ble |= name.rstrip(b'\0') == b'ble_app_ota.bin'
        cursor += 32
        if cursor >= first_data_offset:
            break
    require(found_ble, 'Native BLE app loader missing')
    # Rebuild only the transport container. Flash.bin's bytes and its internal geometry stay fixed.
    result = bytearray(inner[:before.entries[0].eoffset])
    headers = []
    for ent in before.entries:
        while len(result) % 32:
            result.append(0xff)
        ph = bytearray(ent.plain_header)
        payload = inner[ent.eoffset:ent.eoffset+ent.esize]
        if ent.name in replacements:
            payload, crc = replacements[ent.name]
            struct.pack_into('<H', ph, 4, crc)
        struct.pack_into('<III', ph, 8, len(result), len(payload), (len(payload)+31)//32*32)
        result.extend(payload)
        jl_enc_cipher(ph, 0, len(ph), 0xffff)
        headers.extend(ph)
    while len(result) % 32:
        result.append(0xff)
    h = bytearray(before.header_plain)
    struct.pack_into('<I', h, 4, len(result))
    struct.pack_into('<H', h, 2, jl_crc16(bytes(headers)))
    struct.pack_into('<H', h, 0, jl_crc16(bytes(h[2:])))
    jl_enc_cipher(h, 0, len(h), 0xffff)
    result[:64] = h
    result[64:64+len(headers)] = bytes(headers)
    # Parse using a dummy Qix prefix solely to inspect the native container.
    after = parse_ufw(candidate[:27] + bytes(result))
    require(after.flash_bin_plain == before.flash_bin_plain, 'H01 flash image changed')
    require(after.chipkey == before.chipkey, 'Chipkey changed')
    for old, new in zip(before.entries, after.entries):
        require((old.name, old.etype) == (new.name, new.etype), 'Entry identity changed')
        original = inner[old.eoffset:old.eoffset+old.esize]
        actual = bytes(result[new.eoffset:new.eoffset+new.esize])
        require(actual == (replacements[old.name][0] if old.name in replacements else original), 'Payload changed unexpectedly')
    require(jl_crc16(after.header_plain[2:]) == int.from_bytes(after.header_plain[:2], 'little'), 'Output header CRC')
    require(jl_crc16(bytes(headers)) == int.from_bytes(after.header_plain[2:4], 'little'), 'Output list CRC')
    manifest = dict(provenance, output_sha256=hashlib.sha256(result).hexdigest(),
                    output_bytes=len(result), native_rcsp=True,
                    loader_source_sha256=hashlib.sha256(sdk).hexdigest(),
                    loader_entries_replaced=['ota.bin', 'v_ota.bin'],
                    h01_flash_image_byte_exact=True, hardware_validated=False)
    args.output.write_bytes(result)
    args.output.with_suffix('.json').write_text(json.dumps(manifest, indent=2)+'\n')
    print(json.dumps(manifest, indent=2))


if __name__ == '__main__':
    main()
