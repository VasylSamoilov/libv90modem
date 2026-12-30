#!/usr/bin/env python3
# Tables for modem/v34mod.c (pure Python, no numpy):
#  - root-raised-cosine pulse, polyphase, for V.34 Table 1's symbol rates at 8 kHz
#    (3429 is 24000 / 7 exactly, 7 / 3 samples a symbol; 2743 is 19200 / 7)
#  - the ten pre-emphasis filters of V.34 Figures 1 and 2 / Tables 3 and 4 as
#    linear-phase FIRs at 8 kHz, per symbol rate (the templates are functions
#    of f / S), and the gain that keeps the transmit power for each carrier.
# Usage: python3 tools/gen_v34mod_tabs.py > modem/v34mod_tabs.h
import math, sys

ALPHA = 0.10        # excess bandwidth: flat over carrier +- 0.45 S (V.34 5.4)
# What the pulse leaves outside 0..4000 Hz folds back into the band at 8 kHz,
# where no equaliser can remove it. G.711's rounding error is at the least
# 38 dB below a V.34 signal; the folded energy is held 30 dB below that error
FOLD_DB = 38 + 30
RATES = [(2400, 3, 10), (2743, 12, 35), (2800, 7, 20), (3000, 3, 8), (3200, 2, 5), (3429, 3, 7)]   # S, and S / 8000 = a / b
EXACT = {2743: 19200 / 7, 3429: 24000 / 7}  # the symbol rate itself where the tables' name rounds it
# Table 2; at 3429 one carrier, 4/7 (1959 Hz), in both columns
CARRIERS = {2400: [(2, 3), (3, 4)], 2743: [(3, 5), (2, 3)], 2800: [(3, 5), (2, 3)], 3000: [(3, 5), (2, 3)],
            3200: [(4, 7), (3, 5)], 3429: [(4, 7), (4, 7)]}
NPRE = 25           # pre-emphasis FIR taps (odd)

def rrc(t, a):
    if abs(t) < 1e-9:
        return 1 - a + 4 * a / math.pi
    if abs(abs(t) - 1 / (4 * a)) < 1e-9:
        return a / math.sqrt(2) * ((1 + 2 / math.pi) * math.sin(math.pi / (4 * a)) + (1 - 2 / math.pi) * math.cos(math.pi / (4 * a)))
    return (math.sin(math.pi * t * (1 - a)) + 4 * a * t * math.cos(math.pi * t * (1 + a))) / (math.pi * t * (1 - (4 * a * t) ** 2))

def i0(x):
    s = t = 1.0; k = 1
    while t > 1e-12 * s:
        t *= (x / (2 * k)) ** 2; s += t; k += 1
    return s

def pulse(t, span, beta):
    """RRC under a Kaiser window of parameter beta, span symbols each side"""
    if abs(t) > span: return 0.0
    return rrc(t, ALPHA) * i0(beta * math.sqrt(1 - (t / span) ** 2)) / i0(beta)

def rrc_table(b, span, beta):
    """[phase][tap], Q13, unit energy per symbol"""
    tab = [[pulse(ph / b + k - span, span, beta) for k in range(2 * span + 1)] for ph in range(b)]
    norm = math.sqrt(sum(v * v for r in tab for v in r) / b)
    return [[round(v / norm * 8192) for v in r] for r in tab]

def folded_db(tab, S, carriers):
    """the energy of a table's pulse outside 0..4000 Hz once on its carrier,
    dB below the pulse's own, at the carrier where it is the most"""
    b = len(tab); fs = b * S
    h = [tab[ph][k] for k in range(len(tab[0])) for ph in range(b)]
    r = [sum(h[i] * h[i + l] for i in range(len(h) - l)) for l in range(len(h))]
    worst = 0.0
    for d, e in carriers:
        x1 = -S * d / e / fs; x2 = (4000.0 - S * d / e) / fs    # the band, base-band, of fs
        band = r[0] * (x2 - x1) + 2 * sum(r[l] * (math.sin(2 * math.pi * l * x2) - math.sin(2 * math.pi * l * x1)) / (2 * math.pi * l)
                                          for l in range(1, len(h)))
        worst = max(worst, 1 - band / r[0])
    return -10 * math.log10(worst)

def window(S, b, carriers, span):
    """the smallest Kaiser parameter (steps of 0.1), so the pulse nearest to
    the RRC, whose folded energy is within the limit; None: too short"""
    for i in range(81):
        if folded_db(rrc_table(b, span, i / 10.0), S, carriers) >= FOLD_DB: return i / 10.0
    return None

def shortest():
    """symbols each side: the fewest that are enough at every rate"""
    span = 10
    while any(window(EXACT.get(S, S), b, CARRIERS[S], span) is None for S, a, b in RATES): span += 1
    return span

def template_db(idx, x):
    """pre-emphasis template, dB at normalised frequency x = f / S"""
    if idx == 0: return 0.0
    if idx <= 5:                    # Figure 1 / Table 3: alpha dB at x = 1, straight line from 0
        return 2.0 * idx * x
    beta = 0.5 * (idx - 5); gamma = 1.0 * (idx - 5)     # Figure 2 / Table 4
    if x <= 0.4: return 0.0
    if x <= 0.8: return beta * (x - 0.4) / 0.4
    return beta + gamma * (x - 0.8) / 0.4

def solve(A, b):
    n = len(b)
    M = [A[i][:] + [b[i]] for i in range(n)]
    for c in range(n):
        p = max(range(c, n), key=lambda r: abs(M[r][c]))
        M[c], M[p] = M[p], M[c]
        for r in range(c + 1, n):
            f = M[r][c] / M[c][c]
            for k in range(c, n + 1): M[r][k] -= f * M[c][k]
    x = [0.0] * n
    for c in range(n - 1, -1, -1):
        x[c] = (M[c][n] - sum(M[c][k] * x[k] for k in range(c + 1, n))) / M[c][c]
    return x

def design(S, idx):
    """zero-phase FIR h[-H..H]: amplitude A(w) = c0 + 2 sum c_k cos(k w), least squares"""
    H = NPRE // 2
    fmax = min(1.25 * S, 3950.0)
    fs = [50.0 + i * (fmax - 50.0) / 399 for i in range(400)]
    n = H + 1
    A = [[0.0] * n for _ in range(n)]; b = [0.0] * n
    for f in fs:
        w = 2 * math.pi * f / 8000.0
        row = [1.0] + [2 * math.cos(k * w) for k in range(1, n)]
        d = 10 ** (template_db(idx, f / S) / 20.0)
        for i in range(n):
            b[i] += row[i] * d
            for j in range(n): A[i][j] += row[i] * row[j]
    for i in range(n): A[i][i] += 1e-7
    return solve(A, b)

def amp(c, f):
    w = 2 * math.pi * f / 8000.0
    return c[0] + 2 * sum(c[k] * math.cos(k * w) for k in range(1, len(c)))

SPAN = shortest()   # symbols each side

out = []
out.append("/* Generated by tools/gen_v34mod_tabs.py: do not edit. */")
out.append("#ifndef V90D_MODEM_V34MOD_TABS_H\n#define V90D_MODEM_V34MOD_TABS_H\n#include <stdint.h>")
out.append("#define V34MOD_SPAN %d\n#define V34MOD_NT %d\n#define V34MOD_NPRE %d" % (SPAN, 2 * SPAN + 1, NPRE))
for S, a, b in RATES:
    beta = window(EXACT.get(S, S), b, CARRIERS[S], SPAN)
    tab = rrc_table(b, SPAN, beta)
    # ISI of the pulse through its own matched filter, at T / b resolution
    g = [pulse(i / b, SPAN, beta) for i in range(-b * SPAN, b * SPAN + 1)]
    ac = lambda lag: sum(g[i] * g[i + lag] for i in range(len(g) - lag))
    isi = sum(ac(k * b) ** 2 for k in range(1, 2 * SPAN + 1)) * 2 / ac(0) ** 2
    sys.stderr.write("%d: span %d, Kaiser %.1f, folded energy %.1f dB, matched ISI %.1f dB\n"
                     % (S, SPAN, beta, -folded_db(tab, EXACT.get(S, S), CARRIERS[S]), 10 * math.log10(isi)))
    out.append("static const int16_t v34mod_rrc_%d[%d][V34MOD_NT] = {" % (S, b))
    for r in tab:
        out.append("  { " + ",".join("%d" % v for v in r) + " },")
    out.append("};")
for name, a, b in RATES:
    S = EXACT.get(name, name)
    out.append("/* pre-emphasis filters 1..10 at %d symbols/s: taps 0..%d of a symmetric FIR, Q13 */" % (name, NPRE // 2))
    out.append("static const int16_t v34mod_pre_%d[10][%d] = {" % (name, NPRE // 2 + 1))
    gains = []
    for idx in range(1, 11):
        c = design(S, idx)
        worst = 0.0
        for (d, e) in CARRIERS[name]:
            dev = [20 * math.log10(amp(c, S * (d / e + x / 100.0))) - template_db(idx, d / e + x / 100.0) for x in range(-45, 46)]
            worst = max(worst, max(abs(v) for v in dev))
        sys.stderr.write("%d filter %d: worst deviation %.2f dB\n" % (name, idx, worst))
        out.append("  { " + ",".join("%d" % round(v * 8192) for v in c) + " },")
        row = []
        for (d, e) in CARRIERS[name]:
            fc = S * d / e
            # power gain over the RRC spectrum of the signal
            num = den = 0.0
            for i in range(-600, 601):
                x = i / 1000.0
                ax = abs(x)
                if ax <= (1 - ALPHA) / 2: p = 1.0
                elif ax >= (1 + ALPHA) / 2: p = 0.0
                else: p = 0.5 * (1 + math.cos(math.pi / ALPHA * (ax - (1 - ALPHA) / 2)))
                num += p * amp(c, fc + x * S) ** 2; den += p
            row.append(round(4096 / math.sqrt(num / den)))
        gains.append(row)
    out.append("};")
    out.append("/* ... and the gain (Q12) that restores the power, [filter - 1][low / high carrier] */")
    out.append("static const int16_t v34mod_pre_gain_%d[10][2] = { " % name +", ".join("{%d,%d}" % (r[0], r[1]) for r in gains) + " };")
out.append("#endif")
print("\n".join(out))
