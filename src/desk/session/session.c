/*
 * session.c - pure M3 session state machine, no OS contact.
 * Host tests drive it directly; sess_io.c binds it to struct desk_io.
 */
#include <string.h>
#include "session.h"

void session_init(struct desk_session *s) {
    memset(s, 0, sizeof *s);
    s->active = -1;
}

int session_attach(struct desk_session *s, int pid, const char *name,
                   int pipe_wr) {
    struct desk_app *a;

    if (s->n_apps >= DESK_MAX_APPS || strlen(name) >= DESK_NAME_MAX) {
        return -1;
    }
    a = &s->apps[s->n_apps];
    a->pid = pid;
    a->pipe_wr = pipe_wr;
    a->stopped = 0;
    strcpy(a->name, name);
    return s->n_apps++;
}

void session_detach(struct desk_session *s, int slot) {
    int i;

    if (slot < 0 || slot >= s->n_apps) return;
    for (i = slot; i + 1 < s->n_apps; i++) {
        s->apps[i] = s->apps[i + 1];
    }
    s->n_apps--;
    if (s->active == slot) {
        s->active = -1; /* back to the launcher */
    } else if (s->active > slot) {
        s->active--;
    }
}

int session_next(const struct desk_session *s, int from) {
    if (s->n_apps == 0) return -1;
    if (from < 0) return 0;
    if (s->n_apps < 2) return -1;
    return (from + 1) % s->n_apps;
}

/* The config stores tty byte values (esc=27, tab=9, enter=13, a plain
 * printable as itself); the wire protocol uses kernel tags, with the
 * payload byte in `a` for letters/digits. */
static int wire_match(int bind_key, const struct desk_input_event *ev) {
    switch (bind_key) {
    case DESK_KEY_ESC:
        return ev->code == DESK_WIRE_ESC;
    case DESK_KEY_TAB:
        return ev->code == DESK_WIRE_TAB;
    case DESK_KEY_ENTER:
        return ev->code == DESK_WIRE_ENTER;
    default:
        return ev->code == DESK_WIRE_LETTER && ev->a == bind_key;
    }
}

int session_hotkey(const struct desk_config *c, struct desk_session *s,
                   const struct desk_input_event *ev) {
    char want;

    if (ev->kind != DESK_EV_KEY || c == NULL) return 0;
    if (ev->code == DESK_WIRE_LALT || ev->code == DESK_WIRE_RALT) {
        s->alt = ev->down;
        return 0;
    }
    if (ev->code == DESK_WIRE_LSHIFT || ev->code == DESK_WIRE_RSHIFT) {
        s->shift = ev->down;
        return 0;
    }
    want = c->bind_key[DESK_BIND_SWITCH];
    if (want != 0 && ev->down && wire_match((unsigned char)want, ev) &&
        (!c->switch_alt || s->alt)) {
        return 1;
    }
    return 0;
}

int session_key_bytes(const struct desk_input_event *ev, int shift,
                      unsigned char *out) {
    int ch;

    if (ev->kind != DESK_EV_KEY || !ev->down) return 0;
    switch (ev->code) {
    case DESK_WIRE_LETTER:
        ch = ev->a;
        if (shift && ch >= 'a' && ch <= 'z') ch -= 'a' - 'A';
        out[0] = (unsigned char)ch;
        return 1;
    case DESK_WIRE_DIGIT:
        out[0] = (unsigned char)ev->a;
        return 1;
    case DESK_WIRE_ENTER:
        out[0] = '\n';
        return 1;
    case DESK_WIRE_TAB:
        out[0] = '\t';
        return 1;
    case DESK_WIRE_SPACE:
        out[0] = ' ';
        return 1;
    case DESK_WIRE_BACKSPACE:
        out[0] = 0x7F;
        return 1;
    case DESK_WIRE_ESC:
        out[0] = 0x1B;
        return 1;
    case DESK_WIRE_UP:
        out[0] = 0x1B; out[1] = '['; out[2] = 'A';
        return 3;
    case DESK_WIRE_DOWN:
        out[0] = 0x1B; out[1] = '['; out[2] = 'B';
        return 3;
    case DESK_WIRE_RIGHT:
        out[0] = 0x1B; out[1] = '['; out[2] = 'C';
        return 3;
    case DESK_WIRE_LEFT:
        out[0] = 0x1B; out[1] = '['; out[2] = 'D';
        return 3;
    default:
        return 0;
    }
}
