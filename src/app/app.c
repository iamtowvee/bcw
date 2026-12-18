#define _CRT_SECURE_NO_WARNINGS
#include "raylib.h"
#include "cp_rec.h"
#include "app.h"
#include "../sys/sys.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <time.h>

#define STORE_PATH  "bcw_store.dat"
#define CONFIG_PATH "bcw_config.dat"

typedef enum { VIEW_LIST, VIEW_DELETED, VIEW_SETTINGS, VIEW_LICENSES } ViewMode;
typedef enum { LANG_RU = 0, LANG_EN = 1 } UiLang;
typedef enum { LAYOUT_LIST = 0, LAYOUT_TILE = 1 } LayoutMode;

typedef struct EditLine { size_t start; size_t end; } EditLine;

typedef struct App {
    CPStore store;
    ViewMode view;
    int scroll;
    float scroll_vel;
    int selected;
    bool quit;

    bool compact_view;
    int ui_lang;
    int text_size;
    int layout_mode;
    int win_width;
    int win_height;

    bool autostart;
    bool window_visible;

    bool dragging;
    Vector2 drag_offset;

    bool menu_open;
    int menu_index;
    Vector2 menu_pos;

    // мультивыбор (Ctrl+ЛКМ)
    bool multi_select;
    char **selected_uuids;   // массив uuid выбранных
    size_t selected_count;
    size_t selected_cap;

    bool stats_open;
    char stats_text[512];

    // Лицензии
    int license_tab;          // 0 = MIT License (iamtowvee), 1 = Zlib License (raylib)
    int license_scroll;       // вертикальный
    float license_scroll_vel;
    int license_hscroll;      // горизонтальный
    float license_hscroll_vel;

    bool edit_open;
    char edit_uuid[CP_UUID_LEN];
    char *edit_buf;
    size_t edit_len;
    size_t edit_cap;
    size_t edit_cursor;
    size_t edit_sel_start;
    size_t edit_sel_end;
    bool edit_has_sel;
    bool edit_mouse_sel;
    float edit_scroll;
    float edit_scroll_vel;
    double edit_blink;
    double edit_repeat_time;
    EditLine *edit_lines;
    int edit_line_count;
    int edit_line_cap;
    bool edit_scroll_to_cursor;
    int edit_desired_col;

    int settings_scroll;
    float settings_scroll_vel;

    // состояние перетаскивания скроллбаров
    bool vscroll_dragging;
    bool hscroll_dragging;
    float drag_grab_offset;     // смещение курсора от начала ползунка
    int drag_axis;              // 1 = вертикальный, 2 = горизонтальный

    // Превью картинок
    bool hover_preview_enabled;   // настройка: показывать увеличенное превью при наведении
    int  hover_preview_index;     // индекс карточки под курсором (-1 = нет)
    bool photo_preview_open;      // модальное окно Photo Preview
    char photo_preview_uuid[CP_UUID_LEN];
} App;

static App *g_app = NULL;
static Font g_font;
static bool g_font_is_custom = false;

static const char *T(App *app, const char *ru, const char *en) {
    return (app && app->ui_lang == LANG_EN) ? en : ru;
}

static float ui_scale(App *app) { return (float)(app ? app->text_size : 14) / 14.0f; }

static float text_y_center(float box_y, float box_h, float font_size, float scale) {
    float fs = font_size * scale;
    return box_y + (box_h - fs) * 0.5f - 1.0f;
}

static void ui_text(App *app, const char *text, float x, float y, float size, Color color) {
    DrawTextEx(g_font, text, (Vector2){ x, y }, size * ui_scale(app), 1.0f, color);
}

static void ui_text_centered(App *app, const char *text, Rectangle box, float size, Color color) {
    float fs = size * ui_scale(app);
    float w = MeasureTextEx(g_font, text, fs, 1.0f).x;
    float x = box.x + (box.width - w) * 0.5f;
    float y = box.y + (box.height - fs) * 0.5f - 1.0f;
    DrawTextEx(g_font, text, (Vector2){ x, y }, fs, 1.0f, color);
}

static float ui_text_width(App *app, const char *text, float size) {
    return MeasureTextEx(g_font, text, size * ui_scale(app), 1.0f).x;
}

static void ui_text_multiline(App *app, const char *text, float x, float y, float size, float line_h, Color color) {
    const char *p = text;
    float cy = y;
    while (*p) {
        const char *nl = strchr(p, '\n');
        if (nl) {
            size_t n = (size_t)(nl - p);
            char tmp[256];
            if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
            memcpy(tmp, p, n);
            tmp[n] = '\0';
            ui_text(app, tmp, x, cy, size, color);
            cy += line_h;
            p = nl + 1;
        } else {
            ui_text(app, p, x, cy, size, color);
            break;
        }
    }
}

static void fit_text(App *app, const char *src, float max_width, float size, char *out, size_t out_size) {
    if (!out || out_size == 0) return;
    out[0] = '\0';
    if (!src || !src[0]) return;

    float fs = size * ui_scale(app);
    if (MeasureTextEx(g_font, src, fs, 1.0f).x <= max_width) {
        strncpy(out, src, out_size - 1);
        out[out_size - 1] = '\0';
        return;
    }

    const char *ellipsis = "...";
    float ell_w = MeasureTextEx(g_font, ellipsis, fs, 1.0f).x;
    size_t n = strlen(src);
    size_t i = 0;
    size_t oi = 0;

    while (i < n) {
        unsigned char c = (unsigned char)src[i];
        size_t clen = 1;
        if ((c & 0x80) == 0) clen = 1;
        else if ((c & 0xE0) == 0xC0) clen = 2;
        else if ((c & 0xF0) == 0xE0) clen = 3;
        else if ((c & 0xF8) == 0xF0) clen = 4;
        if (i + clen > n) clen = n - i;
        if (oi + clen + 4 >= out_size) break;

        memcpy(out + oi, src + i, clen);
        oi += clen;
        out[oi] = '\0';

        if (MeasureTextEx(g_font, out, fs, 1.0f).x + ell_w > max_width) {
            oi -= clen;
            out[oi] = '\0';
            break;
        }
        i += clen;
    }
    strncat(out, ellipsis, out_size - strlen(out) - 1);
}

static void sanitize_preview(const char *src, char *dst, size_t dst_size) {
    size_t oi = 0;
    if (!src) { dst[0] = '\0'; return; }
    for (size_t i = 0; src[i] && oi + 1 < dst_size; i++) {
        char c = src[i];
        if (c == '\n' || c == '\r' || c == '\t') c = ' ';
        dst[oi++] = c;
    }
    dst[oi] = '\0';
}

static int utf8_encode(int cp, char *out) {
    if (cp < 0x80) { out[0] = (char)cp; return 1; }
    if (cp < 0x800) {
        out[0] = (char)(0xC0 | (cp >> 6));
        out[1] = (char)(0x80 | (cp & 0x3F));
        return 2;
    }
    if (cp < 0x10000) {
        out[0] = (char)(0xE0 | (cp >> 12));
        out[1] = (char)(0x80 | ((cp >> 6) & 0x3F));
        out[2] = (char)(0x80 | (cp & 0x3F));
        return 3;
    }
    out[0] = (char)(0xF0 | (cp >> 18));
    out[1] = (char)(0x80 | ((cp >> 12) & 0x3F));
    out[2] = (char)(0x80 | ((cp >> 6) & 0x3F));
    out[3] = (char)(0x80 | (cp & 0x3F));
    return 4;
}

static float measure_substr(float font_size, float scale, float spacing,
                            const char *s, size_t byte_len) {
    if (!s || byte_len == 0) return 0.0f;
    char tmp[1024];
    size_t n = byte_len;
    if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
    memcpy(tmp, s, n);
    tmp[n] = '\0';
    return MeasureTextEx(g_font, tmp, font_size * scale, spacing).x;
}

static size_t next_utf8_len(const char *s, size_t len, size_t p) {
    unsigned char c = (unsigned char)s[p];
    size_t clen = 1;
    if ((c & 0xE0) == 0xC0) clen = 2;
    else if ((c & 0xF0) == 0xE0) clen = 3;
    else if ((c & 0xF8) == 0xF0) clen = 4;
    if (p + clen > len) clen = len - p;
    return clen;
}

static void load_config(App *app) {
    app->compact_view = false;
    app->ui_lang = LANG_RU;
    app->text_size = 14;
    app->layout_mode = LAYOUT_LIST;
    app->win_width = 420;
    app->win_height = 520;
    app->store.restore_session = true;
    app->hover_preview_enabled = true;

    char path[512];
    snprintf(path, sizeof(path), "%s\\%s", sys_user_dir(), CONFIG_PATH);
    FILE *f = fopen(path, "r");
    if (f) {
        char line[128];
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "restore_session=", 16) == 0)
                app->store.restore_session = (line[16] == '1');
            else if (strncmp(line, "compact_view=", 13) == 0)
                app->compact_view = (line[13] == '1');
            else if (strncmp(line, "ui_lang=", 8) == 0)
                app->ui_lang = atoi(line + 8);
            else if (strncmp(line, "text_size=", 10) == 0)
                app->text_size = atoi(line + 10);
            else if (strncmp(line, "layout_mode=", 12) == 0)
                app->layout_mode = atoi(line + 12);
            else if (strncmp(line, "win_width=", 10) == 0)
                app->win_width = atoi(line + 10);
            else if (strncmp(line, "win_height=", 11) == 0)
                app->win_height = atoi(line + 11);
            else if (strncmp(line, "hover_preview=", 14) == 0)
                app->hover_preview_enabled = (line[14] == '1');
        }
        fclose(f);
    }

    app->autostart = sys_autostart_get();

    if (app->text_size < 10) app->text_size = 10;
    if (app->text_size > 28) app->text_size = 28;
    if (app->ui_lang != LANG_RU && app->ui_lang != LANG_EN) app->ui_lang = LANG_RU;
    if (app->layout_mode != LAYOUT_LIST && app->layout_mode != LAYOUT_TILE) app->layout_mode = LAYOUT_LIST;
    if (app->win_width < 300) app->win_width = 300;
    if (app->win_width > 1600) app->win_width = 1600;
    if (app->win_height < 360) app->win_height = 360;
    if (app->win_height > 1200) app->win_height = 1200;
}

static void save_config(App *app) {
    char path[512];
    snprintf(path, sizeof(path), "%s\\%s", sys_user_dir(), CONFIG_PATH);
    FILE *f = fopen(path, "w");
    if (!f) return;
    fprintf(f, "restore_session=%d\n", app->store.restore_session ? 1 : 0);
    fprintf(f, "compact_view=%d\n", app->compact_view ? 1 : 0);
    fprintf(f, "ui_lang=%d\n", app->ui_lang);
    fprintf(f, "text_size=%d\n", app->text_size);
    fprintf(f, "layout_mode=%d\n", app->layout_mode);
    fprintf(f, "win_width=%d\n", app->win_width);
    fprintf(f, "win_height=%d\n", app->win_height);
    fprintf(f, "hover_preview=%d\n", app->hover_preview_enabled ? 1 : 0);
    fclose(f);
}

static void edit_clear_sel(App *app) {
    app->edit_has_sel = false;
    app->edit_sel_start = 0;
    app->edit_sel_end = 0;
}

static void edit_normalize_sel(App *app) {
    if (app->edit_sel_start > app->edit_sel_end) {
        size_t t = app->edit_sel_start;
        app->edit_sel_start = app->edit_sel_end;
        app->edit_sel_end = t;
    }
}

static void edit_close(App *app) {
    app->edit_open = false;
    free(app->edit_buf); app->edit_buf = NULL;
    app->edit_len = 0; app->edit_cap = 0; app->edit_cursor = 0;
    app->edit_scroll = 0; app->edit_scroll_vel = 0;
    free(app->edit_lines); app->edit_lines = NULL;
    app->edit_line_count = 0; app->edit_line_cap = 0;
    app->edit_scroll_to_cursor = false;
    edit_clear_sel(app);
    app->edit_mouse_sel = false;
}

static void edit_start(App *app, const char *uuid) {
    CPRec *r = cprec_find(&app->store, uuid);
    if (!r || r->format != 0) return;
    edit_close(app);
    size_t len = strlen(r->text);
    app->edit_cap = len + 64;
    app->edit_buf = (char*)malloc(app->edit_cap);
    if (!app->edit_buf) return;
    memcpy(app->edit_buf, r->text, len + 1);
    app->edit_len = len;
    app->edit_cursor = len;
    strncpy(app->edit_uuid, uuid, CP_UUID_LEN);
    app->edit_open = true;
    app->edit_blink = GetTime();
    app->edit_repeat_time = 0;
    app->edit_scroll_to_cursor = true;
    app->edit_desired_col = -1;
}

static void edit_save(App *app) {
    CPRec *r = cprec_find(&app->store, app->edit_uuid);
    if (r) {
        free(r->text);
        r->text = _strdup(app->edit_buf ? app->edit_buf : "");
        r->text_len = strlen(r->text);
    }
    edit_close(app);
}

static void edit_insert_raw(App *app, const char *s, size_t n) {
    if (!app->edit_buf || !s || n == 0) return;
    if (app->edit_has_sel) {
        edit_normalize_sel(app);
        size_t s0 = app->edit_sel_start, e0 = app->edit_sel_end;
        memmove(app->edit_buf + s0, app->edit_buf + e0, app->edit_len - e0 + 1);
        app->edit_len -= (e0 - s0);
        app->edit_cursor = s0;
        edit_clear_sel(app);
    }
    if (app->edit_len + n + 1 > app->edit_cap) {
        app->edit_cap = (app->edit_len + n + 64) * 2;
        char *nb = (char*)realloc(app->edit_buf, app->edit_cap);
        if (!nb) return;
        app->edit_buf = nb;
    }
    memmove(app->edit_buf + app->edit_cursor + n, app->edit_buf + app->edit_cursor, app->edit_len - app->edit_cursor + 1);
    memcpy(app->edit_buf + app->edit_cursor, s, n);
    app->edit_cursor += n;
    app->edit_len += n;
}

static void edit_insert_codepoint(App *app, int cp) {
    if (!app->edit_buf || cp <= 0) return;
    char tmp[4];
    int n = utf8_encode(cp, tmp);
    edit_insert_raw(app, tmp, (size_t)n);
}

static void edit_delete_range(App *app, size_t a, size_t b) {
    if (!app->edit_buf || a >= b || b > app->edit_len) return;
    memmove(app->edit_buf + a, app->edit_buf + b, app->edit_len - b + 1);
    app->edit_len -= (b - a);
    app->edit_cursor = a;
    edit_clear_sel(app);
}

static void edit_backspace(App *app) {
    if (!app->edit_buf) return;
    if (app->edit_has_sel) { edit_normalize_sel(app); edit_delete_range(app, app->edit_sel_start, app->edit_sel_end); return; }
    if (app->edit_cursor == 0) return;
    size_t p = app->edit_cursor - 1;
    while (p > 0 && ((unsigned char)app->edit_buf[p] & 0xC0) == 0x80) p--;
    size_t remove = app->edit_cursor - p;
    memmove(app->edit_buf + p, app->edit_buf + app->edit_cursor, app->edit_len - app->edit_cursor + 1);
    app->edit_len -= remove;
    app->edit_cursor = p;
}

static void edit_delete(App *app) {
    if (!app->edit_buf) return;
    if (app->edit_has_sel) { edit_normalize_sel(app); edit_delete_range(app, app->edit_sel_start, app->edit_sel_end); return; }
    if (app->edit_cursor >= app->edit_len) return;
    size_t p = app->edit_cursor + 1;
    while (p < app->edit_len && ((unsigned char)app->edit_buf[p] & 0xC0) == 0x80) p++;
    size_t remove = p - app->edit_cursor;
    memmove(app->edit_buf + app->edit_cursor, app->edit_buf + p, app->edit_len - p + 1);
    app->edit_len -= remove;
}

static size_t edit_prev_char(App *app, size_t p) {
    if (p == 0) return 0;
    p--;
    while (p > 0 && ((unsigned char)app->edit_buf[p] & 0xC0) == 0x80) p--;
    return p;
}

static size_t edit_next_char(App *app, size_t p) {
    if (p >= app->edit_len) return app->edit_len;
    p++;
    while (p < app->edit_len && ((unsigned char)app->edit_buf[p] & 0xC0) == 0x80) p++;
    return p;
}

static void edit_set_cursor_with_sel(App *app, size_t new_pos, bool shift) {
    if (shift) {
        if (!app->edit_has_sel) {
            app->edit_sel_start = app->edit_cursor;
            app->edit_sel_end = new_pos;
            app->edit_has_sel = (app->edit_sel_start != app->edit_sel_end);
        } else {
            app->edit_sel_end = new_pos;
            if (app->edit_sel_start == app->edit_sel_end) edit_clear_sel(app);
        }
    } else {
        edit_clear_sel(app);
    }
    app->edit_cursor = new_pos;
    app->edit_blink = GetTime();
    app->edit_scroll_to_cursor = true;
    app->edit_desired_col = -1;
}

static bool edit_ensure_line_cap(App *app, int need) {
    if (app->edit_line_cap >= need) return true;
    int nc = app->edit_line_cap ? app->edit_line_cap * 2 : 128;
    while (nc < need) nc *= 2;
    EditLine *nl = (EditLine*)realloc(app->edit_lines, nc * sizeof(EditLine));
    if (!nl) return false;
    app->edit_lines = nl;
    app->edit_line_cap = nc;
    return true;
}

static void edit_rebuild_lines(App *app, float max_w, float font_size) {
    app->edit_line_count = 0;
    if (!app->edit_buf) {
        if (edit_ensure_line_cap(app, 1)) {
            app->edit_lines[0].start = 0; app->edit_lines[0].end = 0; app->edit_line_count = 1;
        }
        return;
    }
    size_t len = app->edit_len, pos = 0;
    float scale = ui_scale(app);
    while (pos <= len) {
        if (!edit_ensure_line_cap(app, app->edit_line_count + 1)) break;
        size_t start = pos, p = pos;
        while (p < len) {
            unsigned char c = (unsigned char)app->edit_buf[p];
            if (c == '\n') break;
            if (c == '\r') { p++; continue; }
            size_t clen = next_utf8_len(app->edit_buf, len, p);
            float w = measure_substr(font_size, scale, 1.0f, app->edit_buf + start, (p + clen) - start);
            if (w > max_w && p > start) break;
            p += clen;
        }
        app->edit_lines[app->edit_line_count].start = start;
        app->edit_lines[app->edit_line_count].end = p;
        app->edit_line_count++;
        if (p < len && app->edit_buf[p] == '\n') {
            pos = p + 1;
            if (pos == len) {
                if (edit_ensure_line_cap(app, app->edit_line_count + 1)) {
                    app->edit_lines[app->edit_line_count].start = pos;
                    app->edit_lines[app->edit_line_count].end = pos;
                    app->edit_line_count++;
                }
                break;
            }
        } else if (p < len) pos = p;
        else break;
    }
    if (app->edit_line_count == 0) {
        if (edit_ensure_line_cap(app, 1)) {
            app->edit_lines[0].start = 0; app->edit_lines[0].end = 0; app->edit_line_count = 1;
        }
    }
}

static int edit_find_line_for_pos(App *app, size_t pos) {
    for (int i = 0; i < app->edit_line_count; i++)
        if (pos >= app->edit_lines[i].start && pos <= app->edit_lines[i].end) return i;
    if (app->edit_line_count > 0) return app->edit_line_count - 1;
    return 0;
}

static void edit_line_col(App *app, int line, size_t pos, float font_size, float *out_x, int *out_col) {
    if (line < 0 || line >= app->edit_line_count) { if (out_x) *out_x = 0; if (out_col) *out_col = 0; return; }
    size_t s = app->edit_lines[line].start, e = app->edit_lines[line].end;
    if (pos < s) pos = s;
    if (pos > e) pos = e;
    float scale = ui_scale(app);
    float x = measure_substr(font_size, scale, 1.0f, app->edit_buf + s, pos - s);
    int col = 0;
    size_t p = s;
    while (p < pos && p < e) {
        unsigned char c = (unsigned char)app->edit_buf[p];
        if (c == '\r') { p++; continue; }
        size_t clen = next_utf8_len(app->edit_buf, e, p);
        if (p + clen > pos) break;
        p += clen; col++;
    }
    if (out_x) *out_x = x;
    if (out_col) *out_col = col;
}

static size_t edit_pos_from_mouse(App *app, int line, float target_x, float font_size, float scale) {
    if (line < 0 || line >= app->edit_line_count) return 0;
    size_t s = app->edit_lines[line].start, e = app->edit_lines[line].end;
    size_t p = s;
    while (p < e) {
        unsigned char c = (unsigned char)app->edit_buf[p];
        if (c == '\r') { p++; continue; }
        size_t clen = next_utf8_len(app->edit_buf, e, p);
        float w_prev = measure_substr(font_size, scale, 1.0f, app->edit_buf + s, p - s);
        float w_next = measure_substr(font_size, scale, 1.0f, app->edit_buf + s, (p + clen) - s);
        if (target_x < (w_prev + w_next) * 0.5f) break;
        p += clen;
    }
    return p;
}

static void edit_draw(App *app, int sw, int sh) {
    if (!app->edit_open) return;

    bool ctrl_down = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    bool shift_down = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);

    if (!ctrl_down) {
        int cp;
        while ((cp = GetCharPressed()) > 0) {
            if (cp == '\r' || cp == '\n') continue;
            if (cp < 32) continue;
            edit_insert_codepoint(app, cp);
            app->edit_blink = GetTime();
            app->edit_scroll_to_cursor = true;
        }
        if (IsKeyPressed(KEY_ENTER) || IsKeyPressed(KEY_KP_ENTER)) {
            edit_insert_codepoint(app, '\n');
            app->edit_blink = GetTime();
            app->edit_scroll_to_cursor = true;
        }
    }
    if (ctrl_down && IsKeyPressed(KEY_A)) {
        if (app->edit_len > 0) {
            app->edit_has_sel = true; app->edit_sel_start = 0; app->edit_sel_end = app->edit_len; app->edit_cursor = app->edit_len;
        }
        app->edit_blink = GetTime();
    }
    if (ctrl_down && IsKeyPressed(KEY_C)) {
        if (app->edit_has_sel) {
            edit_normalize_sel(app);
            size_t n = app->edit_sel_end - app->edit_sel_start;
            char *tmp = (char*)malloc(n + 1);
            if (tmp) { memcpy(tmp, app->edit_buf + app->edit_sel_start, n); tmp[n] = '\0'; sys_clipboard_set_text(tmp); free(tmp); }
        }
    }
    if (ctrl_down && IsKeyPressed(KEY_X)) {
        if (app->edit_has_sel) {
            edit_normalize_sel(app);
            size_t n = app->edit_sel_end - app->edit_sel_start;
            char *tmp = (char*)malloc(n + 1);
            if (tmp) { memcpy(tmp, app->edit_buf + app->edit_sel_start, n); tmp[n] = '\0'; sys_clipboard_set_text(tmp); free(tmp); }
            edit_delete_range(app, app->edit_sel_start, app->edit_sel_end);
        } else {
            size_t s = app->edit_cursor; while (s > 0 && app->edit_buf[s - 1] != '\n') s--;
            size_t e = app->edit_cursor; while (e < app->edit_len && app->edit_buf[e] != '\n') e++;
            if (e < app->edit_len && app->edit_buf[e] == '\n') e++;
            size_t n = e - s;
            if (n > 0) {
                char *tmp = (char*)malloc(n + 1);
                if (tmp) { memcpy(tmp, app->edit_buf + s, n); tmp[n] = '\0'; sys_clipboard_set_text(tmp); free(tmp); }
                edit_delete_range(app, s, e);
            }
        }
        app->edit_blink = GetTime();
        app->edit_scroll_to_cursor = true;
    }
    if (ctrl_down && IsKeyPressed(KEY_V)) {
        char *clip = sys_clipboard_get_text();
        if (clip) { edit_insert_raw(app, clip, strlen(clip)); free(clip); app->edit_blink = GetTime(); app->edit_scroll_to_cursor = true; }
    }
    if (IsKeyPressed(KEY_BACKSPACE)) {
        edit_backspace(app); app->edit_repeat_time = GetTime() + 0.4; app->edit_blink = GetTime(); app->edit_scroll_to_cursor = true;
    } else if (IsKeyDown(KEY_BACKSPACE) && GetTime() > app->edit_repeat_time) {
        edit_backspace(app); app->edit_repeat_time = GetTime() + 0.03; app->edit_blink = GetTime(); app->edit_scroll_to_cursor = true;
    }
    if (IsKeyPressed(KEY_DELETE)) { edit_delete(app); app->edit_blink = GetTime(); app->edit_scroll_to_cursor = true; }
    if (IsKeyPressed(KEY_LEFT))  { edit_set_cursor_with_sel(app, edit_prev_char(app, app->edit_cursor), shift_down); }
    if (IsKeyPressed(KEY_RIGHT)) { edit_set_cursor_with_sel(app, edit_next_char(app, app->edit_cursor), shift_down); }
    if (IsKeyPressed(KEY_HOME)) {
        size_t p = app->edit_cursor; while (p > 0 && app->edit_buf[p - 1] != '\n') p--;
        edit_set_cursor_with_sel(app, p, shift_down);
    }
    if (IsKeyPressed(KEY_END)) {
        size_t p = app->edit_cursor; while (p < app->edit_len && app->edit_buf[p] != '\n') p++;
        edit_set_cursor_with_sel(app, p, shift_down);
    }

    DrawRectangle(0, 0, sw, sh, (Color){ 0, 0, 0, 150 });

    int mw = 560; if (mw > sw - 20) mw = sw - 20;
    int mh = 380; if (mh > sh - 20) mh = sh - 20;

    Rectangle box = { (sw - mw) / 2.0f, (sh - mh) / 2.0f, (float)mw, (float)mh };
    DrawRectangleRounded(box, 0.08f, 6, (Color){ 40, 44, 54, 255 });
    DrawRectangleRoundedLinesEx(box, 0.08f, 6, 1.0f, (Color){ 90, 96, 110, 255 });
    ui_text(app, T(app, "Редактирование", "Edit"), box.x + 16, box.y + 12, 20, RAYWHITE);

    float bottom_bar_h = 46.0f;
    Rectangle area = { box.x + 16, box.y + 46, box.width - 32, box.height - 46 - bottom_bar_h - 14 };
    DrawRectangleRounded(area, 0.05f, 4, (Color){ 28, 31, 38, 255 });
    DrawRectangleRoundedLinesEx(area, 0.05f, 4, 1.0f, (Color){ 70, 76, 90, 255 });

    float font_size = 16.0f, spacing = 1.0f;
    float scale = ui_scale(app);
    float fs = font_size * scale;
    float line_h = fs + 4.0f;
    float max_w = area.width - 12.0f;

    edit_rebuild_lines(app, max_w, font_size);

    int cur_line = edit_find_line_for_pos(app, app->edit_cursor);
    if (IsKeyPressed(KEY_UP) && cur_line > 0) {
        int target = cur_line - 1; int cur_col = 0;
        edit_line_col(app, cur_line, app->edit_cursor, font_size, NULL, &cur_col);
        if (app->edit_desired_col < 0) app->edit_desired_col = cur_col;
        int want = app->edit_desired_col;
        size_t s = app->edit_lines[target].start, e = app->edit_lines[target].end;
        size_t p = s; int col = 0;
        while (p < e) {
            unsigned char c = (unsigned char)app->edit_buf[p];
            if (c == '\r') { p++; continue; }
            size_t clen = next_utf8_len(app->edit_buf, e, p);
            if (col >= want) break;
            p += clen; col++;
        }
        edit_set_cursor_with_sel(app, p, shift_down);
        app->edit_desired_col = want;
    }
    if (IsKeyPressed(KEY_DOWN) && cur_line + 1 < app->edit_line_count) {
        int target = cur_line + 1; int cur_col = 0;
        edit_line_col(app, cur_line, app->edit_cursor, font_size, NULL, &cur_col);
        if (app->edit_desired_col < 0) app->edit_desired_col = cur_col;
        int want = app->edit_desired_col;
        size_t s = app->edit_lines[target].start, e = app->edit_lines[target].end;
        size_t p = s; int col = 0;
        while (p < e) {
            unsigned char c = (unsigned char)app->edit_buf[p];
            if (c == '\r') { p++; continue; }
            size_t clen = next_utf8_len(app->edit_buf, e, p);
            if (col >= want) break;
            p += clen; col++;
        }
        edit_set_cursor_with_sel(app, p, shift_down);
        app->edit_desired_col = want;
    }

    Vector2 mp = GetMousePosition();
    bool over_area = CheckCollisionPointRec(mp, area);
    if (over_area) SetMouseCursor(MOUSE_CURSOR_IBEAM);

    if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && over_area) {
        float ly = mp.y - (area.y + 6) + app->edit_scroll;
        int li = (int)(ly / line_h);
        if (li < 0) li = 0;
        if (li >= app->edit_line_count) li = app->edit_line_count - 1;
        if (li >= 0 && li < app->edit_line_count) {
            float target_x = mp.x - (area.x + 6);
            size_t p = edit_pos_from_mouse(app, li, target_x, font_size, scale);
            edit_set_cursor_with_sel(app, p, false);
            app->edit_mouse_sel = true;
            app->edit_sel_start = p; app->edit_sel_end = p;
        }
    }
    if (app->edit_mouse_sel && IsMouseButtonDown(MOUSE_LEFT_BUTTON) && over_area) {
        float ly = mp.y - (area.y + 6) + app->edit_scroll;
        int li = (int)(ly / line_h);
        if (li < 0) li = 0;
        if (li >= app->edit_line_count) li = app->edit_line_count - 1;
        if (li >= 0 && li < app->edit_line_count) {
            float target_x = mp.x - (area.x + 6);
            size_t p = edit_pos_from_mouse(app, li, target_x, font_size, scale);
            app->edit_sel_end = p; app->edit_cursor = p;
            app->edit_has_sel = (app->edit_sel_start != app->edit_sel_end);
        }
    }
    if (IsMouseButtonReleased(MOUSE_LEFT_BUTTON)) app->edit_mouse_sel = false;

    if (over_area) {
        float wheel = GetMouseWheelMove();
        if (wheel != 0) {
            app->edit_scroll -= wheel * line_h * 3.0f;
            app->edit_scroll_vel = -wheel * line_h * 25.0f;
            app->edit_scroll_to_cursor = false;
        }
    }

    int cursor_line = edit_find_line_for_pos(app, app->edit_cursor);
    float cursor_x = 0;
    edit_line_col(app, cursor_line, app->edit_cursor, font_size, &cursor_x, NULL);

    float view_h = area.height - 8.0f;
    float total_h = app->edit_line_count * line_h;
    float max_scroll = total_h - view_h;
    if (max_scroll < 0) max_scroll = 0;

    if (fabsf(app->edit_scroll_vel) > 0.05f) {
        app->edit_scroll += app->edit_scroll_vel * GetFrameTime();
        app->edit_scroll_vel *= 0.85f;
    } else app->edit_scroll_vel = 0;

    if (app->edit_scroll_to_cursor) {
        float cy = cursor_line * line_h;
        if (cy < app->edit_scroll) app->edit_scroll = cy;
        if (cy + line_h > app->edit_scroll + view_h) app->edit_scroll = cy + line_h - view_h;
        app->edit_scroll_to_cursor = false;
    }
    if (app->edit_scroll < 0) app->edit_scroll = 0;
    if (app->edit_scroll > max_scroll) app->edit_scroll = max_scroll;

    BeginScissorMode((int)area.x + 2, (int)area.y + 2, (int)area.width - 4, (int)area.height - 4);
    for (int i = 0; i < app->edit_line_count; i++) {
        float y = area.y + 6 + i * line_h - app->edit_scroll;
        if (y + line_h < area.y || y > area.y + area.height) continue;
        size_t s = app->edit_lines[i].start, e = app->edit_lines[i].end;
        if (app->edit_has_sel) {
            size_t ss = app->edit_sel_start, se = app->edit_sel_end;
            if (ss > se) { size_t t = ss; ss = se; se = t; }
            if (se > s && ss < e) {
                size_t a = ss > s ? ss : s, b = se < e ? se : e;
                float x1 = 0, x2 = 0;
                edit_line_col(app, i, a, font_size, &x1, NULL);
                edit_line_col(app, i, b, font_size, &x2, NULL);
                DrawRectangle((int)(area.x + 6 + x1), (int)y, (int)(x2 - x1), (int)line_h, (Color){ 50, 90, 150, 180 });
            }
        }
        size_t n = e - s;
        char *linebuf = (char*)malloc(n + 2);
        if (!linebuf) continue;
        size_t oi = 0;
        for (size_t k = s; k < e; k++) { if (app->edit_buf[k] != '\r') linebuf[oi++] = app->edit_buf[k]; }
        linebuf[oi] = '\0';
        DrawTextEx(g_font, linebuf, (Vector2){ area.x + 6, y }, fs, spacing, RAYWHITE);
        free(linebuf);
    }

    double t = GetTime() - app->edit_blink;
    bool blink_on = (((int)(t * 2.0)) % 2) == 0;
    if (blink_on) {
        float cy = area.y + 6 + cursor_line * line_h - app->edit_scroll;
        DrawRectangle((int)(area.x + 6 + cursor_x), (int)cy, 2, (int)fs + 2, RAYWHITE);
    }
    EndScissorMode();

    float btn_w = 140.0f, btn_h = 32.0f, gap = 12.0f;
    if (btn_w * 2 + gap + 32 > box.width) { btn_w = (box.width - gap - 32) * 0.5f; if (btn_w < 60) btn_w = 60; }
    Rectangle btn_save = { box.x + box.width - 16 - btn_w * 2 - gap, box.y + box.height - btn_h - 12, btn_w, btn_h };
    Rectangle btn_cancel = { box.x + box.width - 16 - btn_w, box.y + box.height - btn_h - 12, btn_w, btn_h };

    bool hov_save = CheckCollisionPointRec(mp, btn_save);
    bool hov_cancel = CheckCollisionPointRec(mp, btn_cancel);
    if (hov_save || hov_cancel) SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);

    DrawRectangleRounded(btn_save, 0.2f, 6, hov_save ? (Color){ 70, 140, 90, 255 } : (Color){ 55, 110, 75, 255 });
    ui_text_centered(app, T(app, "Сохранить", "Save"), btn_save, 16, RAYWHITE);
    DrawRectangleRounded(btn_cancel, 0.2f, 6, hov_cancel ? (Color){ 100, 65, 65, 255 } : (Color){ 70, 50, 50, 255 });
    ui_text_centered(app, T(app, "Отмена", "Cancel"), btn_cancel, 16, RAYWHITE);

    if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
        if (hov_save) { edit_save(app); return; }
        if (hov_cancel) { edit_close(app); return; }
    }
}

static CPRec *get_paste_record(CPStore *s) {
    CPRec *r = cprec_get_last_used(s);
    if (r) return r;
    CPRec *best = NULL;
    for (size_t i = 0; i < s->record_count; i++) {
        CPRec *x = s->records[i];
        if (!x || x->deleted) continue;
        if (!best || x->copied_at > best->copied_at) best = x;
    }
    return best;
}

static void use_record(App *app, CPRec *r, bool paste_now) {
    if (!r || r->deleted) return;
    cprec_use(&app->store, r->uuid);
    if (r->format == 1) sys_clipboard_set_image((const unsigned char*)r->text, r->text_len);
    else sys_clipboard_set_text(r->text);
    if (paste_now) sys_paste_to_prev();
}

static void on_sys_key(SysKeyEvent ev) {
    if (!g_app) return;

    if (ev == SYS_CLIPBOARD_CHANGED) {
        if (g_app->edit_open) return;

        if (sys_clipboard_has_image()) {
            size_t sz = 0;
            unsigned char *img = sys_clipboard_get_image(&sz);
            if (img && sz > 0) {
                char proc[CP_PROC_NAME_LEN] = "unknown";
                sys_get_foreground_process(proc, sizeof(proc));
                char uuid[CP_UUID_LEN];
                if (cprec_add_image(&g_app->store, img, sz, proc, uuid))
                    cprec_mark_last(&g_app->store, uuid);
                free(img);
                return;
            }
            free(img);
        }

        char *text = sys_clipboard_get_text();
        if (!text) return;
        // отбрасываем пустые и состоящие только из \r / пробелов
        bool has_visible = false;
        for (const char *p = text; *p; p++) {
            if (*p == '\r' || *p == '\n' || *p == ' ' || *p == '\t') continue;
            has_visible = true;
            break;
        }
        if (!has_visible) { free(text); return; }

        CPRec *existing = NULL;
        for (size_t i = 0; i < g_app->store.record_count; i++) {
            CPRec *r = g_app->store.records[i];
            if (r && !r->deleted && r->format == 0 && strcmp(r->text, text) == 0) { existing = r; break; }
        }
        if (existing) {
            cprec_mark_last(&g_app->store, existing->uuid);
            existing->copied_at = time(NULL);
            sys_get_foreground_process(existing->source_process, CP_PROC_NAME_LEN);
        } else {
            char proc[CP_PROC_NAME_LEN] = "unknown";
            sys_get_foreground_process(proc, sizeof(proc));
            char uuid[CP_UUID_LEN];
            if (cprec_add(&g_app->store, text, proc, uuid)) cprec_mark_last(&g_app->store, uuid);
        }
        free(text);
    }
    else if (ev == SYS_KEY_PASTE) {
        CPRec *r = get_paste_record(&g_app->store);
        if (r) {
            cprec_use(&g_app->store, r->uuid);
            if (r->format == 1) sys_clipboard_set_image((const unsigned char*)r->text, r->text_len);
            else sys_clipboard_set_text(r->text);
        }
    }
    else if (ev == SYS_KEY_OPEN_WINDOW) {
        if (!sys_is_window_visible()) { sys_show_window(); g_app->window_visible = true; }
        else sys_bring_own_to_front();
    }
}

static int count_visible(CPStore *s) {
    int n = 0;
    for (size_t i = 0; i < s->record_count; i++)
        if (s->records[i] && !s->records[i]->deleted) n++;
    return n;
}

static CPRec *visible_at_newest(CPStore *s, int idx) {
    int total = count_visible(s);
    int want = total - 1 - idx;
    int k = 0;
    for (size_t i = 0; i < s->record_count; i++) {
        CPRec *r = s->records[i];
        if (r && !r->deleted) { if (k == want) return r; k++; }
    }
    return NULL;
}

static int count_deleted(CPStore *s) {
    int n = 0;
    for (size_t i = 0; i < s->record_count; i++)
        if (s->records[i] && s->records[i]->deleted) n++;
    return n;
}

static CPRec *deleted_at(CPStore *s, int idx) {
    int k = 0;
    for (size_t i = 0; i < s->record_count; i++) {
        CPRec *r = s->records[i];
        if (r && r->deleted) { if (k == idx) return r; k++; }
    }
    return NULL;
}

static void draw_icon_button(App *app, Rectangle btn, const char *fallback, bool hover, Color base_col, int icon_kind) {
    Color bg = hover ? (Color){ 70, 74, 86, 255 } : base_col;
    DrawRectangleRounded(btn, 0.3f, 6, bg);
    if (hover) SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
    (void)fallback;

    Color c = RAYWHITE;
    float cx = btn.x + btn.width * 0.5f;
    float cy = btn.y + btn.height * 0.5f;
    float s = (btn.width < btn.height ? btn.width : btn.height) * 0.35f;
    float t = 2.0f;

    switch (icon_kind) {
        case 0:
            DrawLineEx((Vector2){ cx - s, cy }, (Vector2){ cx + s, cy }, t, c);
            DrawLineEx((Vector2){ cx, cy - s }, (Vector2){ cx, cy + s }, t, c);
            break;
        case 1:
            DrawCircleLines((int)cx, (int)cy, s, c);
            DrawCircle((int)cx, (int)cy, s * 0.35f, c);
            for (int i = 0; i < 8; i++) {
                float a = (float)i * (PI / 4.0f);
                float x1 = cx + cosf(a) * s;
                float y1 = cy + sinf(a) * s;
                float x2 = cx + cosf(a) * (s + 2.0f);
                float y2 = cy + sinf(a) * (s + 2.0f);
                DrawLineEx((Vector2){ x1, y1 }, (Vector2){ x2, y2 }, t, c);
            }
            break;
        case 2:
            DrawLineEx((Vector2){ cx - s, cy - s * 0.6f }, (Vector2){ cx + s, cy - s * 0.6f }, t, c);
            DrawRectangleLinesEx((Rectangle){ cx - s * 0.7f, cy - s * 0.4f, s * 1.4f, s * 1.4f }, t, c);
            DrawLineEx((Vector2){ cx - s * 0.3f, cy - s }, (Vector2){ cx + s * 0.3f, cy - s }, t, c);
            break;
        case 3:
            DrawLineEx((Vector2){ cx - s * 0.8f, cy - s * 0.8f }, (Vector2){ cx + s * 0.8f, cy + s * 0.8f }, t + 0.5f, c);
            DrawLineEx((Vector2){ cx - s * 0.8f, cy + s * 0.8f }, (Vector2){ cx + s * 0.8f, cy - s * 0.8f }, t + 0.5f, c);
            break;
        case 4:
            DrawCircleLines((int)cx, (int)cy, s, c);
            DrawLineEx((Vector2){ cx, cy - s * 0.45f }, (Vector2){ cx, cy + s * 0.55f }, t, c);
            DrawCircle((int)cx, (int)(cy - s * 0.75f), t * 0.9f, c);
            break;
        case 5:
            // домик/репозиторий: крыша + основание
            DrawLineEx((Vector2){ cx - s, cy - s * 0.2f }, (Vector2){ cx, cy - s }, t, c);
            DrawLineEx((Vector2){ cx, cy - s }, (Vector2){ cx + s, cy - s * 0.2f }, t, c);
            DrawRectangleLinesEx((Rectangle){ cx - s * 0.7f, cy - s * 0.2f, s * 1.4f, s * 1.0f }, t, c);
            break;
    }
}

static void multi_clear(App *app) {
    app->selected_count = 0;
    app->multi_select = false;
}

static bool multi_contains(App *app, const char *uuid) {
    for (size_t i = 0; i < app->selected_count; i++)
        if (strcmp(app->selected_uuids[i], uuid) == 0) return true;
    return false;
}

static void multi_toggle(App *app, const char *uuid) {
    for (size_t i = 0; i < app->selected_count; i++) {
        if (strcmp(app->selected_uuids[i], uuid) == 0) {
            free(app->selected_uuids[i]);
            for (size_t k = i; k + 1 < app->selected_count; k++)
                app->selected_uuids[k] = app->selected_uuids[k + 1];
            app->selected_count--;
            if (app->selected_count == 0) app->multi_select = false;
            return;
        }
    }
    if (app->selected_count == app->selected_cap) {
        size_t nc = app->selected_cap ? app->selected_cap * 2 : 16;
        char **na = (char**)realloc(app->selected_uuids, nc * sizeof(char*));
        if (!na) return;
        app->selected_uuids = na;
        app->selected_cap = nc;
    }
    app->selected_uuids[app->selected_count++] = _strdup(uuid);
    app->multi_select = true;
}

static void multi_delete_all(App *app) {
    for (size_t i = 0; i < app->selected_count; i++) {
        cprec_delete(&app->store, app->selected_uuids[i]);
    }
    multi_clear(app);
}

static void free_record_preview(CPRec *r) {
    if (r && r->preview_tex) {
        Texture2D *ptex = (Texture2D*)r->preview_tex;
        UnloadTexture(*ptex);
        free(ptex);
        r->preview_tex = NULL;
    }
}

typedef struct {
    unsigned int   biSize;
    int            biWidth;
    int            biHeight;
    unsigned short biPlanes;
    unsigned short biBitCount;
    unsigned int   biCompression;
    unsigned int   biSizeImage;
    int            biXPelsPerMeter;
    int            biYPelsPerMeter;
    unsigned int   biClrUsed;
    unsigned int   biClrImportant;
} BITMAPINFOHEADER_LOCAL;

static bool dib_to_texture(const unsigned char *dib, size_t dib_size, Texture2D *out_tex) {
    if (!dib || dib_size < sizeof(BITMAPINFOHEADER_LOCAL)) return false;

    const BITMAPINFOHEADER_LOCAL *bi = (const BITMAPINFOHEADER_LOCAL*)dib;
    if (bi->biSize < sizeof(BITMAPINFOHEADER_LOCAL)) return false;

    // Поддерживаем: BI_RGB (24/32), BI_BITFIELDS (32)
    if (bi->biCompression != 0 && bi->biCompression != 3) return false;
    if (bi->biBitCount != 24 && bi->biBitCount != 32) return false;

    int w = bi->biWidth;
    int h = bi->biHeight;
    bool top_down = (h < 0);
    if (h < 0) h = -h;
    if (w <= 0 || h <= 0) return false;

    // Защита от гигантских картинок
    if ((uint64_t)w * (uint64_t)h > (uint64_t)64 * 1024 * 1024) return false;

    int bpp = bi->biBitCount / 8;
    size_t header_size = bi->biSize;

    // Для BI_BITFIELDS после заголовка идут 3 (или 4) DWORD масок — их нужно пропустить
    if (bi->biCompression == 3) {
        size_t masks = 3;
        // если biSize == 40, маски идут сразу после; если больше — уже внутри заголовка
        if (bi->biSize == sizeof(BITMAPINFOHEADER_LOCAL)) header_size += masks * sizeof(unsigned int);
        else if (bi->biSize == sizeof(BITMAPINFOHEADER_LOCAL) + 4 * sizeof(unsigned int)) header_size = bi->biSize;
        else header_size += masks * sizeof(unsigned int);
    }

    size_t row_stride = ((size_t)w * bpp + 3) & ~3u;
    size_t pixels_size = row_stride * (size_t)h;
    if (header_size + pixels_size > dib_size) return false;

    const unsigned char *px = dib + header_size;

    Image img = GenImageColor(w, h, BLANK);
    if (!img.data) return false;

    unsigned char *dst = (unsigned char*)img.data;
    bool any_alpha = false;

    for (int y = 0; y < h; y++) {
        int src_y = top_down ? y : (h - 1 - y);
        const unsigned char *row = px + src_y * row_stride;
        unsigned char *drow = dst + (size_t)y * (size_t)w * 4;
        for (int x = 0; x < w; x++) {
            unsigned char b = row[x * bpp + 0];
            unsigned char g = row[x * bpp + 1];
            unsigned char r = row[x * bpp + 2];
            unsigned char a = (bpp == 4) ? row[x * bpp + 3] : 255;
            if (a != 0) any_alpha = true;
            drow[x * 4 + 0] = r;
            drow[x * 4 + 1] = g;
            drow[x * 4 + 2] = b;
            drow[x * 4 + 3] = a;
        }
    }

    // Для 32-бит с BI_BITFIELDS (или BI_RGB), если все alpha = 0 — считаем непрозрачной
    if (bpp == 4 && !any_alpha) {
        for (size_t i = 3; i < (size_t)w * (size_t)h * 4; i += 4)
            dst[i] = 255;
    }

    Texture2D tex = LoadTextureFromImage(img);
    UnloadImage(img);
    if (tex.id == 0) return false;
    SetTextureFilter(tex, TEXTURE_FILTER_BILINEAR);
    *out_tex = tex;
    return true;
}

static void draw_record_card(App *app, CPRec *r, Rectangle rect, bool hov, bool modal, bool over_menu, int index) {
    Color bg = hov ? (Color){ 48, 52, 62, 255 } : (Color){ 36, 39, 46, 255 };
    DrawRectangleRounded(rect, 0.15f, 6, bg);
    if (r->pinned) DrawRectangleRoundedLinesEx(rect, 0.15f, 6, 2.0f, (Color){ 240, 200, 60, 255 });

    float scale = ui_scale(app);
    float pad = app->compact_view ? 8.0f : 12.0f;
    float max_text_w = rect.width - pad * 2.0f - (r->pinned ? 20.0f : 0.0f);
    float title_sz = app->compact_view ? 15.0f : 18.0f;
    float meta_sz  = app->compact_view ? 12.0f : 14.0f;
    float title_y = rect.y + (app->compact_view ? 3.0f : 7.0f);
    float meta_y  = rect.y + (app->compact_view ? title_y - rect.y + title_sz * scale + 1.0f : 32.0f);

    if (r->format == 1) {
        // ленивая загрузка превью
        if (r->preview_tex == NULL && !r->preview_failed) {
            Texture2D tex = {0};
            if (dib_to_texture((const unsigned char*)r->text, r->text_len, &tex)) {
                Texture2D *ptex = (Texture2D*)malloc(sizeof(Texture2D));
                if (ptex) {
                    *ptex = tex;
                    r->preview_tex = ptex;
                    r->preview_w = tex.width;
                    r->preview_h = tex.height;
                } else {
                    UnloadTexture(tex);
                    r->preview_failed = true;
                }
            } else {
                r->preview_failed = true;
            }
        }

        if (r->preview_tex) {
            Texture2D *ptex = (Texture2D*)r->preview_tex;
            float avail_w = rect.width - pad * 2.0f;
            float avail_h = rect.height - pad * 2.0f - 18.0f; // 18px под meta-строку
            if (avail_h < 16.0f) avail_h = 16.0f;
            float sc = avail_w / (float)ptex->width;
            float sc_h = avail_h / (float)ptex->height;
            if (sc_h < sc) sc = sc_h;
            float dw = (float)ptex->width * sc;
            float dh = (float)ptex->height * sc;
            if (dw > avail_w) dw = avail_w;
            if (dh > avail_h) dh = avail_h;
            Rectangle src = { 0, 0, (float)ptex->width, (float)ptex->height };
            Rectangle dst = { rect.x + pad, rect.y + pad, dw, dh };
            DrawTexturePro(*ptex, src, dst, (Vector2){ 0, 0 }, 0.0f, RAYWHITE);
        } else {
            char ibuf[64];
            snprintf(ibuf, sizeof(ibuf), "<image> %zu bytes", r->text_len);
            ui_text(app, ibuf, rect.x + pad, title_y, title_sz, RAYWHITE);
        }
    } else if (r->text_len == 0) {
        ui_text(app, T(app, "<пусто>", "<empty>"), rect.x + pad, title_y, title_sz, (Color){ 130, 135, 145, 255 });
    } else {
        char single[1024], fitted[256];
        sanitize_preview(r->text, single, sizeof(single));
        fit_text(app, single, max_text_w, title_sz, fitted, sizeof(fitted));
        ui_text(app, fitted, rect.x + pad, title_y, title_sz, RAYWHITE);
    }

    char meta[256], meta_fit[256];
    snprintf(meta, sizeof(meta), "%s | %llu | %zu",
             r->source_process[0] ? r->source_process : "unknown",
             (unsigned long long)r->use_count, r->text_len);
    fit_text(app, meta, max_text_w, meta_sz, meta_fit, sizeof(meta_fit));
    float meta_y_draw = (r->format == 1) ? (rect.y + rect.height - 18.0f) : meta_y;
    ui_text(app, meta_fit, rect.x + pad, meta_y_draw, meta_sz, (Color){ 155, 160, 170, 255 });

    if (r->pinned) ui_text(app, "*", rect.x + rect.width - 22, rect.y + 4, 22, (Color){ 240, 200, 60, 255 });

    Vector2 mp = GetMousePosition();
    bool hovered = !modal && !over_menu && CheckCollisionPointRec(mp, rect);
    if (hovered) SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
    if (hovered && r->format == 1) app->hover_preview_index = index;

    bool ctrl_down = IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL);
    bool is_selected = multi_contains(app, r->uuid);

    if (is_selected) {
        DrawRectangleRoundedLinesEx(rect, 0.15f, 6, 2.0f, (Color){ 90, 160, 240, 255 });
    }

    if (hovered && IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
        if (ctrl_down) {
            multi_toggle(app, r->uuid);
        } else {
            multi_clear(app);
            app->selected = index;
            use_record(app, r, true);
            app->menu_open = false;
        }
    }
    if (hovered && IsMouseButtonPressed(MOUSE_RIGHT_BUTTON)) {
        app->menu_open = true; app->menu_index = index; app->menu_pos = mp;
    }
    if (hovered && (IsKeyDown(KEY_LEFT_CONTROL) || IsKeyDown(KEY_RIGHT_CONTROL)) && IsKeyPressed(KEY_X)) {
        if (r->format == 1) sys_clipboard_set_image((const unsigned char*)r->text, r->text_len);
        else sys_clipboard_set_text(r->text);
        if (!r->pinned) cprec_delete(&app->store, r->uuid);
    }
}

static Rectangle draw_adaptive_button(App *app, const char *label, float x, float y,
                                      float min_w, float h, Color bg, Color bg_hover,
                                      bool enabled, bool *clicked) {
    float text_w = ui_text_width(app, label, 16);
    float w = text_w + 28.0f;
    if (w < min_w) w = min_w;
    if (x + w > GetScreenWidth() - 8.0f) { w = GetScreenWidth() - 8.0f - x; if (w < 40.0f) w = 40.0f; }
    Rectangle btn = { x, y, w, h };
    bool hov = enabled && CheckCollisionPointRec(GetMousePosition(), btn);
    DrawRectangleRounded(btn, 0.2f, 6, hov ? bg_hover : bg);
    ui_text_centered(app, label, btn, 16, RAYWHITE);
    if (hov) SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
    if (clicked) *clicked = (hov && IsMouseButtonPressed(MOUSE_LEFT_BUTTON));
    return btn;
}

static int draw_vscrollbar(App *app, Rectangle area, int scroll, int max_scroll,
                           float content_h, float total_h) {
    if (max_scroll <= 0) return scroll;

    float bar_w = 10.0f;
    float hit_w = 16.0f;
    float bar_x = area.x + area.width + 2.0f;
    float bar_y = area.y;
    float bar_h = area.height;

    Rectangle track_hit = { bar_x - 3.0f, bar_y, hit_w, bar_h };
    DrawRectangleRounded((Rectangle){ bar_x, bar_y, bar_w, bar_h }, 0.5f, 4, (Color){ 40, 44, 54, 255 });

    float frac = (total_h > 0) ? (content_h / total_h) : 1.0f;
    if (frac > 1.0f) frac = 1.0f;
    float thumb_h = bar_h * frac;
    if (thumb_h < 24.0f) thumb_h = 24.0f;
    if (thumb_h > bar_h) thumb_h = bar_h;

    float t = (max_scroll > 0) ? ((float)scroll / (float)max_scroll) : 0.0f;
    float thumb_y = bar_y + (bar_h - thumb_h) * t;
    Rectangle thumb = { bar_x, thumb_y, bar_w, thumb_h };

    Vector2 mp = GetMousePosition();
    bool hov_thumb = CheckCollisionPointRec(mp, thumb);
    bool hov_track = CheckCollisionPointRec(mp, track_hit);

    // Начало перетаскивания: клик по ползунку ИЛИ по треку
    if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && (hov_thumb || hov_track)) {
        app->vscroll_dragging = true;
        app->drag_axis = 1;
        if (hov_thumb) {
            app->drag_grab_offset = mp.y - thumb_y;
        } else {
            // клик по треку — центрируем ползунок на курсоре
            app->drag_grab_offset = thumb_h * 0.5f;
            float rel = (mp.y - bar_y - app->drag_grab_offset) / (bar_h - thumb_h);
            if (rel < 0) rel = 0;
            if (rel > 1) rel = 1;
            scroll = (int)(rel * max_scroll);
            thumb_y = bar_y + (bar_h - thumb_h) * rel;
            thumb.y = thumb_y;
        }
    }

    if (app->vscroll_dragging) {
        if (IsMouseButtonDown(MOUSE_LEFT_BUTTON)) {
            float new_thumb_y = mp.y - app->drag_grab_offset;
            float rel = (new_thumb_y - bar_y) / (bar_h - thumb_h);
            if (rel < 0) rel = 0;
            if (rel > 1) rel = 1;
            scroll = (int)(rel * max_scroll);
            thumb_y = bar_y + (bar_h - thumb_h) * rel;
            thumb.y = thumb_y;
            hov_thumb = true;
        } else {
            app->vscroll_dragging = false;
            app->drag_axis = 0;
        }
    }

    if (hov_thumb || (app->vscroll_dragging && IsMouseButtonDown(MOUSE_LEFT_BUTTON))) {
        SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
    }
    DrawRectangleRounded(thumb, 0.5f, 4, (hov_thumb || app->vscroll_dragging) ? (Color){ 120, 130, 150, 255 } : (Color){ 80, 90, 110, 255 });

    return scroll;
}

static int draw_hscrollbar(App *app, Rectangle area, int hscroll, int max_hscroll,
                           float content_w, float total_w) {
    if (max_hscroll <= 0) return hscroll;

    float bar_h = 10.0f;
    float hit_h = 16.0f;
    float bar_x = area.x;
    float bar_y = area.y + area.height + 2.0f;
    float bar_w = area.width;

    Rectangle track_hit = { bar_x, bar_y - 3.0f, bar_w, hit_h };
    DrawRectangleRounded((Rectangle){ bar_x, bar_y, bar_w, bar_h }, 0.5f, 4, (Color){ 40, 44, 54, 255 });

    float frac = (total_w > 0) ? (content_w / total_w) : 1.0f;
    if (frac > 1.0f) frac = 1.0f;
    float thumb_w = bar_w * frac;
    if (thumb_w < 24.0f) thumb_w = 24.0f;
    if (thumb_w > bar_w) thumb_w = bar_w;

    float t = (max_hscroll > 0) ? ((float)hscroll / (float)max_hscroll) : 0.0f;
    float thumb_x = bar_x + (bar_w - thumb_w) * t;
    Rectangle thumb = { thumb_x, bar_y, thumb_w, bar_h };

    Vector2 mp = GetMousePosition();
    bool hov_thumb = CheckCollisionPointRec(mp, thumb);
    bool hov_track = CheckCollisionPointRec(mp, track_hit);

    if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && (hov_thumb || hov_track)) {
        app->hscroll_dragging = true;
        app->drag_axis = 2;
        if (hov_thumb) {
            app->drag_grab_offset = mp.x - thumb_x;
        } else {
            app->drag_grab_offset = thumb_w * 0.5f;
            float rel = (mp.x - bar_x - app->drag_grab_offset) / (bar_w - thumb_w);
            if (rel < 0) rel = 0;
            if (rel > 1) rel = 1;
            hscroll = (int)(rel * max_hscroll);
            thumb_x = bar_x + (bar_w - thumb_w) * rel;
            thumb.x = thumb_x;
        }
    }

    if (app->hscroll_dragging) {
        if (IsMouseButtonDown(MOUSE_LEFT_BUTTON)) {
            float new_thumb_x = mp.x - app->drag_grab_offset;
            float rel = (new_thumb_x - bar_x) / (bar_w - thumb_w);
            if (rel < 0) rel = 0;
            if (rel > 1) rel = 1;
            hscroll = (int)(rel * max_hscroll);
            thumb_x = bar_x + (bar_w - thumb_w) * rel;
            thumb.x = thumb_x;
            hov_thumb = true;
        } else {
            app->hscroll_dragging = false;
            app->drag_axis = 0;
        }
    }

    if (hov_thumb || (app->hscroll_dragging && IsMouseButtonDown(MOUSE_LEFT_BUTTON))) {
        SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
    }
    DrawRectangleRounded(thumb, 0.5f, 4, (hov_thumb || app->hscroll_dragging) ? (Color){ 120, 130, 150, 255 } : (Color){ 80, 90, 110, 255 });

    return hscroll;
}

static void draw_ui(App *app) {
    int sw = GetScreenWidth();
    int sh = GetScreenHeight();
    SetMouseCursor(MOUSE_CURSOR_DEFAULT);
    app->hover_preview_index = -1;

    bool modal = app->edit_open || app->stats_open || app->photo_preview_open;

    if (!IsMouseButtonDown(MOUSE_LEFT_BUTTON)) {
        app->vscroll_dragging = false;
        app->hscroll_dragging = false;
        app->drag_axis = 0;
    }

    if (IsKeyPressed(KEY_ESCAPE)) {
        if (app->edit_open) edit_close(app);
        else if (app->stats_open) app->stats_open = false;
        else if (app->photo_preview_open) app->photo_preview_open = false;
    }

    if (!modal && app->selected_count > 0 && IsKeyPressed(KEY_DELETE)) {
        multi_delete_all(app);
    }
    ClearBackground((Color){ 24, 26, 31, 255 });

    int top_h = 48;
    DrawRectangle(0, 0, sw, top_h, (Color){ 34, 37, 44, 255 });

    Rectangle btn_add = { 8, 8, 32, 32 };
    Rectangle btn_set = { 48, 8, 32, 32 };
    Rectangle btn_del = { 88, 8, 32, 32 };
    Rectangle btn_lic = { 128, 8, 32, 32 };
    Rectangle btn_gh = { (float)sw - 80, 8, 32, 32 };
    Rectangle btn_close = { (float)sw - 40, 8, 32, 32 };

    Vector2 mp = GetMousePosition();
    bool hov_add = CheckCollisionPointRec(mp, btn_add);
    bool hov_set = CheckCollisionPointRec(mp, btn_set);
    bool hov_del = CheckCollisionPointRec(mp, btn_del);
    bool hov_lic = CheckCollisionPointRec(mp, btn_lic);
    bool hov_gh = CheckCollisionPointRec(mp, btn_gh);
    bool hov_cls = CheckCollisionPointRec(mp, btn_close);

    draw_icon_button(app, btn_add, "+", hov_add, (Color){ 50, 54, 64, 255 }, 0);
    draw_icon_button(app, btn_set, "*", hov_set, (Color){ 50, 54, 64, 255 }, 1);
    draw_icon_button(app, btn_del, "D", hov_del, (Color){ 50, 54, 64, 255 }, 2);
    draw_icon_button(app, btn_lic, "i", hov_lic, (Color){ 50, 54, 64, 255 }, 4);
    draw_icon_button(app, btn_gh, "gh", hov_gh, (Color){ 50, 54, 64, 255 }, 5);
    draw_icon_button(app, btn_close, "x", hov_cls, (Color){ 70, 40, 40, 255 }, 3);

    // Кнопка массового удаления при мультивыборе
    if (app->selected_count > 0 && !modal) {
        char label[64];
        snprintf(label, sizeof(label), "%s (%zu)",
                 T(app, "Удалить выбранные", "Delete selected"),
                 app->selected_count);
        Rectangle btn_multi = { 128, 8, 0, 32 };
        bool clicked = false;
        float tw = ui_text_width(app, label, 14);
        btn_multi.width = tw + 24.0f;
        bool hov_m = CheckCollisionPointRec(mp, btn_multi);
        if (hov_m) SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
        DrawRectangleRounded(btn_multi, 0.3f, 6,
            hov_m ? (Color){ 160, 40, 40, 255 } : (Color){ 120, 30, 30, 255 });
        ui_text_centered(app, label, btn_multi, 14, RAYWHITE);
        clicked = hov_m && IsMouseButtonPressed(MOUSE_LEFT_BUTTON);
        if (clicked) {
            multi_delete_all(app);
            app->menu_open = false;
        }
    }

    if (!modal) {
        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
            if (mp.y < top_h &&
                !CheckCollisionPointRec(mp, btn_add) &&
                !CheckCollisionPointRec(mp, btn_set) &&
                !CheckCollisionPointRec(mp, btn_del) &&
                !CheckCollisionPointRec(mp, btn_gh) &&
                !CheckCollisionPointRec(mp, btn_close)) {
                app->dragging = true; app->drag_offset = mp;
            }
        }
        if (app->dragging) {
            if (IsMouseButtonDown(MOUSE_LEFT_BUTTON)) {
                Vector2 pos = GetWindowPosition();
                SetWindowPosition((int)(pos.x + mp.x - app->drag_offset.x),
                                  (int)(pos.y + mp.y - app->drag_offset.y));
            } else app->dragging = false;
        }
        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
            if (CheckCollisionPointRec(mp, btn_add)) {
                char uuid[CP_UUID_LEN];
                const char *def = T(app, "Новая запись", "New note");
                if (cprec_add(&app->store, def, "manual", uuid)) {
                    edit_start(app, uuid);
                }
            }
            if (CheckCollisionPointRec(mp, btn_set)) {
                app->view = (app->view == VIEW_SETTINGS) ? VIEW_LIST : VIEW_SETTINGS;
                app->menu_open = false;
                multi_clear(app);
                app->scroll = 0; app->scroll_vel = 0;
                app->settings_scroll = 0; app->settings_scroll_vel = 0;
            }
            if (CheckCollisionPointRec(mp, btn_del)) {
                app->view = (app->view == VIEW_DELETED) ? VIEW_LIST : VIEW_DELETED;
                app->menu_open = false;
                multi_clear(app);
                app->scroll = 0; app->scroll_vel = 0;
            }
            if (CheckCollisionPointRec(mp, btn_lic)) {
                app->view = (app->view == VIEW_LICENSES) ? VIEW_LIST : VIEW_LICENSES;
                app->menu_open = false;
                app->license_scroll = 0;
                app->license_scroll_vel = 0;
                multi_clear(app);
            }
            if (CheckCollisionPointRec(mp, btn_close)) {
                sys_hide_window(); app->window_visible = false;
            }
            if (CheckCollisionPointRec(mp, btn_gh)) {
                sys_open_url("https://github.com/iamtowvee/bcw/");
            }
        }
    }

    Rectangle menu = {0};
    bool has_menu = !modal && app->menu_open;
    if (has_menu) {
        int item_count = 7; float ih = 26.0f; int mw = 220; int mh = (int)(item_count * ih + 8);
        menu = (Rectangle){ app->menu_pos.x, app->menu_pos.y, (float)mw, (float)mh };
        if (menu.x + menu.width > sw) menu.x = sw - menu.width;
        if (menu.y + menu.height > sh) menu.y = sh - menu.height;
    }
    bool over_menu = has_menu && CheckCollisionPointRec(mp, menu);

    if (app->view == VIEW_LIST) {
        int list_y = top_h + 8;
        int visible_count = count_visible(&app->store);
        float sb_w = 14.0f;

        if (app->layout_mode == LAYOUT_LIST) {
            int row_h = app->compact_view ? 42 : 64;
            float area_w = (float)sw - sb_w - 2.0f;
            float area_h = (float)sh - list_y - 2.0f;

            if (!modal && !over_menu) {
                float wheel = GetMouseWheelMove();
                if (wheel != 0) app->scroll_vel = -wheel * 60.0f;
            }
            if (!modal) {
                if (fabsf(app->scroll_vel) > 0.05f) {
                    app->scroll += (int)(app->scroll_vel * GetFrameTime() * 10.0f);
                    app->scroll_vel *= 0.85f;
                } else app->scroll_vel = 0;
                if (app->scroll < 0) app->scroll = 0;
                int max_scroll = visible_count * row_h - (int)area_h;
                if (max_scroll < 0) max_scroll = 0;
                if (app->scroll > max_scroll) app->scroll = max_scroll;
            }

            BeginScissorMode(0, list_y, (int)area_w, (int)area_h);
            for (int i = 0; i < visible_count; i++) {
                CPRec *r = visible_at_newest(&app->store, i);
                if (!r) continue;
                int y = list_y + i * row_h - app->scroll;
                if (y + row_h < list_y || y > sh) continue;
                Rectangle row = { 8, (float)y, area_w - 16, (float)row_h - 6 };
                bool hov = !modal && !over_menu && CheckCollisionPointRec(mp, row);
                draw_record_card(app, r, row, hov, modal, over_menu, i);
            }
            EndScissorMode();

            {
                Rectangle area = { 0, (float)list_y, area_w, area_h };
                int total_h = visible_count * row_h;
                int max_scroll = total_h - (int)area_h;
                if (max_scroll < 0) max_scroll = 0;
                app->scroll = draw_vscrollbar(app, area, app->scroll, max_scroll, area_h, (float)total_h);
            }
        } else {
            int gap = 8;
            float tile_w = app->compact_view ? 160.0f : 230.0f;
            float area_w = (float)sw - sb_w - 2.0f;
            float area_h = (float)sh - list_y - 2.0f;
            int cols = ((int)area_w - 16 + gap) / (int)(tile_w + gap);
            if (cols < 1) cols = 1;
            tile_w = ((int)area_w - 16 - (cols - 1) * gap) / (float)cols;
            int tile_h = app->compact_view ? 46 : 74;
            int total_rows = (visible_count + cols - 1) / cols;
            int total_h = total_rows * (tile_h + gap);

            if (!modal && !over_menu) {
                float wheel = GetMouseWheelMove();
                if (wheel != 0) app->scroll_vel = -wheel * 60.0f;
            }
            if (!modal) {
                if (fabsf(app->scroll_vel) > 0.05f) {
                    app->scroll += (int)(app->scroll_vel * GetFrameTime() * 10.0f);
                    app->scroll_vel *= 0.85f;
                } else app->scroll_vel = 0;
                if (app->scroll < 0) app->scroll = 0;
                int max_scroll = total_h - (int)area_h;
                if (max_scroll < 0) max_scroll = 0;
                if (app->scroll > max_scroll) app->scroll = max_scroll;
            }

            BeginScissorMode(0, list_y, (int)area_w, (int)area_h);
            for (int i = 0; i < visible_count; i++) {
                CPRec *r = visible_at_newest(&app->store, i);
                if (!r) continue;
                int row = i / cols;
                int col = i % cols;
                int x = 8 + col * ((int)tile_w + gap);
                int y = list_y + row * (tile_h + gap) - app->scroll;
                if (y + tile_h < list_y || y > sh) continue;
                Rectangle tile = { (float)x, (float)y, tile_w, (float)tile_h };
                bool hov = !modal && !over_menu && CheckCollisionPointRec(mp, tile);
                draw_record_card(app, r, tile, hov, modal, over_menu, i);
            }
            EndScissorMode();

            {
                Rectangle area = { 0, (float)list_y, area_w, area_h };
                int max_scroll = total_h - (int)area_h;
                if (max_scroll < 0) max_scroll = 0;
                app->scroll = draw_vscrollbar(app, area, app->scroll, max_scroll, area_h, (float)total_h);
            }
        }

        if (has_menu) {
            CPRec *r = visible_at_newest(&app->store, app->menu_index);
            if (!r) app->menu_open = false;
            else {
                const char *items_ru[8] = {
                    "Использовать", "Вставить как последнюю", "Добавить в категорию",
                    "Изменить", r->format == 1 ? "Просмотр фото" : "Статистика",
                    r->pinned ? "Открепить" : "Закрепить", "Удалить", ""
                };
                const char *items_en[8] = {
                    "Use", "Paste as last", "Add to category",
                    "Edit", r->format == 1 ? "Photo Preview" : "Stats",
                    r->pinned ? "Unpin" : "Pin", "Delete", ""
                };
                const char **items = (app->ui_lang == LANG_EN) ? items_en : items_ru;
                int item_count = 7; float ih = 26.0f;

                DrawRectangleRounded(menu, 0.1f, 6, (Color){ 44, 48, 58, 255 });
                DrawRectangleRoundedLinesEx(menu, 0.1f, 6, 1.0f, (Color){ 80, 86, 100, 255 });

                for (int i = 0; i < item_count; i++) {
                    Rectangle it = { menu.x + 4, menu.y + 4 + i * ih, menu.width - 8, ih };
                    bool hov = CheckCollisionPointRec(mp, it);
                    if (hov) SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
                    if (hov) DrawRectangleRounded(it, 0.1f, 4, (Color){ 70, 76, 90, 255 });
                    ui_text(app, items[i], it.x + 8, text_y_center(it.y, it.height, 14, ui_scale(app)), 14, RAYWHITE);

                    if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && hov) {
                        switch (i) {
                            case 0: use_record(app, r, true); break;
                            case 1: use_record(app, r, false); break;
                            case 2: break;
                            case 3:
                                if (r->format == 0) edit_start(app, r->uuid);
                                break;
                            case 4: {
                                if (r->format == 1) {
                                    strncpy(app->photo_preview_uuid, r->uuid, CP_UUID_LEN);
                                    app->photo_preview_open = true;
                                    break;
                                }
                                char tbuf[64];
                                time_t tt = r->copied_at;
                                struct tm *lt = localtime(&tt);
                                if (lt) strftime(tbuf, sizeof(tbuf), "%Y-%m-%d %H:%M:%S", lt);
                                else strcpy(tbuf, "?");
                                snprintf(app->stats_text, sizeof(app->stats_text),
                                         "%s: %llu\n%s: %zu\n%s: %s\n%s: %s",
                                         T(app, "Использований", "Uses"), (unsigned long long)r->use_count,
                                         T(app, "Символов", "Chars"), r->text_len,
                                         T(app, "Процесс", "Process"), r->source_process[0] ? r->source_process : "unknown",
                                         T(app, "Скопировано", "Copied"), tbuf);
                                app->stats_open = true;
                                break;
                            }
                            case 5:
                                if (r->pinned) cprec_unpin(&app->store, r->uuid);
                                else cprec_pin(&app->store, r->uuid);
                                break;
                            case 6: cprec_delete(&app->store, r->uuid); break;
                        }
                        app->menu_open = false;
                    }
                }
                if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && !over_menu) app->menu_open = false;
            }
        }
    }
    else if (app->view == VIEW_DELETED) {
        int list_y = top_h + 8;
        int row_h = app->compact_view ? 42 : 64;
        int del_count = count_deleted(&app->store);
        float sb_w = 14.0f;
        float area_w = (float)sw - sb_w - 2.0f;
        float area_h = (float)sh - list_y - 2.0f;

        if (!modal) {
            float wheel = GetMouseWheelMove();
            if (wheel != 0) app->scroll_vel = -wheel * 60.0f;
            if (fabsf(app->scroll_vel) > 0.05f) {
                app->scroll += (int)(app->scroll_vel * GetFrameTime() * 10.0f);
                app->scroll_vel *= 0.85f;
            } else app->scroll_vel = 0;
            if (app->scroll < 0) app->scroll = 0;
            int max_scroll = del_count * row_h - (int)area_h;
            if (max_scroll < 0) max_scroll = 0;
            if (app->scroll > max_scroll) app->scroll = max_scroll;
        }
        BeginScissorMode(0, list_y, (int)area_w, (int)area_h);
        for (int i = 0; i < del_count; i++) {
            CPRec *r = deleted_at(&app->store, i);
            if (!r) continue;
            int y = list_y + i * row_h - app->scroll;
            if (y + row_h < list_y || y > sh) continue;
            Rectangle row = { 8, (float)y, area_w - 16, (float)row_h - 6 };
            bool hov = !modal && CheckCollisionPointRec(mp, row);
            if (hov && r->format == 1) app->hover_preview_index = i;
            Color bg = hov ? (Color){ 48, 52, 62, 255 } : (Color){ 36, 39, 46, 255 };
            DrawRectangleRounded(row, 0.15f, 6, bg);

            // Резервируем 20px внизу под текст "клик чтобы восстановить"
            float img_h = row.height - 22.0f;
            if (img_h < 10.0f) img_h = 10.0f;

            if (r->format == 1) {
                if (r->preview_tex == NULL && !r->preview_failed) {
                    Texture2D tex = {0};
                    if (dib_to_texture((const unsigned char*)r->text, r->text_len, &tex)) {
                        Texture2D *ptex = (Texture2D*)malloc(sizeof(Texture2D));
                        if (ptex) { *ptex = tex; r->preview_tex = ptex; r->preview_w = tex.width; r->preview_h = tex.height; }
                        else { UnloadTexture(tex); r->preview_failed = true; }
                    } else r->preview_failed = true;
                }
                if (r->preview_tex) {
                    Texture2D *ptex = (Texture2D*)r->preview_tex;
                    float avail_w = row.width - 24.0f;
                    float avail_h = img_h;
                    float sc = avail_w / (float)ptex->width;
                    float sc_h = avail_h / (float)ptex->height;
                    if (sc_h < sc) sc = sc_h;
                    float dw = ptex->width * sc, dh = ptex->height * sc;
                    Rectangle src = { 0, 0, (float)ptex->width, (float)ptex->height };
                    Rectangle dst = { row.x + 12, row.y + 4, dw, dh };
                    DrawTexturePro(*ptex, src, dst, (Vector2){ 0, 0 }, 0.0f, RAYWHITE);
                } else {
                    char single[64];
                    snprintf(single, sizeof(single), "<image> %zu bytes", r->text_len);
                    ui_text(app, single, row.x + 12, row.y + 6, 18, (Color){ 170, 175, 185, 255 });
                }
            } else {
                char single[1024], fitted[256];
                sanitize_preview(r->text, single, sizeof(single));
                fit_text(app, single, row.width - 24.0f, 18, fitted, sizeof(fitted));
                ui_text(app, fitted, row.x + 12, row.y + 6, 18, (Color){ 170, 175, 185, 255 });
            }

            // Текст в самом низу карточки, под картинкой
            ui_text(app, T(app, "клик чтобы восстановить", "click to restore"),
                    row.x + 12, row.y + row.height - 18.0f, 12, (Color){ 110, 150, 110, 255 });

            if (!modal && IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && hov)
                cprec_restore(&app->store, r->uuid);
        }
        EndScissorMode();

        {
            Rectangle area = { 0, (float)list_y, area_w, area_h };
            int total_h = del_count * row_h;
            int max_scroll = total_h - (int)area_h;
            if (max_scroll < 0) max_scroll = 0;
            app->scroll = draw_vscrollbar(app, area, app->scroll, max_scroll, area_h, (float)total_h);
        }
    }
    else if (app->view == VIEW_LICENSES) {
        int list_y = top_h + 8;
        int sh2 = GetScreenHeight();

        float pad_x = 16.0f;
        float pad_bottom = 16.0f;
        float scrollbar_w = 12.0f;
        float scrollbar_h = 12.0f;
        float tabs_h = 36.0f;
        float content_w = (float)sw - pad_x * 2.0f - scrollbar_w - 4.0f;
        float content_h = (float)sh2 - list_y - tabs_h - pad_bottom - scrollbar_h - 4.0f;
        if (content_w < 40.0f) content_w = 40.0f;
        if (content_h < 40.0f) content_h = 40.0f;

        float font_size = 16.0f;
        float line_h = font_size * ui_scale(app) + 6.0f;

        const char *text = NULL;
        if (app->license_tab == 0) {
            text =
                "MIT License\n"
                "\n"
                "Copyright (c) 2026 iamtowvee\n"
                "\n"
                "Permission is hereby granted, free of charge, to any person obtaining a copy\n"
                "of this software and associated documentation files (the \"Software\"), to deal\n"
                "in the Software without restriction, including without limitation the rights\n"
                "to use, copy, modify, merge, publish, distribute, sublicense, and/or sell\n"
                "copies of the Software, and to permit persons to whom the Software is\n"
                "furnished to do so, subject to the following conditions:\n"
                "\n"
                "The above copyright notice and this permission notice shall be included in all\n"
                "copies or substantial portions of the Software.\n"
                "\n"
                "THE SOFTWARE IS PROVIDED \"AS IS\", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR\n"
                "IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,\n"
                "FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE\n"
                "AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER\n"
                "LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM,\n"
                "OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE\n"
                "SOFTWARE.\n";
        } else {
            text =
                "Copyright (c) 2013-2026 Ramon Santamaria (@raysan5)\n"
                "\n"
                "This software is provided \"as-is\", without any express or implied warranty.\n"
                "In no event will the authors be held liable for any damages arising from the use\n"
                "of this software.\n"
                "\n"
                "Permission is granted to anyone to use this software for any purpose, including\n"
                "commercial applications, and to alter it and redistribute it freely, subject to\n"
                "the following restrictions:\n"
                "\n"
                "  1. The origin of this software must not be misrepresented; you must not claim\n"
                "     that you wrote the original software. If you use this software in a product,\n"
                "     an acknowledgment in the product documentation would be appreciated but is\n"
                "     not required.\n"
                "\n"
                "  2. Altered source versions must be plainly marked as such, and must not be\n"
                "     misrepresented as being the original software.\n"
                "\n"
                "  3. This notice may not be removed or altered from any source distribution.\n";
        }

        int line_count = 1;
        float max_line_w = 0;
        {
            const char *p = text;
            const char *line_start = p;
            while (*p) {
                if (*p == '\n') {
                    size_t n = (size_t)(p - line_start);
                    char tmp[1024];
                    if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
                    memcpy(tmp, line_start, n);
                    tmp[n] = '\0';
                    float w = measure_substr(font_size, ui_scale(app), 1.0f, tmp, strlen(tmp));
                    if (w > max_line_w) max_line_w = w;
                    line_count++;
                    p++;
                    line_start = p;
                } else p++;
            }
            size_t n = (size_t)(p - line_start);
            char tmp[1024];
            if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
            memcpy(tmp, line_start, n);
            tmp[n] = '\0';
            float w = measure_substr(font_size, ui_scale(app), 1.0f, tmp, strlen(tmp));
            if (w > max_line_w) max_line_w = w;
        }

        float total_h = line_count * line_h;
        float total_w = max_line_w;

        Vector2 wheel = GetMouseWheelMoveV();
        bool shift_down = IsKeyDown(KEY_LEFT_SHIFT) || IsKeyDown(KEY_RIGHT_SHIFT);
        if (!modal) {
            if (wheel.x != 0 || (wheel.y != 0 && shift_down)) {
                float dx = (wheel.x != 0 ? wheel.x : wheel.y);
                app->license_hscroll_vel = -dx * 60.0f;
            } else if (wheel.y != 0) {
                app->license_scroll_vel = -wheel.y * 60.0f;
            }
            if (fabsf(app->license_scroll_vel) > 0.05f) {
                app->license_scroll += (int)(app->license_scroll_vel * GetFrameTime() * 10.0f);
                app->license_scroll_vel *= 0.85f;
            } else app->license_scroll_vel = 0;
            if (fabsf(app->license_hscroll_vel) > 0.05f) {
                app->license_hscroll += (int)(app->license_hscroll_vel * GetFrameTime() * 10.0f);
                app->license_hscroll_vel *= 0.85f;
            } else app->license_hscroll_vel = 0;
        }

        float max_vscroll = total_h - content_h;
        if (max_vscroll < 0) max_vscroll = 0;
        float max_hscroll = total_w - content_w;
        if (max_hscroll < 0) max_hscroll = 0;

        if (app->license_scroll < 0) app->license_scroll = 0;
        if (app->license_scroll > max_vscroll) app->license_scroll = (int)max_vscroll;
        if (app->license_hscroll < 0) app->license_hscroll = 0;
        if (app->license_hscroll > max_hscroll) app->license_hscroll = (int)max_hscroll;

        const char *tab_labels[2] = { "MIT License", "Zlib License" };
        float tab_x = pad_x;
        float tab_y = (float)list_y;
        for (int i = 0; i < 2; i++) {
            float tw = ui_text_width(app, tab_labels[i], 14) + 24.0f;
            Rectangle tab = { tab_x, tab_y, tw, 28 };
            bool active = (app->license_tab == i);
            bool hov = !modal && CheckCollisionPointRec(mp, tab);
            if (hov) SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
            DrawRectangleRounded(tab, 0.2f, 6,
                active ? (Color){ 70, 110, 170, 255 } :
                         (hov ? (Color){ 70, 74, 86, 255 } : (Color){ 50, 54, 64, 255 }));
            ui_text_centered(app, tab_labels[i], tab, 14, RAYWHITE);
            if (!modal && IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && hov) {
                app->license_tab = i;
                app->license_scroll = 0;
                app->license_scroll_vel = 0;
                app->license_hscroll = 0;
                app->license_hscroll_vel = 0;
            }
            tab_x += tw + 8.0f;
        }

        Rectangle area = { pad_x, tab_y + tabs_h, content_w, content_h };
        DrawRectangleRounded(area, 0.05f, 4, (Color){ 28, 31, 38, 255 });
        DrawRectangleRoundedLinesEx(area, 0.05f, 4, 1.0f, (Color){ 70, 76, 90, 255 });

        BeginScissorMode((int)area.x + 2, (int)area.y + 2, (int)area.width - 4, (int)area.height - 4);
        {
            const char *p = text;
            float ly = area.y + 6.0f - (float)app->license_scroll;
            while (*p) {
                const char *nl = strchr(p, '\n');
                size_t n = nl ? (size_t)(nl - p) : strlen(p);
                char tmp[1024];
                if (n >= sizeof(tmp)) n = sizeof(tmp) - 1;
                memcpy(tmp, p, n);
                tmp[n] = '\0';
                if (ly + line_h >= area.y && ly <= area.y + area.height) {
                    ui_text(app, tmp, area.x + 6.0f - (float)app->license_hscroll, ly, font_size, (Color){ 220, 225, 235, 255 });
                }
                ly += line_h;
                if (!nl) break;
                p = nl + 1;
            }
        }
        EndScissorMode();

        {
            Rectangle area_sb = { pad_x, tab_y + tabs_h, content_w, content_h };
            int s = draw_vscrollbar(app, area_sb, app->license_scroll, (int)max_vscroll,
                                    content_h, total_h);
            app->license_scroll = s;

            int hs = draw_hscrollbar(app, area_sb, app->license_hscroll, (int)max_hscroll,
                                     content_w, total_w);
            app->license_hscroll = hs;
        }
    }
    else {
        int list_y = top_h + 8;
        float sb_w = 14.0f;
        float area_w = (float)sw - sb_w - 12.0f;
        float area_h = (float)sh - list_y - 12.0f;
        if (area_w < 40.0f) area_w = 40.0f;
        if (area_h < 40.0f) area_h = 40.0f;

        if (!modal) {
            float wheel = GetMouseWheelMove();
            if (wheel != 0) app->settings_scroll_vel = -wheel * 60.0f;
            if (fabsf(app->settings_scroll_vel) > 0.05f) {
                app->settings_scroll += (int)(app->settings_scroll_vel * GetFrameTime() * 10.0f);
                app->settings_scroll_vel *= 0.85f;
            } else app->settings_scroll_vel = 0;
        }

        BeginScissorMode(0, list_y, (int)area_w + 12, (int)area_h);
        float pad_x = 16.0f;
        float y = (float)list_y - app->settings_scroll;
        float avail_w = area_w - pad_x * 2.0f;
        bool narrow = (avail_w < 360.0f);
        float row_h = 44.0f;

        ui_text(app, T(app, "Настройки", "Settings"), pad_x, y, 22, RAYWHITE);
        y += 40;

        // Restore session
        if (!narrow) {
            ui_text(app, T(app, "Восстановление сессии:", "Restore session:"), pad_x, y + 6, 16, RAYWHITE);
            bool clicked = false;
            draw_adaptive_button(app, app->store.restore_session ? T(app, "Да", "Yes") : T(app, "Нет", "No"),
                                 pad_x + avail_w - 96.0f, y, 80, 28,
                                 app->store.restore_session ? (Color){ 60, 140, 80, 255 } : (Color){ 90, 60, 60, 255 },
                                 app->store.restore_session ? (Color){ 75, 165, 95, 255 } : (Color){ 110, 75, 75, 255 },
                                 !modal, &clicked);
            if (clicked) { app->store.restore_session = !app->store.restore_session; save_config(app); }
        } else {
            ui_text(app, T(app, "Восстановление сессии:", "Restore session:"), pad_x, y, 16, RAYWHITE);
            y += 24;
            bool clicked = false;
            draw_adaptive_button(app, app->store.restore_session ? T(app, "Да", "Yes") : T(app, "Нет", "No"),
                                 pad_x, y, 80, 28,
                                 app->store.restore_session ? (Color){ 60, 140, 80, 255 } : (Color){ 90, 60, 60, 255 },
                                 app->store.restore_session ? (Color){ 75, 165, 95, 255 } : (Color){ 110, 75, 75, 255 },
                                 !modal, &clicked);
            if (clicked) { app->store.restore_session = !app->store.restore_session; save_config(app); }
        }
        y += row_h;

        // Compact
        if (!narrow) {
            ui_text(app, T(app, "Компактный вид:", "Compact view:"), pad_x, y + 6, 16, RAYWHITE);
            bool clicked = false;
            draw_adaptive_button(app, app->compact_view ? T(app, "Да", "Yes") : T(app, "Нет", "No"),
                                 pad_x + avail_w - 96.0f, y, 80, 28,
                                 app->compact_view ? (Color){ 60, 140, 80, 255 } : (Color){ 90, 60, 60, 255 },
                                 app->compact_view ? (Color){ 75, 165, 95, 255 } : (Color){ 110, 75, 75, 255 },
                                 !modal, &clicked);
            if (clicked) { app->compact_view = !app->compact_view; save_config(app); }
        } else {
            ui_text(app, T(app, "Компактный вид:", "Compact view:"), pad_x, y, 16, RAYWHITE);
            y += 24;
            bool clicked = false;
            draw_adaptive_button(app, app->compact_view ? T(app, "Да", "Yes") : T(app, "Нет", "No"),
                                 pad_x, y, 80, 28,
                                 app->compact_view ? (Color){ 60, 140, 80, 255 } : (Color){ 90, 60, 60, 255 },
                                 app->compact_view ? (Color){ 75, 165, 95, 255 } : (Color){ 110, 75, 75, 255 },
                                 !modal, &clicked);
            if (clicked) { app->compact_view = !app->compact_view; save_config(app); }
        }
        y += row_h;

        // Language
        if (!narrow) {
            ui_text(app, T(app, "Язык интерфейса:", "Language:"), pad_x, y + 6, 16, RAYWHITE);
            bool clicked = false;
            draw_adaptive_button(app, app->ui_lang == LANG_RU ? "Русский" : "English",
                                 pad_x + avail_w - 156.0f, y, 140, 28,
                                 (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 },
                                 !modal, &clicked);
            if (clicked) { app->ui_lang = (app->ui_lang == LANG_RU) ? LANG_EN : LANG_RU; save_config(app); }
        } else {
            ui_text(app, T(app, "Язык интерфейса:", "Language:"), pad_x, y, 16, RAYWHITE);
            y += 24;
            bool clicked = false;
            draw_adaptive_button(app, app->ui_lang == LANG_RU ? "Русский" : "English",
                                 pad_x, y, 140, 28,
                                 (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 },
                                 !modal, &clicked);
            if (clicked) { app->ui_lang = (app->ui_lang == LANG_RU) ? LANG_EN : LANG_RU; save_config(app); }
        }
        y += row_h;

        // Text size
        {
            ui_text(app, T(app, "Размер текста:", "Text size:"), pad_x, y + 6, 16, RAYWHITE);
            float cx = narrow ? pad_x : (pad_x + avail_w - 116.0f);
            float cy = narrow ? y + 24 : y;
            bool clicked = false;
            Rectangle m = draw_adaptive_button(app, "-", cx, cy, 28, 28,
                                               (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 }, !modal, &clicked);
            if (clicked && app->text_size > 10) { app->text_size--; save_config(app); }
            char szbuf[16]; snprintf(szbuf, sizeof(szbuf), "%d", app->text_size);
            ui_text_centered(app, szbuf, (Rectangle){ m.x + m.width + 4, cy, 40, 28 }, 16, RAYWHITE);
            draw_adaptive_button(app, "+", m.x + m.width + 48, cy, 28, 28,
                                 (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 }, !modal, &clicked);
            if (clicked && app->text_size < 28) { app->text_size++; save_config(app); }
        }
        y += narrow ? row_h + 24 : row_h;

        // Layout
        if (!narrow) {
            ui_text(app, T(app, "Вид:", "View:"), pad_x, y + 6, 16, RAYWHITE);
            bool clicked = false;
            draw_adaptive_button(app, app->layout_mode == LAYOUT_LIST ? T(app, "Список", "List") : T(app, "Плитка", "Tile"),
                                 pad_x + avail_w - 156.0f, y, 140, 28,
                                 (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 },
                                 !modal, &clicked);
            if (clicked) { app->layout_mode = (app->layout_mode == LAYOUT_LIST) ? LAYOUT_TILE : LAYOUT_LIST; save_config(app); }
        } else {
            ui_text(app, T(app, "Вид:", "View:"), pad_x, y, 16, RAYWHITE);
            y += 24;
            bool clicked = false;
            draw_adaptive_button(app, app->layout_mode == LAYOUT_LIST ? T(app, "Список", "List") : T(app, "Плитка", "Tile"),
                                 pad_x, y, 140, 28,
                                 (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 },
                                 !modal, &clicked);
            if (clicked) { app->layout_mode = (app->layout_mode == LAYOUT_LIST) ? LAYOUT_TILE : LAYOUT_LIST; save_config(app); }
        }
        y += row_h;

        // Hover preview
        if (!narrow) {
            ui_text(app, T(app, "Превью при наведении:", "Hover preview:"), pad_x, y + 6, 16, RAYWHITE);
            bool clicked = false;
            draw_adaptive_button(app, app->hover_preview_enabled ? T(app, "Да", "Yes") : T(app, "Нет", "No"),
                                 pad_x + avail_w - 96.0f, y, 80, 28,
                                 app->hover_preview_enabled ? (Color){ 60, 140, 80, 255 } : (Color){ 90, 60, 60, 255 },
                                 app->hover_preview_enabled ? (Color){ 75, 165, 95, 255 } : (Color){ 110, 75, 75, 255 },
                                 !modal, &clicked);
            if (clicked) { app->hover_preview_enabled = !app->hover_preview_enabled; save_config(app); }
        } else {
            ui_text(app, T(app, "Превью при наведении:", "Hover preview:"), pad_x, y, 16, RAYWHITE);
            y += 24;
            bool clicked = false;
            draw_adaptive_button(app, app->hover_preview_enabled ? T(app, "Да", "Yes") : T(app, "Нет", "No"),
                                 pad_x, y, 80, 28,
                                 app->hover_preview_enabled ? (Color){ 60, 140, 80, 255 } : (Color){ 90, 60, 60, 255 },
                                 app->hover_preview_enabled ? (Color){ 75, 165, 95, 255 } : (Color){ 110, 75, 75, 255 },
                                 !modal, &clicked);
            if (clicked) { app->hover_preview_enabled = !app->hover_preview_enabled; save_config(app); }
        }
        y += narrow ? row_h + 24 : row_h;

        // Window width
        {
            ui_text(app, T(app, "Ширина окна:", "Window width:"), pad_x, y + 6, 16, RAYWHITE);
            float cx = narrow ? pad_x : (pad_x + avail_w - 116.0f);
            float cy = narrow ? y + 24 : y;
            bool clicked = false;
            Rectangle m = draw_adaptive_button(app, "-", cx, cy, 28, 28,
                                               (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 }, !modal, &clicked);
            if (clicked && app->win_width > 300) { app->win_width -= 20; SetWindowSize(app->win_width, app->win_height); save_config(app); }
            char wbuf[16]; snprintf(wbuf, sizeof(wbuf), "%d", app->win_width);
            ui_text_centered(app, wbuf, (Rectangle){ m.x + m.width + 4, cy, 48, 28 }, 16, RAYWHITE);
            draw_adaptive_button(app, "+", m.x + m.width + 56, cy, 28, 28,
                                 (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 }, !modal, &clicked);
            if (clicked && app->win_width < 1600) { app->win_width += 20; SetWindowSize(app->win_width, app->win_height); save_config(app); }
        }
        y += narrow ? row_h + 24 : row_h;

        // Window height
        {
            ui_text(app, T(app, "Высота окна:", "Window height:"), pad_x, y + 6, 16, RAYWHITE);
            float cx = narrow ? pad_x : (pad_x + avail_w - 116.0f);
            float cy = narrow ? y + 24 : y;
            bool clicked = false;
            Rectangle m = draw_adaptive_button(app, "-", cx, cy, 28, 28,
                                               (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 }, !modal, &clicked);
            if (clicked && app->win_height > 360) { app->win_height -= 20; SetWindowSize(app->win_width, app->win_height); save_config(app); }
            char hbuf[16]; snprintf(hbuf, sizeof(hbuf), "%d", app->win_height);
            ui_text_centered(app, hbuf, (Rectangle){ m.x + m.width + 4, cy, 48, 28 }, 16, RAYWHITE);
            draw_adaptive_button(app, "+", m.x + m.width + 56, cy, 28, 28,
                                 (Color){ 50, 54, 64, 255 }, (Color){ 70, 74, 86, 255 }, !modal, &clicked);
            if (clicked && app->win_height < 1200) { app->win_height += 20; SetWindowSize(app->win_width, app->win_height); save_config(app); }
        }
        y += narrow ? row_h + 24 : row_h;

        // Autostart
        if (!narrow) {
            ui_text(app, T(app, "Запуск с системой:", "Run at startup:"), pad_x, y + 6, 16, RAYWHITE);
            bool clicked = false;
            draw_adaptive_button(app, app->autostart ? T(app, "Да", "Yes") : T(app, "Нет", "No"),
                                 pad_x + avail_w - 96.0f, y, 80, 28,
                                 app->autostart ? (Color){ 60, 140, 80, 255 } : (Color){ 90, 60, 60, 255 },
                                 app->autostart ? (Color){ 75, 165, 95, 255 } : (Color){ 110, 75, 75, 255 },
                                 !modal, &clicked);
            if (clicked) { app->autostart = !app->autostart; sys_autostart_set(app->autostart); save_config(app); }
        } else {
            ui_text(app, T(app, "Запуск с системой:", "Run at startup:"), pad_x, y, 16, RAYWHITE);
            y += 24;
            bool clicked = false;
            draw_adaptive_button(app, app->autostart ? T(app, "Да", "Yes") : T(app, "Нет", "No"),
                                 pad_x, y, 80, 28,
                                 app->autostart ? (Color){ 60, 140, 80, 255 } : (Color){ 90, 60, 60, 255 },
                                 app->autostart ? (Color){ 75, 165, 95, 255 } : (Color){ 110, 75, 75, 255 },
                                 !modal, &clicked);
            if (clicked) { app->autostart = !app->autostart; sys_autostart_set(app->autostart); save_config(app); }
        }
        y += narrow ? row_h + 24 : row_h;

        // Clear unpinned
        {
            bool clicked = false;
            draw_adaptive_button(app, T(app, "Очистить незакреплённые", "Clear unpinned"),
                                 pad_x, y, 0, 34,
                                 (Color){ 60, 45, 45, 255 }, (Color){ 80, 60, 60, 255 },
                                 !modal, &clicked);
            if (clicked) cprec_clear_unpinned(&app->store);
        }
        y += row_h + 8;

        // Danger zone
        ui_text(app, T(app, "Опасная зона:", "Danger zone:"), pad_x, y, 16, (Color){ 220, 100, 100, 255 });
        y += 24;
        {
            bool clicked = false;
            draw_adaptive_button(app, T(app, "Очистить всё (вкл. закрепл.)", "Clear ALL (incl. pinned)"),
                                 pad_x, y, 0, 34,
                                 (Color){ 120, 30, 30, 255 }, (Color){ 160, 40, 40, 255 },
                                 !modal, &clicked);
            if (clicked) cprec_clear_all(&app->store);
        }
        y += 44;

        int total_h = (int)(y - (float)list_y + app->settings_scroll) + 20;
        if (app->settings_scroll < 0) app->settings_scroll = 0;
        int max_scroll = total_h - (int)area_h;
        if (max_scroll < 0) max_scroll = 0;
        if (app->settings_scroll > max_scroll) app->settings_scroll = max_scroll;

        EndScissorMode();

        {
            Rectangle area = { 12.0f, (float)list_y, area_w, area_h };
            app->settings_scroll = draw_vscrollbar(app, area, app->settings_scroll,
                                                   max_scroll, area_h, (float)total_h);
        }
    }

    if (app->stats_open) {
        DrawRectangle(0, 0, sw, sh, (Color){ 0, 0, 0, 140 });
        int mw = 340, mh = 240;
        Rectangle box = { (sw - mw) / 2.0f, (sh - mh) / 2.0f, (float)mw, (float)mh };
        DrawRectangleRounded(box, 0.1f, 6, (Color){ 44, 48, 58, 255 });
        DrawRectangleRoundedLinesEx(box, 0.1f, 6, 1.0f, (Color){ 90, 96, 110, 255 });
        ui_text(app, T(app, "Статистика", "Statistics"), box.x + 16, box.y + 12, 20, RAYWHITE);
        ui_text_multiline(app, app->stats_text, box.x + 16, box.y + 48, 16, 22, (Color){ 210, 215, 225, 255 });

        Rectangle close_btn = { box.x + box.width - 90, box.y + box.height - 40, 74, 28 };
        bool hov = CheckCollisionPointRec(mp, close_btn);
        if (hov) SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
        DrawRectangleRounded(close_btn, 0.2f, 6, hov ? (Color){ 90, 60, 60, 255 } : (Color){ 60, 45, 45, 255 });
        ui_text_centered(app, T(app, "Закрыть", "Close"), close_btn, 16, RAYWHITE);
        if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON) && hov) app->stats_open = false;
    }

    // ----- Hover preview (увеличенное превью при наведении на картинку) -----
    if (!modal && app->hover_preview_enabled && app->hover_preview_index >= 0 &&
        app->view == VIEW_LIST) {
        CPRec *r = visible_at_newest(&app->store, app->hover_preview_index);
        if (r && r->format == 1 && r->preview_tex) {
            Texture2D *ptex = (Texture2D*)r->preview_tex;
            Vector2 mouse = GetMousePosition();
            float max_w = sw * 0.6f;
            float max_h = sh * 0.6f;
            float sc = max_w / (float)ptex->width;
            float sc_h = max_h / (float)ptex->height;
            if (sc_h < sc) sc = sc_h;
            if (sc > 1.0f) sc = 1.0f; // не увеличиваем сверх оригинала
            float dw = ptex->width * sc;
            float dh = ptex->height * sc;
            float px = mouse.x + 16.0f;
            float py = mouse.y + 16.0f;
            if (px + dw > sw - 8) px = sw - 8 - dw;
            if (py + dh > sh - 8) py = sh - 8 - dh;
            if (px < 8) px = 8;
            if (py < 8) py = 8;
            Rectangle box = { px, py, dw, dh };
            DrawRectangleRounded((Rectangle){ px - 6, py - 6, dw + 12, dh + 12 }, 0.05f, 4, (Color){ 20, 22, 28, 240 });
            DrawRectangleRoundedLinesEx((Rectangle){ px - 6, py - 6, dw + 12, dh + 12 }, 0.05f, 4, 1.0f, (Color){ 90, 96, 110, 255 });
            Rectangle src = { 0, 0, (float)ptex->width, (float)ptex->height };
            DrawTexturePro(*ptex, src, box, (Vector2){ 0, 0 }, 0.0f, RAYWHITE);
        }
    }

    // ----- Hover preview для удалённых -----
    if (!modal && app->hover_preview_enabled && app->hover_preview_index >= 0 &&
        app->view == VIEW_DELETED) {
        CPRec *r = deleted_at(&app->store, app->hover_preview_index);
        if (r && r->format == 1 && r->preview_tex) {
            Texture2D *ptex = (Texture2D*)r->preview_tex;
            Vector2 mouse = GetMousePosition();
            float max_w = sw * 0.6f;
            float max_h = sh * 0.6f;
            float sc = max_w / (float)ptex->width;
            float sc_h = max_h / (float)ptex->height;
            if (sc_h < sc) sc = sc_h;
            if (sc > 1.0f) sc = 1.0f;
            float dw = ptex->width * sc, dh = ptex->height * sc;
            float px = mouse.x + 16.0f, py = mouse.y + 16.0f;
            if (px + dw > sw - 8) px = sw - 8 - dw;
            if (py + dh > sh - 8) py = sh - 8 - dh;
            if (px < 8) px = 8;
            if (py < 8) py = 8;
            Rectangle box = { px, py, dw, dh };
            DrawRectangleRounded((Rectangle){ px - 6, py - 6, dw + 12, dh + 12 }, 0.05f, 4, (Color){ 20, 22, 28, 240 });
            DrawRectangleRoundedLinesEx((Rectangle){ px - 6, py - 6, dw + 12, dh + 12 }, 0.05f, 4, 1.0f, (Color){ 90, 96, 110, 255 });
            Rectangle src = { 0, 0, (float)ptex->width, (float)ptex->height };
            DrawTexturePro(*ptex, src, box, (Vector2){ 0, 0 }, 0.0f, RAYWHITE);
        }
    }

    // ----- Photo Preview modal -----
    if (app->photo_preview_open) {
        DrawRectangle(0, 0, sw, sh, (Color){ 0, 0, 0, 180 });
        CPRec *r = cprec_find(&app->store, app->photo_preview_uuid);
        if (!r || r->format != 1) {
            app->photo_preview_open = false;
        } else {
            if (r->preview_tex == NULL && !r->preview_failed) {
                Texture2D tex = {0};
                if (dib_to_texture((const unsigned char*)r->text, r->text_len, &tex)) {
                    Texture2D *ptex = (Texture2D*)malloc(sizeof(Texture2D));
                    if (ptex) { *ptex = tex; r->preview_tex = ptex; r->preview_w = tex.width; r->preview_h = tex.height; }
                    else { UnloadTexture(tex); r->preview_failed = true; }
                } else r->preview_failed = true;
            }

            int mw = sw - 80, mh = sh - 80;
            if (mw < 200) mw = 200;
            if (mh < 200) mh = 200;
            Rectangle box = { (sw - mw) / 2.0f, (sh - mh) / 2.0f, (float)mw, (float)mh };
            DrawRectangleRounded(box, 0.04f, 6, (Color){ 32, 36, 44, 255 });
            DrawRectangleRoundedLinesEx(box, 0.04f, 6, 1.0f, (Color){ 90, 96, 110, 255 });

            // нижняя панель под кнопку
            float bottom_h = 44.0f;

            if (r->preview_tex) {
                Texture2D *ptex = (Texture2D*)r->preview_tex;
                float avail_w = box.width - 24.0f;
                float avail_h = box.height - 24.0f - bottom_h;
                float sc = avail_w / (float)ptex->width;
                float sc_h = avail_h / (float)ptex->height;
                if (sc_h < sc) sc = sc_h;
                float dw = ptex->width * sc, dh = ptex->height * sc;
                Rectangle src = { 0, 0, (float)ptex->width, (float)ptex->height };
                Rectangle dst = {
                    box.x + (box.width - dw) * 0.5f,
                    box.y + 12.0f + (avail_h - dh) * 0.5f,
                    dw, dh
                };
                DrawTexturePro(*ptex, src, dst, (Vector2){ 0, 0 }, 0.0f, RAYWHITE);
            } else {
                ui_text(app, T(app, "Не удалось загрузить изображение", "Failed to load image"),
                        box.x + 16, box.y + 48, 16, (Color){ 220, 100, 100, 255 });
            }

            // Кнопка Close ПОД картинкой
            Rectangle close_btn = {
                box.x + (box.width - 120.0f) * 0.5f,
                box.y + box.height - bottom_h + 8.0f,
                120.0f, 28.0f
            };
            bool hov = CheckCollisionPointRec(mp, close_btn);
            if (hov) SetMouseCursor(MOUSE_CURSOR_POINTING_HAND);
            DrawRectangleRounded(close_btn, 0.2f, 6, hov ? (Color){ 90, 60, 60, 255 } : (Color){ 60, 45, 45, 255 });
            ui_text_centered(app, T(app, "Закрыть", "Close"), close_btn, 16, RAYWHITE);

            if (IsMouseButtonPressed(MOUSE_LEFT_BUTTON)) {
                if (hov) app->photo_preview_open = false;
                else if (!CheckCollisionPointRec(mp, box)) app->photo_preview_open = false;
            }
        }
    }

    edit_draw(app, sw, sh);
}

static void load_ui_font(void) {
    static int codepoints[512];
    int count = 0;
    for (int c = 32; c <= 126; c++) codepoints[count++] = c;
    for (int c = 0x0400; c <= 0x04FF; c++) codepoints[count++] = c;

    const char *candidates[] = {
        "src/app/assets/FiraMono-Regular.ttf",
        "F:/iats/bcw/src/app/assets/FiraMono-Regular.ttf",
        "assets/FiraMono-Regular.ttf",
        "F:/iats/bcw/assets/FiraMono-Regular.ttf",
        "FiraMono-Regular.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/tahoma.ttf"
    };

    for (int i = 0; i < (int)(sizeof(candidates) / sizeof(candidates[0])); i++) {
        if (FileExists(candidates[i])) {
            Font f = LoadFontEx(candidates[i], 32, codepoints, count);
            if (f.texture.id != 0) {
                g_font = f;
                g_font_is_custom = true;
                SetTextureFilter(g_font.texture, TEXTURE_FILTER_BILINEAR);
                TraceLog(LOG_INFO, "Font loaded: %s", candidates[i]);
                return;
            }
        }
    }
    g_font = GetFontDefault();
    g_font_is_custom = false;
}

int app_run(void) {
    sys_com_init();

    App app;
    memset(&app, 0, sizeof(app));
    cprec_store_init(&app.store);
    app.view = VIEW_LIST;
    app.selected = -1;

    load_config(&app);
    char store_path[512];
    snprintf(store_path, sizeof(store_path), "%s\\%s", sys_user_dir(), STORE_PATH);
    cprec_load(&app.store, store_path);

    g_app = &app;
    sys_set_open_hotkey('V', true, false);

    SetConfigFlags(FLAG_WINDOW_UNDECORATED | FLAG_MSAA_4X_HINT);
    InitWindow(app.win_width, app.win_height, "BloomClipWindow");
    SetExitKey(KEY_NULL);
    load_ui_font();
    sys_set_own_window(GetWindowHandle());
    sys_set_popup_window(true);
    sys_hook_install(on_sys_key);
    sys_tray_init();
    sys_tray_set_tip("BloomClipWindow");

    if (!app.autostart) { sys_show_window(); app.window_visible = true; }
    else { sys_hide_window(); app.window_visible = false; }

    SetTargetFPS(60);

    while (!WindowShouldClose() && !app.quit) {
        sys_update_foreground();
        sys_pump_messages();

        if (sys_tray_quit_requested()) { app.quit = true; break; }

        if (app.window_visible && sys_is_window_visible() && !IsWindowFocused()) {
            Vector2 mp = GetMousePosition();
            int sw = GetScreenWidth();
            int sh = GetScreenHeight();
            bool inside = (mp.x >= 0 && mp.y >= 0 && mp.x < sw && mp.y < sh);
            if (!inside) { sys_hide_window(); app.window_visible = false; }
        }

        if (app.window_visible) {
            BeginDrawing();
            draw_ui(&app);
            EndDrawing();
        } else {
            WaitTime(0.01);
        }
    }

    app.win_width = GetScreenWidth();
    app.win_height = GetScreenHeight();
    save_config(&app);
    cprec_save(&app.store, store_path);
    for (size_t i = 0; i < app.store.record_count; i++)
        free_record_preview(app.store.records[i]);
    cprec_store_free(&app.store);
    cprec_store_free(&app.store);

    for (size_t i = 0; i < app.selected_count; i++) free(app.selected_uuids[i]);
    free(app.selected_uuids);
    app.selected_uuids = NULL;
    app.selected_count = 0;
    app.selected_cap = 0;

    sys_tray_shutdown();
    sys_hook_uninstall();
    g_app = NULL;

    if (g_font_is_custom) UnloadFont(g_font);
    CloseWindow();
    sys_com_uninit();
    return 0;
}