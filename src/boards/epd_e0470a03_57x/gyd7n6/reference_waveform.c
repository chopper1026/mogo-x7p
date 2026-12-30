/* SPDX-License-Identifier: Apache-2.0
 * E0470A03 on GYD7N6. The temperature selects a table, not a sensor reading.
 */
#include <stdbool.h>
#include <rtthread.h>
#include "mem_map.h"
#include "mem_section.h"
#include "../epd_waveform.h"
#include "reference_waveform.h"
#include "../../../mogo/display/reader_night.h"
#include "epd_waveform_bin_reader.h"

#define TEXT_MAX_FRAMES 64
#define TEXT_ERASE_FRAMES 30
#define FAST_ERASE_MAX_FRAMES 64u
#define FAST_RIPPLE_MAX_FRAMES 57u /* RIPPLE_LIMIT(64) - (RIPPLE_BANDS(8) - 1) */
#define FAST_ERASE_EXTRA_FRAMES 8u /* +8f (~94 ms at 85 Hz) for 0..14->15 white saturation */
#define FAST_LIGHT_DST_FIRST 12u   /* dst = 12, 13, 14: direct B+W without leading W */
/* Strictly zero-DC bipolar fast defaults (W->B net == -(B->W net)):
 *   DU_FAST:  12B (+12) vs 2B+14W (-12) -> cycle net DC = 0
 *   A2_ULTRA:  4B (+4)  vs 3B+7W  (-4)  -> cycle net DC = 0 */
#define FAST_DU_B_DEFAULT 12u
#define FAST_DU_W_DEFAULT 14u
#define FAST_DU_PRE_DEFAULT 2u
#define FAST_A2_B_DEFAULT 4u
#define FAST_A2_W_DEFAULT 7u
#define FAST_A2_PRE_DEFAULT 3u
#define FAST_DRIVE_MIN 3u
#define FAST_DRIVE_MAX 22u
#define FAST_PRE_MAX 6u

#if defined(__GNUC__) && !defined(__clang__)
#define WAVE_HOT __attribute__((optimize("O2")))
#else
#define WAVE_HOT
#endif

typedef struct
{
    uint8_t start;
    uint8_t white_start;
} erase_pulse_t;

static int ready;
static int selected_mode = 3;
/* Only the display task changes the active value. Debug requests may arrive
 * while a frame is being trimmed, scanned, or recovered via INIT + GC16. */
static volatile int requested_temp_c = EPD_DEFAULT_TEMP_C;
static int wave_temp_c = EPD_DEFAULT_TEMP_C;
static uint8_t du_b_cfg = FAST_DU_B_DEFAULT;
static uint8_t du_w_cfg = FAST_DU_W_DEFAULT;
static uint8_t du_pre_cfg = FAST_DU_PRE_DEFAULT;
static uint8_t a2_b_cfg = FAST_A2_B_DEFAULT;
static uint8_t a2_w_cfg = FAST_A2_W_DEFAULT;
static uint8_t a2_pre_cfg = FAST_A2_PRE_DEFAULT;
static uint8_t active_fast_b, active_fast_w, active_fast_pre, active_fast_frames;
static uint8_t full_extra_w, full_extra_b;
static uint8_t full_lel = EPD_WAVE_LEL_FULL_DEFAULT;
static uint8_t active_rail_extra;
static uint32_t active_base_frames;
static uint8_t erase_white_end, fast_white_end, fast_erase0_net;
static uint32_t fast_frames;
static bool gl_fast_bw_preshake = true;
static bool active_reader_night;
enum { NIGHT_TOPUP_PHASES = 3 };

void epd_reader_night_stage(bool enabled)
{
    active_reader_night = enabled;
}

/* Prepared before HV; four two-bit drive codes share each cached byte. */
static uint8_t text_luts[TEXT_MAX_FRAMES][256 / 4];
static uint32_t text_frames;
L2_RET_BSS_SECT_BEGIN(epd_gl16)
static uint8_t gray_repaint[256] L2_RET_BSS_SECT(epd_gl16);
static uint8_t gray_repaint_slot[15] L2_RET_BSS_SECT(epd_gl16);
static erase_pulse_t erase[15] L2_RET_BSS_SECT(epd_gl16);
static uint8_t fast_luts[FAST_ERASE_MAX_FRAMES][256 / 4] L2_RET_BSS_SECT(epd_gl16);
/* Keep calibration scratch off lcd_task's 2 KB stack (Cortex-M33 STKOF guard). */
static uint32_t wave_raw_scratch[256] L2_RET_BSS_SECT(epd_gl16);
static uint16_t wave_eq_mask[15][15] L2_RET_BSS_SECT(epd_gl16);
static uint8_t fast_m5_pat[FAST_LIGHT_DST_FIRST][FAST_ERASE_MAX_FRAMES] L2_RET_BSS_SECT(epd_gl16);
L2_RET_BSS_SECT_END
static bool fast_partial_ready, gray_repaint_ready, erase_ready, fast_erase_ready;
static int erase_cal_zone = -1, erase_cal_mode = -1;
static int repaint_cal_zone = -1, fast_cal_zone = -1;
static int polish_cal_zone = -1;
static uint8_t polish_half_cached = 18u;

static int temp_zone_index(int temp_c)
{
    static const int8_t upper[13] = {0, 3, 6, 9, 12, 15, 18, 21, 24, 27, 30, 33, 38};
    for (int zone = 0; zone < 13; ++zone)
        if (temp_c < upper[zone]) return zone;
    return 13;
}

static inline void fast_lut_set(uint32_t frame, unsigned index, unsigned code)
{
    unsigned shift = (index & 3u) * 2u;
    uint8_t *packed = &fast_luts[frame][index >> 2];
    *packed = (uint8_t)((*packed & ~(3u << shift)) | ((code & 3u) << shift));
}

static void update_fast_erase_bw(void)
{
    if (!fast_erase0_net || !fast_white_end || !fast_frames) return;
    unsigned net = fast_erase0_net;
    unsigned start, white_start;
    if (gl_fast_bw_preshake)
    {
        unsigned white_count = (fast_white_end + net) / 2u;
        white_start = fast_white_end - white_count;
        start = white_start - (white_count - net);
    }
    else
    {
        /* Keep the exact same net erase impulse for B->W without the leading B
         * pre-shake so pure B/W GL16_FAST frames skip leading HOLD phases. */
        white_start = fast_white_end - net;
        start = white_start;
    }
    for (uint32_t f = 0; f < fast_frames; ++f)
    {
        unsigned code = 0u;
        if (f >= start && f < fast_white_end)
            code = f < white_start ? 1u : 2u;
        fast_lut_set(f, 0x0fu, code);
    }
}

static uint8_t scale_fast_drive(uint8_t base, int temp_c)
{
    /* Below 10 C electrophoretic viscosity is too high for ultra-short pulses. */
    if (temp_c < 10) return 0u;
    unsigned d = base;
    if (temp_c < 18)
    {
        d = (base * 135u + 50u) / 100u;
        if (d > FAST_DRIVE_MAX) d = FAST_DRIVE_MAX;
    }
    else if (temp_c >= 36)
    {
        d = (base * 85u + 50u) / 100u;
        if (d < 4u) d = 4u;
    }
    return (uint8_t)d;
}

static bool prepare_gray_repaint(int temp_c)
{
    uint32_t frames = waveform_bin_reader_get_frames(temp_c, WAVE_MODE_PARTIAL);
    if (!frames) return false;
    for (unsigned gray = 0; gray < 15u; ++gray)
    {
        for (unsigned a = 0; a < 15u; ++a)
        {
            uint16_t mask = 0u;
            if (a != gray)
            {
                for (unsigned b = a + 1u; b < 15u; ++b)
                    if (b != gray) mask |= (uint16_t)(1u << b);
            }
            wave_eq_mask[gray][a] = mask;
        }
    }
    for (uint32_t frame = 0; frame < frames; ++frame)
    {
        waveform_bin_reader_fill_lut(wave_raw_scratch, frame);
        for (unsigned gray = 0; gray < 15u; ++gray)
        {
            uint8_t codes[15];
            for (unsigned s = 0; s < 15u; ++s)
                codes[s] = (uint8_t)((wave_raw_scratch[(s << 4) | gray] >> 3) & 3u);
            for (unsigned a = 0; a < 14u; ++a)
            {
                uint16_t mask = wave_eq_mask[gray][a];
                if (!mask) continue;
                uint8_t ca = codes[a];
                for (unsigned b = a + 1u; b < 15u; ++b)
                    if ((mask & (uint16_t)(1u << b)) && codes[b] != ca)
                        mask &= (uint16_t)~(1u << b);
                wave_eq_mask[gray][a] = mask;
            }
        }
    }
    for (unsigned i = 0; i < 256u; ++i) gray_repaint[i] = (uint8_t)i;
    for (unsigned gray = 0; gray < 15u; ++gray)
    {
        /* Prefer the classic (6,7) / (4,5) pairs when identical in this zone. */
        unsigned pref_a = (gray == 6u || gray == 7u) ? 4u : 6u;
        unsigned pref_b = pref_a + 1u;
        unsigned chosen_a = 15u, chosen_b = 15u;
        if (wave_eq_mask[gray][pref_a] & (uint16_t)(1u << pref_b))
        {
            chosen_a = pref_a;
            chosen_b = pref_b;
        }
        else
        {
            for (unsigned a = 0; a < 14u && chosen_a == 15u; ++a)
            {
                uint16_t mask = wave_eq_mask[gray][a];
                if (!mask) continue;
                for (unsigned b = a + 1u; b < 15u; ++b)
                    if (mask & (uint16_t)(1u << b)) { chosen_a = a; chosen_b = b; break; }
            }
        }
        if (chosen_a == 15u) return false;
        uint8_t slot = (uint8_t)((chosen_b << 4) | gray);
        gray_repaint_slot[gray] = slot;
        gray_repaint[slot] = (uint8_t)((chosen_a << 4) | gray);
        gray_repaint[gray * 17u] = slot;
    }
    return true;
}

static bool prepare_balanced_erase(int temp_c, int mode)
{
    uint32_t frames = waveform_bin_reader_get_frames(temp_c, (WAVE_TABLE_MODE_T)mode);
    if (frames < 10u || frames > 255u) return false;
    uint32_t white_end = frames - 2u; /* Preserve 2 trailing 0 V discharge HOLD phases. */
    uint16_t dark[15] = {0}, white[15] = {0};
    for (uint32_t frame = 0; frame < frames; ++frame)
    {
        waveform_bin_reader_fill_lut(wave_raw_scratch, frame);
        for (unsigned gray = 0; gray < 15u; ++gray)
        {
            unsigned code = (wave_raw_scratch[(gray << 4) | 15u] >> 3) & 3u;
            if (code == 3u || (code && frame >= white_end)) return false;
            dark[gray] += (uint16_t)(code == 1u);
            white[gray] += (uint16_t)(code == 2u);
        }
    }
    unsigned net[15];
    for (unsigned gray = 0; gray < 15u; ++gray)
    {
        if (white[gray] <= dark[gray]) return false;
        net[gray] = (unsigned)(white[gray] - dark[gray]);
    }
    /* Extend both polarities equally over unused leading/trailing HOLD slots
     * while preserving each gray's exact vendor net white drive (strict 0 DC). */
    unsigned max_dark0 = (white_end - net[0]) / 2u;
    unsigned target_dark0 = (net[0] * 2u + 1u) / 3u;
    if (max_dark0 > target_dark0) max_dark0 = target_dark0;
    for (unsigned gray = 0; gray < 15u; ++gray)
    {
        unsigned extra = (max_dark0 * (20u - gray) + 10u) / 20u;
        if (gray == 14u && extra > max_dark0 / 4u)
            extra = max_dark0 / 4u;
        else if (gray >= 12u && extra > max_dark0 / 3u)
            extra = max_dark0 / 3u;
        unsigned d = (unsigned)dark[gray] + extra;
        unsigned limit = (white_end - net[gray]) / 2u;
        if (d > limit) d = limit;
        unsigned w = d + net[gray];
        erase[gray].white_start = (uint8_t)(white_end - w);
        erase[gray].start = (uint8_t)(erase[gray].white_start - d);
    }
    erase_white_end = (uint8_t)white_end;
    return true;
}

static bool prepare_fast_erase(int temp_c)
{
    uint32_t base_frames = waveform_bin_reader_get_frames(temp_c, (WAVE_TABLE_MODE_T)EPD_WAVE_GL16_FAST);
    if (base_frames < 8u || base_frames > FAST_ERASE_MAX_FRAMES) return false;

    /* Read standard GL16 (mode 5) to capture:
     *   - verbatim 15->0..11 factory-calibrated 16-gray pulse sequences
     *   - light-gray (12..14) black-to-gray white lifts w5_light[0..2]
     *   - white rail potential phi5_15 (0->15 net white). */
    uint32_t m5_frames = waveform_bin_reader_get_frames(temp_c, WAVE_MODE_PARTIAL);
    if (m5_frames < 8u) return false;

    int phi5_15 = 0;
    uint32_t first_nz[FAST_LIGHT_DST_FIRST];
    uint8_t pat_len[FAST_LIGHT_DST_FIRST] = {0};
    int16_t net15[FAST_LIGHT_DST_FIRST] = {0};
    uint8_t last_b[15u - FAST_LIGHT_DST_FIRST] = {0};
    uint8_t w5_light[15u - FAST_LIGHT_DST_FIRST] = {0};
    for (unsigned b = 0; b < FAST_LIGHT_DST_FIRST; ++b) first_nz[b] = ~0u;

    for (uint32_t f = 0; f < m5_frames; ++f)
    {
        waveform_bin_reader_fill_lut(wave_raw_scratch, f);
        unsigned c0 = (wave_raw_scratch[0x0fu] >> 3) & 3u;
        if (c0 == 2u) ++phi5_15;
        else if (c0 == 1u) --phi5_15;

        for (unsigned b = 0; b < FAST_LIGHT_DST_FIRST; ++b)
        {
            unsigned c = (wave_raw_scratch[0xf0u | b] >> 3) & 3u;
            if (c == 3u) return false;
            if (c)
            {
                if (first_nz[b] == ~0u) first_nz[b] = f;
                uint32_t pos = f - first_nz[b];
                if (pos >= FAST_ERASE_MAX_FRAMES) return false;
                fast_m5_pat[b][pos] = (uint8_t)c;
                pat_len[b] = (uint8_t)(pos + 1u);
                if (c == 2u) ++net15[b];
                else --net15[b];
            }
            else if (first_nz[b] != ~0u)
            {
                uint32_t pos = f - first_nz[b];
                if (pos < FAST_ERASE_MAX_FRAMES) fast_m5_pat[b][pos] = 0u;
            }
        }
        for (unsigned b = FAST_LIGHT_DST_FIRST; b < 15u; ++b)
        {
            unsigned di = b - FAST_LIGHT_DST_FIRST;
            unsigned c = (wave_raw_scratch[0xf0u | b] >> 3) & 3u;
            if (c == 1u) { last_b[di] = 1u; w5_light[di] = 0u; }
            else if (c == 2u && last_b[di]) ++w5_light[di];
        }
    }
    if (phi5_15 <= 0 || w5_light[0] == 0u || w5_light[0] >= w5_light[1] ||
        w5_light[1] >= w5_light[2] || (int)w5_light[2] >= phi5_15)
        return false;

    /* Extend room-temperature GL16_FAST by up to +8 frames (within ripple limit
     * and never exceeding M5) so 0..14->15 reaches strong bipolar white saturation
     * while 0..15->0..11 retains full M5 16-gray calibration and rail reset. */
    uint32_t frames = base_frames;
    if (frames <= FAST_RIPPLE_MAX_FRAMES)
    {
        frames += FAST_ERASE_EXTRA_FRAMES;
        if (frames > m5_frames) frames = m5_frames;
        if (frames > FAST_RIPPLE_MAX_FRAMES) frames = FAST_RIPPLE_MAX_FRAMES;
    }
    if (frames > FAST_ERASE_MAX_FRAMES) frames = FAST_ERASE_MAX_FRAMES;
    uint32_t white_end = frames - 2u; /* Preserve 2 trailing 0 V discharge HOLD phases. */

    unsigned phi[16];
    uint8_t lead_b[FAST_LIGHT_DST_FIRST];
    for (unsigned b = 0; b < FAST_LIGHT_DST_FIRST; ++b)
    {
        if (!pat_len[b] || pat_len[b] > white_end) return false;
        int pb = phi5_15 + (int)net15[b];
        if (pb < 0 || pb >= phi5_15) return false;
        phi[b] = (unsigned)pb;
        uint8_t lb = 0u;
        while (lb < pat_len[b] && fast_m5_pat[b][lb] == 1u) ++lb;
        lead_b[b] = lb;
    }
    for (unsigned b = FAST_LIGHT_DST_FIRST; b < 15u; ++b)
        phi[b] = w5_light[b - FAST_LIGHT_DST_FIRST];
    if ((int)(frames - 1u) - (int)phi[14] < phi5_15 || (int)white_end - 6 < phi5_15)
        return false;
    phi[15] = (unsigned)phi5_15;

    for (unsigned a = 0; a < 16u; ++a)
    {
        for (unsigned b = 0; b < 16u; ++b)
        {
            unsigned idx = (a << 4) | b;
            if (a == b)
            {
                for (uint32_t f = 0; f < frames; ++f) fast_lut_set(f, idx, 0u);
                continue;
            }
            if (b == 15u)
            {
                unsigned net = phi[15] - phi[a];
                unsigned w_cnt, b_cnt;
                if (a < FAST_LIGHT_DST_FIRST)
                {
                    w_cnt = (white_end + net) / 2u;
                    b_cnt = w_cnt - net;
                }
                else
                {
                    /* Keep light-gray box exit (14->15) gentle while matching
                     * strong white lift across 12..14->15. */
                    unsigned base_b = (a < 14u) ? 8u : 6u;
                    b_cnt = (base_b * phi[15] + 9u) / 18u;
                    if (b_cnt > (white_end - net) / 2u) b_cnt = (white_end - net) / 2u;
                    w_cnt = b_cnt + net;
                }
                if (b_cnt + w_cnt > white_end) return false;
                uint32_t ws = white_end - w_cnt;
                uint32_t st = ws - b_cnt;
                for (uint32_t f = 0; f < frames; ++f)
                {
                    unsigned c = (f < st || f >= white_end) ? 0u : (f < ws ? 1u : 2u);
                    fast_lut_set(f, idx, c);
                }
            }
            else if (b >= FAST_LIGHT_DST_FIRST)
            {
                /* Light-gray callout boxes (12..14): direct B+W with zero leading W
                 * prevents W->B->W old-text revival while matching 15->b optical lift. */
                unsigned b_cnt = phi[a];
                unsigned w_cnt = phi[b];
                uint32_t tot = b_cnt + w_cnt;
                uint32_t max_end = (a == 15u) ? (frames - 1u) : white_end;
                if (tot > max_end) return false;
                uint32_t st, en;
                if (a == 15u)
                {
                    en = (tot == frames - 1u) ? (frames - 1u) : white_end;
                    st = en - tot;
                }
                else
                {
                    st = (tot + 1u <= white_end) ? 1u : 0u;
                    en = st + tot;
                }
                uint32_t ws = st + b_cnt;
                for (uint32_t f = 0; f < frames; ++f)
                {
                    unsigned c = (f < st || f >= en) ? 0u : (f < ws ? 1u : 2u);
                    fast_lut_set(f, idx, c);
                }
            }
            else
            {
                /* Dark/mid grays (0..11, text & illustrations): replay factory M5
                 * 15->b verbatim (full 16-gray sub-steps) and precede a<15->b with
                 * W->B rail reset so old text never leaves bright ghosts on art. */
                unsigned pre_w = (a == 15u) ? 0u : (phi[15] - phi[a]);
                unsigned len = pat_len[b];
                unsigned total = pre_w + len;
                unsigned cut = (total > white_end) ? ((total - white_end + 1u) / 2u) : 0u;
                if (cut > pre_w || cut + 4u > lead_b[b]) return false;
                unsigned pw = pre_w - cut;
                unsigned tail = len - cut;
                uint32_t st = white_end - (pw + tail);
                uint32_t ps = st + pw;
                for (uint32_t f = 0; f < frames; ++f)
                {
                    unsigned c = 0u;
                    if (f >= st && f < white_end)
                        c = (f < ps) ? 2u : (unsigned)fast_m5_pat[b][cut + (f - ps)];
                    fast_lut_set(f, idx, c);
                }
            }
        }
    }

    fast_frames = frames;
    fast_white_end = (uint8_t)white_end;
    fast_erase0_net = (uint8_t)phi[15];
    update_fast_erase_bw();
    return true;
}

static void apply_erase(uint32_t *lut, uint32_t frame, unsigned end, const erase_pulse_t *pulses)
{
    if (frame >= end) return;
    for (unsigned gray = 0; gray < 15; ++gray)
    {
        const erase_pulse_t *pulse = &pulses[gray];
        unsigned code = 0;
        if (frame >= pulse->start)
            code = frame < pulse->white_start ? 1u : 2u;
        lut[(gray << 4) | 15u] = code << 3;
    }
}

const uint8_t *epd_wave_gray_repaint_indices(void)
{
    return selected_mode == WAVE_MODE_PARTIAL && gray_repaint_ready &&
           repaint_cal_zone == temp_zone_index(wave_temp_c) ?
           gray_repaint : NULL;
}

static void text_lut_set(uint32_t frame, unsigned index, unsigned code)
{
    unsigned shift = (index & 3u) * 2u;
    uint8_t *packed = &text_luts[frame][index >> 2];
    *packed = (uint8_t)((*packed & ~(3u << shift)) | ((code & 3u) << shift));
}

static int prepare_text(void)
{
    uint32_t gray_frames, du_frames, f, i;
    unsigned white_count[16] = {0}, black_count = 0;
    uint8_t white_code = 0, black_code = 0;
    int white_done = 0, black_done = 0;

    if (text_frames) return 0;
    gray_frames = waveform_bin_reader_get_frames(wave_temp_c, WAVE_MODE_PARTIAL);
    if (gray_frames < TEXT_ERASE_FRAMES + 2 || gray_frames > TEXT_MAX_FRAMES)
        return -RT_ERROR;
    for (f = 0; f < gray_frames; ++f)
    {
        waveform_bin_reader_fill_lut(wave_raw_scratch, f);
        for (i = 0; i < 256; ++i)
        {
            unsigned old = i >> 4, next = i & 15;
            text_lut_set(f, i, old == next || next == 0 || next == 15
                              ? 0 : ((wave_raw_scratch[i] >> 3) & 3));
        }
    }

    du_frames = waveform_bin_reader_get_frames(wave_temp_c, (WAVE_TABLE_MODE_T)1);
    if (!du_frames || du_frames > gray_frames) return -RT_ERROR;
    for (f = 0; f < du_frames; ++f)
    {
        uint8_t white, black;
        waveform_bin_reader_fill_lut(wave_raw_scratch, f);
        white = (wave_raw_scratch[0x0f] >> 3) & 3;
        black = (wave_raw_scratch[0xf0] >> 3) & 3;
        if (!f)
        {
            white_code = white; black_code = black;
            if (!white || !black || white == 3 || black == 3 || white == black)
                return -RT_ERROR;
        }
        /* The fitted pulse assumes a single leading DU pulse, then neutral. */
        if ((white && white_done) || (black && black_done)) return -RT_ERROR;
        if (!white) white_done = 1;
        if (!black) black_done = 1;
        if (black) ++black_count;
        for (i = 0; i < 16; ++i)
        {
            unsigned b = (wave_raw_scratch[i << 4] >> 3) & 3;
            unsigned w = (wave_raw_scratch[(i << 4) | 15] >> 3) & 3;
            if ((b && b != black_code) || (w && w != white_code)) return -RT_ERROR;
            if (i) text_lut_set(f, i << 4, b);
            if (w) ++white_count[i];
        }
    }
    if (white_count[0] != 18 || black_count != 18) return -RT_ERROR;
    /* Preserve the DU's relative erase duration for lighter old gray levels. */
    for (i = 0; i < 15; ++i)
    {
        unsigned count;
        if (!white_count[i] || white_count[i] > white_count[0]) return -RT_ERROR;
        count = (white_count[i] * TEXT_ERASE_FRAMES + white_count[0] / 2) / white_count[0];
        for (f = 0; f < count; ++f) text_lut_set(f, (i << 4) | 15, white_code);
    }
    text_frames = gray_frames;
    return 0;
}

static void refresh_polish_half(int temp_c);

void ref57_wave_init(void)
{
    text_frames = 0;
    selected_mode = 3;
    requested_temp_c = wave_temp_c = EPD_DEFAULT_TEMP_C;
    active_base_frames = active_rail_extra = 0;
    du_b_cfg = FAST_DU_B_DEFAULT;
    du_w_cfg = FAST_DU_W_DEFAULT;
    du_pre_cfg = FAST_DU_PRE_DEFAULT;
    a2_b_cfg = FAST_A2_B_DEFAULT;
    a2_w_cfg = FAST_A2_W_DEFAULT;
    a2_pre_cfg = FAST_A2_PRE_DEFAULT;
    active_fast_b = active_fast_w = active_fast_pre = active_fast_frames = 0;
    erase_white_end = fast_white_end = fast_erase0_net = 0;
    fast_frames = 0;
    erase_cal_zone = erase_cal_mode = repaint_cal_zone = fast_cal_zone = polish_cal_zone = -1;
    polish_half_cached = 18u;
    gl_fast_bw_preshake = true;
    epd_reader_night_stage(false);
    ready = waveform_bin_reader_init(CUSTOM_EPD_WAVE_TABLE_SIZE) == 0;
    fast_partial_ready = ready && waveform_bin_reader_get_frames(wave_temp_c, (WAVE_TABLE_MODE_T)EPD_WAVE_GL16_FAST);
    int z = temp_zone_index(wave_temp_c);
    if (ready) refresh_polish_half(wave_temp_c);
    gray_repaint_ready = ready && prepare_gray_repaint(wave_temp_c);
    if (ready) repaint_cal_zone = z;
    erase_ready = ready && prepare_balanced_erase(wave_temp_c, WAVE_MODE_PARTIAL);
    if (ready) { erase_cal_zone = z; erase_cal_mode = WAVE_MODE_PARTIAL; }
    fast_erase_ready = fast_partial_ready && prepare_fast_erase(wave_temp_c);
    if (fast_partial_ready) fast_cal_zone = z;
}

void ref57_wave_set_temperature(int temp_c)
{
    if (temp_c < -20) temp_c = -20;
    if (temp_c > 65) temp_c = 65;
    requested_temp_c = temp_c;
}

int ref57_wave_get_temperature(void) { return requested_temp_c; }

void ref57_wave_set_fast_profile(uint8_t du_b, uint8_t du_w, uint8_t du_pre,
                                 uint8_t a2_b, uint8_t a2_w, uint8_t a2_pre,
                                 bool bw_preshake)
{
    if (du_b >= FAST_DRIVE_MIN && du_b <= FAST_DRIVE_MAX) du_b_cfg = du_b;
    if (du_w >= FAST_DRIVE_MIN && du_w <= FAST_DRIVE_MAX) du_w_cfg = du_w;
    if (du_pre <= FAST_PRE_MAX) du_pre_cfg = du_pre;
    if (a2_b >= FAST_DRIVE_MIN && a2_b <= FAST_DRIVE_MAX) a2_b_cfg = a2_b;
    if (a2_w >= FAST_DRIVE_MIN && a2_w <= FAST_DRIVE_MAX) a2_w_cfg = a2_w;
    if (a2_pre <= FAST_PRE_MAX) a2_pre_cfg = a2_pre;
    gl_fast_bw_preshake = bw_preshake;
    if (fast_erase_ready) update_fast_erase_bw();
}

void ref57_wave_get_fast_profile(uint8_t *du_b, uint8_t *du_w, uint8_t *du_pre,
                                 uint8_t *a2_b, uint8_t *a2_w, uint8_t *a2_pre,
                                 bool *bw_preshake)
{
    if (du_b) *du_b = du_b_cfg;
    if (du_w) *du_w = du_w_cfg;
    if (du_pre) *du_pre = du_pre_cfg;
    if (a2_b) *a2_b = a2_b_cfg;
    if (a2_w) *a2_w = a2_w_cfg;
    if (a2_pre) *a2_pre = a2_pre_cfg;
    if (bw_preshake) *bw_preshake = gl_fast_bw_preshake;
}

void ref57_wave_set_fast_params(uint8_t du_fast_drive, uint8_t a2_ultra_drive,
                                bool bw_preshake)
{
    ref57_wave_set_fast_profile(du_fast_drive, du_fast_drive, 0u,
                                a2_ultra_drive, a2_ultra_drive, 0u, bw_preshake);
}

void ref57_wave_get_fast_params(uint8_t *du_fast_drive, uint8_t *a2_ultra_drive,
                                bool *bw_preshake)
{
    if (du_fast_drive) *du_fast_drive = du_w_cfg;
    if (a2_ultra_drive) *a2_ultra_drive = a2_w_cfg;
    if (bw_preshake) *bw_preshake = gl_fast_bw_preshake;
}

void ref57_wave_set_full_boost(uint8_t extra_w, uint8_t extra_b)
{
    if (extra_w > 24u) extra_w = 24u;
    if (extra_b > 24u) extra_b = 24u;
    full_extra_w = extra_w;
    full_extra_b = extra_b;
}

void ref57_wave_get_full_boost(uint8_t *extra_w, uint8_t *extra_b)
{
    if (extra_w) *extra_w = full_extra_w;
    if (extra_b) *extra_b = full_extra_b;
}

void ref57_wave_set_full_lel(uint8_t lel)
{
    if (lel < EPD_WAVE_LEL_FAST) lel = EPD_WAVE_LEL_FAST;
    full_lel = lel;
}

uint8_t ref57_wave_get_full_lel(void)
{
    return full_lel;
}

uint8_t ref57_wave_frame_lel(uint32_t frame_num)
{
    if (full_lel <= EPD_WAVE_LEL_FAST) return EPD_WAVE_LEL_FAST;
    if (selected_mode == 3)
    {
        uint32_t total = active_base_frames + full_extra_b + full_extra_w;
        return (active_base_frames >= 4u && frame_num + 2u < total) ? full_lel : EPD_WAVE_LEL_FAST;
    }
    if (selected_mode == 0 && active_base_frames >= 4u && active_rail_extra > 0u)
    {
        /* Keep all 14 intermediate gray levels on the factory-calibrated 85.38 Hz
         * body while running leading/trailing pure B/W rail saturation phases at
         * full_lel (55 Hz) for maximum whiteness and jet-black contrast at 0 DC. */
        uint32_t lead = (uint32_t)active_rail_extra + (uint32_t)full_extra_b;
        uint32_t body_end = active_base_frames - 2u;
        uint32_t tail_end = lead + body_end + (uint32_t)active_rail_extra + (uint32_t)full_extra_w;
        if (frame_num < lead) return full_lel;
        if (frame_num >= lead + body_end && frame_num < tail_end) return full_lel;
    }
    return EPD_WAVE_LEL_FAST;
}

/* Phase trimming and physical output must agree on same-color drive. */
static inline bool night_topup_enabled(void)
{
    return active_reader_night && fast_erase_ready && fast_erase0_net >= NIGHT_TOPUP_PHASES &&
           fast_white_end >= fast_erase0_net && fast_white_end < fast_frames;
}

bool ref57_wave_mode_partial_diag_zero(int mode)
{
    /* Unchanged black and white can be active outside dirty spans. */
    if (mode == EPD_WAVE_GL16_FAST && night_topup_enabled()) return false;
    return mode == 1 || mode == WAVE_MODE_PARTIAL || mode == EPD_WAVE_GL16_FAST ||
           mode == EPD_WAVE_TEXT || mode == EPD_WAVE_DU_FAST || mode == EPD_WAVE_A2_ULTRA;
}

static void refresh_polish_half(int temp_c)
{
    uint32_t fr = waveform_bin_reader_get_frames(temp_c, (WAVE_TABLE_MODE_T)0);
    unsigned nb = 0u, nw = 0u;
    for (uint32_t f = 0; f < fr; ++f)
    {
        waveform_bin_reader_fill_lut(wave_raw_scratch, f);
        unsigned code = (wave_raw_scratch[0xffu] >> 3) & 3u;
        if (code == 1u) ++nb;
        else if (code == 2u) ++nw;
    }
    unsigned half = nb < nw ? nb : nw;
    if (half < 6u) half = 18u;
    if (half > 72u) half = 72u;
    polish_half_cached = (uint8_t)half;
    polish_cal_zone = temp_zone_index(temp_c);
}

uint8_t ref57_wave_polish_half_phases(void)
{
    /* A diagnostic read must never replace the BIN under an active scan. */
    return polish_half_cached;
}

static int prepare_scan(int mode)
{
    selected_mode = -1;
    active_fast_b = active_fast_w = active_fast_pre = active_fast_frames = 0;
    active_rail_extra = 0u;
    active_base_frames = 0u;
    if (!ready) return -RT_ERROR;
    int z = temp_zone_index(wave_temp_c);
    if (polish_cal_zone != z) refresh_polish_half(wave_temp_c);
    if (mode == EPD_WAVE_DU_FAST || mode == EPD_WAVE_A2_ULTRA)
    {
        bool is_a2 = mode == EPD_WAVE_A2_ULTRA;
        uint8_t sb = scale_fast_drive(is_a2 ? a2_b_cfg : du_b_cfg, wave_temp_c);
        uint8_t sw = scale_fast_drive(is_a2 ? a2_w_cfg : du_w_cfg, wave_temp_c);
        uint8_t sp = is_a2 ? a2_pre_cfg : du_pre_cfg;
        if (sb && sw)
        {
            /* Maintain strict zero-DC (sb + sp == sw) across all temperature zones
             * whenever bipolar pre-shake is enabled. */
            if (sp > 0u && sw > sb)
            {
                unsigned need = (unsigned)(sw - sb);
                if (need > FAST_PRE_MAX)
                {
                    sp = FAST_PRE_MAX;
                    sw = (uint8_t)(sb + sp);
                }
                else sp = (uint8_t)need;
            }
            else if (wave_temp_c >= 36 && sp > 1u) --sp;
            uint8_t total_drive = (uint8_t)(sp + sw);
            if (sb > total_drive) total_drive = sb;
            selected_mode = mode;
            active_fast_b = sb;
            active_fast_w = sw;
            active_fast_pre = sp;
            active_fast_frames = (uint8_t)(total_drive + 1u);
            return 0;
        }
        /* Below 10 C fall back to the temperature-compensated vendor DU table. */
        mode = 1;
    }
    if (mode == EPD_WAVE_GL16_FAST && !fast_partial_ready) mode = WAVE_MODE_PARTIAL;
    if (mode != 0 && mode != 1 && mode != 3 &&
        mode != EPD_WAVE_GL16_FAST && mode != WAVE_MODE_PARTIAL && mode != EPD_WAVE_TEXT)
        return -RT_EINVAL;
    selected_mode = mode;
    if (mode == WAVE_MODE_PARTIAL || mode == WAVE_MODE_FULL)
    {
        if (erase_cal_zone != z || erase_cal_mode != mode)
        {
            erase_ready = prepare_balanced_erase(wave_temp_c, mode);
            erase_cal_zone = z;
            erase_cal_mode = mode;
        }
        if (mode == WAVE_MODE_PARTIAL && repaint_cal_zone != z)
        {
            gray_repaint_ready = prepare_gray_repaint(wave_temp_c);
            repaint_cal_zone = z;
        }
    }
    else if (mode == EPD_WAVE_GL16_FAST && fast_cal_zone != z)
    {
        fast_erase_ready = prepare_fast_erase(wave_temp_c);
        fast_cal_zone = z;
    }
    if (mode == EPD_WAVE_TEXT) return prepare_text();
    /* Calibration may load other modes. Select the actual table last and
     * keep its length stable until the next scan is prepared. */
    active_base_frames = waveform_bin_reader_get_frames(wave_temp_c, (WAVE_TABLE_MODE_T)mode);
    if (!active_base_frames) return -RT_ERROR;
    if (mode == WAVE_MODE_FULL && full_lel > EPD_WAVE_LEL_FAST && active_base_frames >= 4u)
    {
        uint32_t t_fast = 388u + EPD_WAVE_LEL_FAST;
        uint32_t t_slow = 388u + (uint32_t)full_lel;
        uint32_t extra = ((uint32_t)polish_half_cached * (t_slow - t_fast) + t_slow - 1u) / t_slow;
        if (extra > 12u) extra = 12u;
        active_rail_extra = (uint8_t)extra;
    }
    return 0;
}

int ref57_wave_prepare_mode(int mode)
{
    int requested = requested_temp_c;
    if (temp_zone_index(requested) != temp_zone_index(wave_temp_c))
        text_frames = 0;
    wave_temp_c = requested;
    return prepare_scan(mode);
}

int epd_wave_continue_frame(int mode)
{
    if (prepare_scan(mode)) return -RT_ERROR;
    uint32_t frames = ref57_wave_get_frames();
    return frames ? (int)frames : -RT_ERROR;
}

int ref57_wave_get_selected_mode(void) { return selected_mode; }

uint32_t ref57_wave_get_frames(void)
{
    if (!ready || selected_mode < 0) return 0;
    if (selected_mode == EPD_WAVE_DU_FAST || selected_mode == EPD_WAVE_A2_ULTRA)
        return active_fast_frames;
    if (selected_mode == EPD_WAVE_TEXT) return text_frames;
    if (!active_base_frames) return 0;
    if (selected_mode == EPD_WAVE_GL16_FAST && fast_erase_ready &&
        fast_cal_zone == temp_zone_index(wave_temp_c) && fast_frames)
        return fast_frames;
    uint32_t base = active_base_frames;
    if (base >= 4u && selected_mode == 0)
        return base + 2u * (uint32_t)active_rail_extra + (uint32_t)full_extra_b + (uint32_t)full_extra_w;
    if (base >= 4u && selected_mode == 3)
        return base + (uint32_t)full_extra_b + (uint32_t)full_extra_w;
    return base;
}

WAVE_HOT void ref57_wave_fill_lut(uint32_t *lut, uint32_t frame_num)
{
    unsigned i;
    if (frame_num >= ref57_wave_get_frames())
    {
        for (i = 0; i < 256u; ++i) lut[i] = 0xff000000u;
        return;
    }
    if (selected_mode == EPD_WAVE_DU_FAST || selected_mode == EPD_WAVE_A2_ULTRA)
    {
        unsigned drive_b = active_fast_b;
        unsigned drive_w = active_fast_w;
        unsigned pre = active_fast_pre;
        if (!active_fast_frames || frame_num + 1u >= active_fast_frames)
        {
            for (i = 0; i < 256u; ++i) lut[i] = 0xff000000u;
            return;
        }
        for (i = 0; i < 256u; ++i)
        {
            unsigned old = i >> 4, next = i & 15u;
            uint32_t code = 0u;
            if (old != next)
            {
                if (next < 8u)
                {
                    unsigned dur = (old * drive_b + 7u) / 15u;
                    if (!dur) dur = 1u;
                    if (frame_num < dur) code = 1u;
                }
                else
                {
                    unsigned w_dur = ((15u - old) * drive_w + 7u) / 15u;
                    if (!w_dur) w_dur = 1u;
                    if (pre && old < 4u)
                    {
                        if (frame_num < pre) code = 1u;
                        else if (frame_num < pre + w_dur) code = 2u;
                    }
                    else if (frame_num < w_dur)
                        code = 2u;
                }
            }
            lut[i] = 0xff000000u | code;
        }
        return;
    }
    if (selected_mode == EPD_WAVE_TEXT)
    {
        const uint8_t *codes = text_luts[frame_num];
        for (i = 0; i < 256; i += 4)
        {
            unsigned packed = *codes++;
            lut[i]     = 0xff000000u | (packed & 3u);
            lut[i + 1] = 0xff000000u | ((packed >> 2) & 3u);
            lut[i + 2] = 0xff000000u | ((packed >> 4) & 3u);
            lut[i + 3] = 0xff000000u | ((packed >> 6) & 3u);
        }
        return;
    }
    if ((selected_mode == 0 || selected_mode == 3) && active_base_frames >= 4u &&
        (active_rail_extra || full_extra_w || full_extra_b))
    {
        uint32_t rail = (selected_mode == 0) ? (uint32_t)active_rail_extra : 0u;
        uint32_t lead = rail + (uint32_t)full_extra_b;
        uint32_t tail = rail + (uint32_t)full_extra_w;
        uint32_t body_end = active_base_frames - 2u;
        if (frame_num < lead)
        {
            if (frame_num < rail)
            {
                for (i = 0; i < 256u; ++i)
                {
                    unsigned dst = i & 15u;
                    lut[i] = dst == 15u ? 0xff000001u : (dst == 0u ? 0xff000002u : 0xff000000u);
                }
            }
            else
            {
                uint32_t fill = (selected_mode == 3) ? 0xff000001u : 0xff000000u;
                for (i = 0; i < 256u; ++i) lut[i] = fill;
                if (selected_mode == 0) lut[0xffu] = 0xff000001u;
            }
            return;
        }
        if (frame_num >= lead + body_end)
        {
            uint32_t t = frame_num - (lead + body_end);
            if (t < rail)
            {
                for (i = 0; i < 256u; ++i)
                {
                    unsigned dst = i & 15u;
                    lut[i] = dst == 15u ? 0xff000002u : (dst == 0u ? 0xff000001u : 0xff000000u);
                }
            }
            else if (t < tail)
            {
                if (selected_mode == 3)
                {
                    for (i = 0; i < 256u; ++i) lut[i] = 0xff000002u;
                }
                else
                {
                    for (i = 0; i < 256u; ++i)
                        lut[i] = ((i & 15u) == 15u) ? 0xff000002u : 0xff000000u;
                }
            }
            else
            {
                for (i = 0; i < 256u; ++i) lut[i] = 0xff000000u;
            }
            return;
        }
        frame_num -= lead;
    }
    int z = temp_zone_index(wave_temp_c);
    if (selected_mode == EPD_WAVE_GL16_FAST && fast_erase_ready &&
        fast_cal_zone == z && frame_num < fast_frames)
    {
        const uint8_t *codes = fast_luts[frame_num];
        for (i = 0; i < 256u; i += 4u)
        {
            unsigned packed = *codes++;
            lut[i]     = 0xff000000u | (packed & 3u);
            lut[i + 1] = 0xff000000u | ((packed >> 2) & 3u);
            lut[i + 2] = 0xff000000u | ((packed >> 4) & 3u);
            lut[i + 3] = 0xff000000u | ((packed >> 6) & 3u);
        }
        /* Use the calibrated white-to-black train as the common window.
         * Cold vendor tables already have synchronous endpoints. */
        if (active_reader_night)
        {
            unsigned left = frame_num < fast_white_end ? fast_white_end - frame_num : 0u;
            lut[0x0f] = left && left <= fast_erase0_net ? 0xff000002u : 0xff000000u;
            /* Recipe 27 reinforces only equal rails during the final three
             * active phases. Leave the discharge tail and all grays intact. */
            if (left && left <= NIGHT_TOPUP_PHASES && night_topup_enabled())
            {
                lut[0x00] = 0xff000001u;
                lut[0xff] = 0xff000002u;
            }
        }
        return;
    }
    waveform_bin_reader_fill_lut(lut, frame_num);
    const uint8_t *indices = epd_wave_gray_repaint_indices();
    if (indices)
    {
        for (unsigned gray = 0; gray < 15; ++gray)
            lut[gray_repaint_slot[gray]] = lut[gray * 17u];
    }
    if ((selected_mode == WAVE_MODE_PARTIAL || selected_mode == WAVE_MODE_FULL) &&
        erase_ready && erase_cal_zone == z && erase_cal_mode == selected_mode)
        apply_erase(lut, frame_num, erase_white_end, erase);
    /* Keep unchanged pixels steady during a partial scan of the whole panel. */
    bool partial = selected_mode == 1 || selected_mode == WAVE_MODE_PARTIAL ||
                   selected_mode == EPD_WAVE_GL16_FAST;
    for (i = 0; i < 256; ++i)
    {
        /* Vendor bits 4:3 -> EPD_8BIT/F2_SWAP bits 1:0. */
        lut[i] = (lut[i] >> 3) | 0xff000000u;
        if (partial && (i >> 4) == (i & 15)) lut[i] = 0xff000000u;
    }
}
