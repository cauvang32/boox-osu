#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#define RAW_MAX_X 20966.0
#define RAW_MAX_Y 15725.0
#define UNITS_PER_MM 100.0
#define OUT_MAX 32767

struct raw_ev64 {
    int64_t sec;
    int64_t usec;
    uint16_t type;
    uint16_t code;
    int32_t value;
};

static volatile sig_atomic_t running = 1;
static void on_sig(int s) { (void)s; running = 0; }

static int read_exact(int fd, void *buf, size_t n) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < n && running) {
        ssize_t r = read(fd, p + got, n - got);
        if (r <= 0) {
            if (r < 0 && errno == EINTR) continue;
            return 0;
        }
        got += (size_t)r;
    }
    return running ? 1 : 0;
}

static void emit(int fd, uint16_t type, uint16_t code, int32_t val) {
    struct input_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = type;
    ev.code = code;
    ev.value = val;
    if (write(fd, &ev, sizeof(ev)) < 0) {
        /* ignore transient write error in minimal CLI bridge */
    }
}

int main(int argc, char **argv) {
    int rot = 90;          // 90 hoặc 270: dựng dọc | 0 hoặc 180: đặt ngang
    double area_w = 96.0;  // chiều rộng vùng vẽ (mm)
    double area_h = 54.0;  // chiều cao vùng vẽ (mm)
    double off_x = 30.6;   // cách mép trái (mm) - căn giữa chiều ngang 157.25mm
    double off_y = 25.0;   // cách mép trên (mm) - chừa ~13cm kính phẳng phía dưới
    int no_click = 0;
    int debug = 0;

    for (int i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "--rot") && i + 1 < argc) rot = atoi(argv[++i]);
        else if (!strcmp(argv[i], "--w") && i + 1 < argc) area_w = atof(argv[++i]);
        else if (!strcmp(argv[i], "--h") && i + 1 < argc) area_h = atof(argv[++i]);
        else if (!strcmp(argv[i], "--x") && i + 1 < argc) off_x = atof(argv[++i]);
        else if (!strcmp(argv[i], "--y") && i + 1 < argc) off_y = atof(argv[++i]);
        else if (!strcmp(argv[i], "--no-click")) no_click = 1;
        else if (!strcmp(argv[i], "--debug")) debug = 1;
    }

    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    int ufd = open("/dev/uinput", O_WRONLY | O_NONBLOCK);
    if (ufd < 0) {
        perror("Khong mo duoc /dev/uinput (hay log out/in lai hoac chay voi sudo)");
        return 1;
    }

    ioctl(ufd, UI_SET_EVBIT, EV_KEY);
    ioctl(ufd, UI_SET_KEYBIT, BTN_LEFT);
    ioctl(ufd, UI_SET_KEYBIT, BTN_RIGHT);
    ioctl(ufd, UI_SET_KEYBIT, BTN_MIDDLE);

    ioctl(ufd, UI_SET_EVBIT, EV_ABS);
    ioctl(ufd, UI_SET_ABSBIT, ABS_X);
    ioctl(ufd, UI_SET_ABSBIT, ABS_Y);

    struct uinput_abs_setup ax = {0}, ay = {0};
    ax.code = ABS_X; ax.absinfo.minimum = 0; ax.absinfo.maximum = OUT_MAX;
    ay.code = ABS_Y; ay.absinfo.minimum = 0; ay.absinfo.maximum = OUT_MAX;
    ioctl(ufd, UI_ABS_SETUP, &ax);
    ioctl(ufd, UI_ABS_SETUP, &ay);

    struct uinput_setup us = {0};
    us.id.bustype = BUS_USB;
    us.id.vendor = 0x2d1f;
    us.id.product = 0x0001;
    snprintf(us.name, UINPUT_MAX_NAME_SIZE, "Boox Note Air EMR Tablet");
    ioctl(ufd, UI_DEV_SETUP, &us);
    if (ioctl(ufd, UI_DEV_CREATE) < 0) {
        perror("UI_DEV_CREATE failed");
        close(ufd);
        return 1;
    }

    printf("Boox EMR Bridge dang chay | rot=%d | area=%.1fx%.1fmm | offset=(%.1f, %.1f)mm | click=%s\n",
           rot, area_w, area_h, off_x, off_y, no_click ? "OFF" : "ON");
    printf("Nhan Ctrl+C de dung.\n");

    FILE *pipe = popen("adb exec-out cat /dev/input/event2", "r");
    if (!pipe) {
        perror("popen adb failed");
        ioctl(ufd, UI_DEV_DESTROY);
        close(ufd);
        return 1;
    }
    int afd = fileno(pipe);

    int raw_x = -1, raw_y = -1;
    int last_ox = -1, last_oy = -1;
    int touch_state = 0, last_touch = 0;
    struct raw_ev64 ev;

    while (read_exact(afd, &ev, sizeof(ev))) {
        if (ev.type == EV_ABS) {
            if (ev.code == ABS_X) raw_x = ev.value;
            else if (ev.code == ABS_Y) raw_y = ev.value;
        } else if (ev.type == EV_KEY && ev.code == BTN_TOUCH) {
            touch_state = ev.value ? 1 : 0;
        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
            if (raw_x < 0 || raw_y < 0) continue;

            double mx, my;
            if (rot == 90) {
                mx = (RAW_MAX_Y - raw_y) / UNITS_PER_MM;
                my = raw_x / UNITS_PER_MM;
            } else if (rot == 270) {
                mx = raw_y / UNITS_PER_MM;
                my = (RAW_MAX_X - raw_x) / UNITS_PER_MM;
            } else if (rot == 180) {
                mx = (RAW_MAX_X - raw_x) / UNITS_PER_MM;
                my = (RAW_MAX_Y - raw_y) / UNITS_PER_MM;
            } else {
                mx = raw_x / UNITS_PER_MM;
                my = raw_y / UNITS_PER_MM;
            }

            double nx = (mx - off_x) / area_w;
            double ny = (my - off_y) / area_h;
            if (nx < 0.0) nx = 0.0; else if (nx > 1.0) nx = 1.0;
            if (ny < 0.0) ny = 0.0; else if (ny > 1.0) ny = 1.0;

            int ox = (int)(nx * OUT_MAX + 0.5);
            int oy = (int)(ny * OUT_MAX + 0.5);
            int send_touch = no_click ? 0 : touch_state;

            if (ox != last_ox || oy != last_oy || send_touch != last_touch) {
                if (ox != last_ox) { emit(ufd, EV_ABS, ABS_X, ox); last_ox = ox; }
                if (oy != last_oy) { emit(ufd, EV_ABS, ABS_Y, oy); last_oy = oy; }
                if (send_touch != last_touch) {
                    emit(ufd, EV_KEY, BTN_LEFT, send_touch);
                    last_touch = send_touch;
                }
                emit(ufd, EV_SYN, SYN_REPORT, 0);
                if (debug) {
                    printf("mm=(%5.1f, %5.1f) -> cursor=(%5d, %5d)\r", mx, my, ox, oy);
                    fflush(stdout);
                }
            }
        }
    }

    pclose(pipe);
    ioctl(ufd, UI_DEV_DESTROY);
    close(ufd);
    printf("\nDa dung Boox EMR Bridge.\n");
    return 0;
}
