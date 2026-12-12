/*
 * legacy.c - the no-input-focus fallback (M2 behavior) kept as one
 * place: blocking managed launch with the tty handed to the child,
 * plus the comma-separated autostart walker shared by both modes.
 */
#include <stdio.h>
#include <string.h>
#include "session.h"
#include "../kbd/kbd.h"

/* Legacy managed launch: the tty goes to the child for the run and
 * back afterwards; the desk blocks in waitpid. APP_STARTED/APP_RETURN
 * only for a child that ran. */
int session_launch_blocking(const struct desk_io *io, const char *name,
                            int kbd) {
    char path[DESK_NAME_MAX + 5];
    char *argv[2];
    long pid, waited;
    int status = 0;

    if (strlen(name) >= DESK_NAME_MAX) {
        fprintf(stderr, "desk: app name too long: %s\n", name);
        return -1;
    }
    memcpy(path, "/bin/", 5);
    strcpy(path + 5, name);
    argv[0] = path;
    argv[1] = NULL;
    kbd_yield(io, kbd); /* the child owns the tty while it runs */
    pid = io->spawn(path, argv, DESK_RING);
    if (pid < 0) {
        fprintf(stderr, "desk: spawn %s failed\n", name);
        kbd_reclaim(io, kbd);
        return -1;
    }
    desk_emit("APP_STARTED %s %d", name, (int)pid);
    /* A parked waiter answers -EINTR/-ENOENT (runtime.c): retry like
     * libonyxc system() does, never treat those as the exit code. */
    do {
        waited = io->waitpid((int)pid, &status, 0);
    } while (waited == -DESK_EINTR || waited == -DESK_ENOENT);
    kbd_reclaim(io, kbd); /* the child returned: the tty is ours */
    if (waited < 0) status = 1;
    desk_emit("APP_RETURN %d", status);
    return 0;
}

/* Walk a comma-separated autostart list; returns 1 when at least one
 * app was launched. Focus mode tracks the apps in the session table,
 * legacy mode blocks inside each launch. */
int session_autostart(const struct desk_io *io, struct desk_session *s,
                      const char *autostart, int focus, int kbd) {
    const char *p = autostart;
    int launched = 0;

    while (p != NULL && *p != '\0') {
        const char *comma = strchr(p, ',');
        int len = comma != NULL ? (int)(comma - p) : (int)strlen(p);
        char name[DESK_NAME_MAX];

        if (len > 0 && (size_t)len < sizeof name) {
            memcpy(name, p, (size_t)len);
            name[len] = '\0';
            if (focus ? session_launch(io, s, name) == 0
                      : session_launch_blocking(io, name, kbd) == 0)
                launched = 1;
        }
        p = comma != NULL ? comma + 1 : NULL;
    }
    return launched;
}
