/*
 * http.h - minimal HTTPS client on top of WinHTTP (no third-party TLS).
 *
 * Only what the Microsoft login flow needs: form POST, JSON POST, and an
 * authorised GET. Every call is synchronous and must not run on the UI thread.
 */
#ifndef MC_HTTP_H
#define MC_HTTP_H

#include <stdbool.h>
#include <stddef.h>

typedef struct {
    int status;      /* HTTP status, 0 on transport failure */
    char *body;      /* NUL-terminated, may be NULL */
    size_t len;
    char error[256]; /* readable transport error */
    char headers[1024]; /* raw response headers (trimmed to the first 1 KB) */
} HttpResult;

bool http_post(const wchar_t *host, const wchar_t *path, const char *content_type,
               const char *body, size_t body_len, const wchar_t *extra_headers,
               HttpResult *out);
bool http_get(const wchar_t *host, const wchar_t *path, const wchar_t *extra_headers,
              HttpResult *out);
void http_free(HttpResult *r);

/* application/x-www-form-urlencoded escaping into a caller buffer. */
void http_url_encode(const char *in, char *out, size_t cap);

#endif /* MC_HTTP_H */
