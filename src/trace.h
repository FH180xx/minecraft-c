/*
 * trace.h - the developer "total output" buffer.
 *
 * While developer verification mode is on, every HTTP exchange and every login
 * step is appended here verbatim (not just JSON). The login screen shows it in
 * a scrollable floating window with a one-click copy. Recording is off unless
 * the developer option enables it, so normal play keeps no such data.
 */
#ifndef MC_TRACE_H
#define MC_TRACE_H

#include <stdbool.h>
#include <stddef.h>

void trace_init(void);
void trace_shutdown(void);
void trace_set_enabled(bool on);
bool trace_enabled(void);

/* Appends one line (fmt is printf-style). No-op when disabled. */
void trace_add(const char *fmt, ...);
void trace_clear(void);

size_t trace_count(void);
const char *trace_line(size_t index); /* 0 = oldest */

/* Copies the whole buffer as CRLF-joined text. Returns bytes written. */
size_t trace_copy_all(char *dst, size_t cap);

#endif /* MC_TRACE_H */
