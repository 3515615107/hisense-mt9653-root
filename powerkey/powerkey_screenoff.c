// Power-key -> original Hisense direct screen-off (short press) and original
// standby selection menu (long press >= 2s).
//
// The IR keylayout remaps kernel KEY_POWER (116) to FUNCTION so Android's
// PhoneWindowManager never sees KEYCODE_POWER (which would bypass the retail
// standby selection menu because persist.sys.tofac_mode=M on this TV, and
// could enter STR or shutdown directly).
//
// This daemon watches raw /dev/input/event0 IR events and:
//   - short press: call the original ViewService TVBox screen-off entry
//     (com.hisense.tvbox_user_set, isPowerKey=false) -> 息屏智音/only panel off
//   - long press >= 2s: call the original standby selection menu entry
//     (com.hisense.tvbox.ENTRY, isPowerKey=true)
// On screen-off it pauses the active media and while in screen-off/TVBox mode
// it consumes the wake key, clears the TVBox state and sends CONTROL_SCREEN
// type=1 so the panel/backlight turns back on on the previous foreground app.

#define _GNU_SOURCE
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include <sys/system_properties.h>

#define TRIGGER_KEYCODE 116 /* KEY_POWER, before keylayout remapping */
#define LONG_PRESS_MS 2000
#define IR_DEVICE_NAME "Hisense Smart TV IR Receiver"
#define STATE_DIR "/data/adb/powerkey_screenoff"
#define LOCK_FILE STATE_DIR "/daemon.lock"
#define LOG_FILE STATE_DIR "/daemon.log"

static int log_fd = -1;
static int bg_task_id = -1;

static void log_msg(const char *fmt, ...)
{
    if (log_fd < 0)
        return;
    char buf[512];
    struct timeval tv;
    gettimeofday(&tv, NULL);
    int n = snprintf(buf, sizeof(buf), "%ld.%03ld ", (long)tv.tv_sec, (long)(tv.tv_usec / 1000));
    if (n < 0 || n >= (int)sizeof(buf))
        return;
    va_list ap;
    va_start(ap, fmt);
    int m = vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
    va_end(ap);
    if (m < 0)
        return;
    size_t len = strnlen(buf, sizeof(buf));
    if (len < sizeof(buf) - 1)
        buf[len++] = '\n';
    (void)write(log_fd, buf, len);
}

static void on_sigchld(int sig)
{
    (void)sig;
    while (waitpid(-1, NULL, WNOHANG) > 0) {}
}

static void get_prop(const char *name, char *buf)
{
    buf[0] = '\0';
    __system_property_get(name, buf);
}

static int prop_equals(const char *name, const char *expected)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get(name, value);
    return strcmp(value, expected) == 0;
}

static int screen_is_off(void)
{
    return prop_equals("init.svc.drawblack", "running");
}

static long long now_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000LL + ts.tv_nsec / 1000000LL;
}

static int tvbox_state_active(void)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get("sys.tvbox.state", value);
    return value[0] != '\0' && strcmp(value, "0") != 0;
}

static double uptime_seconds(void)
{
    FILE *f = fopen("/proc/uptime", "re");
    if (!f)
        return 0.0;
    double up = 0.0;
    if (fscanf(f, "%lf", &up) != 1)
        up = 0.0;
    fclose(f);
    return up;
}

static void wait_for_services(void)
{
    char value[PROP_VALUE_MAX] = {0};
    for (;;) {
        __system_property_get("sys.boot_completed", value);
        if (strcmp(value, "1") == 0)
            break;
        sleep(1);
    }
    /* TVServices' KeyCodeIntentHandler takes several seconds after
       boot_completed to connect its SystemManager/AudioManager listeners. */
    if (uptime_seconds() < 45.0)
        sleep(15);
}

static void run_program(char *const argv[])
{
    pid_t pid = fork();
    if (pid < 0) {
        log_msg("fork failed: %s", strerror(errno));
        return;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO)
                close(devnull);
        }
        execv(argv[0], argv);
        _exit(127);
    }
}

static void send_control_screen(int on)
{
    char type_arg[8];
    snprintf(type_arg, sizeof(type_arg), "%d", on ? 1 : 0);
    char *argv[] = {
        "/system/bin/cmd", "activity", "broadcast",
        "-a", "com.hisense.tvbox.CONTROL_SCREEN",
        "--ei", "type", type_arg,
        NULL
    };
    run_program(argv);
}

static void run_program_wait(char *const argv[])
{
    sigset_t set, old;
    sigemptyset(&set);
    sigaddset(&set, SIGCHLD);
    sigprocmask(SIG_BLOCK, &set, &old);
    pid_t pid = fork();
    if (pid < 0) {
        log_msg("fork failed: %s", strerror(errno));
        sigprocmask(SIG_SETMASK, &old, NULL);
        return;
    }
    if (pid == 0) {
        int devnull = open("/dev/null", O_RDWR);
        if (devnull >= 0) {
            dup2(devnull, STDIN_FILENO);
            dup2(devnull, STDOUT_FILENO);
            dup2(devnull, STDERR_FILENO);
            if (devnull > STDERR_FILENO)
                close(devnull);
        }
        execv(argv[0], argv);
        _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {}
    sigprocmask(SIG_SETMASK, &old, NULL);
}

static int parse_task_id_from_line(const char *line)
{
    const char *p = line;
    const char *last = NULL;
    while ((p = strstr(p, " t")) != NULL) {
        if (isdigit((unsigned char)p[2]))
            last = p + 2;
        p += 2;
    }
    return last ? atoi(last) : -1;
}

static int get_resumed_task_id(void)
{
    FILE *fp = popen("/system/bin/dumpsys activity activities 2>/dev/null", "r");
    if (!fp)
        return -1;
    char line[1024];
    int task = -1;
    while (fgets(line, sizeof(line), fp)) {
        if (strstr(line, "mResumedActivity:")) {
            int t = parse_task_id_from_line(line);
            if (t > 0) {
                task = t;
                break;
            }
        }
    }
    pclose(fp);
    return task;
}

static int get_home_task_id(void)
{
    FILE *fp = popen("/system/bin/am stack list 2>/dev/null", "r");
    if (!fp)
        return -1;
    char line[1024];
    int next_is_home_task = 0;
    int home = -1;
    while (fgets(line, sizeof(line), fp)) {
        if (strstr(line, "mActivityType=home")) {
            next_is_home_task = 1;
            continue;
        }
        if (next_is_home_task) {
            char *p = strstr(line, "taskId=");
            if (p) {
                home = atoi(p + 7);
                break;
            }
        }
    }
    pclose(fp);
    return home;
}

/* Pause the foreground video/app that doesn't handle media keys: move it to
   background via HOME so Android pauses its Activity/audio, remember the
   task id, and bring it back to the front before turning the panel back on. */
static void background_top_task(void)
{
    if (bg_task_id > 0)
        return;
    int top = get_resumed_task_id();
    int home = get_home_task_id();
    log_msg("screen-off top task=%d home task=%d", top, home);
    if (top <= 0 || top == home) {
        log_msg("no background switch (home/unknown top task)");
        return;
    }
    bg_task_id = top;
    log_msg("background task %d via KEYCODE_HOME to pause foreground playback", top);
    char *argv[] = {
        "/system/bin/input", "keyevent", "KEYCODE_HOME",
        NULL
    };
    run_program_wait(argv);
}

static void restore_backgrounded_task(void)
{
    if (bg_task_id <= 0)
        return;
    int task = bg_task_id;
    bg_task_id = -1;
    char idarg[16];
    snprintf(idarg, sizeof(idarg), "%d", task);
    log_msg("restore task %d before screen on", task);
    char *lock_argv[] = {
        "/system/bin/am", "task", "lock", idarg,
        NULL
    };
    run_program_wait(lock_argv);
    char *stop_argv[] = {
        "/system/bin/am", "task", "lock", "stop",
        NULL
    };
    run_program_wait(stop_argv);
}

static void pause_media(void)
{
    log_msg("pause media on screen off");
    char *session_argv[] = {
        "/system/bin/cmd", "media_session", "dispatch", "pause",
        NULL
    };
    char *key_argv[] = {
        "/system/bin/input", "keyevent", "KEYCODE_MEDIA_PAUSE",
        NULL
    };
    run_program(session_argv);
    run_program(key_argv);
}

static void start_tvbox_menu(void)
{
    if (!prop_equals("persist.sys.tvbox.enable", "1"))
        __system_property_set("persist.sys.tvbox.enable", "1");
    log_msg("trigger original standby menu (standby.show=%d)",
            prop_equals("sys.vt.standby.show", "1"));
    char *argv[] = {
        "/system/bin/am", "start-foreground-service",
        "-n", "com.hisense.electronictutorial/.service.ViewService",
        "-a", "com.hisense.tvbox.ENTRY",
        NULL
    };
    run_program(argv);
}

static void clear_tvbox_state(void)
{
    __system_property_set("sys.tvbox.state", "0");
    __system_property_set("sys.aicloud.state", "0");
    if (prop_equals("persist.sys.tvmoon.mode", "true"))
        __system_property_set("persist.sys.tvmoon.mode", "false");
}

static void start_direct_screen_off(void)
{
    log_msg("short press -> direct screen-off (pause media + CONTROL_SCREEN type=0)");
    clear_tvbox_state();
    pause_media();
    send_control_screen(0);
}

static void close_standby_menu(void)
{
    char *argv[] = {
        "/system/bin/input", "keyevent", "KEYCODE_BACK",
        NULL
    };
    run_program(argv);
}

static int wait_screen_state(int want_off, int timeout_ms)
{
    for (int waited = 0; waited <= timeout_ms; waited += 100) {
        if (screen_is_off() == want_off)
            return 1;
        usleep(100000);
    }
    return screen_is_off() == want_off;
}

static int set_control_screen_state(int want_off)
{
    for (int attempt = 0; attempt < 5; attempt++) {
        send_control_screen(want_off ? 0 : 1);
        if (wait_screen_state(want_off, 1000))
            return 1;
        log_msg("CONTROL_SCREEN type=%d not active, retrying (%d)",
                want_off ? 0 : 1, attempt + 1);
    }
    log_msg("failed to change screen state to %s", want_off ? "off" : "on");
    return 0;
}

/* Wake from screen-off/TVBox mode without sending the original
   com.hisense.tvbox.EXIT broadcast: that broadcast makes TVServices/AppSwitch
   emit com.hisense.tvbox_entry state=0, which forces the launcher (home) to
   the foreground.  Clearing the state properties and sending CONTROL_SCREEN
   type=1 wakes the panel and preserves the previous foreground app. */
static void wake_from_tvbox_or_screenoff(void)
{
    char state[PROP_VALUE_MAX] = {0};
    get_prop("sys.tvbox.state", state);
    log_msg("wake requested (tvbox.state='%s')", state);

    clear_tvbox_state();
    restore_backgrounded_task();
    if (set_control_screen_state(0))
        log_msg("wake via CONTROL_SCREEN type=1 ok (foreground preserved)");
}

static int grab_ir(int fd, int grab)
{
    int r = ioctl(fd, EVIOCGRAB, (void *)(intptr_t)(grab ? 1 : 0));
    log_msg("EVIOCGRAB %d -> %d%s%s", grab, r,
            r < 0 ? " " : "", r < 0 ? strerror(errno) : "");
    return r == 0;
}

static int find_ir_device(char *path, size_t path_len)
{
    DIR *dir = opendir("/sys/class/input");
    if (dir) {
        struct dirent *de;
        while ((de = readdir(dir)) != NULL) {
            if (strncmp(de->d_name, "event", 5) != 0)
                continue;
            char name_path[256];
            snprintf(name_path, sizeof(name_path), "/sys/class/input/%s/device/name", de->d_name);
            int fd = open(name_path, O_RDONLY);
            if (fd < 0)
                continue;
            char name[128] = {0};
            ssize_t n = read(fd, name, sizeof(name) - 1);
            close(fd);
            if (n <= 0)
                continue;
            while (n > 0 && (name[n - 1] == '\n' || name[n - 1] == '\r' || name[n - 1] == ' '))
                name[--n] = '\0';
            if (strcmp(name, IR_DEVICE_NAME) == 0) {
                snprintf(path, path_len, "/dev/input/%s", de->d_name);
                closedir(dir);
                return 0;
            }
        }
        closedir(dir);
    }
    return -1;
}

/* Returns 1 when a direct screen-off was requested. */
static int on_short_press(void)
{
    if (screen_is_off()) {
        log_msg("short press while screen off -> wake");
        wake_from_tvbox_or_screenoff();
        return 0;
    }
    if (tvbox_state_active()) {
        char state[PROP_VALUE_MAX] = {0};
        get_prop("sys.tvbox.state", state);
        log_msg("short press while tvbox.active='%s' -> clear state/wake", state);
        wake_from_tvbox_or_screenoff();
        return 0;
    }
    if (prop_equals("sys.vt.standby.show", "1")) {
        log_msg("short press while standby menu showing -> close menu then screen off");
        close_standby_menu();
        usleep(500000);
    }
    start_direct_screen_off();
    return 1;
}

static void on_long_press(void)
{
    if (screen_is_off()) {
        log_msg("long press while screen off -> wake");
        wake_from_tvbox_or_screenoff();
        return;
    }
    if (tvbox_state_active()) {
        char state[PROP_VALUE_MAX] = {0};
        get_prop("sys.tvbox.state", state);
        log_msg("long press while tvbox.active='%s' -> clear state/wake", state);
        wake_from_tvbox_or_screenoff();
        return;
    }
    if (prop_equals("sys.vt.standby.show", "1")) {
        log_msg("long press while standby menu showing -> close menu");
        close_standby_menu();
        return;
    }
    start_tvbox_menu();
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, on_sigchld);

    mkdir(STATE_DIR, 0700);

    int lock_fd = open(LOCK_FILE, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock_fd >= 0 && flock(lock_fd, LOCK_EX | LOCK_NB) != 0)
        return 0; /* another instance is already running */

    log_fd = open(LOG_FILE, O_CREAT | O_WRONLY | O_APPEND | O_CLOEXEC, 0600);
    log_msg("daemon started (pid=%d)", (int)getpid());

    wait_for_services();
    log_msg("services ready, starting input monitor");

    int logged_screen_state = -1;

    for (;;) {
        char dev_path[128];
        if (find_ir_device(dev_path, sizeof(dev_path)) != 0)
            snprintf(dev_path, sizeof(dev_path), "/dev/input/event0");

        int fd = open(dev_path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            log_msg("open %s failed: %s", dev_path, strerror(errno));
            sleep(2);
            continue;
        }
        log_msg("opened %s", dev_path);

        int grabbed = 0;
        int waking = 0;
        int power_down = 0;
        int long_fired = 0;
        long long power_down_ms = 0;
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;

        for (;;) {
            int timeout_ms = 500;
            if (power_down && !long_fired) {
                long long elapsed = now_ms() - power_down_ms;
                if (elapsed >= LONG_PRESS_MS) {
                    long_fired = 1;
                    log_msg("power key held %lldms -> long press menu", elapsed);
                    on_long_press();
                } else {
                    long long remain = LONG_PRESS_MS - elapsed;
                    if (remain < 10)
                        remain = 10;
                    if (remain < timeout_ms)
                        timeout_ms = (int)remain;
                }
            }
            int pr = poll(&pfd, 1, timeout_ms);
            if (pr < 0) {
                if (errno == EINTR)
                    continue;
                log_msg("poll failed: %s", strerror(errno));
                break;
            }
            if (pr == 0) {
                int off = screen_is_off();
                if (off != logged_screen_state) {
                    log_msg("screen %s", off ? "off" : "on");
                    logged_screen_state = off;
                    if (off) {
                        clear_tvbox_state();
                        pause_media();
                        if (!grabbed && !waking) {
                            if (grab_ir(fd, 1))
                                grabbed = 1;
                        }
                        background_top_task();
                    } else {
                        restore_backgrounded_task();
                    }
                }
                if (off && !grabbed && !waking) {
                    power_down = 0;
                    long_fired = 0;
                    if (grab_ir(fd, 1))
                        grabbed = 1;
                } else if (!off && grabbed && !waking) {
                    if (grab_ir(fd, 0))
                        grabbed = 0;
                }
                continue;
            }
            if (pfd.revents & (POLLERR | POLLHUP | POLLNVAL)) {
                log_msg("evdev error/hangup, reopening");
                break;
            }
            if (!(pfd.revents & POLLIN))
                continue;

            struct input_event ev;
            ssize_t n = read(fd, &ev, sizeof(ev));
            if (n < 0) {
                if (errno == EINTR)
                    continue;
                log_msg("read %s failed: %s", dev_path, strerror(errno));
                usleep(200000);
                break;
            }
            if (n == 0) {
                log_msg("evdev EOF, reopening");
                break;
            }
            if (n != (ssize_t)sizeof(ev))
                continue;

            if (ev.type == EV_KEY) {
                if (grabbed) {
                    if (ev.value == 1) {
                        if (!waking) {
                            waking = 1;
                            log_msg("key %u down while grabbed -> wake", ev.code);
                            wake_from_tvbox_or_screenoff();
                        }
                    } else if (ev.value == 0 && waking) {
                        if (!screen_is_off() && grab_ir(fd, 0))
                            grabbed = 0;
                        waking = 0;
                    }
                } else if (ev.code == TRIGGER_KEYCODE) {
                    if (ev.value == 1 && !power_down) {
                        power_down = 1;
                        long_fired = 0;
                        power_down_ms = now_ms();
                    } else if (ev.value == 0 && power_down) {
                        int already_long = long_fired;
                        long long duration = now_ms() - power_down_ms;
                        power_down = 0;
                        long_fired = 0;
                        if (already_long) {
                            log_msg("power key release after long press (%lldms)", duration);
                        } else if (duration >= LONG_PRESS_MS) {
                            log_msg("power key held %lldms -> long press menu", duration);
                            on_long_press();
                        } else {
                            log_msg("power key short press (%lldms)", duration);
                            if (on_short_press()) {
                                if (wait_screen_state(1, 1000)) {
                                    if (grab_ir(fd, 1))
                                        grabbed = 1;
                                    logged_screen_state = 1;
                                    background_top_task();
                                } else {
                                    log_msg("short press screen-off did not start in time");
                                }
                            }
                        }
                    }
                }
            }
            if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                int off = screen_is_off();
                if (off != logged_screen_state) {
                    log_msg("screen %s", off ? "off" : "on");
                    logged_screen_state = off;
                    if (off) {
                        clear_tvbox_state();
                        pause_media();
                        if (!grabbed && !waking) {
                            if (grab_ir(fd, 1))
                                grabbed = 1;
                        }
                        background_top_task();
                    } else {
                        restore_backgrounded_task();
                    }
                }
                if (off && !grabbed && !waking) {
                    power_down = 0;
                    long_fired = 0;
                    if (grab_ir(fd, 1))
                        grabbed = 1;
                } else if (!off && grabbed && !waking) {
                    if (grab_ir(fd, 0))
                        grabbed = 0;
                }
            }
        }
        if (grabbed)
            grab_ir(fd, 0);
        close(fd);
        sleep(1);
    }
    return 0;
}
