/*
 * chatfmt.h - Minecraft text components as legacy section-coded strings.
 *
 * The wire sends chat as JSON (system chat NBT, unsigned content) with colour
 * and style fields; the rest of the client only needs one flat string, so we
 * flatten components to the familiar "§c" codes and render those runs.
 */
#ifndef MC_CHATFMT_H
#define MC_CHATFMT_H

#include <stdbool.h>
#include <stddef.h>

/* § codes produced: 0-9 a-f colours, §l bold, §o italic, §n underline,
 * §m strikethrough, §k obfuscated, §r reset. */
void chat_component_json(const char *json, char *out, size_t cap);
void chat_component_nbt(const unsigned char *data, size_t len, char *out, size_t cap);
void chat_component_nbt_ex(const unsigned char *data, size_t len, char *out, size_t cap,
                           char *click, size_t click_cap);

/* Copies the text without its section codes (for drop shadows). */
void chat_strip_codes(const char *in, char *out, size_t cap);

/* Draws a section-coded string; returns the width in pixels. */
float chat_draw_line(float x, float y, const char *fmt, float alpha);

#endif /* MC_CHATFMT_H */
