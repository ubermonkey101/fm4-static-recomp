# Copyright (c) 2026, i2kiselev
# BSD 3-Clause License: see LICENSE in the repository root.
"""Compile a verified local scene edit into source ranges, never asset payloads."""
import argparse
import struct
import subprocess
import tempfile
from pathlib import Path


def ranges(source, target):
    # A suffix automaton over the reversed source yields the longest forward copy at every target byte.
    edges, lengths, links, ends = [{}], [0], [-1], [0]
    last = 0
    for pos, byte in enumerate(reversed(source)):
        node = len(edges)
        edges.append({})
        lengths.append(lengths[last] + 1)
        ends.append(pos)
        links.append(0)
        prev = last
        while prev >= 0 and byte not in edges[prev]:
            edges[prev][byte] = node
            prev = links[prev]
        if prev >= 0:
            other = edges[prev][byte]
            if lengths[prev] + 1 == lengths[other]:
                links[node] = other
            else:
                clone = len(edges)
                edges.append(edges[other].copy())
                lengths.append(lengths[prev] + 1)
                ends.append(ends[other])
                links.append(links[other])
                while prev >= 0 and edges[prev].get(byte) == other:
                    edges[prev][byte] = clone
                    prev = links[prev]
                links[node] = links[other] = clone
        last = node
    matches = []
    node = length = 0
    for byte in reversed(target):
        while node and byte not in edges[node]:
            node = links[node]
            length = lengths[node]
        node = edges[node][byte]
        length += 1
        matches.append((len(source) - 1 - ends[node], length))
    i = 0
    while i < len(target):
        offset, length = matches[-1-i]
        assert source[offset:offset+length] == target[i:i+length]
        yield offset, length
        i += length


def recipe(source, target):
    pairs = list(ranges(source, target))
    if b''.join(source[p:p+n] for p, n in pairs) != target:
        raise ValueError('copy recipe does not reproduce the target')
    return b''.join(struct.pack('>II', *pair) for pair in pairs)


def compressed(data):
    with tempfile.TemporaryDirectory() as tmp:
        source = Path(tmp) / 'ranges'
        cabinet = Path(tmp) / 'ranges.cab'
        source.write_bytes(data)
        subprocess.run(['makecab.exe', '/D', 'CompressionType=LZX', '/D', 'CompressionMemory=17',
                        str(source), str(cabinet)], check=True, stdout=subprocess.DEVNULL)
        cab = cabinet.read_bytes()
    pos, count, fmt = struct.unpack_from('<IHH', cab, 36)
    assert fmt == 0x1103 and struct.unpack_from('<HHH', cab, 26) == (1, 1, 0)
    payload = bytearray()
    for _ in range(count):
        _, packed, size = struct.unpack_from('<IHH', cab, pos)
        pos += 8
        payload += struct.pack('>BHH', 255, size, packed) + cab[pos:pos+packed]
        pos += packed
    assert pos == len(cab)
    return payload


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('stock', type=Path, help='directory of original picker members')
    parser.add_argument('expanded', type=Path, help='directory of verified expanded picker members')
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    lines = ['// Copyright (c) 2026, i2kiselev', '// BSD 3-Clause License: see LICENSE in the repository root.',
             '// Generated source-offset/length pairs, compressed with LZX. No literal asset data.', '']
    for scene, ext, size in [('115_c_buy_mfrselect', 'bgf', 145774), ('115_c_buy_mfrselect', 'bsg', 37569),
                             ('115_c_buy_mfrselect', 'fbf', 183927), ('108_c_buy_carselect', 'bgf', 297693),
                             ('108_c_buy_carselect', 'bsg', 74819), ('108_c_buy_carselect', 'fbf', 427612),
                             ('123_f_trk_trackselect', 'bgf', 50649), ('123_f_trk_trackselect', 'bsg', 13966),
                             ('123_f_trk_trackselect', 'fbf', 79331), ('122_f_trk_locselect', 'bgf', 51149),
                             ('122_f_trk_locselect', 'bsg', 18774), ('122_f_trk_locselect', 'fbf', 100245),
                             ('527_c_upg_upgrades', 'bgf', 158735), ('527_c_upg_upgrades', 'bsg', 37307),
                             ('527_c_upg_upgrades', 'fbf', 187308), ('509_c_liv_select', 'bgf', 35512),
                             ('509_c_liv_select', 'bsg', 11239), ('509_c_liv_select', 'fbf', 61336)]:
        name = scene + '.' + ext
        symbol = {'108': 'Car', '115': 'Brand', '123': 'Track', '122': 'Environment',
                  '527': 'Upgrade', '509': 'Paint'}[scene[:3]] + ext.upper()
        stock = (args.stock / name).read_bytes()
        if len(stock) != size:
            parser.error(f'{name}: expected {size} original bytes, without padding')
        if name in ('123_f_trk_trackselect.bsg', '122_f_trk_locselect.bsg', '122_f_trk_locselect.fbf',
                    '509_c_liv_select.bsg', '509_c_liv_select.fbf'):
            stock += (args.stock / (scene + '.bgf')).read_bytes()
        data = recipe(stock, (args.expanded / name).read_bytes())
        packed = compressed(data)
        lines += [f'constexpr size_t k{symbol}RecipeBytes = {len(data)};',
                  f'inline constexpr uint8_t k{symbol}Recipe[] = {{']
        lines += ['  ' + ', '.join(f'0x{b:02x}' for b in packed[i:i+16]) + ',' for i in range(0, len(packed), 16)]
        lines += ['};', '']
    args.output.write_text('\n'.join(lines), encoding='ascii', newline='\n')
