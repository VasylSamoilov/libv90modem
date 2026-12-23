#!/usr/bin/env python3
"""Tables of the fax JPEG coder (fax/jpeg_tabs.c), pure Python, no input but
the numbers here. Usage, from the repository's root:

    python3 tools/gen_jpeg.py > fax/jpeg_tabs.c

From T.81: Tables K.1 and K.2 (quantisation), K.3 to K.6 as K.3.3 lists them
(Huffman), the zig-zag order of Figure A.6. For 12 bits a component T.81
gives no Huffman tables; ours are K.3 to K.6 with the missing categories put
in as the rarest, by the procedure of K.2.

Colour: sRGB (IEC 61966-2-1, the matrix is T.42's III-2) to X/Xn, Y/Yn, Z/Zn
under D50 (T.42 6.2.1.2), the white point moved from D65 by Bradford's
matrix; the way back for each illuminant T.4 E.6.7 names, and for colour
temperatures; T.42 Appendix II's cube root."""

K1 = [16,11,10,16,24,40,51,61, 12,12,14,19,26,58,60,55, 14,13,16,24,40,57,69,56, 14,17,22,29,51,87,80,62,
      18,22,37,56,68,109,103,77, 24,35,55,64,81,104,113,92, 49,64,78,87,103,121,120,101, 72,92,95,98,112,100,103,99]
K2 = [17,18,24,47,99,99,99,99, 18,21,26,66,99,99,99,99, 24,26,56,99,99,99,99,99, 47,66,99,99,99,99,99,99] + [99] * 32
B3 = '00 01 05 01 01 01 01 01 01 00 00 00 00 00 00 00'
B4 = '00 03 01 01 01 01 01 01 01 01 01 00 00 00 00 00'
B5 = '00 02 01 03 03 02 04 03 05 05 04 04 00 00 01 7D'
V5 = '''01 02 03 00 04 11 05 12 21 31 41 06 13 51 61 07 22 71 14 32 81 91 A1 08 23 42 B1 C1 15 52 D1 F0
24 33 62 72 82 09 0A 16 17 18 19 1A 25 26 27 28 29 2A 34 35 36 37 38 39 3A 43 44 45 46 47 48 49
4A 53 54 55 56 57 58 59 5A 63 64 65 66 67 68 69 6A 73 74 75 76 77 78 79 7A 83 84 85 86 87 88 89
8A 92 93 94 95 96 97 98 99 9A A2 A3 A4 A5 A6 A7 A8 A9 AA B2 B3 B4 B5 B6 B7 B8 B9 BA C2 C3 C4 C5
C6 C7 C8 C9 CA D2 D3 D4 D5 D6 D7 D8 D9 DA E1 E2 E3 E4 E5 E6 E7 E8 E9 EA F1 F2 F3 F4 F5 F6 F7 F8 F9 FA'''
B6 = '00 02 01 02 04 04 03 04 07 05 04 04 00 01 02 77'
V6 = '''00 01 02 03 11 04 05 21 31 06 12 41 51 07 61 71 13 22 32 81 08 14 42 91 A1 B1 C1 09 23 33 52 F0
15 62 72 D1 0A 16 24 34 E1 25 F1 17 18 19 1A 26 27 28 29 2A 35 36 37 38 39 3A 43 44 45 46 47 48
49 4A 53 54 55 56 57 58 59 5A 63 64 65 66 67 68 69 6A 73 74 75 76 77 78 79 7A 82 83 84 85 86 87
88 89 8A 92 93 94 95 96 97 98 99 9A A2 A3 A4 A5 A6 A7 A8 A9 AA B2 B3 B4 B5 B6 B7 B8 B9 BA C2 C3
C4 C5 C6 C7 C8 C9 CA D2 D3 D4 D5 D6 D7 D8 D9 DA E2 E3 E4 E5 E6 E7 E8 E9 EA F2 F3 F4 F5 F6 F7 F8 F9 FA'''

def octets(s):
    return [int(x, 16) for x in s.split()]

def huffman(freq):
    """K.2: Figures K.1 to K.4. The reserved point, 256, keeps the word of
    all ones free"""
    f = dict(freq)
    f[256] = 1
    size = dict.fromkeys(f, 0)
    group = {v: [v] for v in f}
    while len(f) > 1:
        v1 = min(f, key=lambda v: (f[v], -v))
        a = f.pop(v1)
        v2 = min(f, key=lambda v: (f[v], -v))
        f[v2] += a
        group[v2] += group.pop(v1)
        for v in group[v2]:
            size[v] += 1
    bits = [0] * 64
    for s in size.values():
        bits[s] += 1
    for i in range(63, 16, -1):
        while bits[i]:
            j = i - 2
            while not bits[j]:
                j -= 1
            bits[i] -= 2
            bits[i-1] += 1
            bits[j+1] += 2
            bits[j] -= 1
    i = 16
    while not bits[i]:
        i -= 1
    bits[i] -= 1
    order = sorted((v for v in size if v != 256), key=lambda v: (size[v], v))
    return bits[1:17], order

def wider(bits, vals, more):
    f, i = {}, 0
    for l, n in enumerate(bits, 1):
        for v in vals[i:i+n]:
            f[v] = 2 ** (24 - l)
        i += n
    for v in more:
        f[v] = 8                    # half as often as a word of 16 bits... at most
    return huffman(f)

# ---- colour ----

def mul(a, b):
    return [[sum(a[i][k] * b[k][j] for k in range(3)) for j in range(len(b[0]))] for i in range(3)]

def inv(m):
    (a, b, c), (d, e, f), (g, h, i) = m
    t = a * (e * i - f * h) - b * (d * i - f * g) + c * (d * h - e * g)
    return [[(e*i - f*h) / t, (c*h - b*i) / t, (b*f - c*e) / t],
            [(f*g - d*i) / t, (a*i - c*g) / t, (c*d - a*f) / t],
            [(d*h - e*g) / t, (b*g - a*h) / t, (a*e - b*d) / t]]

SRGB = [[0.4124, 0.3576, 0.1805], [0.2126, 0.7152, 0.0722], [0.0193, 0.1192, 0.9505]]
BRAD = [[0.8951, 0.2664, -0.1614], [-0.7502, 1.7135, 0.0367], [0.0389, -0.0685, 1.0296]]
D65 = [sum(r) for r in SRGB]
WHITES = [('D50', '00 44 35 30', (0.96422, 1, 0.82521)), ('D65', '00 44 36 35', tuple(D65)),
          ('D75', '00 44 37 35', (0.94972, 1, 1.22638)), ('SA', '00 00 53 41', (1.09850, 1, 0.35585)),
          ('SC', '00 00 53 43', (0.98074, 1, 1.18232)), ('F2', '00 00 46 32', (0.99186, 1, 0.67393)),
          ('F7', '00 00 46 37', (0.95041, 1, 1.08747)), ('F11', '00 46 31 31', (1.00962, 1, 0.64350))]
TEMPS = [2000, 2300, 2600, 3000, 3500, 4000, 5000, 6000, 7500, 10000, 25000]

def white_of(t):
    """the colour of a black body below 4000 K, of daylight from there on (CIE 15)"""
    if t < 4000:
        x = -0.2661239e9 / t**3 - 0.2343589e6 / t**2 + 0.8776956e3 / t + 0.179910
        y = (-1.1063814 * x**3 - 1.34811020 * x**2 + 2.18555832 * x - 0.20219683 if t < 2222 else
             -0.9549476 * x**3 - 1.37418593 * x**2 + 2.09137015 * x - 0.16748867)
    else:
        x = (-4.6070e9 / t**3 + 2.9678e6 / t**2 + 0.09911e3 / t + 0.244063 if t <= 7000 else
             -2.0064e9 / t**3 + 1.9018e6 / t**2 + 0.24748e3 / t + 0.237040)
        y = -3 * x * x + 2.870 * x - 0.275
    return x / y, 1, (1 - x - y) / y

def to_white(w):
    """linear sRGB to X/Xn, Y/Yn, Z/Zn under the white point w"""
    a = mul(BRAD, [[v] for v in D65])
    b = mul(BRAD, [[v] for v in w])
    d = [[b[i][0] / a[i][0] if i == j else 0 for j in range(3)] for i in range(3)]
    m = mul(mul(mul(inv(BRAD), d), BRAD), SRGB)
    return [[v / w[i] for v in m[i]] for i in range(3)]

def fixed(m, one):
    """rounded, each row's sum exactly one: white stays white"""
    out = []
    for r in m:
        q = [round(v * one) for v in r]
        q[max(range(3), key=lambda i: abs(q[i]))] += one - sum(q)
        out += q
    return out

def table(name, vals, kind, dims, per=16, fmt='%d'):
    print('const %s %s%s = {' % (kind, name, dims))
    for i in range(0, len(vals), per):
        print('    ' + ' '.join(fmt % v + ',' for v in vals[i:i+per]))
    print('};')

def nested(name, rows, kind, dims, per=9):
    print('const %s %s%s = {' % (kind, name, dims))
    for r in rows:
        ls = [' '.join('%d,' % v for v in r[i:i+per]) for i in range(0, len(r), per)]
        print('    { ' + '\n      '.join(ls) + ' },')
    print('};')

def main():
    zz = sorted(range(64), key=lambda n: (n // 8 + n % 8, n % 8 if (n // 8 + n % 8) % 2 == 0 else n // 8))
    print('/* made by tools/gen_jpeg.py: do not edit */\n#include "jpeg.h"\n')
    print('/* T.81 Figure A.6: where the k-th coefficient of a block is, row by row */')
    table('jpeg_zigzag', zz, 'uint8_t', '[64]')
    print('\n/* T.81 Tables K.1 and K.2, in zig-zag order */')
    nested('jpeg_quant', [[t[z] for z in zz] for t in (K1, K2)], 'uint8_t', '[2][64]', 16)
    dc = list(range(12))
    t8 = [(octets(B3), dc), (octets(B4), dc), (octets(B5), octets(V5)), (octets(B6), octets(V6))]
    more = [r << 4 | s for r in range(16) for s in range(11, 15)]
    t12 = [wider(*t8[0], range(12, 16)), wider(*t8[1], range(12, 16)), wider(*t8[2], more), wider(*t8[3], more)]
    print('\n/* the number of words of each length, 1 to 16 bits: DC of L*, DC of a* and b*,\n'
          ' * AC of L*, AC of a* and b*; for 8 bits a component T.81 Tables K.3 to K.6 */')
    rows = []
    for t in t8 + t12:
        assert sum(t[0]) == len(t[1]) and sum(n << (16 - l) for l, n in enumerate(t[0], 1)) < 65536
        assert len(set(t[1])) == len(t[1])
        rows.append(t[0])
    nested('jpeg_huff_bits', rows, 'uint8_t', '[8][16]', 16)
    print('\n/* their values, one table after the other */')
    table('jpeg_huff_vals', [v for t in t8 + t12 for v in t[1]], 'uint8_t', '[JPEG_HUFF_VALS]', 16, '0x%02x')
    lin = [(v / 255 / 12.92 if v / 255 <= 0.04045 else ((v / 255 + 0.055) / 1.055) ** 2.4) for v in range(256)]
    print('\n/* sRGB to linear light, 65535 for 1 */')
    table('jpeg_linear', [round(v * 65535) for v in lin], 'uint16_t', '[256]', 12)
    print('\n/* and near the way back: the last value whose light is no more than 128 times the index */')
    light = [round(v * 65535) for v in lin]
    table('jpeg_gamma', [max(i for i in range(255) if light[i] <= 128 * k) for k in range(512)], 'uint8_t', '[512]')
    print('\n/* the cube root of 1/8 to 1 in steps of 1/256: 32768 to 65536, less 32768 */')
    table('jpeg_cbrt', [round(((32 + i) / 256) ** (1 / 3) * 65536) - 32768 for i in range(225)], 'uint16_t', '[225]', 12)
    print('\n/* linear sRGB to X/Xn, Y/Yn, Z/Zn under D50, 16384 for 1 */')
    table('jpeg_to_d50', fixed(to_white(WHITES[0][2]), 16384), 'int16_t', '[9]', 9)
    back = [fixed(inv(to_white(w[2])), 4096) for w in WHITES]
    temps = [fixed(inv(to_white(white_of(t))), 4096) for t in TEMPS]
    for m in back + temps:
        for i in range(0, 9, 3):        # what jpeg_col.c's sums have room for
            assert sum(v for v in m[i:i+3] if v > 0) * 81920 < 2**31 and -sum(v for v in m[i:i+3] if v < 0) * 81920 < 2**31
    print('\n/* and back, 4096 for 1: under ' + ', '.join(w[0] for w in WHITES) + ' (T.4 E.6.7) */')
    print('const uint8_t jpeg_illum[8][4] = {')
    for w in WHITES:
        print('    { ' + ', '.join('0x' + x for x in w[1].split()) + ' },')
    print('};')
    nested('jpeg_from_illum', back, 'int16_t', '[8][9]')
    print('\n/* and under light of these temperatures, in kelvin */')
    table('jpeg_temp', TEMPS, 'uint16_t', '[JPEG_TEMPS]')
    nested('jpeg_from_temp', temps, 'int16_t', '[JPEG_TEMPS][9]')

if __name__ == '__main__':
    main()
