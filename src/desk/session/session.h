/*
 * session.h - M3 session state machine: the table of launched apps,
 * the active-app pointer and the pure input translation helpers.
 *
 * The desk runs up to DESK_MAX_APPS apps at once. Exactly one is
 * active (gets input focus delivery); the others are SIGSTOPped. The
 * switch hotkey (bind=switch:alt-tab) cycles the active slot.
 *
 * session.c holds the pure logic (host-tested without any OS);
 * sess_io.c drives the same state through struct desk_io (spawn,
 * kill, pipe, input_read) and emits the smoke markers.
 */
#ifndef ONYXDESK_SESSION_H
#define ONYXDESK_SESSION_H

#include "../desk.h"

struct desk_app {
    int pid;
    int pipe_wr; /* stdin pipe write end owned by the desk, -1 = tty */
    int stopped; /* SIGSTOPped: not the active window */
    char name[DESK_NAME_MAX];
};

struct desk_session {
    struct desk_app apps[DESK_MAX_APPS];
    int n_apps; /* slots 0..n_apps-1 are used (compact array) */
    int active; /* index of the active app, -1 = launcher */
    int alt, shift; /* modifier state tracked from the event stream */
};

void session_init(struct desk_session *s);

/* Append one launched app; returns its slot or -1 when the table is
 * full or the name does not fit. */
int session_attach(struct desk_session *s, int pid, const char *name,
                   int pipe_wr);

/* Remove slot (compacts the array); the active pointer follows the
 * slot contents, and removing the active app returns to launcher. */
void session_detach(struct desk_session *s, int slot);

/* Next slot after `from` for the switch hotkey (wraps); -1 when fewer
 * than two apps run (or `from` is the only one). */
int session_next(const struct desk_session *s, int from);

/* Feed one raw event: updates the modifier state and returns 1 when
 * the event completes the configured switch chord (bind=switch:...). */
int session_hotkey(const struct desk_config *c, struct desk_session *s,
                   const struct desk_input_event *ev);

/* Translate one KEY event into the byte(s) the tty would have
 * delivered to the app (letters honour shift, arrows are ANSI
 * sequences). Returns the byte count, 0 = nothing to forward. */
int session_key_bytes(const struct desk_input_event *ev, int shift,
                      unsigned char *out);

/* sess_io.c: the same state driven through struct desk_io. */
int session_launch(const struct desk_io *io, struct desk_session *s,
                   const char *name);
void session_switch(const struct desk_io *io, struct desk_session *s);
int session_reap(const struct desk_io *io, struct desk_session *s);
void session_drain_input(const struct desk_io *io,
                         const struct desk_config *c,
                         struct desk_session *s);
void session_teardown(const struct desk_io *io, struct desk_session *s);

/* legacy.c: no-focus fallback and the shared autostart walker. */
int session_launch_blocking(const struct desk_io *io, const char *name,
                            int kbd);
int session_autostart(const struct desk_io *io, struct desk_session *s,
                      const char *autostart, int focus, int kbd);

#endif /* ONYXDESK_SESSION_H */
