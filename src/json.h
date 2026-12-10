/*
 * json.h - the only JSON reader this project needs: pull a top-level-ish key's
 * string or number out of a small OAuth response. Not a general parser; it
 * scans for `"key"` and decodes the value that follows.
 */
#ifndef MC_JSON_H
#define MC_JSON_H

#include <stdbool.h>
#include <stddef.h>

bool json_string(const char *json, const char *key, char *out, size_t cap);
bool json_number(const char *json, const char *key, double *out);

#endif /* MC_JSON_H */
