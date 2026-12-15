/* ***** BEGIN LICENSE BLOCK *****
    Source last modified: $Id: ps.c,v 1.0 2023/10/01 00:00:00 $

    Portions Copyright (c) 1995-2005 RealNetworks, Inc. All Rights Reserved.

    The contents of this file, and the files included with this file,
    are subject to the current version of the RealNetworks Public
    Source License (the "RPSL") available at
    http://www.helixcommunity.org/content/rpsl unless you have licensed
    the file under the current version of the RealNetworks Community
    Source License (the "RCSL") available at
    http://www.helixcommunity.org/content/rcsl, in which case the RCSL
    will apply. You may also obtain the license terms directly from
    RealNetworks.  You may not use this file except in compliance with
    the RPSL or, if you have a valid RCSL with RealNetworks applicable
    to this file, the RCSL.  Please see the applicable RPSL or RCSL for
    the rights, obligations and limitations governing use of the
    contents of the file.

    This file is part of the Helix DNA Technology. RealNetworks is the
    developer of the Original Code and owns the copyrights in the
    portions it created.

    This file, and the files included with this file, is distributed
    and made available on an 'AS IS' basis, WITHOUT WARRANTY OF ANY
    KIND, EITHER EXPRESS OR IMPLIED, AND REALNETWORKS HEREBY DISCLAIMS
    ALL SUCH WARRANTIES, INCLUDING WITHOUT LIMITATION, ANY WARRANTIES
    OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE, QUIET
    ENJOYMENT OR NON-INFRINGEMENT.

    Technology Compatibility Kit Test Suite(s) Location:
      http://www.helixcommunity.org/content/tck

    Contributor(s):

 * ***** END LICENSE BLOCK ***** */

#include "ps.h"
#if defined(ESP8266) || defined(ESP32)
#include <pgmspace.h>
#endif

#include <stdbool.h>

#if defined(AAC_ENABLE_PS) && AAC_ENABLE_PS

#include "sbr.h"
#include <string.h>

#if defined(ESP8266) || defined(ESP32)
#define READ_TAB_INT(tab, idx) pgm_read_dword(&(tab)[idx])
#define READ_TAB_LL(tab, idx) pgm_read_ll(&(tab)[idx])
#define READ_TAB_BYTE(tab, idx) pgm_read_byte(&(tab)[idx])
#define READ_TAB_INT_SINGLE(tab) pgm_read_dword(&(tab))
#define READ_TAB_LL_SINGLE(tab) pgm_read_ll(&(tab))
#else
#define READ_TAB_INT(tab, idx) ((tab)[idx])
#define READ_TAB_LL(tab, idx) ((tab)[idx])
#define READ_TAB_BYTE(tab, idx) ((tab)[idx])
#define READ_TAB_INT_SINGLE(tab) ((tab))
#define READ_TAB_LL_SINGLE(tab) ((tab))
#endif

/* Fixed point multiply: Q31 * Q31 -> Q31 (both operands signed) */
static inline int q31_mul(int a, int b) {
    return (int)(((long long)a * b) >> 31);
}

/* Q31 multiply where one operand may exceed int range */
static inline long long q31_mul_ll(long long a, long long b) {
    return (a * b) >> 31;
}

/* Q31: two-slot input delay and the 3+4+5 link states of each all-pass
   band, the 14-slot line of each delay band (indexed from the first
   delay band). */

static const int ps_nr_par_bands[2]    = { 20, 34 };
static const int ps_nr_ipdopd_bands[2] = { 11, 17 };
static const int ps_nr_bands[2]        = { 71, 91 };
static const int ps_decay_cutoff[2]    = { 10, 32 };
static const int ps_nr_allpass[2]      = { 30, 50 };
static const int ps_short_delay_band[2] = { 42, 62 };
#define PS_DECAY_SLOPE_Q31 READ_TAB_INT_SINGLE(ps_decay_slope)

static const uint8_t ps_nr_iidicc_par[6] = { 10, 20, 34, 10, 20, 34 };
static const uint8_t ps_nr_ipdopd_par[6] = { 5, 11, 17, 5, 11, 17 };
static const uint8_t ps_num_env_tab[2][4] = { { 0, 1, 2, 4 }, { 1, 2, 3, 4 } };

/* Table 8.48 / 8.49: parameter band b(k) of each hybrid sub-band k. */
static const int8_t ps_k_to_b_20[71] = {
     1,  0,  0,  1,  2,  3,  4,  5,  6,  7,  8,  9, 10, 11, 12, 13, 14, 14, 15,
    15, 15, 16, 16, 16, 16, 17, 17, 17, 17, 17, 18, 18, 18, 18, 18, 18, 18, 18,
    18, 18, 18, 18, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19,
    19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19, 19
};
static const int8_t ps_k_to_b_34[91] = {
     0,  1,  2,  3,  4,  5,  6,  6,  7,  2,  1,  0, 10, 10,  4,  5,  6,  7,  8,
     9, 10, 11, 12,  9, 14, 11, 12, 13, 14, 15, 16, 13, 16, 17, 18, 19, 20, 21,
    22, 22, 23, 23, 24, 24, 25, 25, 26, 26, 27, 27, 27, 28, 28, 28, 29, 29, 29,
    30, 30, 30, 31, 31, 31, 31, 32, 32, 32, 32, 33, 33, 33, 33, 33, 33, 33, 33,
    33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33, 33
};

/* The two-way split prototype (§8.6.4.3), Q2 = 2, 7 symmetric real taps. */
static const int ps_g1_q2[7] PROGMEM = { 0, 40791184, 0, -156618971, 0, 657057638, 1073741824 };

/* Bitstream reader (§8.6.2) */

typedef struct {
    BitStreamInfo *bsi;
    uint32_t consumed;
} BitReader;

static uint32_t bit_get(BitReader *r, int n) {
    r->consumed += (uint32_t)n;
    return GetBits(r->bsi, n);
}

static uint32_t bit_get1(BitReader *r) {
    r->consumed += 1;
    return GetBits(r->bsi, 1);
}

static void bit_skip(BitReader *r, int n) {
    r->consumed += (uint32_t)n;
    AdvanceBitstream(r->bsi, n);
}

/* Deltas along frequency (df) or against the previous envelope (dt). */
static int ps_huff_decode(BitReader *bs, const PSHuffBook *book) {
    uint32_t code = 0, first_code = 0;
    for (int len = 1; len <= HB_MAX_LEN; len++) {
        code = (code << 1) | bit_get1(bs);
        int first = book->first[len], end = book->first[len + 1];
        if (!book->tab) {
            uint32_t index = code - first_code;
            if (index < (uint32_t)(end - first))
                return (int)book->order[first + index] - book->offset;
            first_code = (first_code + (uint32_t)(end - first)) << 1;
        } else {
            for (int i = first; i < end; i++) {
                uint32_t c = book->tab[book->order[i]].code;
                if (c == code) return (int)book->order[i] - book->offset;
                if (c > code) break;
            }
        }
    }
    return 0;
}

static bool ps_read_par(BitReader *bs, PSState *ps, int8_t par[PS_MAX_ENV][PS_NR_PAR], int num, int e, bool dt,
                        const PSHuffBook *book, int mask, int limit)
{
    if (dt) {
        int e_prev = e ? e - 1 : (int)ps->num_env_old - 1;
        if (e_prev < 0) e_prev = 0;
        for (int b = 0; b < num; b++) {
            int v = (int)par[e_prev][b] + ps_huff_decode(bs, book);
            if (mask) v &= mask;
            par[e][b] = (int8_t)v;
            if (limit && (v > limit || v < -limit)) return false;
        }
    } else {
        int v = 0;
        for (int b = 0; b < num; b++) {
            v += ps_huff_decode(bs, book);
            if (mask) v &= mask;
            par[e][b] = (int8_t)v;
            if (limit && (v > limit || v < -limit)) return false;
        }
    }
    return true;
}

static void ps_copy_envelope(PSState *ps, int to, int from)
{
    memcpy(ps->iid_par[to], ps->iid_par[from], sizeof(ps->iid_par[0]));
    memcpy(ps->icc_par[to], ps->icc_par[from], sizeof(ps->icc_par[0]));
    memcpy(ps->ipd_par[to], ps->ipd_par[from], sizeof(ps->ipd_par[0]));
    memcpy(ps->opd_par[to], ps->opd_par[from], sizeof(ps->opd_par[0]));
}

static void ps_clear_params(PSState *ps)
{
    memset(ps->iid_par, 0, sizeof(ps->iid_par));
    memset(ps->icc_par, 0, sizeof(ps->icc_par));
    memset(ps->ipd_par, 0, sizeof(ps->ipd_par));
    memset(ps->opd_par, 0, sizeof(ps->opd_par));
}

/* ps_data(): bits_left is the extension payload still available. */
int ps_read_data(BitStreamInfo *bsi, PSState *ps, uint32_t bits_left)
{
    BitReader bs = { bsi, 0 };
    bool ok = true;

    if (bit_get(&bs, 1)) { /* enable_ps_header */
        ps->enable_iid = bit_get(&bs, 1);
        if (ps->enable_iid) {
            int mode = (int)bit_get(&bs, 3);
            if (mode > 5) { ok = false; mode = 0; }
            ps->nr_iid_par = ps_nr_iidicc_par[mode];
            ps->iid_quant = mode > 2;
            ps->nr_ipdopd_par = ps_nr_ipdopd_par[mode];
        }
        ps->enable_icc = bit_get(&bs, 1);
        if (ps->enable_icc) {
            int mode = (int)bit_get(&bs, 3);
            if (mode > 5) { ok = false; mode = 0; }
            ps->icc_mode = (uint8_t)mode;
            ps->nr_icc_par = ps_nr_iidicc_par[mode];
        }
        ps->enable_ext = bit_get(&bs, 1);
        ps->start = true;
    }

    ps->frame_class = (uint8_t)bit_get(&bs, 1);
    ps->num_env_old = ps->num_env;
    int num_env = ps_num_env_tab[ps->frame_class & 1][bit_get(&bs, 2) & 3];
    ps->num_env = (uint8_t)num_env;
    ps->border[0] = -1;
    int num_qmf_slots = 32;
    if (ps->frame_class) {
        for (int e = 1; e <= num_env && e < PS_MAX_ENV; e++) {
            ps->border[e] = (int8_t)bit_get(&bs, 5);
            if (ps->border[e] < ps->border[e - 1]) ok = false;
        }
    } else {
        for (int e = 1; e <= num_env && e < PS_MAX_ENV; e++) {
            int shift = (ps->num_env == 4) ? 2 : (ps->num_env == 2) ? 1 : 0;
            ps->border[e] = (int8_t)(((e * num_qmf_slots) >> shift) - 1);
        }
    }

    if (ps->enable_iid) {
        int limit = ps->iid_quant ? 15 : 7;
        for (int e = 0; e < ps->num_env && ok; e++) {
            bool dt = bit_get(&bs, 1);
            int book = ps->iid_quant ? (dt ? HB_PS_IID_DT_FINE : HB_PS_IID_DF_FINE)
                                     : (dt ? HB_PS_IID_DT : HB_PS_IID_DF);
            ok = ps_read_par(&bs, ps, ps->iid_par, ps->nr_iid_par, e, dt, &ps_books[book], 0, limit);
        }
    } else {
        memset(ps->iid_par, 0, sizeof(ps->iid_par));
    }
    if (ps->enable_icc) {
        for (int e = 0; e < ps->num_env && ok; e++) {
            bool dt = bit_get(&bs, 1);
            ok = ps_read_par(&bs, ps, ps->icc_par, ps->nr_icc_par, e, dt,
                             &ps_books[dt ? HB_PS_ICC_DT : HB_PS_ICC_DF], 0, 0);
            for (int b = 0; b < ps->nr_icc_par; b++) if ((unsigned)ps->icc_par[e][b] > 7) ok = false;
        }
    } else {
        memset(ps->icc_par, 0, sizeof(ps->icc_par));
    }

    if (ps->enable_ext && ok) {
        int cnt = (int)bit_get(&bs, 4);
        if (cnt == 15) cnt += (int)bit_get(&bs, 8);
        cnt *= 8;
        while (cnt > 7) {
            uint32_t before = bs.consumed;
            int id = (int)bit_get(&bs, 2);
            if (id == 0) {
                ps->enable_ipdopd = bit_get(&bs, 1);
                if (ps->enable_ipdopd) {
                    for (int e = 0; e < ps->num_env; e++) {
                        bool dt = bit_get(&bs, 1);
                        ps_read_par(&bs, ps, ps->ipd_par, ps->nr_ipdopd_par, e, dt,
                                    &ps_books[dt ? HB_PS_IPD_DT : HB_PS_IPD_DF], 7, 0);
                        dt = bit_get(&bs, 1);
                        ps_read_par(&bs, ps, ps->opd_par, ps->nr_ipdopd_par, e, dt,
                                    &ps_books[dt ? HB_PS_OPD_DT : HB_PS_OPD_DF], 7, 0);
                    }
                }
                bit_skip(&bs, 1);
            }
            uint32_t used = bs.consumed - before;
            if (used == 0) { ok = false; break; }
            cnt -= (int)used;
        }
        if (cnt < 0) ok = false;
        else bit_skip(&bs, (uint32_t)cnt);
    }

    if (ok) {
        /* The parameters must reach the end of the frame: a frame without
           envelopes holds the previous frame's last parameters for its
           whole length, one whose last border stops short repeats its
           last envelope up to slot 31. */
        if (ps->num_env == 0) {
            if (ps->num_env_old > 1) ps_copy_envelope(ps, 0, ps->num_env_old - 1);
            ps->num_env = 1;
            ps->border[1] = (int8_t)(num_qmf_slots - 1);
        } else if (ps->border[ps->num_env] < num_qmf_slots - 1) {
            ps_copy_envelope(ps, ps->num_env, ps->num_env - 1);
            ps->num_env++;
            ps->border[ps->num_env] = (int8_t)(num_qmf_slots - 1);
        }
        ps->is34_old = ps->is34;
        if (ps->enable_iid || ps->enable_icc)
            ps->is34 = (ps->enable_iid && ps->nr_iid_par == 34) || (ps->enable_icc && ps->nr_icc_par == 34);
        if (!ps->enable_ipdopd) {
            memset(ps->ipd_par, 0, sizeof(ps->ipd_par));
            memset(ps->opd_par, 0, sizeof(ps->opd_par));
        }
    } else {
        ps->start = false;
        ps_clear_params(ps);
    }

    uint32_t used = bs.consumed;
    if (used < bits_left) bit_skip(&bs, (uint32_t)(bits_left - used));
    return 0;
}

/* Hybrid filterbank (§8.6.4.3) */

/* One slot of a Q-way split of one QMF band. The 13-tap filters f_q share
   the symmetric real prototype, so f_q[12-j] = conj(f_q[j]) and each tap
   pair costs one complex multiply: f x_j + conj(f) x_{12-j}. */
static void ps_split_slot(int out[][2], const int in[][2], const int f[][7][2], int bands)
{
    for (int q = 0; q < bands; q++) {
        int sr = q31_mul(READ_TAB_INT(f[q][6], 0), in[6][0]), si = q31_mul(READ_TAB_INT(f[q][6], 0), in[6][1]);
        for (int j = 0; j < 6; j++) {
            int fr = READ_TAB_INT(f[q][j], 0), fi = READ_TAB_INT(f[q][j], 1);
            int ar = in[j][0], ai = in[j][1], br = in[12 - j][0], bi = in[12 - j][1];
            sr += q31_mul(fr, ar + br) - q31_mul(fi, ai - bi);
            si += q31_mul(fr, ai + bi) + q31_mul(fi, ar - br);
        }
        out[q][0] = sr;
        out[q][1] = si;
    }
}

/* Two-way split with the real prototype g1_Q2, whose even taps are zero:
   the two sub-bands are the center tap plus and minus the odd-tap sum. */
static void ps_split2_slot(int out[2][2], const int in[][2], int reverse)
{
    int cr = q31_mul(READ_TAB_INT(ps_g1_q2, 6), in[6][0]), ci = q31_mul(READ_TAB_INT(ps_g1_q2, 6), in[6][1]);
    int sr = 0, si = 0;
    for (int j = 1; j < 6; j += 2) {
        sr += q31_mul(READ_TAB_INT(ps_g1_q2, j), in[j][0] + in[12 - j][0]);
        si += q31_mul(READ_TAB_INT(ps_g1_q2, j), in[j][1] + in[12 - j][1]);
    }
    out[reverse][0] = cr + sr;   out[reverse][1] = ci + si;
    out[!reverse][0] = cr - sr;  out[!reverse][1] = ci - si;
}

/* Slot n of the hybrid domain: the low QMF bands split, the rest passed
   through. in_buf holds the QMF slots with six of look-back, so the filter
   centered on slot n reads in_buf[n .. n+12]. */
static void ps_hybrid_analysis_slot(PSState *ps, int n, int out[PS_NR_BANDS][2], const int X[64][2])
{
    if (ps->is34) {
        ps_split_slot(out,         ps->in_buf[0] + n, ps_split12_g0, 12);
        ps_split_slot(out + 12,    ps->in_buf[1] + n, ps_split8_g1, 8);
        ps_split_slot(out + 20,    ps->in_buf[2] + n, ps_split4_g2, 4);
        ps_split_slot(out + 24,    ps->in_buf[3] + n, ps_split4_g2, 4);
        ps_split_slot(out + 28,    ps->in_buf[4] + n, ps_split4_g2, 4);
        for (int k = 5; k < QMFS_BANDS; k++) { out[k + 27][0] = X[k][0]; out[k + 27][1] = X[k][1]; }
    } else {
        /* QMF band 0 splits eight ways and the sub-bands merge to six in
           frequency order; bands 1 and 2 split two ways. */
        int t[8][2];
        ps_split_slot(t, ps->in_buf[0] + n, ps_split8_g0, 8);
        out[0][0] = t[6][0];           out[0][1] = t[6][1];
        out[1][0] = t[7][0];           out[1][1] = t[7][1];
        out[2][0] = t[0][0];           out[2][1] = t[0][1];
        out[3][0] = t[1][0];           out[3][1] = t[1][1];
        out[4][0] = t[2][0] + t[5][0]; out[4][1] = t[2][1] + t[5][1];
        out[5][0] = t[3][0] + t[4][0]; out[5][1] = t[3][1] + t[4][1];
        ps_split2_slot(out + 6, ps->in_buf[1] + n, 1);
        ps_split2_slot(out + 8, ps->in_buf[2] + n, 0);
        for (int k = 3; k < QMFS_BANDS; k++) { out[k + 7][0] = X[k][0]; out[k + 7][1] = X[k][1]; }
    }
}

/* Hybrid synthesis of one slot: the sub-bands of a split QMF band sum
   back, the others pass through. */
static void ps_hybrid_synthesis_slot(const int in[PS_NR_BANDS][2], int out[64][2], bool is34)
{
    if (is34) {
        static const uint8_t counts[5] = { 12, 8, 4, 4, 4 };
        int k = 0;
        for (int b = 0; b < 5; b++) {
            int sr = 0, si = 0;
            for (int q = 0; q < counts[b]; q++, k++) { sr += in[k][0]; si += in[k][1]; }
            out[b][0] = sr; out[b][1] = si;
        }
        for (int b = 5; b < QMFS_BANDS; b++) { out[b][0] = in[b + 27][0]; out[b][1] = in[b + 27][1]; }
    } else {
        int sr = 0, si = 0;
        for (int q = 0; q < 6; q++) { sr += in[q][0]; si += in[q][1]; }
        out[0][0] = sr; out[0][1] = si;
        out[1][0] = in[6][0] + in[7][0]; out[1][1] = in[6][1] + in[7][1];
        out[2][0] = in[8][0] + in[9][0]; out[2][1] = in[8][1] + in[9][1];
        for (int b = 3; b < QMFS_BANDS; b++) { out[b][0] = in[b + 7][0]; out[b][1] = in[b + 7][1]; }
    }
}

/* Transient detection for one slot: per parameter band, a peak-decay
   envelope against smoothed power gives the gain G_tr(b). */
static void ps_transient_gain_slot(PSState *ps, const int s[PS_NR_BANDS][2], int gain[PS_NR_PAR])
{
    bool is34 = ps->is34;
    const int8_t *k_to_b = is34 ? ps_k_to_b_34 : ps_k_to_b_20;

    long long power[PS_NR_PAR] = { 0 };
    for (int k = 0; k < ps_nr_bands[is34]; k++)
        power[k_to_b[k]] += (long long)s[k][0] * s[k][0] + (long long)s[k][1] * s[k][1];
    for (int b = 0; b < ps_nr_par_bands[is34]; b++) {
        long long pw = power[b] >> 31;
        long long peak = (ps->peak_decay_nrg[b] * (long long)READ_TAB_INT_SINGLE(ps_peak_decay)) >> 31;
        if (peak < pw) peak = pw;
        ps->peak_decay_nrg[b] = peak;
        ps->power_smooth[b] += q31_mul_ll((long long)READ_TAB_INT_SINGLE(ps_alpha), (pw - ps->power_smooth[b]));
        ps->peak_decay_diff_smooth[b] += q31_mul_ll((long long)READ_TAB_INT_SINGLE(ps_alpha), (peak - pw - ps->peak_decay_diff_smooth[b]));
        long long thr = (ps->peak_decay_diff_smooth[b] * READ_TAB_LL_SINGLE(ps_impact)) >> 31;
        if (thr > ps->power_smooth[b]) {
            long long pw2 = ps->power_smooth[b] >> 16;
            long long th2 = thr >> 16;
            gain[b] = th2 > 0 ? (int)((pw2 * (1LL << 31)) / th2) : (1 << 31);
        } else {
            gain[b] = (1 << 31);
        }
    }
}

/* One slot through
   H_k(z) = z^-2 phi_k prod_m (Q_m z^-d_m - a_m g_k) / (1 - a_m g_k Q_m z^-d_m)
   for the all-pass bands (link delays 3, 4, 5, each in direct form II so its
   state is d_m samples in a ring), and through a 14- or 1-slot delay for the
   rest; then scaled by the transient gain of the band's parameter band. */
static void ps_decorrelate_slot(PSState *ps, const int s[PS_NR_BANDS][2], int d[PS_NR_BANDS][2])
{
    bool is34 = ps->is34;
    const int8_t *k_to_b = is34 ? ps_k_to_b_34 : ps_k_to_b_20;
    const int nr_allpass = ps_nr_allpass[is34];
    int gain[PS_NR_PAR];

    ps_transient_gain_slot(ps, s, gain);

    int k = 0;
    for (; k < nr_allpass; k++) {
        int slope = (1 << 31) - (READ_TAB_INT_SINGLE(ps_decay_slope) * (k - ps_decay_cutoff[is34]));
        if (slope < 0) slope = 0;
        if (slope > (1 << 31)) slope = (1 << 31);

        /* two-slot input delay, then the fractional-delay phase */
        int (*in)[2] = ps->dc_in[k];
        int xr = in[0][0], xi = in[0][1];
        in[0][0] = in[1][0]; in[0][1] = in[1][1];
        in[1][0] = s[k][0];  in[1][1] = s[k][1];
        const int *phi = &ps_phi_fract[is34][k][0];
        int ur = q31_mul(xr, READ_TAB_INT(phi, 0)) - q31_mul(xi, READ_TAB_INT(phi, 1));
        int ui = q31_mul(xr, READ_TAB_INT(phi, 1)) + q31_mul(xi, READ_TAB_INT(phi, 0));

        int (*st)[2] = ps->dc_ap[k];
        for (int m = 0; m < 3; m++) {
            int ag = q31_mul(READ_TAB_INT(ps_link_a, m), slope);
            const int *q = &ps_q_fract[is34][k][m][0];
            int (*v)[2] = st + ps->ap_pos[m]; /* v(n - d_m) */
            int tr = q31_mul(v[0][0], READ_TAB_INT(q, 0)) - q31_mul(v[0][1], READ_TAB_INT(q, 1)); /* Q v(n-d) */
            int ti = q31_mul(v[0][0], READ_TAB_INT(q, 1)) + q31_mul(v[0][1], READ_TAB_INT(q, 0));
            int vr = ur + q31_mul(ag, tr);   /* v(n) */
            int vi = ui + q31_mul(ag, ti);
            ur = tr - q31_mul(ag, vr);        /* link output */
            ui = ti - q31_mul(ag, vi);
            v[0][0] = vr; v[0][1] = vi;
            st += READ_TAB_INT(ps_link_delay, m);
        }
        int g = gain[k_to_b[k]];
        d[k][0] = q31_mul(g, ur);
        d[k][1] = q31_mul(g, ui);
    }
    for (; k < ps_nr_bands[is34]; k++) {
        int dl = (k < ps_short_delay_band[is34]) ? PS_MAX_DELAY : 1;
        int (*line)[2] = ps->dc_delay[k - nr_allpass];
        int rd = (ps->dl_pos + PS_MAX_DELAY - dl) % PS_MAX_DELAY;
        int g = gain[k_to_b[k]];
        d[k][0] = q31_mul(g, line[rd][0]);
        d[k][1] = q31_mul(g, line[rd][1]);
        line[ps->dl_pos][0] = s[k][0];
        line[ps->dl_pos][1] = s[k][1];
    }
    for (int m = 0; m < 3; m++) ps->ap_pos[m] = (uint8_t)((ps->ap_pos[m] + 1) % READ_TAB_INT(ps_link_delay, m));
    ps->dl_pos = (uint8_t)((ps->dl_pos + 1) % PS_MAX_DELAY);
}

/* Parameter band layouts */

/* The 10, 20 and 34-band layouts meet when a frame switches layout or
   codes IPD/OPD on fewer bands: parameters and the previous frame's mixing
   matrix have to be read on another grid. The 10-band layout pairs the
   20-band one. Between 20 and 34 bands, a target band takes the mean of the
   source bands whose center frequency falls inside it, or the nearest one;
   those maps are built from the band centers at start. */

/* Reads band j of the target layout from src, which has n_src bands of the
   source layout (10, 20 or 34 bands, or the low 5, 11 or 17 of them). */
static int ps_layout_of(int n_par) { return n_par >= 34 || n_par == 17 ? 34 : n_par >= 20 || n_par == 11 ? 20 : 10; }

/* Parameters of every envelope onto this frame's grid (full: all its bands,
   else the low IPD/OPD subset). */
static int ps_band_sum_count(const int *src, int n_src, int src_layout, int dst_layout, int j, int *count)
{
    if (src_layout == dst_layout) {
        *count = (j < n_src) ? 1 : 0;
        return j < n_src ? src[j] : 0;
    }
    if (src_layout == 10) {
        if (dst_layout == 20) {
            *count = (j >> 1) < n_src ? 1 : 0;
            return (j >> 1) < n_src ? src[j >> 1] : 0;
        }
        int sum = 0, n = 0;
        for (int i = READ_TAB_BYTE(ps_map_20_34_first, j); i < READ_TAB_BYTE(ps_map_20_34_first, j) + READ_TAB_BYTE(ps_map_20_34_count, j); i++)
            if ((i >> 1) < n_src) { sum += src[i >> 1]; n++; }
        *count = n;
        return sum;
    }
    int sum = 0, n = 0;
    const uint8_t *mf = (src_layout == 34) ? ps_map_34_20_first : ps_map_20_34_first;
    const uint8_t *mc = (src_layout == 34) ? ps_map_34_20_count : ps_map_20_34_count;
    for (int i = READ_TAB_BYTE(mf, j); i < READ_TAB_BYTE(mf, j) + READ_TAB_BYTE(mc, j) && i < n_src; i++) { sum += src[i]; n++; }
    *count = n;
    return sum;
}

/* Parameters of every envelope onto this frame's grid (full: all its bands,
   else the low IPD/OPD subset). */
static void ps_remap(int8_t dst[PS_MAX_ENV][PS_NR_PAR], int8_t src[PS_MAX_ENV][PS_NR_PAR], int n_src, int num_env, bool full, bool is34)
{
    int dst_layout = is34 ? 34 : 20;
    int n_dst = full ? dst_layout : ps_nr_ipdopd_bands[is34];
    int src_layout = ps_layout_of(n_src);
    for (int e = 0; e < num_env; e++) {
        int v[PS_NR_PAR];
        for (int i = 0; i < n_src; i++) v[i] = (int)src[e][i];
        for (int j = 0; j < n_dst; j++) {
            int n;
            int sum = ps_band_sum_count(v, n_src, src_layout, dst_layout, j, &n);
            int result;
            if (n == 0) result = 0;
            else if (sum >= 0) result = (sum + n / 2) / n;
            else result = -((-sum + n / 2) / n);
            dst[e][j] = (int8_t)result;
        }
    }
}

/* The previous frame's mixing matrix row onto the other grid. */
static long long ps_band_read_ll(const long long *src, int n_src, int src_layout, int dst_layout, int j)
{
    if (src_layout == dst_layout) return j < n_src ? src[j] : 0;
    if (src_layout == 10) {
        if (dst_layout == 20) return (j >> 1) < n_src ? src[j >> 1] : 0;
        long long sum = 0; int n = 0;
        for (int i = READ_TAB_BYTE(ps_map_20_34_first, j); i < READ_TAB_BYTE(ps_map_20_34_first, j) + READ_TAB_BYTE(ps_map_20_34_count, j); i++)
            if ((i >> 1) < n_src) { sum += src[i >> 1]; n++; }
        return n ? sum / n : 0;
    }
    const uint8_t *mf = (src_layout == 34) ? ps_map_34_20_first : ps_map_20_34_first;
    const uint8_t *mc = (src_layout == 34) ? ps_map_34_20_count : ps_map_20_34_count;
    long long sum = 0; int n = 0;
    for (int i = READ_TAB_BYTE(mf, j); i < READ_TAB_BYTE(mf, j) + READ_TAB_BYTE(mc, j) && i < n_src; i++) { sum += src[i]; n++; }
    return n ? sum / n : 0;
}

static void ps_remap_values(long long *p, bool to34)
{
    long long src[PS_NR_PAR];
    memcpy(src, p, sizeof(src));
    int n = to34 ? 34 : 20;
    for (int j = 0; j < n; j++) p[j] = ps_band_read_ll(src, to34 ? 20 : 34, to34 ? 20 : 34, to34 ? 34 : 20, j);
}

/* Stereo processing (§8.6.4.7) */

/* The mixing matrix at every envelope border, from the IID/ICC (and IPD/OPD)
   parameters; slots interpolate between borders. Entry [e][b] is the matrix
   at the end of envelope e - 1, [0] carrying over from the previous frame. */
static void ps_mixing_matrices(PSState *ps)
{
    bool is34 = ps->is34;
    const long long (*H_LUT)[8][4] = (ps->icc_mode < 3) ? ps_HA : ps_HB;
    int8_t iid_m[PS_MAX_ENV][PS_NR_PAR], icc_m[PS_MAX_ENV][PS_NR_PAR], ipd_m[PS_MAX_ENV][PS_NR_PAR], opd_m[PS_MAX_ENV][PS_NR_PAR];
    long long (*H)[2][PS_MAX_ENV + 1][PS_NR_PAR] = ps->H; /* [matrix entry][re/im][border][band] */

    if (ps->num_env_old) {
        for (int i = 0; i < 4; i++)
            for (int c = 0; c < 2; c++)
                memcpy(H[i][c][0], H[i][c][ps->num_env_old], sizeof(H[i][c][0]));
    }
    ps_remap(iid_m, ps->iid_par, ps->nr_iid_par, ps->num_env, true, is34);
    ps_remap(icc_m, ps->icc_par, ps->nr_icc_par, ps->num_env, true, is34);
    if (ps->enable_ipdopd) {
        ps_remap(ipd_m, ps->ipd_par, ps->nr_ipdopd_par, ps->num_env, false, is34);
        ps_remap(opd_m, ps->opd_par, ps->nr_ipdopd_par, ps->num_env, false, is34);
    }
    if (is34 != ps->is34_old) {
        for (int i = 0; i < 4; i++)
            for (int c = 0; c < 2; c++) {
                ps_remap_values(H[i][c][0], is34);
            }
        memset(ps->ipd_hist, 0, sizeof(ps->ipd_hist));
        memset(ps->opd_hist, 0, sizeof(ps->opd_hist));
    }

    for (int e = 0; e < ps->num_env; e++) {
        for (int b = 0; b < ps_nr_par_bands[is34]; b++) {
            int iid = (int)iid_m[e][b] + 7 + 23 * (ps->iid_quant ? 1 : 0);
            int icc = icc_m[e][b] & 7;
            if (iid < 0) iid = 0;
            if (iid > 45) iid = 45;
            long long h[4] = { READ_TAB_LL(H_LUT[iid][icc], 0), READ_TAB_LL(H_LUT[iid][icc], 1), READ_TAB_LL(H_LUT[iid][icc], 2), READ_TAB_LL(H_LUT[iid][icc], 3) };
            long long hi[4] = { 0, 0, 0, 0 };
            if (ps->enable_ipdopd && b < ps_nr_ipdopd_bands[is34]) {
                int opd = opd_m[e][b] & 7, ipd = ipd_m[e][b] & 7;
                long long opd_re, opd_im, ipd_re, ipd_im;
                int opd_idx = (int)ps->opd_hist[b] >> 3;
                opd_re = READ_TAB_LL(ps_pd_smooth[opd_idx * 64 + ((int)ps->opd_hist[b] & 7) * 8 + opd], 0);
                opd_im = READ_TAB_LL(ps_pd_smooth[opd_idx * 64 + ((int)ps->opd_hist[b] & 7) * 8 + opd], 1);
                int ipd_idx = (int)ps->ipd_hist[b] >> 3;
                ipd_re = READ_TAB_LL(ps_pd_smooth[ipd_idx * 64 + ((int)ps->ipd_hist[b] & 7) * 8 + ipd], 0);
                ipd_im = READ_TAB_LL(ps_pd_smooth[ipd_idx * 64 + ((int)ps->ipd_hist[b] & 7) * 8 + ipd], 1);
                ps->opd_hist[b] = (int8_t)(((ps->opd_hist[b] & 7) << 3) | opd);
                ps->ipd_hist[b] = (int8_t)(((ps->ipd_hist[b] & 7) << 3) | ipd);
                long long adj_re = q31_mul_ll(opd_re, ipd_re) + q31_mul_ll(opd_im, ipd_im);
                long long adj_im = q31_mul_ll(opd_im, ipd_re) - q31_mul_ll(opd_re, ipd_im);
                hi[0] = q31_mul_ll(h[0], opd_im); h[0] = q31_mul_ll(h[0], opd_re);
                hi[1] = q31_mul_ll(h[1], adj_im); h[1] = q31_mul_ll(h[1], adj_re);
                hi[2] = q31_mul_ll(h[2], opd_im); h[2] = q31_mul_ll(h[2], opd_re);
                hi[3] = q31_mul_ll(h[3], adj_im); h[3] = q31_mul_ll(h[3], adj_re);
            }
            for (int i = 0; i < 4; i++) { H[i][0][e + 1][b] = h[i]; H[i][1][e + 1][b] = hi[i]; }
        }
    }
}

/* Mix one slot: slot n of envelope e (border[e] < n <= border[e+1]) uses
   the matrix interpolated (n - border[e]) / (border[e+1] - border[e]) of
   the way from border e to border e + 1. */
static void ps_mix_slot(PSState *ps, int n, int l[PS_NR_BANDS][2], int r[PS_NR_BANDS][2])
{
    bool is34 = ps->is34;
    const int8_t *k_to_b = is34 ? ps_k_to_b_34 : ps_k_to_b_20;
    long long (*H)[2][PS_MAX_ENV + 1][PS_NR_PAR] = ps->H;
    int e = 0;
    while (e + 1 < ps->num_env && n > ps->border[e + 1]) e++;
    int start = ps->border[e], stop = ps->border[e + 1];
    if (stop <= start) return;
    long long t = (long long)(n - start) * (1LL << 31) / (stop - start);

    /* the matrix varies per parameter band; interpolate it once per band */
    long long h[PS_NR_PAR][4], hI[PS_NR_PAR][4], hF[PS_NR_PAR][4];
    for (int b = 0; b < ps_nr_par_bands[is34]; b++)
        for (int i = 0; i < 4; i++)
            h[b][i] = H[i][0][e][b] + ((H[i][0][e + 1][b] - H[i][0][e][b]) * t >> 31);
    if (ps->enable_ipdopd) {
        for (int b = 0; b < ps_nr_par_bands[is34]; b++)
            for (int i = 0; i < 4; i++) {
                hI[b][i] = H[i][1][e][b] + ((H[i][1][e + 1][b] - H[i][1][e][b]) * t >> 31);
                hF[b][i] = -H[i][1][e][b] + ((H[i][1][e + 1][b] + H[i][1][e][b]) * t >> 31);
            }
    }

    for (int k = 0; k < ps_nr_bands[is34]; k++) {
        const long long *hb = h[k_to_b[k]];
        int lr = l[k][0], li = l[k][1], rr = r[k][0], ri = r[k][1];
        if (!ps->enable_ipdopd) {
            l[k][0] = (int)(q31_mul_ll(hb[0], lr) + q31_mul_ll(hb[2], rr));
            l[k][1] = (int)(q31_mul_ll(hb[0], li) + q31_mul_ll(hb[2], ri));
            r[k][0] = (int)(q31_mul_ll(hb[1], lr) + q31_mul_ll(hb[3], rr));
            r[k][1] = (int)(q31_mul_ll(hb[1], li) + q31_mul_ll(hb[3], ri));
        } else {
            /* the phase runs the other way in the bands whose sub-band
               order the hybrid split reversed */
            bool flip = (is34 && k >= 9 && k <= 13) || (!is34 && k <= 1);
            const long long *hi = flip ? hF[k_to_b[k]] : hI[k_to_b[k]];
            l[k][0] = (int)(q31_mul_ll(hb[0], lr) + q31_mul_ll(hb[2], rr) - q31_mul_ll(hi[0], li) - q31_mul_ll(hi[2], ri));
            l[k][1] = (int)(q31_mul_ll(hb[0], li) + q31_mul_ll(hb[2], ri) + q31_mul_ll(hi[0], lr) + q31_mul_ll(hi[2], rr));
            r[k][0] = (int)(q31_mul_ll(hb[1], lr) + q31_mul_ll(hb[3], rr) - q31_mul_ll(hi[1], li) - q31_mul_ll(hi[3], ri));
            r[k][1] = (int)(q31_mul_ll(hb[1], li) + q31_mul_ll(hb[3], ri) + q31_mul_ll(hi[1], lr) + q31_mul_ll(hi[3], rr));
        }
    }
}

/* Stage the five hybrid bands without retaining the high-band frame. */
void ps_frame_input(PSState *ps, int n, int X[64][2])
{
    for (int i = 0; i < 5; i++) {
        ps->in_buf[i][n + 6][0] = X[i][0];
        ps->in_buf[i][n + 6][1] = X[i][1];
    }
}

/* Prepare mixing matrices and reset histories when the band layout changes. */
void ps_frame_begin(PSState *ps, int top)
{
    bool is34 = ps->is34;
    if (is34 != ps->is34_old) {
        memset(ps->peak_decay_nrg, 0, sizeof(ps->peak_decay_nrg));
        memset(ps->power_smooth, 0, sizeof(ps->power_smooth));
        memset(ps->peak_decay_diff_smooth, 0, sizeof(ps->peak_decay_diff_smooth));
        memset(ps->dc_in, 0, sizeof(ps->dc_in));
        memset(ps->dc_ap, 0, sizeof(ps->dc_ap));
        memset(ps->dc_delay, 0, sizeof(ps->dc_delay));
    }
    /* bands above the SBR range carry nothing: keep their lines silent */
    {
        int na = ps_nr_allpass[is34], nb = ps_nr_bands[is34];
        int top_k = top + nb - 64;
        if (top_k < 0) top_k = 0;
        if (top_k < na) {
            memset(ps->dc_in + top_k, 0, sizeof(ps->dc_in[0]) * (size_t)(na - top_k));
            memset(ps->dc_ap + top_k, 0, sizeof(ps->dc_ap[0]) * (size_t)(na - top_k));
        }
        int td = top_k > na ? top_k - na : 0;
        if (td < nb - na) memset(ps->dc_delay + td, 0, sizeof(ps->dc_delay[0]) * (size_t)(nb - na - td));
    }
    ps_mixing_matrices(ps);
}

/* One slot: hybrid domain, decorrelated copy, mix, back to the QMF domain. */
void ps_slot(PSState *ps, int n, int X[64][2], int L[64][2], int R[64][2])
{
    int l[PS_NR_BANDS][2], r[PS_NR_BANDS][2];

    ps_hybrid_analysis_slot(ps, n, l, X);
    ps_decorrelate_slot(ps, l, r);
    ps_mix_slot(ps, n, l, r);
    ps_hybrid_synthesis_slot(l, L, ps->is34);
    ps_hybrid_synthesis_slot(r, R, ps->is34);
    int num_qmf_slots = 32;
    if (n == num_qmf_slots - 1) {
        for (int i = 0; i < 5; i++)
            memmove(ps->in_buf[i], ps->in_buf[i] + num_qmf_slots, 6 * sizeof(ps->in_buf[i][0]));
        ps->is34_old = ps->is34;
    }
}

void init_ps_tables(void)
{
}

#endif /* defined(AAC_ENABLE_PS) && AAC_ENABLE_PS */
