#ifndef SYS_H
#define SYS_H

#include <stdbool.h>
#include <stddef.h>

#define SYS_UUID_LEN 37

void sys_com_init(void);
void sys_com_uninit(void);
void sys_gen_uuid(char out[SYS_UUID_LEN]);
void sys_sleep_ms(int ms);

char *sys_clipboard_get_text(void);
bool sys_clipboard_set_text(const char *text);
bool sys_get_foreground_process(char *out, size_t out_size);

bool sys_clipboard_has_image(void);
unsigned char *sys_clipboard_get_image(size_t *out_size);
bool sys_clipboard_set_image(const unsigned char *dib, size_t size);

typedef enum {
    SYS_KEY_COPY,
    SYS_KEY_PASTE,
    SYS_KEY_OPEN_WINDOW,
    SYS_CLIPBOARD_CHANGED
} SysKeyEvent;

typedef void (*SysKeyCallback)(SysKeyEvent ev);

bool sys_hook_install(SysKeyCallback cb);
void sys_hook_uninstall(void);
void sys_set_open_hotkey(char key, bool alt, bool ctrl);
void sys_pump_messages(void);
void sys_clipboard_ignore_next(void);

void sys_set_own_window(void *hwnd);
void sys_update_foreground(void);
void sys_bring_own_to_front(void);
void sys_paste_to_prev(void);

void sys_show_window(void);
void sys_hide_window(void);
bool sys_is_window_visible(void);
void sys_set_popup_window(bool enable);

bool sys_autostart_get(void);
void sys_autostart_set(bool enable);

const char *sys_user_dir(void);

void sys_tray_init(void);
void sys_tray_shutdown(void);
void sys_tray_set_tip(const char *tip);
bool sys_tray_quit_requested(void);

void sys_open_url(const char *url);

#endif // SYS_H