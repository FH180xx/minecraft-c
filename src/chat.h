/* chat.h - chat log shared by the network thread and the UI. */
#ifndef MC_CHAT_H
#define MC_CHAT_H

#include <stdbool.h>

#include "ui.h"

#define CHAT_LINES 64
#define CHAT_TEXT 512
#define CHAT_INPUT 256
#define CHAT_LINK 256

typedef struct {
    char text[CHAT_TEXT];
    char link[CHAT_LINK];
    double stamp;
} ChatLine;

typedef struct {
    ChatLine line[CHAT_LINES];
    int count;
    int head;

    bool open;
    bool composing; /* input box has keyboard focus */
    char input[CHAT_INPUT];
    int input_len;
} ChatState;

double chat_now(void);

/* The one log the UI draws; the network thread pushes into it. */
ChatState *chat_global(void);
void push_chat_line(const char *fmt_text);

void chat_push(ChatState *c, const char *fmt_text);
void chat_push_link(ChatState *c, const char *fmt_text, const char *click);
/* Clickable links: a visible http(s) URL in the line becomes clickable. */
bool chat_line_link_at(ChatState *c, float mx, float my, char *out, int cap);
bool chat_key(ChatState *c, unsigned key, char ch, char *sent, int sent_cap);

/* Appends typed UTF-8 (WM_CHAR) to the input line while it is open. */
void chat_type(ChatState *c, const char *utf8);
void chat_draw(ChatState *c, float W, float H);
Rect chat_input_rect(float W, float H);

#endif /* MC_CHAT_H */
