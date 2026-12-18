#define _CRT_SECURE_NO_WARNINGS
#include "cp_rec.h"
#include "../sys/sys.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

static size_t get_or_grow_null_slot(CPStore *s) {
    for (size_t i = 0; i < s->slot_count; i++) {
        if (s->slots[i][0] == '\0') return i;
    }
    if (s->slot_count == s->slot_cap) {
        size_t nc = s->slot_cap ? s->slot_cap * 2 : 16;
        char (*ns)[CP_UUID_LEN] =
            (char (*)[CP_UUID_LEN])realloc(s->slots, nc * CP_UUID_LEN);
        if (!ns) return (size_t)-1;
        for (size_t i = s->slot_cap; i < nc; i++) ns[i][0] = '\0';
        s->slots = ns;
        s->slot_cap = nc;
    }
    size_t idx = s->slot_count;
    s->slots[idx][0] = '\0';
    s->slot_count++;
    return idx;
}

static int find_slot_by_uuid(CPStore *s, const char *uuid) {
    for (size_t i = 0; i < s->slot_count; i++) {
        if (s->slots[i][0] != '\0' && strcmp(s->slots[i], uuid) == 0)
            return (int)i;
    }
    return -1;
}

void cprec_store_init(CPStore *s) {
    memset(s, 0, sizeof(*s));
    s->record_cap = 64;
    s->records = (CPRec**)calloc(s->record_cap, sizeof(CPRec*));
    s->restore_session = true;
}

void cprec_store_free(CPStore *s) {
    for (size_t i = 0; i < s->record_count; i++) {
        if (s->records[i]) {
            free(s->records[i]->text);
            free(s->records[i]);
        }
    }
    free(s->records);
    free(s->slots);
    memset(s, 0, sizeof(*s));
}

CPRec *cprec_find(CPStore *s, const char *uuid) {
    for (size_t i = 0; i < s->record_count; i++) {
        if (s->records[i] && strcmp(s->records[i]->uuid, uuid) == 0)
            return s->records[i];
    }
    return NULL;
}

static bool store_push_record(CPStore *s, CPRec *r) {
    if (s->record_count == s->record_cap) {
        size_t nc = s->record_cap * 2;
        CPRec **nr = (CPRec**)realloc(s->records, nc * sizeof(CPRec*));
        if (!nr) return false;
        s->records = nr;
        s->record_cap = nc;
    }
    s->records[s->record_count++] = r;
    return true;
}

bool cprec_add(CPStore *s, const char *text, const char *process_name,
               char out_uuid[CP_UUID_LEN]) {
    size_t slot = get_or_grow_null_slot(s);
    if (slot == (size_t)-1) return false;

    CPRec *r = (CPRec*)calloc(1, sizeof(CPRec));
    if (!r) return false;

    sys_gen_uuid(r->uuid);
    r->text = _strdup(text ? text : "");
    r->text_len = strlen(r->text);
    if (r->text_len == 0) {
        free(r->text);
        free(r);
        return false;
    }
    r->format = 0;
    r->copied_at = time(NULL);
    if (process_name) {
        strncpy(r->source_process, process_name, CP_PROC_NAME_LEN - 1);
        r->source_process[CP_PROC_NAME_LEN - 1] = '\0';
    }

    if (!store_push_record(s, r)) {
        free(r->text);
        free(r);
        return false;
    }

    strncpy(s->slots[slot], r->uuid, CP_UUID_LEN);
    if (out_uuid) strncpy(out_uuid, r->uuid, CP_UUID_LEN);
    return true;
}

bool cprec_add_image(CPStore *s, const unsigned char *dib, size_t dib_size,
                     const char *process_name, char out_uuid[CP_UUID_LEN]) {
    if (!dib || dib_size == 0) return false;

    size_t slot = get_or_grow_null_slot(s);
    if (slot == (size_t)-1) return false;

    CPRec *r = (CPRec*)calloc(1, sizeof(CPRec));
    if (!r) return false;

    sys_gen_uuid(r->uuid);
    r->format = 1;
    r->text = (char*)malloc(dib_size);
    if (!r->text) { free(r); return false; }
    memcpy(r->text, dib, dib_size);
    r->text_len = dib_size;
    r->copied_at = time(NULL);
    if (process_name) {
        strncpy(r->source_process, process_name, CP_PROC_NAME_LEN - 1);
        r->source_process[CP_PROC_NAME_LEN - 1] = '\0';
    }

    if (!store_push_record(s, r)) {
        free(r->text);
        free(r);
        return false;
    }
    strncpy(s->slots[slot], r->uuid, CP_UUID_LEN);
    if (out_uuid) strncpy(out_uuid, r->uuid, CP_UUID_LEN);
    return true;
}

bool cprec_delete(CPStore *s, const char *uuid) {
    CPRec *r = cprec_find(s, uuid);
    if (!r) return false;
    if (r->pinned) return false;

    int slot = find_slot_by_uuid(s, uuid);
    if (slot >= 0) s->slots[slot][0] = '\0';

    r->deleted = true;
    r->is_last_used = false;
    return true;
}

bool cprec_restore(CPStore *s, const char *uuid) {
    CPRec *r = cprec_find(s, uuid);
    if (!r || !r->deleted) return false;

    size_t slot = get_or_grow_null_slot(s);
    if (slot == (size_t)-1) return false;

    r->deleted = false;
    r->copied_at = time(NULL);
    strncpy(s->slots[slot], uuid, CP_UUID_LEN);
    return true;
}

bool cprec_pin(CPStore *s, const char *uuid) {
    CPRec *r = cprec_find(s, uuid);
    if (!r || r->deleted) return false;
    r->pinned = true;
    return true;
}

bool cprec_unpin(CPStore *s, const char *uuid) {
    CPRec *r = cprec_find(s, uuid);
    if (!r) return false;
    r->pinned = false;
    return true;
}

void cprec_mark_last(CPStore *s, const char *uuid) {
    for (size_t i = 0; i < s->record_count; i++) {
        if (s->records[i]) s->records[i]->is_last_used = false;
    }
    CPRec *r = cprec_find(s, uuid);
    if (r && !r->deleted) r->is_last_used = true;
}

void cprec_use(CPStore *s, const char *uuid) {
    CPRec *r = cprec_find(s, uuid);
    if (!r || r->deleted) return;

    cprec_mark_last(s, uuid);
    r->use_count++;
}

CPRec *cprec_get_last_used(CPStore *s) {
    for (size_t i = 0; i < s->record_count; i++) {
        if (s->records[i] && s->records[i]->is_last_used &&
            !s->records[i]->deleted)
            return s->records[i];
    }
    return NULL;
}

void cprec_clear_unpinned(CPStore *s) {
    for (size_t i = 0; i < s->record_count; i++) {
        CPRec *r = s->records[i];
        if (!r || r->deleted || r->pinned) continue;
        cprec_delete(s, r->uuid);
    }
}

void cprec_clear_all(CPStore *s) {
    for (size_t i = 0; i < s->record_count; i++) {
        CPRec *r = s->records[i];
        if (!r || r->deleted) continue;
        r->pinned = false;
        cprec_delete(s, r->uuid);
    }
}

static void write_escaped(FILE *f, const char *s) {
    for (const char *p = s; *p; p++) {
        if (*p == '\x1E' || *p == '\x1F') {
            fputc('\x1D', f);
            fputc(*p, f);
        } else {
            fputc(*p, f);
        }
    }
}

static char *read_field(FILE *f, int delim) {
    size_t cap = 64, len = 0;
    char *buf = (char*)malloc(cap);
    if (!buf) return NULL;
    int c;
    while ((c = fgetc(f)) != EOF && c != delim) {
        if (c == '\x1D') {
            int next = fgetc(f);
            if (next == EOF) break;
            c = next;
        }
        if (len + 1 >= cap) {
            cap *= 2;
            char *nb = (char*)realloc(buf, cap);
            if (!nb) { free(buf); return NULL; }
            buf = nb;
        }
        buf[len++] = (char)c;
    }
    buf[len] = '\0';
    return buf;
}

bool cprec_save(CPStore *s, const char *path) {
    FILE *f = fopen(path, "wb");
    if (!f) return false;

    fputs("BCW1\n", f);
    fprintf(f, "%zu\n", s->record_count);
    for (size_t i = 0; i < s->record_count; i++) {
        CPRec *r = s->records[i];
        if (!r) continue;
        write_escaped(f, r->uuid);           fputc('\x1E', f);
        write_escaped(f, r->source_process); fputc('\x1E', f);
        fprintf(f, "%lld\x1E", (long long)r->copied_at);
        fprintf(f, "%llu\x1E", (unsigned long long)r->use_count);
        fprintf(f, "%d\x1E", r->pinned ? 1 : 0);
        fprintf(f, "%d\x1E", r->deleted ? 1 : 0);
        fprintf(f, "%d\x1E", r->is_last_used ? 1 : 0);
        fprintf(f, "%d\x1E", r->format);
        fprintf(f, "%zu\x1E", r->text_len);
        if (r->format == 0) {
            write_escaped(f, r->text);
        } else {
            fwrite(r->text, 1, r->text_len, f);
        }
        fputc('\x1F', f);
    }
    fclose(f);
    return true;
}

bool cprec_load(CPStore *s, const char *path) {
    FILE *f = fopen(path, "rb");
    if (!f) return false;

    char header[8] = {0};
    if (!fgets(header, sizeof(header), f) || strncmp(header, "BCW1", 4) != 0) {
        fclose(f);
        return false;
    }

    size_t n = 0;
    if (fscanf(f, "%zu", &n) != 1) { fclose(f); return false; }
    fgetc(f);

    for (size_t i = 0; i < n; i++) {
        char *uuid = read_field(f, '\x1E');
        char *proc = read_field(f, '\x1E');
        char *ts_s = read_field(f, '\x1E');
        char *uc_s = read_field(f, '\x1E');
        char *pin_s = read_field(f, '\x1E');
        char *del_s = read_field(f, '\x1E');
        char *last_s = read_field(f, '\x1E');
        char *fmt_s = read_field(f, '\x1E');
        char *len_s = read_field(f, '\x1E');

        int fmt = fmt_s ? atoi(fmt_s) : 0;
        size_t tlen = len_s ? (size_t)atoll(len_s) : 0;
        free(fmt_s);
        free(len_s);

        char *text = NULL;
        if (fmt == 1) {
            text = (char*)malloc(tlen + 1);
            if (text) {
                if (tlen > 0) {
                    size_t got = fread(text, 1, tlen, f);
                    (void)got;
                }
                text[tlen] = '\0';
            }
            int dummy = fgetc(f); // \x1F
            (void)dummy;
        } else {
            text = read_field(f, '\x1F');
        }

        if (!uuid || !proc || !ts_s || !uc_s || !pin_s || !del_s || !last_s || !text) {
            free(uuid); free(proc); free(ts_s); free(uc_s);
            free(pin_s); free(del_s); free(last_s); free(text);
            break;
        }

        bool pinned = (pin_s[0] == '1');
        bool deleted = (del_s[0] == '1');
        bool last_used = (last_s[0] == '1');

        bool keep = s->restore_session || pinned;
        if (keep) {
            CPRec *r = (CPRec*)calloc(1, sizeof(CPRec));
            strncpy(r->uuid, uuid, CP_UUID_LEN - 1);
            strncpy(r->source_process, proc, CP_PROC_NAME_LEN - 1);
            r->copied_at = (time_t)atoll(ts_s);
            r->use_count = (uint64_t)strtoull(uc_s, NULL, 10);
            r->pinned = pinned;
            r->deleted = deleted;
            r->is_last_used = last_used;
            r->format = fmt;
            if (fmt == 1) {
                r->text = (char*)malloc(tlen + 1);
                if (r->text) {
                    memcpy(r->text, text, tlen);
                    r->text[tlen] = '\0';
                }
                r->text_len = tlen;
            } else {
                r->text = _strdup(text);
                r->text_len = strlen(text);
            }
            if (fmt == 0) {
                bool has_visible = false;
                for (const char *p = r->text; p && *p; p++) {
                    if (*p == '\r' || *p == '\n' || *p == ' ' || *p == '\t') continue;
                    has_visible = true;
                    break;
                }
                if (!has_visible) {
                    free(r->text);
                    free(r);
                    free(uuid); free(proc); free(ts_s); free(uc_s);
                    free(pin_s); free(del_s); free(last_s); free(text);
                    continue;
                }
            }
            store_push_record(s, r);

            if (!deleted) {
                size_t slot = get_or_grow_null_slot(s);
                if (slot != (size_t)-1)
                    strncpy(s->slots[slot], r->uuid, CP_UUID_LEN);
            }
        }

        free(uuid); free(proc); free(ts_s); free(uc_s);
        free(pin_s); free(del_s); free(last_s); free(text);
    }

    fclose(f);
    return true;
}

void cprec_set_restore_session(CPStore *s, bool enabled) {
    s->restore_session = enabled;
}