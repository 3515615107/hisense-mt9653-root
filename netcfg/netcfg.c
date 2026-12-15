#define _GNU_SOURCE
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <errno.h>
#include <time.h>
#include <sys/socket.h>
#include <sys/ioctl.h>
#include <sys/stat.h>
#include <sys/mount.h>
#include <net/if.h>
#include <netinet/in.h>
#include <arpa/inet.h>

static int kfd = -1;
static void klog(const char *fmt, ...) {
    char buf[768];
    int n = snprintf(buf, sizeof(buf), "<0>NETCFG: ");
    va_list ap; va_start(ap, fmt);
    n += vsnprintf(buf + n, sizeof(buf) - n, fmt, ap);
    va_end(ap);
    if (n > (int)sizeof(buf) - 2) n = sizeof(buf) - 2;
    buf[n++] = '\n';
    if (kfd >= 0) { ssize_t r = write(kfd, buf, n); (void)r; }
    if (getenv("NETCFG_STDOUT")) { fwrite(buf, 1, n, stdout); fflush(stdout); }
}
static void copy_file(const char *src, const char *dst, int append) {
    char buf[4096];
    int in = open(src, O_RDONLY);
    if (in < 0) return;
    int out = open(dst, O_WRONLY | O_CREAT | (append ? O_APPEND : O_TRUNC), 0644);
    if (out < 0) { close(in); return; }
    ssize_t n;
    while ((n = read(in, buf, sizeof(buf))) > 0) {
        ssize_t off = 0;
        while (off < n) { ssize_t w = write(out, buf + off, n - off); if (w <= 0) break; off += w; }
    }
    close(in); close(out);
}

static int cache_is_mounted(void) {
    int f = open("/proc/mounts", O_RDONLY);
    if (f < 0) return 0;
    char buf[8192]; ssize_t n = read(f, buf, sizeof(buf)-1); close(f);
    if (n <= 0) return 0; buf[n] = 0;
    return strstr(buf, " /cache ") != NULL;
}
static void wait_cache(void) {
    for (int i = 0; i < 20; i++) {
        if (cache_is_mounted()) { klog("cache mounted after %d sec", i); return; }
        sleep(1);
    }
    klog("cache mount wait timeout");
}

int main(int argc, char **argv) {
    int testmode = (argc > 1 && strcmp(argv[1], "test") == 0);
    if (!testmode) { kfd = open("/dev/kmsg", O_WRONLY | O_CLOEXEC); wait_cache(); }
    if (testmode) setenv("NETCFG_STDOUT", "1", 1);
    klog("start testmode=%d", testmode);
    int s = socket(AF_INET, SOCK_DGRAM, 0);
    if (s < 0) { klog("socket err %s", strerror(errno)); return 1; }
    struct ifreq ifr;
    memset(&ifr, 0, sizeof(ifr));
    strncpy(ifr.ifr_name, "eth0", IFNAMSIZ - 1);
    if (ioctl(s, SIOCGIFFLAGS, &ifr) < 0) { klog("SIOCGIFFLAGS err %s", strerror(errno)); }
    else { klog("flags=0x%x", ifr.ifr_flags); }
    if (!testmode) {
        memset(&ifr, 0, sizeof(ifr));
        strncpy(ifr.ifr_name, "eth0", IFNAMSIZ - 1);
        struct sockaddr_in *sin = (struct sockaddr_in *)&ifr.ifr_addr;
        sin->sin_family = AF_INET;
        inet_pton(AF_INET, "192.168.1.155", &sin->sin_addr);
        if (ioctl(s, SIOCSIFADDR, &ifr) < 0) klog("SIOCSIFADDR err %s", strerror(errno));
        else klog("SIOCSIFADDR ok");
        memset(&ifr, 0, sizeof(ifr));
        strncpy(ifr.ifr_name, "eth0", IFNAMSIZ - 1);
        sin = (struct sockaddr_in *)&ifr.ifr_netmask;
        sin->sin_family = AF_INET;
        inet_pton(AF_INET, "255.255.255.0", &sin->sin_addr);
        if (ioctl(s, SIOCSIFNETMASK, &ifr) < 0) klog("SIOCSIFNETMASK err %s", strerror(errno));
        else klog("SIOCSIFNETMASK ok");
        memset(&ifr, 0, sizeof(ifr));
        strncpy(ifr.ifr_name, "eth0", IFNAMSIZ - 1);
        if (ioctl(s, SIOCGIFFLAGS, &ifr) == 0) {
            ifr.ifr_flags |= IFF_UP | IFF_RUNNING;
            if (ioctl(s, SIOCSIFFLAGS, &ifr) < 0) klog("SIOCSIFFLAGS err %s", strerror(errno));
            else klog("SIOCSIFFLAGS up ok");
        }
    }
    char path[128], buf[256];
    const char *attrs[] = {"address", "carrier", "operstate", "speed", NULL};
    for (int i = 0; attrs[i]; i++) {
        snprintf(path, sizeof(path), "/sys/class/net/eth0/%s", attrs[i]);
        int f = open(path, O_RDONLY);
        if (f >= 0) { ssize_t n = read(f, buf, sizeof(buf) - 1); close(f); if (n > 0) { buf[n] = 0; for (int j = 0; j < n; j++) if (buf[j] == '\n') buf[j] = 0; klog("eth0 %s=%s", attrs[i], buf); } }
        else klog("eth0 %s read err %s", attrs[i], strerror(errno));
    }
    if (testmode) return 0;
    klog("sleeping 1");
    sleep(1);
    const char *logp = "/tmp/netdiag.log";
    unlink(logp);
    copy_file("/proc/net/dev", logp, 1);
    copy_file("/proc/net/tcp", logp, 1);
    copy_file("/proc/net/route", logp, 1);
    copy_file("/proc/net/arp", logp, 1);
    copy_file("/proc/mounts", logp, 1);
    int cache_ok = cache_is_mounted();
    if (cache_ok) { copy_file(logp, "/cache/netdiag.log", 0); sync(); klog("wrote cache log"); }
    else klog("cache not mounted");
    klog("done");
    return 0;
}
