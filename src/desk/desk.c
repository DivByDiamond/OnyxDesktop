/*
 * desk.c - portable desk daemon main loop.
 * Every OS contact goes through struct desk_io (io.c binds the real
 * OnyxOS syscalls on target; host tests inject a fake) and every smoke
 * marker through desk_emit(); see desk.h for the session contract.
 *
 * M3: with the P2-A input focus held (syscall 105) the desk drains the
 * raw event ring (106), forwards keys to the active app's stdin pipe,
 * and cycles windows with the bind=switch hotkey via SIGSTOP/SIGCONT
 * (session/sess_io.c). Without focus the desk degrades to the M2
 * behavior: blocking managed launch, tty binds only.
 */
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#include "desk.h"
#include "kbd/kbd.h"
#include "session/session.h"
#include "ui.h"

static const struct desk_io *g_io;
static void (*g_sink)(const char *);
static volatile sig_atomic_t g_stop;

void desk_set_io(const struct desk_io *io) { g_io = io; }

void desk_set_marker_sink(void (*sink)(const char *marker)) { g_sink = sink; }

void desk_request_stop(void) { g_stop = 1; }

/* One smoke marker per call, flushed; a test sink replaces stdout. */
void desk_emit(const char *fmt, ...) {
    char marker[64];
    va_list ap;

    va_start(ap, fmt);
    vsnprintf(marker, sizeof marker, fmt, ap);
    va_end(ap);
    if (g_sink) g_sink(marker);
    else { printf("%s\n", marker); fflush(stdout); }
}

/* GET_INFO sanity: nonzero geometry, a supported depth, and a device
 * that holds the packed frame plus the last present row, written at
 * (height-1)*pitch; u32 terms cannot overflow unsigned long. */
static int fb_sane(const struct fb_info *i) {
    unsigned long bytes = i->bpp / 8;

    if (i->width == 0 || i->height == 0) return 0;
    if (i->bpp != 16 && i->bpp != 32) return 0;
    return (unsigned long)i->width * i->height * bytes <= i->size &&
           (unsigned long)(i->height - 1) * i->pitch +
               (unsigned long)i->width * bytes <= i->size;
}

/* Row-by-row blit, the otablet present discipline: every row is
 * seeked to its pitch offset and written as one width*bytes chunk. */
static int present(const struct desk_io *io, int fd,
                   const unsigned char *frame, const struct fb_info *i) {
    unsigned long bytes = i->bpp / 8;
    unsigned long len = i->width * bytes;
    unsigned long y;

    for (y = 0; y < i->height; y++) {
        if (io->lseek(fd, (long)(y * i->pitch), SEEK_SET) < 0) return 0;
        if (io->write(fd, frame + y * i->width * bytes, len) != (long)len)
            return 0;
    }
    return 1;
}

/* Fresh launcher frame plus one present. Returns 0, or DESK_EXIT_FB
 * when the fb write failed (the note is logged here, once, not at
 * every caller). */
static int repaint(const struct desk_config *c, const struct fb_info *i,
                   unsigned char *frame, const struct desk_io *io, int fd) {
    int ok;

    ui_draw_panel(frame, i, c->panel_height, "onyxdesk");
    ui_draw_launcher(frame, i, c, -1);
    ok = present(io, fd, frame, i);
    if (!ok) fprintf(stderr, "desk: present failed\n");
    return ok ? 0 : DESK_EXIT_FB;
}

int desk_run(const struct desk_config *config, const char *autostart,
             int once) {
    struct desk_config fallback;
    const struct desk_io *io = g_io ? g_io : desk_io_default();
    struct desk_session sess;
    struct fb_info info;
    struct desk_pointer p;
    unsigned char *frame;
    unsigned long frame_bytes;
    int fd, down = 0, rc = 0, kbd = 0, focus = 0, hit, reaped;

    if (config == NULL) {
        desk_config_default(&fallback);
        config = &fallback;
    }
    g_stop = 0; /* a stop request belongs to this session only */
    if (io == NULL) {
        fprintf(stderr, "desk: no io backend\n");
        desk_emit("DESK_EXIT %d", DESK_EXIT_FB);
        return DESK_EXIT_FB;
    }
    fd = io->open(DESK_FB_DEV, DESK_FB_FLAGS);
    if (fd < 0) {
        fprintf(stderr, "desk: cannot open %s\n", DESK_FB_DEV);
        goto bad;
    }
    if (io->ioctl(fd, DESK_FB_GET_INFO, (unsigned long)&info) < 0 ||
        !fb_sane(&info)) {
        fprintf(stderr, "desk: unusable framebuffer info\n");
        goto bad;
    }
    if (io->ioctl(fd, DESK_FB_CLAIM, 0) < 0) {
        fprintf(stderr, "desk: framebuffer claim refused\n");
        goto bad; /* no RELEASE: the claim is not ours */
    }
    /* The claim is ours: arm the signal path before anything else so a
     * SIGTERM cannot bypass the RELEASE. Every exit goes through out:. */
    io->catch_signals();
    kbd = kbd_arm(io); /* raw for the session, or the binds stay off */
    /* M3: grab the P2-A input focus; without it the desk runs the
     * legacy single-app blocking mode (hotkeys and routing off). */
    focus = io->input_focus(1) == 0;
    if (focus) desk_emit("INPUT_FOCUS 1");
    else fprintf(stderr, "desk: input focus refused, hotkeys off\n");
    frame_bytes = (unsigned long)info.width * info.height * (info.bpp / 8);
    frame = io->frame_alloc(frame_bytes);
    if (frame == NULL) {
        fprintf(stderr, "desk: out of memory\n");
        rc = DESK_EXIT_FB;
        goto out;
    }
    session_init(&sess);
    desk_emit("DESK_READY");
    if ((rc = repaint(config, &info, frame, io, fd)) != 0) goto out;
    if (autostart != NULL) {
        int launched = session_autostart(io, &sess, autostart, focus, kbd);
        if (!focus && launched && once) goto out;
        if (g_stop) goto out;
        if (!focus || !once || sess.n_apps > 0) {
            if ((rc = repaint(config, &info, frame, io, fd)) != 0) goto out;
        }
    }
    for (;;) {
        if (g_stop) break;
        if (io->mouse_read(&p) < 0) break;
        if (focus) {
            session_drain_input(io, config, &sess);
            reaped = session_reap(io, &sess);
            if (reaped > 0 && sess.active < 0 &&
                (rc = repaint(config, &info, frame, io, fd)) != 0) break;
            if (once && reaped > 0) break;
        } else if (kbd) {
            kbd_pass(config, io);
        }
        io->delay(); /* every table fills every entry: see desk.h */
        if (p.buttons & DESK_BTN_EXIT) break;
        if (!(p.buttons & DESK_BTN_CLICK)) {
            down = 0;
            continue;
        }
        if (down) continue; /* held: one front edge, one launch */
        down = 1;
        hit = ui_hit_test(&info, config->panel_height, config->n_apps,
                          p.x, p.y);
        if (hit < 0) continue;
        if (focus) {
            session_launch(io, &sess, config->apps[hit]);
        } else {
            if (session_launch_blocking(io, config->apps[hit], kbd) == 0 &&
                once)
                break;
            if ((rc = repaint(config, &info, frame, io, fd)) != 0) break;
        }
        if (g_stop) break;
    }
out:
    if (focus) {
        session_teardown(io, &sess);
        io->input_focus(0); /* hand raw input back to the tty */
    }
    if (frame != NULL) io->frame_free(frame);
    kbd_yield(io, kbd); /* hand the tty back on the way out */
    io->ioctl(fd, DESK_FB_RELEASE, 0); /* exactly one RELEASE per claim */
    io->close(fd);
    desk_emit("DESK_EXIT %d", rc);
    return rc;
bad: /* fb open/info/claim failures: no claim to release */
    if (fd >= 0) io->close(fd);
    desk_emit("DESK_EXIT %d", DESK_EXIT_FB);
    return DESK_EXIT_FB;
}
