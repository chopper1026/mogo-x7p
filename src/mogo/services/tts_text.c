// 听书正文净化：阻断小米内联标签误触发，过滤图片占位符与精排装饰符号。
// TTS text sanitizer: block accidental MiMo inline tags and strip image placeholders or decorative symbols.
#include "tts_text.h"
#include <stdint.h>
#include <string.h>

static size_t decode_utf8(const char *s, size_t len, uint32_t *cp) {
    if (!len) return 0;
    const unsigned char *p = (const unsigned char *)s;
    if (p[0] < 0x80) { *cp = p[0]; return 1; }
    if (p[0] < 0xc2) return 0;
    if (p[0] < 0xe0) {
        if (len < 2 || (p[1] & 0xc0) != 0x80) return 0;
        *cp = ((uint32_t)(p[0] & 0x1f) << 6) | (p[1] & 0x3f);
        return 2;
    }
    if (p[0] < 0xf0) {
        if (len < 3 || (p[1] & 0xc0) != 0x80 || (p[2] & 0xc0) != 0x80) return 0;
        if ((p[0] == 0xe0 && p[1] < 0xa0) || (p[0] == 0xed && p[1] >= 0xa0)) return 0;
        *cp = ((uint32_t)(p[0] & 0x0f) << 12) | ((uint32_t)(p[1] & 0x3f) << 6) | (p[2] & 0x3f);
        return 3;
    }
    if (p[0] <= 0xf4) {
        if (len < 4 || (p[1] & 0xc0) != 0x80 || (p[2] & 0xc0) != 0x80 || (p[3] & 0xc0) != 0x80) return 0;
        if ((p[0] == 0xf0 && p[1] < 0x90) || (p[0] == 0xf4 && p[1] >= 0x90)) return 0;
        *cp = ((uint32_t)(p[0] & 0x07) << 18) | ((uint32_t)(p[1] & 0x3f) << 12) |
              ((uint32_t)(p[2] & 0x3f) << 6) | (p[3] & 0x3f);
        return 4;
    }
    return 0;
}

static bool is_ascii_digit(uint32_t cp) {
    return (cp >= '0' && cp <= '9') || (cp >= 0xff10 && cp <= 0xff19);
}

static bool is_numeric_neighbor(uint32_t cp) {
    return is_ascii_digit(cp) || cp == '%' || cp == 0xff05 || cp == '+' || cp == '-';
}

static bool is_speakable(uint32_t cp) {
    if ((cp >= '0' && cp <= '9') || (cp >= 'A' && cp <= 'Z') || (cp >= 'a' && cp <= 'z')) return true;
    if (cp >= 0x00c0 && cp <= 0x024f && cp != 0x00d7 && cp != 0x00f7) return true;
    if (cp >= 0x0370 && cp <= 0x04ff) return true;
    if (cp >= 0x2160 && cp <= 0x217f) return true; // 罗马数字 / Roman numerals
    if (cp >= 0x2460 && cp <= 0x2473) return true; // 带圈数字 / Circled numbers
    if (cp >= 0x3040 && cp <= 0x312f) return true; // 假名、注音 / Kana, Bopomofo
    if (cp >= 0x3400 && cp <= 0x4dbf) return true; // CJK Ext-A
    if (cp >= 0x4e00 && cp <= 0x9fff) return true; // CJK Unified
    if (cp >= 0xac00 && cp <= 0xd7af) return true; // Hangul
    if (cp >= 0xf900 && cp <= 0xfaff) return true; // CJK Compat
    if ((cp >= 0xff10 && cp <= 0xff19) || (cp >= 0xff21 && cp <= 0xff3a) || (cp >= 0xff41 && cp <= 0xff5a))
        return true;
    if (cp >= 0x20000 && cp <= 0x2ceaf) return true; // CJK Ext-B..E
    return false;
}

static bool is_invisible_or_placeholder(uint32_t cp) {
    if (cp < 0x20 && cp != '\n' && cp != '\r' && cp != '\t') return true;
    if (cp == 0x7f || cp == 0x00ad || cp == 0xfeff || cp == 0xfffc || cp == 0xfffd) return true;
    if (cp >= 0x200b && cp <= 0x200f) return true;
    if (cp >= 0x202a && cp <= 0x202f) return true;
    if (cp >= 0x2060 && cp <= 0x206f) return true;
    if (cp >= 0xe000 && cp <= 0xf8ff) return true; // 私用区图标字体 / Private-use icon glyphs
    return false;
}

static bool is_space_cp(uint32_t cp) {
    return cp == ' ' || cp == '\t' || cp == '\r' || cp == 0x00a0 || cp == 0x3000 ||
           (cp >= 0x2000 && cp <= 0x200a);
}

static bool is_block_redaction(uint32_t cp) {
    return cp >= 0x2580 && cp <= 0x259f; // █ ▓ ▒ ░ 等遮盖块 / Block redaction elements
}

static bool is_decorative_symbol(uint32_t cp) {
    if (cp >= 0x2500 && cp <= 0x257f) return true; // 制表框线 / Box drawing
    if (cp >= 0x25a0 && cp <= 0x25ff) return true; // 几何装饰 / Geometric shapes
    if (cp >= 0x2600 && cp <= 0x27bf) return true; // 杂项/星标符号 / Misc symbols & dingbats
    return cp == 0x203b || cp == 0x3013;           // ※ 〓
}

static bool is_ascii_sep_char(uint32_t cp) {
    return cp == '-' || cp == '=' || cp == '*' || cp == '~' || cp == '_' || cp == '#';
}

static bool is_pause_punct(uint32_t cp) {
    return cp == ',' || cp == '.' || cp == '!' || cp == '?' || cp == ':' || cp == ';' ||
           cp == 0x3001 || cp == 0x3002 || cp == 0xff0c || cp == 0xff01 || cp == 0xff1f ||
           cp == 0xff1a || cp == 0xff1b || cp == 0x2026 || cp == 0x2014;
}

// 匹配并跳过 <style ...>...</style> 整块（或单个开/闭标签），防止误触小米风格标签。
// Match and skip <style ...>...</style> blocks (or stray open/close tags) to block MiMo style tags.
static size_t match_style_tag(const char *s, size_t len) {
    if (len < 7 || s[0] != '<') return 0;
    size_t pos = 1;
    bool closing = false;
    if (s[pos] == '/') { closing = true; ++pos; }
    static const char tag[] = "style";
    if (pos + 5 > len) return 0;
    for (size_t i = 0; i < 5; ++i) {
        char c = s[pos + i];
        if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
        if (c != tag[i]) return 0;
    }
    pos += 5;
    if (pos >= len) return 0;
    if (s[pos] != '>' && s[pos] != ' ' && s[pos] != '\t' && s[pos] != '/') return 0;
    size_t limit = len < 48 ? len : 48;
    while (pos < limit && s[pos] != '>') ++pos;
    if (pos >= limit || s[pos] != '>') return 0;
    size_t end = pos + 1;
    if (closing) return end;
    // 若后方存在闭合 </style>，一并跳过其内部指令内容。
    // If a closing </style> follows within bounds, skip the enclosed directive too.
    size_t scan_limit = len < end + 128 ? len : end + 128;
    for (size_t p = end; p + 8 <= scan_limit; ++p) {
        if (s[p] != '<' || s[p + 1] != '/') continue;
        bool ok = true;
        for (size_t i = 0; i < 5; ++i) {
            char c = s[p + 2 + i];
            if (c >= 'A' && c <= 'Z') c = (char)(c - 'A' + 'a');
            if (c != tag[i]) { ok = false; break; }
        }
        if (ok && s[p + 7] == '>') return p + 8;
    }
    return end;
}

static bool append_bytes(char *dst, size_t dst_cap, size_t *out_len, const char *bytes, size_t n) {
    if (*out_len + n > dst_cap) return false;
    memcpy(dst + *out_len, bytes, n);
    *out_len += n;
    return true;
}

static bool emit_pause(char *dst, size_t dst_cap, size_t *out_len, bool ascii_ctx, uint32_t *last_cp) {
    if (ascii_ctx) {
        if (!append_bytes(dst, dst_cap, out_len, ", ", 2)) return false;
        *last_cp = ' ';
    } else {
        if (!append_bytes(dst, dst_cap, out_len, "，", 3)) return false;
        *last_cp = 0xff0c;
    }
    return true;
}

size_t tts_sanitize_phrase(const char *src, size_t src_len, char *dst, size_t dst_cap) {
    if (!src || !src_len || !dst || !dst_cap) return 0;
    size_t out_len = 0;
    size_t line_start = 0;
    bool line_has_speakable = false;
    bool line_has_cjk = false;
    bool pending_pause = false;
    bool pause_cjk = false;
    bool pending_space = false;
    uint32_t last_cp = 0;
    uint32_t last_speakable_cp = 0;
    uint32_t repeat_cp = 0;
    unsigned repeat_count = 0;

    size_t pos = 0;
    while (pos < src_len) {
        // 优先拦截 <style> / </style> 标签。/ Strip <style> / </style> tags first.
        if (src[pos] == '<') {
            size_t tag_len = match_style_tag(src + pos, src_len - pos);
            if (tag_len) {
                pos += tag_len;
                continue;
            }
        }

        uint32_t cp = 0;
        size_t n = decode_utf8(src + pos, src_len - pos, &cp);
        if (!n) {
            ++pos;
            continue;
        }

        // 换行：收尾当前行，丢弃不含可朗读字符的纯符号/纯图行。
        // Newline: finalize current line and drop lines that contain no speakable text.
        if (cp == '\n' || cp == 0x2028 || cp == 0x2029) {
            if (!line_has_speakable) {
                out_len = line_start;
            } else {
                while (out_len > line_start && dst[out_len - 1] == ' ') --out_len;
                if (out_len < dst_cap) dst[out_len++] = '\n';
                line_start = out_len;
            }
            line_has_speakable = false;
            line_has_cjk = false;
            pending_pause = false;
            pause_cjk = false;
            pending_space = false;
            last_cp = 0;
            last_speakable_cp = 0;
            repeat_cp = 0;
            repeat_count = 0;
            pos += n;
            continue;
        }

        if (is_invisible_or_placeholder(cp)) {
            pos += n;
            continue;
        }

        if (is_space_cp(cp)) {
            if (line_has_speakable && !pending_pause && last_cp != ' ' && !is_pause_punct(last_cp))
                pending_space = true;
            pos += n;
            continue;
        }

        // 遮盖块（如 ███）：直接跳过，在正文中间留短停顿。
        // Redaction blocks (e.g. ███): skip and leave a short pause between speakable spans.
        if (is_block_redaction(cp)) {
            if (line_has_speakable && !is_pause_punct(last_cp)) {
                pending_pause = true;
                pause_cjk = true;
            }
            pending_space = false;
            pos += n;
            continue;
        }

        // 框线与几何装饰符：剥离。/ Strip box-drawing and decorative symbols.
        if (is_decorative_symbol(cp)) {
            if (line_has_speakable && !pending_pause && !is_pause_punct(last_cp)) pending_space = true;
            pos += n;
            continue;
        }

        // 连续 3 个以上 ASCII 分隔符（--- / === / *** / ~~~ / ___ / ###）：跳过并留短停顿。
        // Runs of 3+ ASCII separator characters: skip and insert a pause if mid-line.
        if (is_ascii_sep_char(cp)) {
            size_t run_end = pos + n;
            unsigned run_n = 1;
            while (run_end < src_len && (unsigned char)src[run_end] == cp) {
                ++run_end;
                ++run_n;
            }
            if (run_n >= 3) {
                if (line_has_speakable && !is_pause_punct(last_cp)) pending_pause = true;
                pending_space = false;
                pos = run_end;
                continue;
            }
        }

        // 剥离会触发 MiMo 内联标签的方括号与圆括号，以及叠套六角/方头括号。
        // Strip brackets/parens that trigger MiMo inline tags and nested corner brackets.
        if (cp == '[' || cp == ']' || cp == '(' || cp == ')' || cp == 0xff08 || cp == 0xff09) {
            if (line_has_speakable && !is_pause_punct(last_cp)) {
                pending_pause = true;
                if (cp >= 0x80) pause_cjk = true;
            }
            pending_space = false;
            pos += n;
            continue;
        }
        if (cp == 0x3010 || cp == 0x3011 || cp == 0x3016 || cp == 0x3017 || cp == 0x3014 || cp == 0x3015) {
            // 【...】/〖...〗直接去壳保留连贯语流；仅在相邻】【之间留短停顿。
            // Unwrap lenticular/shell brackets cleanly; pause only between adjacent closing/opening pairs.
            if (cp == 0x3011 || cp == 0x3017 || cp == 0x3015) {
                uint32_t next_cp = 0;
                if (decode_utf8(src + pos + n, src_len - (pos + n), &next_cp) &&
                    (next_cp == 0x3010 || next_cp == 0x3016 || next_cp == 0x3014)) {
                    if (line_has_speakable && !is_pause_punct(last_cp)) {
                        pending_pause = true;
                        pause_cjk = true;
                    }
                }
            }
            pending_space = false;
            pos += n;
            continue;
        }

        // 箭头 →：数值区间转为「到」，词间转为短停顿。
        // Arrow →: speak as "到" between numbers/percentages, or pause between words.
        if (cp == 0x2192) {
            uint32_t next_cp = 0;
            bool next_num = decode_utf8(src + pos + n, src_len - (pos + n), &next_cp) &&
                            is_numeric_neighbor(next_cp);
            if (line_has_speakable && is_numeric_neighbor(last_cp) && next_num) {
                pending_pause = false;
                pause_cjk = false;
                pending_space = false;
                if (!append_bytes(dst, dst_cap, &out_len, "到", 3)) break;
                last_cp = 0x5230;
                last_speakable_cp = last_cp;
                line_has_speakable = true;
                line_has_cjk = true;
            } else if (line_has_speakable && !is_pause_punct(last_cp)) {
                pending_pause = true;
                pause_cjk = true;
                pending_space = false;
            }
            pos += n;
            continue;
        }

        // 行首破折号/项目符号（如 "——武装："）：在出现首字前略过。
        // Drop leading dashes/bullets before the first speakable character on a line.
        if (!line_has_speakable &&
            (cp == 0x2014 || cp == 0x2013 || cp == 0x2022 || cp == 0x00b7 ||
             (cp == '-' && !(pos + n < src_len && src[pos + n] >= '0' && src[pos + n] <= '9')))) {
            pos += n;
            continue;
        }

        // 折叠过长破折号（>2 个 —）或省略号（>2 个 …，>3 个 .）。
        // Collapse excessive dashes or ellipses to standard punctuation lengths.
        if (cp == repeat_cp) {
            ++repeat_count;
            if ((cp == 0x2014 || cp == 0x2026) && repeat_count > 2) { pos += n; continue; }
            if (cp == '.' && repeat_count > 3) { pos += n; continue; }
        } else {
            repeat_cp = cp;
            repeat_count = 1;
        }

        // 判断该字符是否触发待定停顿（正文字符或带符号数字如 +1.5%）。
        // Trigger pending pause before speakable tokens or signed numbers like +1.5%.
        bool speakable = is_speakable(cp);
        bool signed_num = (cp == '+' || cp == '-') && pos + n < src_len &&
                          src[pos + n] >= '0' && src[pos + n] <= '9';
        if (is_pause_punct(cp)) {
            // 原文已有标点停顿，取消合成的待定停顿和多余空格。
            // Native punctuation supersedes synthetic pause/space.
            pending_pause = false;
            pause_cjk = false;
            pending_space = false;
            if (!line_has_speakable && (cp == ',' || cp == 0xff0c || cp == 0x3001)) {
                pos += n;
                continue;
            }
        } else if (speakable || signed_num) {
            if (pending_pause) {
                bool ascii_ctx = !line_has_cjk && !pause_cjk &&
                                 last_speakable_cp > 0 && last_speakable_cp < 0x80 && cp < 0x80;
                if (!emit_pause(dst, dst_cap, &out_len, ascii_ctx, &last_cp)) break;
                pending_pause = false;
                pause_cjk = false;
                pending_space = false;
            } else if (pending_space) {
                // 仅在必要处保留单个空格（英文词间或符号隔离），避免中文间无谓断字。
                // Keep a single space between ASCII tokens; avoid stray spaces between CJK chars.
                if (last_cp < 0x80 || cp < 0x80) {
                    if (!append_bytes(dst, dst_cap, &out_len, " ", 1)) break;
                    last_cp = ' ';
                }
                pending_space = false;
            }
        }

        if (!append_bytes(dst, dst_cap, &out_len, src + pos, n)) break;
        last_cp = cp;
        if (speakable) {
            line_has_speakable = true;
            last_speakable_cp = cp;
            if (cp >= 0x3000) line_has_cjk = true;
        }
        pos += n;
    }

    // 收尾末行：若末行无任何可朗读文字则回退，去掉末尾孤立换行与尾空格。
    // Finalize trailing line: drop if non-speakable, and strip trailing whitespace/newlines.
    if (!line_has_speakable) out_len = line_start;
    while (out_len && (dst[out_len - 1] == ' ' || dst[out_len - 1] == '\n')) --out_len;
    if (out_len < dst_cap) dst[out_len] = 0;
    return out_len;
}

bool tts_has_speakable_text(const char *src, size_t src_len) {
    if (!src || !src_len) return false;
    size_t pos = 0;
    while (pos < src_len) {
        if (src[pos] == '<') {
            size_t tag_len = match_style_tag(src + pos, src_len - pos);
            if (tag_len) {
                pos += tag_len;
                continue;
            }
        }
        uint32_t cp = 0;
        size_t n = decode_utf8(src + pos, src_len - pos, &cp);
        if (!n) {
            ++pos;
            continue;
        }
        if (is_speakable(cp)) return true;
        pos += n;
    }
    return false;
}
