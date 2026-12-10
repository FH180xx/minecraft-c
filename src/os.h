/*
 * os.h - the few platform services the UI needs; implemented in platform.c.
 */
#ifndef MC_OS_H
#define MC_OS_H

#include <stdbool.h>
#include <stddef.h>

void os_set_hand_cursor(bool hand);
/* Directory the executable lives in (UTF-8), for data files next to it. */
const char *os_exe_dir(void);
/* Hides the cursor and clips it to the window (first-person look). */
void os_capture_mouse(bool on);
void os_copy_clipboard(const char *utf8);
/* Reads Unicode text from the clipboard as UTF-8; returns buf (empty on fail). */
const char *os_get_clipboard_utf8(char *buf, size_t cap);
void os_request_quit();
void os_show_error(const char *msg);
/* Reads the current back buffer and writes a PNG. Returns false on failure. */
bool os_save_screenshot(int w, int h, const char *path_utf8);
bool os_make_screenshot_dir(void);

#endif
