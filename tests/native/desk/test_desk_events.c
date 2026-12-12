/*
 * test_desk_events.c - desk_run mouse-loop tests.
 *
 * The fake event queue drives the launcher: a front-edge click maps
 * through ui_hit_test to the configured app, spawn failures fall back
 * to the launcher without APP_STARTED, button 2 and the stop request
 * (signal path) exit cleanly, and the RELEASE discipline holds.
 */
#include "fake_desk.h"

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

static void test_click_launch_and_return(void) {
    struct desk_config c;
    const char *want[] = {"DESK_READY", "APP_STARTED osnake 9",
                          "APP_RETURN 0", "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    F.spawn_pid = 9;
    fake_event(0, 3, DESK_BTN_CLICK); /* row 0: y=3 is under panel 2 */
    fake_event(0, 3, 0);
    fake_event(0, 0, DESK_BTN_EXIT);
    CHECK(desk_run(&c, 0, 0) == 0);
    CHECK(markers_exact(want, 4));
    CHECK(strcmp(F.spawn_path, "/bin/osnake") == 0);
    CHECK(F.wait_calls == 1);
    /* Initial paint + repaint after the app returned to the loop. */
    CHECK(F.writes == 8 && F.lseeks == 8);
    CHECK(release_is_last_ioctl());
}

static void test_click_second_app(void) {
    struct desk_config c;
    const char *want[] = {"DESK_READY", "APP_STARTED ochat-gui 7",
                          "APP_RETURN 0", "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    F.info.height = 32;
    F.info.size = 8u * 32u * 2u;
    fake_event(0, 20, DESK_BTN_CLICK); /* row 1 */
    fake_event(0, 20, 0);
    fake_event(0, 0, DESK_BTN_EXIT);
    CHECK(desk_run(&c, 0, 0) == 0);
    CHECK(markers_exact(want, 4));
    CHECK(strcmp(F.spawn_path, "/bin/ochat-gui") == 0);
}

static void test_spawn_fail_returns_to_launcher(void) {
    struct desk_config c;
    const char *want[] = {"DESK_READY", "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    F.spawn_pid = -1;
    fake_event(0, 3, DESK_BTN_CLICK);
    fake_event(0, 3, 0);
    fake_event(0, 0, DESK_BTN_EXIT);
    CHECK(desk_run(&c, 0, 0) == 0);
    CHECK(markers_exact(want, 2)); /* no APP_STARTED: the app never ran */
    CHECK(F.spawn_calls == 1 && F.wait_calls == 0);
    CHECK(F.writes == 8); /* fell back to the launcher and repainted */
    CHECK(release_is_last_ioctl());
}

static void test_panel_click_ignored(void) {
    struct desk_config c;
    const char *want[] = {"DESK_READY", "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    fake_event(0, 0, DESK_BTN_CLICK); /* y=0 is inside the panel strip */
    fake_event(0, 0, 0);
    fake_event(0, 0, DESK_BTN_EXIT);
    CHECK(desk_run(&c, 0, 0) == 0);
    CHECK(markers_exact(want, 2));
    CHECK(F.spawn_calls == 0);
}

static void test_button2_exits(void) {
    struct desk_config c;
    const char *want[] = {"DESK_READY", "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    fake_event(0, 0, DESK_BTN_EXIT);
    CHECK(desk_run(&c, 0, 0) == 0);
    CHECK(markers_exact(want, 2));
    CHECK(F.releases == 1 && F.closes == 1);
    CHECK(F.writes == 4); /* launcher painted once, never overdrawn */
}

static void test_mouse_error_exits(void) {
    struct desk_config c;
    const char *want[] = {"DESK_READY", "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    F.mouse_fail = 1;
    CHECK(desk_run(&c, 0, 0) == 0);
    CHECK(markers_exact(want, 2));
    CHECK(release_is_last_ioctl());
}

static void test_stop_request_exits(void) {
    struct desk_config c;
    const char *want[] = {"DESK_READY", "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    F.stop_on_poll = 1; /* what the SIGTERM/SIGINT handler does */
    CHECK(desk_run(&c, 0, 0) == 0);
    CHECK(markers_exact(want, 2));
    CHECK(release_is_last_ioctl());
}

static void test_default_config_built_in_list(void) {
    const char *want[] = {"DESK_READY", "APP_STARTED osnake 7",
                          "APP_RETURN 0", "DESK_EXIT 0"};

    fake_install();
    /* NULL config: built-in defaults, and the built-in app list is
     * live: a click below the default 24 px panel launches osnake. */
    F.info.height = 32;
    F.info.size = 8u * 32u * 2u;
    fake_event(0, 28, DESK_BTN_CLICK); /* row 0 under the 24 px panel */
    fake_event(0, 28, 0);
    fake_event(0, 0, DESK_BTN_EXIT);
    CHECK(desk_run(0, 0, 0) == 0);
    CHECK(markers_exact(want, 4));
    CHECK(strcmp(F.spawn_path, "/bin/osnake") == 0);
    CHECK(release_is_last_ioctl());
}

static void test_click_once_exits_after_app(void) {
    struct desk_config c;
    const char *want[] = {"DESK_READY", "APP_STARTED osnake 7",
                          "APP_RETURN 0", "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    fake_event(0, 3, DESK_BTN_CLICK);
    fake_event(0, 3, 0); /* release: never reached, once exits first */
    CHECK(desk_run(&c, 0, 1) == 0);
    CHECK(markers_exact(want, 4));
    CHECK(strcmp(F.spawn_path, "/bin/osnake") == 0);
    CHECK(F.wait_calls == 1);
    CHECK(F.writes == 4); /* launcher painted once, no repaint after */
    CHECK(release_is_last_ioctl());
}

static void test_spawn_fail_once_returns_to_launcher(void) {
    struct desk_config c;
    const char *want[] = {"DESK_READY", "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    F.spawn_pid = -1;
    fake_event(0, 3, DESK_BTN_CLICK);
    fake_event(0, 3, 0);
    fake_event(0, 0, DESK_BTN_EXIT);
    CHECK(desk_run(&c, 0, 1) == 0);
    CHECK(markers_exact(want, 2)); /* no APP_STARTED, no early exit */
    CHECK(F.spawn_calls == 1 && F.wait_calls == 0);
    CHECK(F.writes == 8); /* back to the launcher and repainted */
    CHECK(release_is_last_ioctl());
}

/* M3: two autostarted apps, alt-tab switch, key forwarded to the
 * active app's pipe, right-click quits; the parked app gets SIGCONT
 * again at teardown. */
static void test_m3_switch_and_forward(void) {
    struct desk_config c;
    const char *want[] = {
        "INPUT_FOCUS 1", "DESK_READY",
        "APP_STARTED osnake 7", "APP_STARTED ochat-gui 8",
        "APP_SUSPEND osnake 7",
        "APP_SUSPEND ochat-gui 8", "APP_RESUME osnake 7",
        "APP_SWITCH 8 7", "INPUT_KEY 7 97", "DESK_EXIT 0",
    };

    fake_install();
    fake_config(&c, 2);
    c.bind_key[DESK_BIND_SWITCH] = DESK_KEY_TAB; /* alt-tab chord */
    c.switch_alt = 1;
    F.focus_fail = 0;      /* M3 mode: input focus acquired */
    F.hold_children = 1;   /* both apps keep running */
    fake_inev(DESK_EV_KEY, DESK_WIRE_LALT, 1, 0);
    fake_inev(DESK_EV_KEY, DESK_WIRE_TAB, 1, 0);   /* alt+tab: switch */
    fake_inev(DESK_EV_KEY, DESK_WIRE_LETTER, 1, 'a'); /* to active app */
    fake_event(0, 0, 0);                          /* neutral pass */
    fake_event(0, 0, DESK_BTN_EXIT);
    CHECK(desk_run(&c, "osnake,ochat-gui", 0) == 0);
    CHECK(markers_exact(want, 10));
    /* SIGSTOP old / SIGCONT new on switch, SIGCONT at teardown. */
    CHECK(F.n_kills == 4);
    CHECK(F.kills[0][0] == 7 && F.kills[0][1] == DESK_SIGSTOP);
    CHECK(F.kills[1][0] == 8 && F.kills[1][1] == DESK_SIGSTOP);
    CHECK(F.kills[2][0] == 7 && F.kills[2][1] == DESK_SIGCONT);
    CHECK(F.kills[3][0] == 8 && F.kills[3][1] == DESK_SIGCONT);
    /* 'a' went to the active app's stdin pipe, not the tty. */
    CHECK(F.n_pipe_writes == 1 && F.pipe_writes[0] == 'a');
    CHECK(F.pipe_calls == 2 && F.focus_state == 0); /* focus released */
    CHECK(release_is_last_ioctl());
}

/* M3: the active app exits -> reaped via WNOHANG, launcher repaints,
 * --once leaves right after the first return. */
static void test_m3_reap_once(void) {
    struct desk_config c;
    const char *want[] = {"INPUT_FOCUS 1", "DESK_READY",
                          "APP_STARTED osnake 7", "APP_RETURN 0",
                          "DESK_EXIT 0"};

    fake_install();
    fake_config(&c, 2);
    F.focus_fail = 0;
    c.bind_key[DESK_BIND_SWITCH] = DESK_KEY_TAB;
    c.switch_alt = 1;
    /* hold_children clear: the first WNOHANG poll reaps the child. */
    fake_event(0, 0, DESK_BTN_EXIT); /* never reached: once exits first */
    CHECK(desk_run(&c, "osnake", 1) == 0);
    CHECK(markers_exact(want, 5));
    CHECK(F.wait_calls == 1 && F.releases == 1);
}

int main(void) {
    test_click_launch_and_return();
    test_click_second_app();
    test_spawn_fail_returns_to_launcher();
    test_click_once_exits_after_app();
    test_spawn_fail_once_returns_to_launcher();
    test_panel_click_ignored();
    test_button2_exits();
    test_mouse_error_exits();
    test_stop_request_exits();
    test_default_config_built_in_list();
    test_m3_switch_and_forward();
    test_m3_reap_once();
    printf("\ntest_desk_events: %d checks, %d failures\n", checks, failures);
    return failures > 0;
}
