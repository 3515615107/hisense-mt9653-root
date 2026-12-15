// Power-key -> screen/backlight off daemon for Hisense MT9653 TV.
//
// The IR keylayout remaps kernel KEY_POWER (116) to BUTTON_1 so Android does
// not start Hisense STR standby. This daemon reads the raw evdev events and
// uses the built-in Hisense "CONTROL_SCREEN" action to turn off only the
// panel/backlight while the rest of Android keeps running.
//
// While the screen is off, the daemon grabs /dev/input/event0 so the next
// remote key press is consumed here: any key turns the screen back on and is
// not delivered to the foreground app.

#define _GNU_SOURCE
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
#include <unistd.h>
#include <sys/system_properties.h>

#define TRIGGER_KEYCODE 116 /* KEY_POWER, before keylayout remapping */
#define IR_DEVICE_NAME "Hisense Smart TV IR Receiver"
#define STATE_DIR "/data/adb/powerkey_screenoff"
#define LOCK_FILE STATE_DIR "/daemon.lock"
#define LOG_FILE STATE_DIR "/daemon.log"

static int log_fd = -1;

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
    if (len < sizeof(buf) - 1) {
        buf[len++] = '\n';
    }
    (void)write(log_fd, buf, len);
}

static void on_sigchld(int sig)
{
    (void)sig;
    while (waitpid(-1, NULL, WNOHANG) > 0) {}
}

static int screen_is_off(void)
{
    char value[PROP_VALUE_MAX] = {0};
    __system_property_get("init.svc.drawblack", value);
    return strcmp(value, "running") == 0;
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

static void send_control_screen(int on)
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
        execl("/system/bin/cmd", "cmd", "activity", "broadcast",
              "-a", "com.hisense.tvbox.CONTROL_SCREEN",
              "--ei", "type", on ? "1" : "0",
              (char *)NULL);
        _exit(127);
    }
}

/* want_off=1 -> screen/backlight off, want_off=0 -> screen on */
static int set_screen_off_state(int want_off)
{
    for (int attempt = 0; attempt < 5; attempt++) {
        send_control_screen(want_off ? 0 : 1);
        for (int i = 0; i < 10; i++) {
            usleep(100000);
            if (screen_is_off() == want_off)
                return 1;
        }
        log_msg("screen %s not active, retrying (%d)",
                want_off ? "off" : "on", attempt + 1);
    }
    log_msg("failed to turn screen %s", want_off ? "off" : "on");
    return 0;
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

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    signal(SIGCHLD, on_sigchld);

    mkdir(STATE_DIR, 0700);

    int lock_fd = open(LOCK_FILE, O_CREAT | O_RDWR | O_CLOEXEC, 0600);
    if (lock_fd >= 0 && flock(lock_fd, LOCK_EX | LOCK_NB) != 0) {
        return 0; /* another instance is already running */
    }

    log_fd = open(LOG_FILE, O_CREAT | O_WRONLY | O_APPEND | O_CLOEXEC, 0600);
    log_msg("daemon started (pid=%d)", (int)getpid());

    wait_for_services();
    log_msg("services ready, starting input monitor");

    int logged_screen_state = -1;

    for (;;) {
        char dev_path[128];
        if (find_ir_device(dev_path, sizeof(dev_path)) != 0) {
            snprintf(dev_path, sizeof(dev_path), "/dev/input/event0");
        }

        int fd = open(dev_path, O_RDONLY | O_CLOEXEC);
        if (fd < 0) {
            log_msg("open %s failed: %s", dev_path, strerror(errno));
            sleep(2);
            continue;
        }
        log_msg("opened %s", dev_path);

        int grabbed = 0;
        int power_down = 0;
        int press_started_screen_on = 0;
        struct pollfd pfd;
        pfd.fd = fd;
        pfd.events = POLLIN;

        for (;;) {
            int pr = poll(&pfd, 1, 500);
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
                }
                if (off && !grabbed) {
                    if (grab_ir(fd, 1))
                        grabbed = 1;
                } else if (!off && grabbed) {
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
                        log_msg("key %u down while screen off -> wake", ev.code);
                        (void)set_screen_off_state(0);
                        if (grab_ir(fd, 0))
                            grabbed = 0;
                    }
                } else if (ev.code == TRIGGER_KEYCODE) {
                    if (ev.value == 1) {
                        power_down = 1;
                        press_started_screen_on = !screen_is_off();
                        if (!press_started_screen_on)
                            log_msg("power key down while screen already off");
                    } else if (ev.value == 0) {
                        if (power_down && press_started_screen_on && !screen_is_off()) {
                            /* Grab before turning off so no input can leak while
                               the panel/backlight goes down. */
                            if (grab_ir(fd, 1))
                                grabbed = 1;
                            if (!set_screen_off_state(1) && grabbed) {
                                if (grab_ir(fd, 0))
                                    grabbed = 0;
                            }
                        }
                        power_down = 0;
                    }
                }
            }
            if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                int off = screen_is_off();
                if (off != logged_screen_state) {
                    log_msg("screen %s", off ? "off" : "on");
                    logged_screen_state = off;
                }
                if (off && !grabbed) {
                    if (grab_ir(fd, 1))
                        grabbed = 1;
                } else if (!off && grabbed) {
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
