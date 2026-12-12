/*
 * sess_io.c - M3 session helpers bound to struct desk_io.
 *
 * session_launch spawns /bin/<name> with a pipe bound to the child's
 * fd 0 (F_BIND_STDIO), so the desk can forward the raw input events it
 * receives on the P2-A focus ring to the active app only. The new
 * app becomes active; the previous one is SIGSTOPped. session_switch
 * is the hotkey path (SIGSTOP old / SIGCONT new + redraw marker),
 * session_reap collects exited children (WNOHANG) and
 * session_drain_input routes the focus ring: hotkey chords to the
 * switch, everything else to the active app's pipe — or, in the
 * launcher, to the configured binds.
 */
#include <stdio.h>
#include <string.h>
#include "session.h"
#include "../kbd/kbd.h"

/* Managed launch with the stdin pipe (M3 focus mode). */
int session_launch(const struct desk_io *io, struct desk_session *s,
                   const char *name) {
    char path[DESK_NAME_MAX + 5];
    char *argv[2];
    int fds[2];
    long pid;
    int slot, prev;

    if (strlen(name) >= DESK_NAME_MAX) {
        fprintf(stderr, "desk: app name too long: %s\n", name);
        return -1;
    }
    memcpy(path, "/bin/", 5);
    strcpy(path + 5, name);
    argv[0] = path;
    argv[1] = NULL;
    if (io->pipe(fds) != 0) {
        fprintf(stderr, "desk: pipe failed for %s\n", name);
        return -1;
    }
    io->fcntl(fds[1], DESK_F_SETFL, DESK_O_NONBLOCK); /* never block on a parked app */
    io->fcntl(fds[0], DESK_F_BIND_STDIO, 0); /* child inherits fd 0 = pipe */
    pid = io->spawn(path, argv, DESK_RING);
    io->fcntl(-1, DESK_F_BIND_STDIO, 0); /* our own stdin back to the UART */
    io->close(fds[0]);
    if (pid < 0) {
        fprintf(stderr, "desk: spawn %s failed\n", name);
        io->close(fds[1]);
        return -1;
    }
    slot = session_attach(s, (int)pid, name, fds[1]);
    if (slot < 0) {
        fprintf(stderr, "desk: app table full, %s not tracked\n", name);
        io->close(fds[1]);
        return -1;
    }
    desk_emit("APP_STARTED %s %d", name, (int)pid);
    prev = s->active;
    if (prev >= 0 && prev != slot) {
        io->kill(s->apps[prev].pid, DESK_SIGSTOP);
        s->apps[prev].stopped = 1;
        desk_emit("APP_SUSPEND %s %d", s->apps[prev].name, s->apps[prev].pid);
    }
    s->active = slot;
    return 0;
}

/* Alt-tab cycle: SIGSTOP the current app, SIGCONT the next one. The
 * resumed app owns the fb and redraws itself after SIGCONT; the desk
 * repaints only when the session falls back to the launcher. */
void session_switch(const struct desk_io *io, struct desk_session *s) {
    int next = session_next(s, s->active);
    int prev = s->active;

    if (next < 0 || next == prev) return;
    if (prev >= 0) {
        io->kill(s->apps[prev].pid, DESK_SIGSTOP);
        s->apps[prev].stopped = 1;
        desk_emit("APP_SUSPEND %s %d", s->apps[prev].name, s->apps[prev].pid);
    }
    io->kill(s->apps[next].pid, DESK_SIGCONT);
    s->apps[next].stopped = 0;
    desk_emit("APP_RESUME %s %d", s->apps[next].name, s->apps[next].pid);
    desk_emit("APP_SWITCH %d %d", prev >= 0 ? s->apps[prev].pid : -1,
              s->apps[next].pid);
    s->active = next;
}

/* Reap every exited child without blocking. Returns the count. */
int session_reap(const struct desk_io *io, struct desk_session *s) {
    int reaped = 0, i, status;
    long r;

    for (i = 0; i < s->n_apps; i++) {
        r = io->waitpid(s->apps[i].pid, &status, DESK_WNOHANG);
        if (r != s->apps[i].pid) continue;
        desk_emit("APP_RETURN %d", status);
        if (s->apps[i].pipe_wr >= 0) io->close(s->apps[i].pipe_wr);
        session_detach(s, i);
        reaped++;
        i--; /* the next app slid into this slot */
    }
    return reaped;
}

/* Drain the P2-A focus ring: hotkey chords switch the active window,
 * key events go to the active app's stdin pipe (never to a parked
 * one), and in the launcher they hit the configured binds. */
void session_drain_input(const struct desk_io *io,
                         const struct desk_config *c,
                         struct desk_session *s) {
    struct desk_input_event ev[8];
    unsigned char bytes[3];
    long n;
    int i, count, bn;

    while ((n = io->input_read(ev, sizeof ev, DESK_INPUT_NONBLOCK)) > 0) {
        count = (int)(n / (long)sizeof ev[0]);
        for (i = 0; i < count; i++) {
            if (session_hotkey(c, s, &ev[i])) {
                session_switch(io, s);
                continue;
            }
            bn = session_key_bytes(&ev[i], s->shift, bytes);
            if (bn == 0) continue;
            if (s->active >= 0) {
                io->write(s->apps[s->active].pipe_wr, bytes,
                          (unsigned long)bn);
                if (ev[i].kind == DESK_EV_KEY && bn == 1)
                    desk_emit("INPUT_KEY %d %d", s->apps[s->active].pid,
                              bytes[0]);
            } else {
                kbd_report(c, bn == 1 ? bytes[0] : -1);
            }
        }
        if (n < (long)sizeof ev) break;
    }
}

/* Session teardown: wake parked apps and drop the pipes. */
void session_teardown(const struct desk_io *io, struct desk_session *s) {
    int i;

    for (i = 0; i < s->n_apps; i++) {
        if (s->apps[i].stopped) io->kill(s->apps[i].pid, DESK_SIGCONT);
        if (s->apps[i].pipe_wr >= 0) io->close(s->apps[i].pipe_wr);
    }
    s->n_apps = 0;
    s->active = -1;
}
