/* SPDX-License-Identifier: Apache-2.0
 * 中文：九宫格、全键盘、数字符号与中英文共用交互；键盘常亮，不做闪烁刷新。
 * English: Shared T9, QWERTY, symbols and bilingual input; steady keys without timed screen flashing.
 * 用户修订：九宫格只输入中文拼音，英文使用全键盘；数字仅在数字页输入，内部九键编码不展示。
 * User revision: Chinese Pinyin only in T9, English in QWERTY, digits only in the numeric panel; never display internal T9 codes.
 * 用户修订：删除键长按连续删除；抬手、移开、多点或输入会话结束立即取消，仅局部快刷。
 * 用户修订：按键按下加深、下沉两像素，松开复原，只刷该键；同音字可继续翻页。
 * User revision: darken/inset a pressed key, restore on release with local updates, and page through all homophones.
 * User revision: held backspace repeats; release, movement, multitouch or session exit cancels immediately, with local fast updates only.
 * Adapted for a GRAY4 painter and the native input queue.
 */
#include "ui_keyboard.h"
#include "ui_ime.h"
#include "mogo_memory.h"

#include "book/book_search.h"
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
static ui_text_edit_t *s_edit;
static ui_ime_result_t *s_candidates;
static char s_raw[UI_IME_RAW_MAX + 1], s_preferred[9], s_notice[80];
static bool s_ascii, s_chinese, s_nine, s_upper;
static unsigned s_panel;
static size_t s_page, s_window, s_syllable_offset;
static char s_best_roman[UI_IME_RAW_MAX + 1];
static size_t s_best_consume;
static bool s_pressed, s_probe;
static int s_probe_x, s_probe_y;
static mogo_rect_t s_pressed_area, s_key_clip;
enum { KEY_HINT_MS=140 };
static struct {
    mogo_rect_t key;
    char label[8];
    int top;
    unsigned layout;
    bool released;
    uint32_t at;
} s_hint;
static char *s_probe_label;
enum { CANDIDATE_PX=32, UI_LONG_PRESS_MS=500 };
static bool ui_rect_hit(mogo_rect_t r,int x,int y) {
    return x>=r.x && x<r.x+r.w && y>=r.y && y<r.y+r.h;
}
static bool s_delete_hold;
static mogo_rect_t s_delete_area;
static int s_delete_top;
static int64_t s_delete_next_ms, s_delete_last_ms;
static const char *const groups[] = {"", "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz"};
static const char *const symbols[] = {"，","。","？","！","：","；","“","”","（","）","、","…","—","·","-","_","/","@","#","&","+","=","%","\\","*","$","<",">","[","]"};
static const char *const ascii_symbols[] = {"!","@","#","$","%","^","&","*","(",")","-","_","+","=","/","\\",":",";","\"","'",".",",","?","<",">","[","]","{","}","|","`","~"};
static mogo_rect_t rect(int x, int y, int w, int h, int top) { return (mogo_rect_t){x, y + top, w, h}; }
static bool load_candidates(size_t start) {
    if (!s_candidates || !s_edit || !s_chinese) return false;
    char before[129]; size_t n = s_edit->cursor, from = 0;
    if (n >= sizeof(before)) {
        from = n - (sizeof(before) - 1);
        while (from < n && ((unsigned char)s_edit->text[from] & 0xC0) == 0x80) ++from;
        n -= from;
    }
    memcpy(before, s_edit->text + from, n); before[n] = 0;
    return ui_ime_candidates_page(s_raw, s_nine, s_preferred, before, start, s_candidates);
}
static void refresh(void) {
    s_page = s_window = s_syllable_offset = 0;
    s_best_roman[0] = 0; s_best_consume = 0;
    if (!s_candidates || !s_edit || !s_chinese) return;
    if (!load_candidates(0)) snprintf(s_notice, sizeof(s_notice), "内存不足，请缩短拼音后重试");
    else if (s_candidates->count) {
        snprintf(s_best_roman, sizeof(s_best_roman), "%s", s_candidates->items[0].roman);
        s_best_consume = s_candidates->items[0].consume;
    }
}
void ui_keyboard_end(void) {
    ui_keyboard_hold_cancel();
    s_pressed = s_probe = false;
    memset(&s_hint,0,sizeof(s_hint));
    mogo_free(s_candidates); s_candidates = NULL; s_edit = NULL; ui_ime_release();
    memset(s_raw, 0, sizeof(s_raw)); memset(s_preferred, 0, sizeof(s_preferred));
    memset(s_notice, 0, sizeof(s_notice)); s_page = 0;
}
void ui_keyboard_begin(ui_text_edit_t *edit, bool ascii_only) {
    ui_keyboard_end(); s_edit = edit; s_ascii = ascii_only;
    s_chinese = !ascii_only; s_nine = !ascii_only; s_upper = false; s_panel = 0;
    if (!ascii_only) s_candidates = mogo_alloc(sizeof(*s_candidates));
    if (!ascii_only && !s_candidates) { s_chinese = s_nine = false; snprintf(s_notice, sizeof(s_notice), "内存不足，暂用英文键盘"); }
    refresh();
}
unsigned ui_keyboard_layout_id(void) {
    return s_edit ? 1u + (s_panel << 3) + (s_chinese << 2) + (s_nine << 1) + s_upper : 0;
}
bool ui_keyboard_pending(void) { return s_raw[0] != 0; }
static bool insert(const char *text) {
    if (s_edit && ui_text_edit_insert(s_edit, text)) { s_notice[0] = 0; return true; }
    snprintf(s_notice, sizeof(s_notice), "文字已达到长度上限"); return false;
}
static bool commit(size_t index) {
    if (!s_candidates || index >= s_candidates->count) return false;
    const ui_ime_candidate_t *item = &s_candidates->items[index];
    if (!insert(item->text)) return false;
    size_t consume = item->consume, length = strlen(s_raw);
    if (consume > length) return false;
    memmove(s_raw, s_raw + consume, length - consume + 1);
    s_preferred[0] = 0; refresh(); return true;
}
static bool same_rect(mogo_rect_t a, mogo_rect_t b) { return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h; }
static void key_paint(painter_t *fb,mogo_rect_t r,const char *text,int px,bool dark,bool utility) {
    (void)px;
    if (s_probe) {
        if (ui_rect_hit(r,s_probe_x,s_probe_y)) {
            s_key_clip=r;
            if (s_probe_label) {
                /* Action keys can cover the last cells of a symbol row. */
                size_t n=strlen(text);
                if (!utility && n<sizeof(s_hint.label) && strcmp(text,"选词"))
                    memcpy(s_probe_label,text,n+1);
                else s_probe_label[0]=0;
            }
        }
        return;
    }
    bool pressed=s_pressed && same_rect(r,s_pressed_area);
    bool inverse=dark!=pressed;
    int w=utility?2:1;
    rounded(*fb,r.x,r.y,r.w,r.h,12,0);
    if (!inverse) rounded(*fb,r.x+w,r.y+w,r.w-2*w,r.h-2*w,12-w,15);
    if (!strcmp(text,"⌫")) {
        int cx=r.x+r.w/2,cy=r.y+r.h/2,ink=inverse?15:0;
        box(*fb,cx-7,cy-11,25,2,ink);
        box(*fb,cx-7,cy+10,25,2,ink);
        box(*fb,cx+16,cy-11,2,23,ink);
        for(int i=-10;i<=10;i++) box(*fb,cx-18+abs(i),cy+i,2,1,ink);
        for(int i=-5;i<=5;i++) {
            box(*fb,cx+3+i,cy+i,2,1,ink); box(*fb,cx+3-i,cy+i,2,1,ink);
        }
    } else {
        if (!strcmp(text,"中 / En")) text="中/En";
        if (!strcmp(text,"En / 中")) text="En/中";
        label(*fb,r.x+r.w/2,r.y+r.h/2+(pressed?2:0),r.w-4,text,inverse?15:0);
    }
}
static int candidate_width(const char *text) {
    size_t n=reader_selection_utf8(text,strlen(text));
    return (int)n*CANDIDATE_PX;
}
static size_t visible(size_t start, mogo_rect_t boxes[5], int top) {
    if (!s_candidates || !s_chinese) return 0;
    int left = 78, limit = 606; size_t count = 0;
    while (start + count < s_candidates->count && count < 5) {
        const char *text = s_candidates->items[start + count].text;
        int width = candidate_width(text) + 24;
        if (width < 78) width = 78;
        if (width > limit - 78) width = limit - 78;
        if (left + width > limit) break;
        boxes[count] = rect(left, 104, width - 6, 56, top);
        left += width; ++count;
    }
    return count;
}
bool ui_keyboard_page(int direction) {
    if (!s_candidates) return false;
    mogo_rect_t boxes[5]; size_t count = visible(s_page, boxes, 0);
    if (direction > 0 && count) {
        if (s_page + count < s_candidates->count) s_page += count;
        else if (s_candidates->has_more) {
            size_t next = s_window + s_candidates->count;
            if (!load_candidates(next)) return false;
            s_window = next; s_page = 0;
        } else return false;
        return true;
    }
    if (direction < 0 && (s_page || s_window)) {
        if (!s_page) {
            size_t previous = s_window >= UI_IME_CANDIDATES ? s_window - UI_IME_CANDIDATES : 0;
            if (!load_candidates(previous)) return false;
            s_window = previous; s_page = s_candidates->count;
        }
        size_t begin = 0, previous = 0;
        while (begin < s_page) { previous = begin; size_t n = visible(begin, boxes, 0); if (!n) break; begin += n; }
        s_page = previous; return true;
    }
    return false;
}
static size_t syllables(const char *out[4], bool *more) {
    size_t count = 0, seen = 0;
    if (more) *more = false;
    if (!s_chinese || !s_nine || !s_raw[0]) return 0;
    // 先展示匹配最长的完整读音；更多键可遍历全部读音，避免只保留四种解释。
    // Prefer longer matching syllables; More cycles through every reading instead of keeping only four.
    for (size_t length = 8; length; --length) for (size_t i = 0;; ++i) {
        const char *word = book_search_syllable(i); if (!word) break;
        if (strlen(word) != length) continue;
        char digits[16]; if (!ui_ime_digits(word, digits, sizeof(digits))) continue;
        if (strlen(s_raw) < length || strncmp(s_raw, digits, length)) continue;
        if (seen++ < s_syllable_offset) continue;
        if (count < 3) out[count++] = word;
        else { if (more) *more = true; return count; }
    }
    return count;
}
// 未识别的九键编码显示为字母组，避免将数字误当作拼音或可提交的输入。
// Show unresolved T9 codes as letter groups, never as Pinyin or committable digits.
static void composition_text(char out[UI_IME_RAW_MAX * 7 + 1]) {
    if (!s_nine) { snprintf(out, UI_IME_RAW_MAX * 7 + 1, "%s", s_raw); return; }
    size_t consumed = 0, used = 0, length = strlen(s_raw);
    out[0] = 0;
    if (s_best_consume <= length && s_best_consume == strlen(s_best_roman)) {
        consumed = s_best_consume; used = strlen(s_best_roman);
        memcpy(out, s_best_roman, used + 1);
    }
    for (size_t i = consumed; i < length; ++i) {
        const char *letters = s_raw[i] >= '2' && s_raw[i] <= '9' ? groups[s_raw[i] - '1'] : "?";
        used += (size_t)snprintf(out + used, UI_IME_RAW_MAX * 7 + 1 - used, "%s[%s]", used ? " " : "", letters);
    }
}
static void paint_words(painter_t *fb, int top) {
    if (!s_probe) {
        char text[UI_IME_RAW_MAX*7+1];
        const char *msg=s_notice;
        if (!*msg && s_raw[0]) { composition_text(text); msg=text; }
        else if (!*msg) msg=s_chinese?"连续输入拼音，选择词语":"轻点输入，可切换大小写";
        label(*fb,342,top+75,624,msg,0);
    }
    mogo_rect_t boxes[5]; size_t count = visible(s_page, boxes, top);
    for (size_t i = 0; i < count; ++i) {
        char text[UI_IME_TEXT_MAX]; snprintf(text, sizeof(text), "%s", s_candidates->items[s_page + i].text);
        while (strlen(text) && candidate_width(text) > boxes[i].w - 12) {
            size_t n = strlen(text) - 1; while (n && ((unsigned char)text[n] & 192) == 128) --n; text[n] = 0;
        }
        key_paint(fb, boxes[i], text, CANDIDATE_PX, false, i == 0);
    }
    key_paint(fb, rect(24, 104, 44, 56, top), "‹", 30, false, true);
    key_paint(fb, rect(616, 104, 44, 56, top), "›", 30, false, true);
}
static void paint_syllables(painter_t *fb, int top) {
        const char *choices[4]; bool more; size_t n = syllables(choices, &more);
        for (int i = 0; i < 4; ++i) key_paint(fb, rect(24, 180 + i * 58, 82, 50, top),
            i < (int)n ? choices[i] : i == 3 && (more || s_syllable_offset) ? "更多" : "", 22, i < (int)n && !strcmp(s_preferred, choices[i]), true);
}
void ui_keyboard_draw(painter_t *fb, int top) {
    if (!s_probe) box(*fb,16,top-12,652,534,15);
    key_paint(fb, rect(24, 0, 144, 44, top), "九宫格", 24, s_nine, s_ascii || !s_candidates);
    key_paint(fb, rect(176, 0, 144, 44, top), "全键盘", 24, !s_nine, false);
    if (!s_probe) label(*fb,490,top+22,320,s_chinese?"中文拼音":s_upper?"英文大写":"英文小写",0);
    paint_words(fb, top);
    if (s_panel || !s_nine) {
        static const char *const rows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
        for (int row = 0; row < 3; ++row) {
            int len = s_panel ? 10 : (int)strlen(rows[row]);
            int left = s_panel || !row ? 24 : row == 1 ? 55 : 117;
            for (int col = 0; col < len; ++col) {
                char letter[2] = {0}; const char *label;
                if (s_panel == 1) { letter[0] = row == 0 ? "1234567890"[col] : ascii_symbols[(row - 1) * 10 + col][0]; label = letter; }
                else if (s_panel >= 2) label = (s_chinese && !s_ascii && s_panel != 3 ? symbols : ascii_symbols)[s_panel == 3 && row == 0 && col < 6 ? (const int[]){30,31,28,29,26,27}[col] : row * 10 + col];
                else { letter[0] = s_upper ? rows[row][col] - 32 : rows[row][col]; label = letter; }
                key_paint(fb, rect(left + col * 64, 180 + row * 78, 56, 68, top), label, 28, false, false);
            }
        }
        if (s_panel) {
            key_paint(fb, rect(536, 336, 56, 68, top), "重输", 21, false, true);
            key_paint(fb, rect(600, 336, 56, 68, top), "⌫", 28, false, true);
        } else {
            key_paint(fb, rect(24, 336, 80, 68, top), s_upper ? "大写" : "小写", 26, s_upper, true);
            key_paint(fb, rect(578, 336, 82, 68, top), "⌫", 31, false, true);
        }
    } else {
        paint_syllables(fb, top);
        for (int i = 0; i < 9; ++i) {
            char upper[6]; snprintf(upper, sizeof(upper), "%s", groups[i]);
            for (char *c = upper; *c; ++c) *c -= 32;
            mogo_rect_t r = rect(116 + (i % 3) * 150, 180 + (i / 3) * 78, 140, 68, top);
            key_paint(fb, r, i == 0 ? "选词" : upper, 30, false, false);
        }
        key_paint(fb, rect(568, 180, 92, 68, top), "⌫", 32, false, true);
        key_paint(fb, rect(568, 258, 92, 68, top), "重输", 25, false, true);
        key_paint(fb, rect(568, 336, 92, 68, top), "清空", 25, false, true);
    }
    key_paint(fb, rect(24, 430, 86, 72, top), s_panel ? "ABC" : "123", 25, false, true);
    key_paint(fb, rect(118, 430, 80, 72, top), s_panel == 2 ? "更多" : "符号", 24, false, true);
    key_paint(fb, rect(206, 430, 220, 72, top), s_raw[0] ? "选择" : "空格", 26, false, false);
    key_paint(fb, rect(434, 430, 92, 72, top), s_nine ? "中文" : s_chinese ? "中 / En" : "En / 中", 21, false, true);
    key_paint(fb, rect(534, 430, 126, 72, top), "确定", 28, true, false);
    if (!s_probe && s_hint.layout && s_hint.layout==ui_keyboard_layout_id() && s_hint.top==top) {
        mogo_rect_t key=s_hint.key;
        int w=key.w>100?146:86,x=key.x+(key.w-w)/2,y=key.y-86;
        if (x<18) x=18;
        if (x+w>666) x=666-w;
        rounded(*fb,x,y,w,80,16,0);
        rounded(*fb,x+3,y+3,w-6,74,13,15);
        ui_line_px(fb->c,x+w/2,y+40,w-12,64,w>100?40:50,s_hint.label,ALIGN_CENTER,0,15,UI_FIT);
        int center=key.x+key.w/2;
        for (int i=0;i<8;i++) box(*fb,center-8+i,y+80+i,16-2*i,1,0);
    }
}
static void backspace(void) {
    size_t n = strlen(s_raw);
    if (n) { s_raw[n - 1] = 0; s_preferred[0] = 0; refresh(); }
    else if (s_edit) { ui_text_edit_backspace(s_edit); refresh(); }
    s_notice[0] = 0;
}
static void letter_key(char letter) {
    if (!s_chinese) { char text[2] = {s_upper ? letter - 32 : letter, 0}; insert(text); return; }
    size_t n = strlen(s_raw);
    if (n == UI_IME_RAW_MAX) { snprintf(s_notice, sizeof(s_notice), "拼音过长，请先选词"); return; }
    s_notice[0] = 0; s_raw[n] = letter; s_raw[n + 1] = 0; refresh();
}
static ui_keyboard_result_t tap(int x, int y, int top) {
    if (!s_edit || !ui_keyboard_contains(x, y, top)) return UI_KEYBOARD_NONE;
    if (ui_rect_hit(rect(24, 0, 144, 44, top), x, y) || ui_rect_hit(rect(176, 0, 144, 44, top), x, y)) {
        bool nine = x < 168;
        if ((nine && (s_ascii || !s_candidates)) || (nine == s_nine && !s_panel)) return UI_KEYBOARD_NONE;
        if (s_raw[0] && nine != s_nine) {
            char converted[UI_IME_RAW_MAX + 1];
            if (nine && ui_ime_digits(s_raw, converted, sizeof(converted))) snprintf(s_raw, sizeof(s_raw), "%s", converted);
            else if (!nine && s_best_consume == strlen(s_raw) && s_best_roman[0])
                snprintf(s_raw, sizeof(s_raw), "%s", s_best_roman);
            else { snprintf(s_notice, sizeof(s_notice), "请先选词或重输，再切换键盘"); return UI_KEYBOARD_CHANGED; }
        }
        s_nine = nine; s_panel = 0;
        if (nine) { s_chinese = true; s_upper = false; }
        s_preferred[0] = 0; refresh(); return UI_KEYBOARD_CHANGED;
    }
    if (y >= top + 104 && y < top + 160) {
        if (x < 68) return ui_keyboard_page(-1) ? UI_KEYBOARD_CHANGED : UI_KEYBOARD_NONE;
        if (x >= 616) return ui_keyboard_page(1) ? UI_KEYBOARD_CHANGED : UI_KEYBOARD_NONE;
        mogo_rect_t boxes[5]; size_t count = visible(s_page, boxes, top);
        for (size_t i = 0; i < count; ++i) if (ui_rect_hit(boxes[i], x, y)) { commit(s_page + i); return UI_KEYBOARD_CHANGED; }
        return UI_KEYBOARD_NONE;
    }
    if (y >= top + 430 && y < top + 502) {
        if (x >= 534) {
            if (!s_raw[0]) return UI_KEYBOARD_DONE;
            snprintf(s_notice, sizeof(s_notice), "请先选择词语，再保存");
        } else if (x >= 434) {
            if (s_nine) return UI_KEYBOARD_NONE;
            if (s_raw[0]) snprintf(s_notice, sizeof(s_notice), "请先选词，再切换语言");
            else if (!s_ascii && s_candidates) { s_chinese = !s_chinese; refresh(); }
            else snprintf(s_notice, sizeof(s_notice), "密码使用英文、数字与符号");
        } else if (x >= 206) {
            if (s_raw[0]) { if (!commit(s_page)) snprintf(s_notice, sizeof(s_notice), "未识别拼音，请继续输入或重输"); }
            else insert(" ");
        } else if (s_raw[0]) snprintf(s_notice, sizeof(s_notice), "请先选词，再输入数字符号");
        else if (x < 110) s_panel = s_panel ? 0 : 1;
        else s_panel = s_panel == 2 ? 3 : 2;
        return UI_KEYBOARD_CHANGED;
    }
    if (s_panel || !s_nine) {
        static const char *const rows[] = {"qwertyuiop", "asdfghjkl", "zxcvbnm"};
        for (int row = 0; row < 3; ++row) {
            if (s_panel && row == 2 && ui_rect_hit(rect(600, 336, 56, 68, top), x, y)) { backspace(); return UI_KEYBOARD_CHANGED; }
            if (s_panel && row == 2 && ui_rect_hit(rect(536, 336, 56, 68, top), x, y)) {
                s_raw[0] = s_preferred[0] = 0;
                s_edit->text[0] = 0; ui_text_edit_place(s_edit, 0); refresh(); return UI_KEYBOARD_CHANGED;
            }
            if (!s_panel && row == 2 && ui_rect_hit(rect(24, 336, 80, 68, top), x, y)) { s_upper = !s_upper; return UI_KEYBOARD_CHANGED; }
            if (!s_panel && row == 2 && ui_rect_hit(rect(578, 336, 82, 68, top), x, y)) { backspace(); return UI_KEYBOARD_CHANGED; }
            int left = s_panel || !row ? 24 : row == 1 ? 55 : 117;
            int len = s_panel ? 10 : (int)strlen(rows[row]);
            for (int col = 0; col < len; ++col) if (ui_rect_hit(rect(left + col * 64, 180 + row * 78, 56, 68, top), x, y)) {
                if (!s_panel) letter_key(rows[row][col]);
                else if (s_panel == 1) { char value[2] = {row == 0 ? "1234567890"[col] : ascii_symbols[(row - 1) * 10 + col][0], 0}; insert(value); }
                else insert((s_chinese && !s_ascii && s_panel != 3 ? symbols : ascii_symbols)[s_panel == 3 && row == 0 && col < 6 ? (const int[]){30,31,28,29,26,27}[col] : row * 10 + col]);
                return UI_KEYBOARD_CHANGED;
            }
        }
    } else {
        const char *choices[4]; bool more; size_t n = syllables(choices, &more);
        if (ui_rect_hit(rect(24, 354, 82, 50, top), x, y) && (more || s_syllable_offset)) {
            s_syllable_offset = more ? s_syllable_offset + 3 : 0;
            return UI_KEYBOARD_CHANGED;
        }
        for (size_t i = 0; i < n; ++i) if (ui_rect_hit(rect(24, 180 + (int)i * 58, 82, 50, top), x, y)) {
            snprintf(s_preferred, sizeof(s_preferred), "%s", choices[i]); refresh(); return UI_KEYBOARD_CHANGED;
        }
        if (ui_rect_hit(rect(568, 180, 92, 68, top), x, y)) { backspace(); return UI_KEYBOARD_CHANGED; }
        if (ui_rect_hit(rect(568, 258, 92, 68, top), x, y)) { s_raw[0] = s_preferred[0] = s_notice[0] = 0; refresh(); return UI_KEYBOARD_CHANGED; }
        if (ui_rect_hit(rect(568, 336, 92, 68, top), x, y)) {
            s_raw[0] = s_preferred[0] = s_notice[0] = 0;
            s_edit->text[0] = 0; ui_text_edit_place(s_edit, 0); refresh(); return UI_KEYBOARD_CHANGED;
        }
        for (int i = 0; i < 9; ++i) if (ui_rect_hit(rect(116 + (i % 3) * 150, 180 + (i / 3) * 78, 140, 68, top), x, y)) {
            if (!i) {
                if (!commit(s_page)) snprintf(s_notice, sizeof(s_notice), "请先输入拼音并选择词语");
                return UI_KEYBOARD_CHANGED;
            }
            size_t len = strlen(s_raw);
            if (len < UI_IME_RAW_MAX) { s_notice[0] = 0; s_raw[len] = (char)('1' + i); s_raw[len + 1] = 0; refresh(); }
            else snprintf(s_notice, sizeof(s_notice), "拼音过长，请先选词");
            return UI_KEYBOARD_CHANGED;
        }
    }
    return UI_KEYBOARD_NONE;
}

ui_keyboard_result_t ui_keyboard_tap(int x,int y,int top,int64_t now_ms) {
    (void)now_ms;
    return tap(x,y,top);
}
bool ui_keyboard_release(void) {
    ui_keyboard_hold_cancel();
    if (!s_pressed) return false;
    s_pressed = false; return true;
}
static bool probe_key(int x,int y,int top,char *caption) {
    if (!s_edit || x < 0 || y < 0) return false;
    s_probe_label=caption;
    s_probe = true; s_probe_x = x; s_probe_y = y; s_key_clip = (mogo_rect_t){0};
    ui_keyboard_draw(NULL, top); s_probe = false;
    s_probe_label=NULL;
    return s_key_clip.w>0;
}
bool ui_keyboard_press(int x, int y, int top, int64_t now_ms) {
    ui_keyboard_release();
    ui_keyboard_hold_start(x, y, top, now_ms);
    if (!probe_key(x,y,top,NULL)) return false;
    s_pressed_area = s_key_clip; s_pressed = true;
    return true;
}
bool ui_keyboard_hint_press(int x,int y,int top) {
    bool old=s_hint.layout!=0;
    memset(&s_hint,0,sizeof(s_hint));
    if (!s_edit || s_ascii || y<top+180 || y>=top+404 ||
        !probe_key(x,y,top,s_hint.label) || !s_hint.label[0]) return old;
    s_hint.layout=ui_keyboard_layout_id();
    s_hint.top=top;
    s_hint.key=s_key_clip;
    return true;
}
bool ui_keyboard_hint_release(bool cancel,uint32_t now) {
    if (!s_hint.layout) return false;
    if (cancel || s_hint.layout!=ui_keyboard_layout_id()) {
        memset(&s_hint,0,sizeof(s_hint));
        return true;
    }
    if (!s_hint.released) { s_hint.at=now; s_hint.released=true; }
    return false;
}
bool ui_keyboard_hint_expire(uint32_t now) {
    if (!s_hint.layout) return false;
    if (s_hint.layout==ui_keyboard_layout_id() &&
        (!s_hint.released || now-s_hint.at<KEY_HINT_MS)) return false;
    return ui_keyboard_hint_release(true,now);
}
uint32_t ui_keyboard_hint_delay(uint32_t now,uint32_t limit) {
    if (!s_hint.layout || !s_hint.released) return limit;
    uint32_t age=now-s_hint.at;
    if (age>=KEY_HINT_MS) return 0;
    return KEY_HINT_MS-age<limit?KEY_HINT_MS-age:limit;
}
void ui_keyboard_hold_cancel(void) { s_delete_hold = false; }
void ui_keyboard_hold_start(int x, int y, int top, int64_t now_ms) {
    ui_keyboard_hold_cancel();
    if (!s_edit || now_ms < 0) return;
    mogo_rect_t area = s_panel ? rect(600, 336, 56, 68, top)
        : s_nine ? rect(568, 180, 92, 68, top) : rect(578, 336, 82, 68, top);
    if (!ui_rect_hit(area, x, y)) return;
    s_delete_area = area; s_delete_top = top;
    s_delete_hold = true; s_delete_last_ms = now_ms; s_delete_next_ms = now_ms + UI_LONG_PRESS_MS;
}
ui_keyboard_result_t ui_keyboard_hold_tick(bool held, int x, int y, int64_t now_ms) {
    if (!s_delete_hold) return UI_KEYBOARD_NONE;
    if (!s_edit || !held || now_ms < s_delete_last_ms || !ui_rect_hit(s_delete_area, x, y)) {
        ui_keyboard_hold_cancel(); return UI_KEYBOARD_NONE;
    }
    s_delete_last_ms = now_ms;
    if (now_ms < s_delete_next_ms) return UI_KEYBOARD_NONE;
    if (!s_raw[0] && !s_edit->cursor) { ui_keyboard_hold_cancel(); return UI_KEYBOARD_NONE; }
    // 推屏耗时不补发连删，保持可控；每次复用普通删除的脏区标记。
    // Never catch up after display delays; reuse ordinary backspace dirty-region tracking.
    s_delete_next_ms = now_ms + 120;
    ui_keyboard_result_t result = ui_keyboard_tap(s_delete_area.x + s_delete_area.w / 2,
        s_delete_area.y + s_delete_area.h / 2, s_delete_top, now_ms);
    if (result == UI_KEYBOARD_NONE) ui_keyboard_hold_cancel();
    return result;
}
