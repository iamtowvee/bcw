#ifndef CP_REC_H
#define CP_REC_H

#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <time.h>

#define CP_UUID_LEN 37
#define CP_PROC_NAME_LEN 64

typedef struct CPRec {
    char uuid[CP_UUID_LEN];
    char *text;
    size_t text_len;
    int format;           // 0 = текст, 1 = картинка (DIB)
    // Кэш превью для картинок (используется только в UI-слое)
    void *preview_tex;    // Texture2D* (кастуется в app.c)
    int preview_w;
    int preview_h;
    bool  preview_failed;

    time_t copied_at;
    char source_process[CP_PROC_NAME_LEN];

    uint64_t use_count;

    bool pinned;
    bool deleted;
    bool is_last_used;
} CPRec;

typedef struct CPStore {
    char (*slots)[CP_UUID_LEN];
    size_t slot_count;
    size_t slot_cap;

    CPRec **records;
    size_t record_count;
    size_t record_cap;

    bool restore_session;
} CPStore;

void cprec_store_init(CPStore *s);
void cprec_store_free(CPStore *s);

bool cprec_add(CPStore *s, const char *text, const char *process_name,
               char out_uuid[CP_UUID_LEN]);
bool cprec_add_image(CPStore *s, const unsigned char *dib, size_t dib_size,
                     const char *process_name, char out_uuid[CP_UUID_LEN]);

CPRec *cprec_find(CPStore *s, const char *uuid);

bool cprec_delete(CPStore *s, const char *uuid);
bool cprec_restore(CPStore *s, const char *uuid);

bool cprec_pin(CPStore *s, const char *uuid);
bool cprec_unpin(CPStore *s, const char *uuid);

void cprec_mark_last(CPStore *s, const char *uuid);
void cprec_use(CPStore *s, const char *uuid);
CPRec *cprec_get_last_used(CPStore *s);

void cprec_clear_unpinned(CPStore *s);
void cprec_clear_all(CPStore *s);

bool cprec_save(CPStore *s, const char *path);
bool cprec_load(CPStore *s, const char *path);
void cprec_set_restore_session(CPStore *s, bool enabled);

#endif // CP_REC_H