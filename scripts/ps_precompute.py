#!/usr/bin/env python3
"""Precompute the float-derived PS tables as Q31 ints and emit ps_tables.c.

All values are stored as ints in Q31 fixed point: round(value * 2^31).
The tables are generated offline; the runtime code only uses integers.
"""
import math

PI = math.pi
Q31 = 2**31

def q31(x):
    return int(round(x * Q31))

# --- layout constants ---------------------------------------------------
ps_nr_par_bands   = [20, 34]
ps_nr_ipdopd_bands = [11, 17]
ps_nr_bands       = [71, 91]
ps_decay_cutoff   = [10, 32]
ps_nr_allpass     = [30, 50]
ps_short_delay_band = [42, 62]
ps_nr_iidicc_par  = [10, 20, 34, 10, 20, 34]
ps_nr_ipdopd_par  = [5, 11, 17, 5, 11, 17]
ps_num_env_tab    = [[0, 1, 2, 4], [1, 2, 3, 4]]
ps_iid_db_default = [-25, -18, -14, -10, -7, -4, -2, 0, 2, 4, 7, 10, 14, 18, 25]
ps_iid_db_fine    = [-50, -45, -40, -35, -30, -25, -22, -19, -16, -13, -10, -8, -6, -4, -2, 0,
                     2, 4, 6, 8, 10, 13, 16, 19, 22, 25, 30, 35, 40, 45, 50]
ps_icc_invq       = [1.0, 0.937, 0.84118, 0.60092, 0.36764, 0.0, -0.589, -1.0]
ps_f_center_20    = [-3, -1, 1, 3, 5, 7, 10, 14, 18, 22]
ps_f_center_34    = [2, 6, 10, 14, 18, 22, 26, 30, 34, -10, -6, -2, 51, 57, 15, 21,
                     27, 33, 39, 45, 54, 66, 78, 42, 102, 66, 78, 90, 102, 114, 126, 90]

ps_g0_q8  = [0.00746082949812, 0.02270420949825, 0.04546865930473, 0.07266113929591, 0.09885108575264, 0.11793710567217, 0.125]
ps_g0_q12 = [0.04081179924692, 0.03812810994926, 0.05144908135699, 0.06399831151592, 0.07428313801106, 0.08100347892914, 0.08333333333333]
ps_g1_q8  = [0.01565675600122, 0.03752716391991, 0.05417891378782, 0.08417044116767, 0.10307344158036, 0.12222452249753, 0.125]
ps_g2_q4  = [-0.05908211155639, -0.04871498374946, 0.0, 0.07778723915851, 0.16486303567403, 0.23279856662996, 0.25]
ps_g1_q2  = [0.0, 0.01899487526049, 0.0, -0.07293139167538, 0.0, 0.30596630545168, 0.5]

ps_k_to_b_20 = [
     1,  0,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 14, 15,
    15, 15, 16, 16, 16, 16, 17, 17, 17, 17, 17, 18, 18, 18, 18, 18, 18, 18, 18,
    18, 18, 18, 18, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19,
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19
]
ps_k_to_b_34 = [
     0,  1,  2,  3,  4,  5,  6,  6,  7,  2,  1,  0, 10, 10,  4,  5,  6,  7,  8,
     9, 10, 11, 12,  9, 14, 11, 12, 13, 14, 15, 16, 13, 16, 17, 18, 19, 20, 21,
    22, 22, 23, 23, 24, 24, 25, 25, 26, 26, 27, 27, 27, 28, 28, 28, 29, 29, 29,
    30, 30, 30, 31, 31, 31, 31, 32, 32, 32, 32, 33, 33, 33, 33, 33, 33, 33, 33,
    33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33
]

# --- precompute ------------------------------------------------------------

# split filters
def split_filter(proto, Q):
    out = []
    for q in range(Q):
        taps = []
        for n in range(7):
            phase = -2.0 * PI * (q + 0.5) * (n - 6) / Q
            taps.append((q31(proto[n] * math.cos(phase)), q31(proto[n] * math.sin(phase))))
        out.append(taps)
    return out

split8_g0  = split_filter(ps_g0_q8, 8)
split12_g0 = split_filter(ps_g0_q12, 12)
split8_g1  = split_filter(ps_g1_q8, 8)
split4_g2  = split_filter(ps_g2_q4, 4)

# phi/q fractions
links = [0.43, 0.75, 0.347]
gain = 0.39
phi_fract = [[None] * 50 for _ in range(2)]
q_fract = [[[None] * 3 for _ in range(50)] for _ in range(2)]
for is34 in (0, 1):
    nr_allpass = ps_nr_allpass[is34]
    for k in range(nr_allpass):
        fc = (ps_f_center_20[k] / 8.0) if (not is34 and k < 10) else (k - 6.5)
        if is34:
            fc = (ps_f_center_34[k] / 24.0) if k < 32 else (k - 26.5)
        elif k >= 10:
            fc = k - 6.5
        for m in range(3):
            th = -PI * links[m] * fc
            q_fract[is34][k][m] = (q31(math.cos(th)), q31(math.sin(th)))
        th = -PI * gain * fc
        phi_fract[is34][k] = (q31(math.cos(th)), q31(math.sin(th)))

# mixing matrices
HA = [[[None] * 4 for _ in range(8)] for _ in range(46)]
HB = [[[None] * 4 for _ in range(8)] for _ in range(46)]
for i in range(46):
    db = ps_iid_db_default[i] if i < 15 else ps_iid_db_fine[i - 15]
    c = 10.0 ** (db / 20.0)
    c1 = math.sqrt(2.0) / math.sqrt(1.0 + c * c)
    c2 = c * c1
    for icc in range(8):
        alpha = 0.5 * math.acos(ps_icc_invq[icc])
        beta = alpha * (c1 - c2) / math.sqrt(2.0)
        HA[i][icc] = [q31(c2 * math.cos(beta + alpha)), q31(c1 * math.cos(beta - alpha)),
                      q31(c2 * math.sin(beta + alpha)), q31(c1 * math.sin(beta - alpha))]
        rho = ps_icc_invq[icc] if ps_icc_invq[icc] > 0.05 else 0.05
        a = 0.5 * math.atan2(2.0 * c * rho, c * c - 1.0)
        mu = c + 1.0 / c
        mu = math.sqrt(1.0 + (4.0 * rho * rho - 4.0) / (mu * mu))
        gamma = math.atan(math.sqrt((1.0 - mu) / (1.0 + mu)))
        if a < 0:
            a += PI / 2
        HB[i][icc] = [q31(math.sqrt(2.0) * math.cos(a) * math.cos(gamma)),
                      q31(math.sqrt(2.0) * math.sin(a) * math.cos(gamma)),
                      q31(-math.sqrt(2.0) * math.sin(a) * math.sin(gamma)),
                      q31(math.sqrt(2.0) * math.cos(a) * math.sin(gamma))]

# band maps
def layout_centers(is34):
    count = [0] * 34
    center = [0.0] * 34
    k_to_b = ps_k_to_b_34 if is34 else ps_k_to_b_20
    nr_bands = ps_nr_bands[is34]
    for k in range(nr_bands):
        f = (ps_f_center_20[k] / 8.0) if (not is34 and k < 10) else (k - 6.5)
        if is34:
            f = (ps_f_center_34[k] / 24.0) if k < 32 else (k - 26.5)
        elif k >= 10:
            f = k - 6.5
        center[k_to_b[k]] += abs(f)
        count[k_to_b[k]] += 1
    for b in range(ps_nr_par_bands[is34]):
        center[b] /= count[b]
    return center

def build_band_map(src, n_src, dst, n_dst):
    map_ = []
    for j in range(n_dst):
        lo = 0.5 * (dst[j - 1] + dst[j]) if j else 0.0
        hi = 0.5 * (dst[j] + dst[j + 1]) if j + 1 < n_dst else 1e9
        first, count = -1, 0
        for i in range(n_src):
            if src[i] < lo or src[i] >= hi:
                continue
            if first < 0:
                first = i
            count += 1
        if count == 0:
            first = 0
            for i in range(1, n_src):
                if abs(src[i] - dst[j]) < abs(src[first] - dst[j]):
                    first = i
            count = 1
        map_.append((first, count))
    return map_

c20 = layout_centers(False)
c34 = layout_centers(True)
map_34_20 = build_band_map(c34, 34, c20, 20)
map_20_34 = build_band_map(c20, 20, c34, 34)

# pd_smooth table
cs = [1.0, 0.70710678, 0.0, -0.70710678, -1.0, -0.70710678, 0.0, 0.70710678]
ss = [0.0, 0.70710678, 1.0, 0.70710678, 0.0, -0.70710678, -1.0, -0.70710678]
pd_smooth = []
for pd0 in range(8):
    for pd1 in range(8):
        for pd2 in range(8):
            r = 0.25 * cs[pd0] + 0.5 * cs[pd1] + cs[pd2]
            i = 0.25 * ss[pd0] + 0.5 * ss[pd1] + ss[pd2]
            mag = 1.0 / math.hypot(r, i)
            pd_smooth.append((q31(r * mag), q31(i * mag)))

# constants
peak_decay = q31(0.76592833836465)
impact = q31(1.5)
alpha = q31(0.25)
links_a = [q31(0.65143905753106), q31(0.56471812200776), q31(0.48954165955695)]
decay_slope = q31(0.05)

# --- emit -------------------------------------------------------------------
out = []
out.append('/* Generated by scripts/ps_precompute.py -- do not edit by hand */')
out.append('static const int ps_split8_g0[8][7][2] = {')
for q in range(8):
    out.append('    {')
    for n in range(7):
        out.append(f'        {{ {split8_g0[q][n][0]}, {split8_g0[q][n][1]} }},')
    out.append('    },')
out.append('};')
out.append('static const int ps_split12_g0[12][7][2] = {')
for q in range(12):
    out.append('    {')
    for n in range(7):
        out.append(f'        {{ {split12_g0[q][n][0]}, {split12_g0[q][n][1]} }},')
    out.append('    },')
out.append('};')
out.append('static const int ps_split8_g1[8][7][2] = {')
for q in range(8):
    out.append('    {')
    for n in range(7):
        out.append(f'        {{ {split8_g1[q][n][0]}, {split8_g1[q][n][1]} }},')
    out.append('    },')
out.append('};')
out.append('static const int ps_split4_g2[4][7][2] = {')
for q in range(4):
    out.append('    {')
    for n in range(7):
        out.append(f'        {{ {split4_g2[q][n][0]}, {split4_g2[q][n][1]} }},')
    out.append('    },')
out.append('};')
out.append('static const int ps_phi_fract[2][50][2] = {')
for is34 in range(2):
    out.append('    {')
    for k in range(50):
        if k < ps_nr_allpass[is34]:
            out.append(f'        {{ {phi_fract[is34][k][0]}, {phi_fract[is34][k][1]} }},')
        else:
            out.append('        { 0, 0 },')
    out.append('    },')
out.append('};')
out.append('static const int ps_q_fract[2][50][3][2] = {')
for is34 in range(2):
    out.append('    {')
    for k in range(50):
        if k < ps_nr_allpass[is34]:
            out.append('        {')
            for m in range(3):
                out.append(f'            {{ {q_fract[is34][k][m][0]}, {q_fract[is34][k][m][1]} }},')
            out.append('        },')
        else:
            out.append('        { { 0, 0 }, { 0, 0 }, { 0, 0 } },')
    out.append('    },')
out.append('};')
out.append('static const int ps_HA[46][8][4] = {')
for i in range(46):
    out.append('    {')
    for icc in range(8):
        out.append(f'        {{ {HA[i][icc][0]}, {HA[i][icc][1]}, {HA[i][icc][2]}, {HA[i][icc][3]} }},')
    out.append('    },')
out.append('};')
out.append('static const int ps_HB[46][8][4] = {')
for i in range(46):
    out.append('    {')
    for icc in range(8):
        out.append(f'        {{ {HB[i][icc][0]}, {HB[i][icc][1]}, {HB[i][icc][2]}, {HB[i][icc][3]} }},')
    out.append('    },')
out.append('};')
out.append('static const uint8_t ps_map_34_20_first[20] = {')
out.append('    ' + ', '.join(str(m[0]) for m in map_34_20))
out.append('};')
out.append('static const uint8_t ps_map_34_20_count[20] = {')
out.append('    ' + ', '.join(str(m[1]) for m in map_34_20))
out.append('};')
out.append('static const uint8_t ps_map_20_34_first[34] = {')
out.append('    ' + ', '.join(str(m[0]) for m in map_20_34))
out.append('};')
out.append('static const uint8_t ps_map_20_34_count[34] = {')
out.append('    ' + ', '.join(str(m[1]) for m in map_20_34))
out.append('};')
out.append('static const int ps_pd_smooth[512][2] = {')
for r in pd_smooth:
    out.append(f'    {{ {r[0]}, {r[1]} }},')
out.append('};')
out.append('static const int ps_icc_invq[8] = {')
out.append('    ' + ', '.join(str(q31(x)) for x in ps_icc_invq))
out.append('};')
out.append(f'static const int ps_peak_decay = {peak_decay};')
out.append(f'static const int ps_impact = {impact};')
out.append(f'static const int ps_alpha = {alpha};')
out.append(f'static const int ps_decay_slope = {decay_slope};')
out.append(f'static const int ps_link_a[3] = {{ {links_a[0]}, {links_a[1]}, {links_a[2]} }};')
out.append(f'static const int ps_link_delay[3] = {{ 3, 4, 5 }};')

with open('src/libhelix-aac/ps_tables.c', 'w') as f:
    f.write('\n'.join(out) + '\n')

print('written src/libhelix-aac/ps_tables.c')
