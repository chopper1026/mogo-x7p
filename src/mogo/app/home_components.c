/*
 * SPDX-FileCopyrightText: 2026 mindreset
 * SPDX-FileCopyrightText: 2026 chopper1026
 * SPDX-License-Identifier: Apache-2.0
 *
 * Pure E4P grid model and portable B1 serialization.
 */
#include "home_components.h"

#include <stdlib.h>
#include <string.h>

// 隐藏题头的独立编码段：5×5 个槽位组合，再加一组最近模式；显示时沿用原来的字节。
// Hidden headers use two banks of 5x5 slot pairs; visible headers retain their original bytes.
enum { HIDDEN_BASE = 0x40, WIDGET_TYPES = 5, MODE_BANK = WIDGET_TYPES * WIDGET_TYPES };
_Static_assert(WIDGET_TYPES == APP_HOME_WIDGET_MINI_LIBRARY + 1 && HIDDEN_BASE + 2 * MODE_BANK <= 0x80,
               "Home layout encoding");


static const char k_geom_alphabet[] = "0123456789ABCDEFGHIJKLMNOPQRSTUV";

static bool is_real_widget(app_home_widget_t widget) {
    return widget == APP_HOME_WIDGET_READING ||
           widget == APP_HOME_WIDGET_WEATHER ||
           widget == APP_HOME_WIDGET_JOURNAL ||
           widget == APP_HOME_WIDGET_MINI_LIBRARY;
}

static uint8_t rect_mask(unsigned col, unsigned row, unsigned w, unsigned h) {
    uint8_t mask = 0;
    for (unsigned r = row; r < row + h; ++r) {
        for (unsigned c = col; c < col + w; ++c) {
            mask |= (uint8_t)(1u << (r * APP_HOME_GRID_COLS + c));
        }
    }
    return mask;
}


static void grid_from_pair(app_home_widget_t top, app_home_widget_t bottom, app_home_grid_t *out) {
    memset(out, 0, sizeof(*out));
    if (is_real_widget(top)) {
        out->items[out->count++] = (app_home_grid_item_t){top, 0, 0, 2, 2};
    }
    if (is_real_widget(bottom) && bottom != top) {
        out->items[out->count++] = (app_home_grid_item_t){bottom, 0, 2, 2, 2};
    }
}

bool app_home_components_value_valid(uint8_t value) {
    unsigned top, bottom;
    if (value & 0x80u) {
        top = value & 7u;
        bottom = (value >> 3) & 7u;
        if (top > APP_HOME_WIDGET_MINI_LIBRARY || bottom > APP_HOME_WIDGET_MINI_LIBRARY ||
            (!(value & 0x40u) && top != APP_HOME_WIDGET_MINI_LIBRARY && bottom != APP_HOME_WIDGET_MINI_LIBRARY))
            return false;
    } else if (value >= HIDDEN_BASE) {
        unsigned index = value - HIDDEN_BASE;
        if (index >= 2 * MODE_BANK) return false;
        top = index % WIDGET_TYPES;
        bottom = (index % MODE_BANK) / WIDGET_TYPES;
    } else {
        if ((value & 0xf0u) != 0x10u) return false;
        top = value & 3u;
        bottom = (value >> 2) & 3u;
    }
    return top != bottom || top == APP_HOME_WIDGET_EMPTY;
}

static void decode_legacy_value(uint8_t value, app_home_widget_t *top, app_home_widget_t *bottom,
                                bool *recent, bool *hidden) {
    bool is_hidden = value >= HIDDEN_BASE && value < 0x80u;
    if (hidden) *hidden = is_hidden;
    if (is_hidden) {
        unsigned index = value - HIDDEN_BASE;
        if (top) *top = (app_home_widget_t)(index % WIDGET_TYPES);
        if (bottom) *bottom = (app_home_widget_t)((index % MODE_BANK) / WIDGET_TYPES);
        if (recent) *recent = index >= MODE_BANK;
    } else {
        if (top) *top = (app_home_widget_t)(value & ((value & 0x80u) ? 7u : 3u));
        if (bottom) *bottom = (app_home_widget_t)((value >> ((value & 0x80u) ? 3 : 2)) & ((value & 0x80u) ? 7u : 3u));
        if (recent) *recent = (value & 0xc0u) == 0xc0u;
    }
}

bool app_home_grid_valid(const app_home_grid_t *grid) {
    if (!grid || grid->count > APP_HOME_GRID_MAX_ITEMS) return false;
    uint8_t occupied = 0;
    uint32_t seen_widgets = 0;
    for (unsigned i = 0; i < grid->count; ++i) {
        const app_home_grid_item_t *it = &grid->items[i];
        if (!is_real_widget(it->widget)) return false;
        if (it->w < 1u || it->w > APP_HOME_GRID_COLS || it->h < 1u || it->h > 2u) return false;
        if (it->col >= APP_HOME_GRID_COLS || it->row >= APP_HOME_GRID_ROWS) return false;
        if ((unsigned)it->col + it->w > APP_HOME_GRID_COLS ||
            (unsigned)it->row + it->h > APP_HOME_GRID_ROWS) return false;
        uint32_t wbit = 1u << (unsigned)it->widget;
        if (seen_widgets & wbit) return false;
        seen_widgets |= wbit;
        uint8_t mask = rect_mask(it->col, it->row, it->w, it->h);
        if (occupied & mask) return false;
        occupied |= mask;
    }
    return true;
}

void app_home_grid_preset(app_home_preset_t preset, app_home_grid_t *out) {
    if (!out) return;
    memset(out, 0, sizeof(*out));
    switch (preset) {
    case APP_HOME_PRESET_STAGGERED:
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_READING, 0, 0, 2, 2};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_WEATHER, 0, 2, 1, 2};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_JOURNAL, 1, 2, 1, 1};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_MINI_LIBRARY, 1, 3, 1, 1};
        break;
    case APP_HOME_PRESET_DUAL_COL:
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_READING, 0, 0, 1, 2};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_MINI_LIBRARY, 1, 0, 1, 2};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_WEATHER, 0, 2, 2, 1};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_JOURNAL, 0, 3, 2, 1};
        break;
    case APP_HOME_PRESET_CLASSIC:
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_READING, 0, 0, 2, 2};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_WEATHER, 0, 2, 2, 2};
        break;
    case APP_HOME_PRESET_ALL_IN_ONE:
    default:
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_READING, 0, 0, 2, 2};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_WEATHER, 0, 2, 2, 1};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_JOURNAL, 0, 3, 1, 1};
        out->items[out->count++] = (app_home_grid_item_t){APP_HOME_WIDGET_MINI_LIBRARY, 1, 3, 1, 1};
        break;
    }
}

static char encode_widget_char(app_home_widget_t w) {
    unsigned v = (unsigned)w;
    if (v < 10u) return (char)('0' + v);
    if (v < 36u) return (char)('a' + (v - 10u));
    return '?';
}

static int decode_widget_char(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'z') return 10 + (c - 'a');
    return -1;
}

static int decode_geom_char(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'A' && c <= 'V') return 10 + (c - 'A');
    return -1;
}

bool app_home_grid_encode(const app_home_grid_t *grid, char out[APP_HOME_GRID_STR_CAP]) {
    if (!out || !app_home_grid_valid(grid)) return false;
    memset(out, 0, APP_HOME_GRID_STR_CAP);
    out[0] = 'B';
    out[1] = '1';
    for (unsigned i = 0; i < grid->count; ++i) {
        const app_home_grid_item_t *it = &grid->items[i];
        unsigned geom = (unsigned)(it->col & 1u) |
                        ((unsigned)(it->row & 3u) << 1) |
                        ((unsigned)((it->w - 1u) & 1u) << 3) |
                        ((unsigned)((it->h - 1u) & 1u) << 4);
        out[2u + i * 2u] = encode_widget_char(it->widget);
        out[3u + i * 2u] = k_geom_alphabet[geom & 31u];
    }
    return true;
}

bool app_home_grid_decode(const char *encoded, app_home_grid_t *out) {
    if (!encoded || !out) return false;
    size_t len = strnlen(encoded, APP_HOME_GRID_STR_CAP);
    if (len < 2u || len >= APP_HOME_GRID_STR_CAP || (len & 1u) != 0u) return false;
    if (encoded[0] != 'B' || encoded[1] != '1') return false;
    unsigned count = (unsigned)((len - 2u) / 2u);
    if (count > APP_HOME_GRID_MAX_ITEMS) return false;
    app_home_grid_t candidate = {0};
    candidate.count = (uint8_t)count;
    for (unsigned i = 0; i < count; ++i) {
        int w = decode_widget_char(encoded[2u + i * 2u]);
        int g = decode_geom_char(encoded[3u + i * 2u]);
        if (w < 0 || g < 0) return false;
        candidate.items[i] = (app_home_grid_item_t){
            .widget = (app_home_widget_t)w,
            .col = (uint8_t)(g & 1),
            .row = (uint8_t)((g >> 1) & 3),
            .w = (uint8_t)(((g >> 3) & 1) + 1),
            .h = (uint8_t)(((g >> 4) & 1) + 1),
        };
    }
    if (!app_home_grid_valid(&candidate)) return false;
    *out = candidate;
    return true;
}

bool app_home_grid_from_legacy_value(uint8_t legacy_regions, app_home_grid_t *out) {
    if (!out || !app_home_components_value_valid(legacy_regions)) return false;
    app_home_widget_t top = APP_HOME_WIDGET_EMPTY, bottom = APP_HOME_WIDGET_EMPTY;
    decode_legacy_value(legacy_regions, &top, &bottom, NULL, NULL);
    grid_from_pair(top, bottom, out);
    return app_home_grid_valid(out);
}

int app_home_grid_find_widget(const app_home_grid_t *grid, app_home_widget_t widget) {
    if (!grid || !is_real_widget(widget)) return -1;
    for (unsigned i = 0; i < grid->count && i < APP_HOME_GRID_MAX_ITEMS; ++i) {
        if (grid->items[i].widget == widget) return (int)i;
    }
    return -1;
}

int app_home_grid_item_at_cell(const app_home_grid_t *grid, unsigned col, unsigned row) {
    if (!grid || col >= APP_HOME_GRID_COLS || row >= APP_HOME_GRID_ROWS) return -1;
    for (unsigned i = 0; i < grid->count && i < APP_HOME_GRID_MAX_ITEMS; ++i) {
        const app_home_grid_item_t *it = &grid->items[i];
        if (col >= it->col && col < (unsigned)it->col + it->w &&
            row >= it->row && row < (unsigned)it->row + it->h) {
            return (int)i;
        }
    }
    return -1;
}

uint8_t app_home_grid_mask_except(const app_home_grid_t *grid, int ignore_index) {
    if (!grid) return 0;
    uint8_t mask = 0;
    for (unsigned i = 0; i < grid->count && i < APP_HOME_GRID_MAX_ITEMS; ++i) {
        if ((int)i == ignore_index) continue;
        const app_home_grid_item_t *it = &grid->items[i];
        if ((unsigned)it->col + it->w <= APP_HOME_GRID_COLS &&
            (unsigned)it->row + it->h <= APP_HOME_GRID_ROWS) {
            mask |= rect_mask(it->col, it->row, it->w, it->h);
        }
    }
    return mask;
}

bool app_home_grid_can_place(const app_home_grid_t *grid, int ignore_index,
                             unsigned col, unsigned row, unsigned w, unsigned h) {
    if (!grid || w < 1u || w > APP_HOME_GRID_COLS || h < 1u || h > 2u) return false;
    if (col > APP_HOME_GRID_COLS - w || row > APP_HOME_GRID_ROWS - h) return false;
    uint8_t others = app_home_grid_mask_except(grid, ignore_index);
    return (others & rect_mask(col, row, w, h)) == 0u;
}

bool app_home_grid_plan_resize(const app_home_grid_t *grid, unsigned index,
                               unsigned new_w, unsigned new_h, app_home_grid_t *out) {
    if (!app_home_grid_valid(grid) || index >= grid->count) return false;
    if (new_w < 1u || new_w > APP_HOME_GRID_COLS || new_h < 1u || new_h > 2u) return false;
    const app_home_grid_item_t cur = grid->items[index];
    if (cur.w == new_w && cur.h == new_h) {
        if (out) *out = *grid;
        return true;
    }

    // 先试原位，再试贴边夹紧位，最后在覆盖原区域范围内按曼哈顿距离择优微移。
    // Try original anchor, then edge-clamped anchor, then nearest overlapping nudge without moving neighbors.
    const uint8_t old_mask = rect_mask(cur.col, cur.row, cur.w, cur.h);
    unsigned clamp_c = cur.col + new_w <= APP_HOME_GRID_COLS ? cur.col : APP_HOME_GRID_COLS - new_w;
    unsigned clamp_r = cur.row + new_h <= APP_HOME_GRID_ROWS ? cur.row : APP_HOME_GRID_ROWS - new_h;

    int best_c = -1, best_r = -1, best_score = 9999;
    const unsigned pref_c[2] = {cur.col, clamp_c};
    const unsigned pref_r[2] = {cur.row, clamp_r};
    for (unsigned p = 0; p < 2u; ++p) {
        if (app_home_grid_can_place(grid, (int)index, pref_c[p], pref_r[p], new_w, new_h)) {
            best_c = (int)pref_c[p];
            best_r = (int)pref_r[p];
            break;
        }
    }
    if (best_c < 0) {
        for (unsigned r = 0; r + new_h <= APP_HOME_GRID_ROWS; ++r) {
            for (unsigned c = 0; c + new_w <= APP_HOME_GRID_COLS; ++c) {
                if ((rect_mask(c, r, new_w, new_h) & old_mask) == 0u) continue;
                if (!app_home_grid_can_place(grid, (int)index, c, r, new_w, new_h)) continue;
                int dist = abs((int)c - (int)cur.col) + abs((int)r - (int)cur.row);
                if (dist < best_score) {
                    best_score = dist;
                    best_c = (int)c;
                    best_r = (int)r;
                }
            }
        }
    }
    if (best_c < 0) return false;
    if (out) {
        *out = *grid;
        out->items[index].col = (uint8_t)best_c;
        out->items[index].row = (uint8_t)best_r;
        out->items[index].w = (uint8_t)new_w;
        out->items[index].h = (uint8_t)new_h;
    }
    return true;
}

bool app_home_grid_plan_move(const app_home_grid_t *grid, unsigned index,
                             unsigned target_col, unsigned target_row, app_home_grid_t *out) {
    if (!app_home_grid_valid(grid) || index >= grid->count) return false;
    if (target_col >= APP_HOME_GRID_COLS || target_row >= APP_HOME_GRID_ROWS) return false;
    const app_home_grid_item_t cur = grid->items[index];

    int hit = app_home_grid_item_at_cell(grid, target_col, target_row);
    if (hit >= 0 && (unsigned)hit != index) {
        const app_home_grid_item_t other = grid->items[hit];
        if (other.w == cur.w && other.h == cur.h) {
            if (out) {
                *out = *grid;
                out->items[index].col = other.col;
                out->items[index].row = other.row;
                out->items[hit].col = cur.col;
                out->items[hit].row = cur.row;
            }
            return true;
        }
        return false;
    }

    // 目标为空位或落在自身边缘上：优先以夹紧锚点覆盖 (target_col, target_row)，再尝试其他覆盖该格的合法锚点。
    // Target cell is empty or self: try clamped anchor covering (target_col, target_row), then other covering anchors.
    const uint8_t target_bit = (uint8_t)(1u << (target_row * APP_HOME_GRID_COLS + target_col));
    unsigned clamp_c = target_col + cur.w <= APP_HOME_GRID_COLS ? target_col : APP_HOME_GRID_COLS - cur.w;
    unsigned clamp_r = target_row + cur.h <= APP_HOME_GRID_ROWS ? target_row : APP_HOME_GRID_ROWS - cur.h;

    if ((clamp_c != cur.col || clamp_r != cur.row) &&
        (rect_mask(clamp_c, clamp_r, cur.w, cur.h) & target_bit) &&
        app_home_grid_can_place(grid, (int)index, clamp_c, clamp_r, cur.w, cur.h)) {
        if (out) {
            *out = *grid;
            out->items[index].col = (uint8_t)clamp_c;
            out->items[index].row = (uint8_t)clamp_r;
        }
        return true;
    }
    for (unsigned r = 0; r + cur.h <= APP_HOME_GRID_ROWS; ++r) {
        for (unsigned c = 0; c + cur.w <= APP_HOME_GRID_COLS; ++c) {
            if (c == cur.col && r == cur.row) continue;
            if ((rect_mask(c, r, cur.w, cur.h) & target_bit) == 0u) continue;
            if (!app_home_grid_can_place(grid, (int)index, c, r, cur.w, cur.h)) continue;
            if (out) {
                *out = *grid;
                out->items[index].col = (uint8_t)c;
                out->items[index].row = (uint8_t)r;
            }
            return true;
        }
    }
    return false;
}

bool app_home_grid_plan_add(const app_home_grid_t *grid, app_home_widget_t widget,
                            unsigned col, unsigned row, unsigned w, unsigned h, app_home_grid_t *out) {
    if (!app_home_grid_valid(grid) || !is_real_widget(widget)) return false;
    if (grid->count >= APP_HOME_GRID_MAX_ITEMS || app_home_grid_find_widget(grid, widget) >= 0) return false;
    if (col >= APP_HOME_GRID_COLS || row >= APP_HOME_GRID_ROWS) return false;
    if (w < 1u || w > APP_HOME_GRID_COLS || h < 1u || h > 2u) return false;

    const uint8_t target_bit = (uint8_t)(1u << (row * APP_HOME_GRID_COLS + col));
    unsigned clamp_c = col + w <= APP_HOME_GRID_COLS ? col : APP_HOME_GRID_COLS - w;
    unsigned clamp_r = row + h <= APP_HOME_GRID_ROWS ? row : APP_HOME_GRID_ROWS - h;
    int chosen_c = -1, chosen_r = -1;
    if ((rect_mask(clamp_c, clamp_r, w, h) & target_bit) &&
        app_home_grid_can_place(grid, -1, clamp_c, clamp_r, w, h)) {
        chosen_c = (int)clamp_c;
        chosen_r = (int)clamp_r;
    } else {
        for (unsigned r = 0; r + h <= APP_HOME_GRID_ROWS && chosen_c < 0; ++r) {
            for (unsigned c = 0; c + w <= APP_HOME_GRID_COLS; ++c) {
                if ((rect_mask(c, r, w, h) & target_bit) == 0u) continue;
                if (app_home_grid_can_place(grid, -1, c, r, w, h)) {
                    chosen_c = (int)c;
                    chosen_r = (int)r;
                    break;
                }
            }
        }
    }
    if (chosen_c < 0) return false;
    if (out) {
        *out = *grid;
        out->items[out->count++] = (app_home_grid_item_t){
            widget, (uint8_t)chosen_c, (uint8_t)chosen_r, (uint8_t)w, (uint8_t)h};
    }
    return true;
}

bool app_home_grid_plan_remove(const app_home_grid_t *grid, unsigned index, app_home_grid_t *out) {
    if (!app_home_grid_valid(grid) || index >= grid->count) return false;
    if (out) {
        *out = *grid;
        for (unsigned i = index + 1u; i < out->count; ++i) {
            out->items[i - 1u] = out->items[i];
        }
        --out->count;
        memset(&out->items[out->count], 0, sizeof(out->items[0]));
    }
    return true;
}
