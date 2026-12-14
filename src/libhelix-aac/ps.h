/* ***** BEGIN LICENSE BLOCK *****
    Source last modified: $Id: ps.h,v 1.0 2005/02/26 01:47:35 jrecker Exp $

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

    Contributor(s):

 * ***** END LICENSE BLOCK ***** */

#ifndef _PS_H
#define _PS_H

#include "aaccommon.h"
#include "bitstream.h"
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define EXT_PS             2

#define PS_MAX_ENV         5
#define PS_NR_PAR          34
#define PS_NR_BANDS        91
#define PS_MAX_DELAY       14
#define PS_NR_ALLPASS      50
#define PS_AP_STATE        12
#define PS_QMF_SLOTS       32
#define PS_IN_SLOTS        38
#define HB_MAX_LEN         20

#define PS_NR_PAR_BANDS_20     20
#define PS_NR_PAR_BANDS_34     34
#define PS_NR_IPDOPD_BANDS_20  11
#define PS_NR_IPDOPD_BANDS_34  17
#define PS_NR_BANDS_20         71
#define PS_NR_BANDS_34         91
#define PS_DECAY_CUTOFF_20     10
#define PS_DECAY_CUTOFF_34     32
#define PS_SHORT_DELAY_20      42
#define PS_SHORT_DELAY_34      62

#define PS_BOOK_COUNT          10
#define HB_PS_IID_DF_FINE  0
#define HB_PS_IID_DT_FINE  1
#define HB_PS_IID_DF       2
#define HB_PS_IID_DT       3
#define HB_PS_ICC_DF       4
#define HB_PS_ICC_DT       5
#define HB_PS_IPD_DF       6
#define HB_PS_IPD_DT       7
#define HB_PS_OPD_DF       8
#define HB_PS_OPD_DT       9

typedef struct {
    uint32_t code : 24;
    uint32_t len : 8;
} PSHuffEntry;

typedef struct {
    const PSHuffEntry *tab;
    const uint8_t *order;
    int8_t offset;
    uint8_t first[HB_MAX_LEN + 2];
} PSHuffBook;

typedef struct _PSState {
    unsigned char start;
    unsigned char enable_iid, enable_icc, enable_ext, enable_ipdopd, iid_quant;
    uint8_t icc_mode;
    uint8_t nr_iid_par, nr_icc_par, nr_ipdopd_par;
    uint8_t frame_class, num_env, num_env_old;
    int8_t border[PS_MAX_ENV + 1];
    int8_t iid_par[PS_MAX_ENV][PS_NR_PAR];
    int8_t icc_par[PS_MAX_ENV][PS_NR_PAR];
    int8_t ipd_par[PS_MAX_ENV][PS_NR_PAR];
    int8_t opd_par[PS_MAX_ENV][PS_NR_PAR];
    unsigned char is34, is34_old;
    int in_buf[5][PS_IN_SLOTS + 6][2];
    int dc_in[PS_NR_ALLPASS][2][2];
    int dc_ap[PS_NR_ALLPASS][PS_AP_STATE][2];
    int dc_delay[PS_NR_BANDS - 30][PS_MAX_DELAY][2];
    uint8_t ap_pos[3];
    uint8_t dl_pos;
    long long peak_decay_nrg[PS_NR_PAR];
    long long power_smooth[PS_NR_PAR];
    long long peak_decay_diff_smooth[PS_NR_PAR];
    long long H[4][2][PS_MAX_ENV + 1][PS_NR_PAR];
    int8_t ipd_hist[17], opd_hist[17];
} PSState;

/* tables (from ps_tables.c and pstabs.c) */
extern const int ps_split8_g0[8][7][2];
extern const int ps_split12_g0[12][7][2];
extern const int ps_split8_g1[8][7][2];
extern const int ps_split4_g2[4][7][2];
extern const int ps_phi_fract[2][50][2];
extern const int ps_q_fract[2][50][3][2];
extern const uint8_t ps_map_34_20_first[20];
extern const uint8_t ps_map_34_20_count[20];
extern const uint8_t ps_map_20_34_first[34];
extern const uint8_t ps_map_20_34_count[34];
extern const long long ps_pd_smooth[512][2];
extern const long long ps_HA[46][8][4];
extern const long long ps_HB[46][8][4];
extern const long long ps_icc_invq[8];
extern const int ps_peak_decay;
extern const long long ps_impact;
extern const int ps_alpha;
extern const int ps_decay_slope;
extern const int ps_link_a[3];
extern const int ps_link_delay[3];
extern const PSHuffBook ps_books[PS_BOOK_COUNT];

void init_ps_tables(void);
int ps_read_data(BitStreamInfo *bsi, PSState *ps, uint32_t bits_left);
void ps_frame_begin(PSState *ps, int top);
void ps_frame_input(PSState *ps, int n, int X[64][2]);
void ps_slot(PSState *ps, int n, int X[64][2], int L[64][2], int R[64][2]);

#ifdef __cplusplus
}
#endif

#endif /* _PS_H */
