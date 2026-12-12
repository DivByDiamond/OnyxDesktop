/*
 * test_session.c - pure M3 state-machine tests (no OS).
 *
 * session_attach/detach/next drive the app table, session_hotkey
 * tracks the modifier stream and fires only on the configured chord,
 * session_key_bytes translates wire key events into tty bytes, and the
 * bind=switch:... config lines land in the right slots.
 */
#include <stdio.h>
#include <string.h>
#include "desk/session/session.h"

static int checks;
static int failures;

#define CHECK(cond)                                                      \
    do {                                                                 \
        checks++;                                                        \
        if (cond) {                                                      \
            printf("  ok  %s\n", #cond);                                 \
        } else {                                                         \
            printf("  FAIL %s (%s:%d)\n", #cond, __FILE__, __LINE__);    \
            failures++;                                                  \
        }                                                                \
    } while (0)

static struct desk_input_event key(int code, int down, int a) {
    struct desk_input_event e;

    memset(&e, 0, sizeof e);
    e.kind = DESK_EV_KEY;
    e.code = (unsigned char)code;
    e.down = (unsigned char)down;
    e.a = a;
    return e;
}

static void test_attach_detach_next(void) {
    struct desk_session s;

    session_init(&s);
    CHECK(s.active == -1 && s.n_apps == 0);
    CHECK(session_attach(&s, 10, "osnake", 51) == 0);
    CHECK(session_attach(&s, 11, "ochat-gui", 52) == 1);
    CHECK(s.n_apps == 2 && s.apps[0].pid == 10 && s.apps[1].pipe_wr == 52);
    CHECK(session_next(&s, -1) == 0);
    CHECK(session_next(&s, 0) == 1);
    CHECK(session_next(&s, 1) == 0); /* wraps */
    s.active = 0;
    session_detach(&s, 0); /* removing the active app -> launcher */
    CHECK(s.active == -1 && s.n_apps == 1 && s.apps[0].pid == 11);
    s.active = 0;
    session_detach(&s, 0);
    CHECK(s.n_apps == 0 && s.active == -1 && session_next(&s, 0) == -1);
    /* Table full: 8 slots max. */
    session_init(&s);
    {
        int i, ok = 1;
        for (i = 0; i < DESK_MAX_APPS; i++)
            if (session_attach(&s, 100 + i, "app", -1) != i) ok = 0;
        CHECK(ok && session_attach(&s, 200, "app", -1) == -1);
    }
}

static void test_hotkey_chord(void) {
    struct desk_config c;
    struct desk_session s;
    struct desk_input_event ev;

    desk_config_default(&c); /* switch = alt-tab */
    session_init(&s);
    CHECK(c.bind_key[DESK_BIND_SWITCH] == DESK_KEY_TAB && c.switch_alt == 1);
    ev = key(DESK_WIRE_TAB, 1, 0);
    CHECK(session_hotkey(&c, &s, &ev) == 0); /* no alt held */
    ev = key(DESK_WIRE_LALT, 1, 0);
    CHECK(session_hotkey(&c, &s, &ev) == 0 && s.alt == 1);
    ev = key(DESK_WIRE_TAB, 1, 0);
    CHECK(session_hotkey(&c, &s, &ev) == 1); /* alt+tab fires */
    ev = key(DESK_WIRE_LALT, 0, 0);
    session_hotkey(&c, &s, &ev);
    CHECK(s.alt == 0);
    ev = key(DESK_WIRE_TAB, 1, 0);
    CHECK(session_hotkey(&c, &s, &ev) == 0); /* alt released: no chord */
    /* Right alt works too; key release never fires. */
    ev = key(DESK_WIRE_RALT, 1, 0);
    session_hotkey(&c, &s, &ev);
    ev = key(DESK_WIRE_TAB, 0, 0);
    CHECK(session_hotkey(&c, &s, &ev) == 0);
    ev = key(DESK_WIRE_TAB, 1, 0);
    CHECK(session_hotkey(&c, &s, &ev) == 1);
    /* A plain-key switch bind needs no modifier and matches a Letter
     * event carrying the byte, not a raw code equal to it. */
    CHECK(desk_config_parse("bind=switch:f4x\nbind=switch:q\n", &c) == 0);
    CHECK(c.bind_key[DESK_BIND_SWITCH] == 'q' && c.switch_alt == 0);
    session_init(&s);
    ev = key('q', 1, 0);
    CHECK(session_hotkey(&c, &s, &ev) == 0); /* code 113 is no letter */
    ev = key(DESK_WIRE_LETTER, 1, 'q');
    CHECK(session_hotkey(&c, &s, &ev) == 1);
    ev = key(DESK_WIRE_LETTER, 1, 'x');
    CHECK(session_hotkey(&c, &s, &ev) == 0);
    /* alt-tab by name: */
    CHECK(desk_config_parse("bind=switch:alt-tab\n", &c) == 0);
    CHECK(c.bind_key[DESK_BIND_SWITCH] == DESK_KEY_TAB && c.switch_alt == 1);
    /* shift tracking for the translation path: */
    ev = key(DESK_WIRE_LSHIFT, 1, 0);
    session_hotkey(&c, &s, &ev);
    CHECK(s.shift == 1);
}

static void test_key_bytes(void) {
    unsigned char out[3];
    struct desk_input_event ev;

    ev = key(DESK_WIRE_LETTER, 1, 'a');
    CHECK(session_key_bytes(&ev, 0, out) == 1 && out[0] == 'a');
    CHECK(session_key_bytes(&ev, 1, out) == 1 && out[0] == 'A');
    ev = key(DESK_WIRE_LETTER, 0, 'a'); /* release: not forwarded */
    CHECK(session_key_bytes(&ev, 0, out) == 0);
    ev = key(DESK_WIRE_DIGIT, 1, '5');
    CHECK(session_key_bytes(&ev, 0, out) == 1 && out[0] == '5');
    ev = key(DESK_WIRE_ENTER, 1, 0);
    CHECK(session_key_bytes(&ev, 0, out) == 1 && out[0] == '\n');
    ev = key(DESK_WIRE_TAB, 1, 0);
    CHECK(session_key_bytes(&ev, 0, out) == 1 && out[0] == '\t');
    ev = key(DESK_WIRE_ESC, 1, 0);
    CHECK(session_key_bytes(&ev, 0, out) == 1 && out[0] == 0x1B);
    ev = key(DESK_WIRE_BACKSPACE, 1, 0);
    CHECK(session_key_bytes(&ev, 0, out) == 1 && out[0] == 0x7F);
    ev = key(DESK_WIRE_UP, 1, 0);
    CHECK(session_key_bytes(&ev, 0, out) == 3 && out[0] == 0x1B &&
          out[1] == '[' && out[2] == 'A');
    ev = key(DESK_WIRE_LALT, 1, 0); /* modifier: no byte */
    CHECK(session_key_bytes(&ev, 0, out) == 0);
    ev.kind = DESK_EV_BTN; /* not a key at all */
    ev = key(DESK_WIRE_LETTER, 1, 'x');
    ev.kind = DESK_EV_BTN;
    CHECK(session_key_bytes(&ev, 0, out) == 0);
}

int main(void) {
    test_attach_detach_next();
    test_hotkey_chord();
    test_key_bytes();
    printf("\ntest_session: %d checks, %d failures\n", checks, failures);
    return failures > 0;
}
