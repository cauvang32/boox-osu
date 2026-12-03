#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uinput.h>
#include <math.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define RAW_MAX_X 20966.0
#define RAW_MAX_Y 15725.0
#define UNITS_PER_MM 100.0
#define OUT_MAX 65535
#define BATCH_MAX 16

struct raw_ev64 {
    int64_t sec;
    int64_t usec;
    uint16_t type;
    uint16_t code;
    int32_t value;
};

static volatile sig_atomic_t running = 1;
static void on_sig(int s) { (void)s; running = 0; }

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
}

static double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static double alpha_1euro(double dt, double cutoff) {
    double tau = 1.0 / (2.0 * M_PI * fmax(0.1, cutoff));
    return 1.0 / (1.0 + tau / fmax(0.0005, dt));
}

static void write_line_nb(int blocking, const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (len <= 0) return;
    size_t total = (size_t)len < sizeof(buf) ? (size_t)len : sizeof(buf) - 1;
    size_t off = 0;
    int retries = 0;
    while (off < total) {
        ssize_t w = write(STDOUT_FILENO, buf + off, total - off);
        if (w > 0) {
            off += (size_t)w;
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
            if (!blocking || retries >= 25) break;
            struct timespec ts = { .tv_sec = 0, .tv_nsec = 1000000L };
            nanosleep(&ts, NULL);
            retries++;
            continue;
        }
        break;
    }
}

typedef struct {
    struct input_event evs[BATCH_MAX];
    int n;
} EventBatch;

static void batch_add(EventBatch *b, uint16_t type, uint16_t code, int32_t val) {
    if (b->n >= BATCH_MAX) return;
    struct input_event *ev = &b->evs[b->n++];
    memset(ev, 0, sizeof(*ev));
    ev->type = type;
    ev->code = code;
    ev->value = val;
}

static int batch_flush(int fd, EventBatch *b) {
    if (fd < 0 || b->n <= 0) {
        b->n = 0;
        return 0;
    }
    const uint8_t *p = (const uint8_t *)b->evs;
    size_t total = (size_t)b->n * sizeof(struct input_event);
    size_t off = 0;
    while (off < total) {
        ssize_t w = write(fd, p + off, total - off);
        if (w > 0) {
            off += (size_t)w;
            continue;
        }
        if (w < 0 && errno == EINTR) continue;
        b->n = 0;
        return -1;
    }
    b->n = 0;
    return 0;
}

typedef struct {
    int mode;          /* 0=osu Absolute, 1=Artist Pen, 2=Relative Mouse */
    int rot;
    double area_w, area_h;
    double off_x, off_y;
    double mon_x0, mon_y0, mon_w, mon_h;
    int no_click;
    int filter_type;   /* 0=Raw, 1=RadialFollow, 2=OneEuro, 3=AntiChatter */
    double filter_p1;  /* Radial r_in / 1-Euro min_cutoff / Chatter */
    double filter_p2;  /* Radial r_out / 1-Euro beta */
    int out_hz;
    int btn1_act;      /* 0=Off, 1=Right, 2=Middle, 3=Eraser */
    double p_gamma;
    int tip_thresh;
    double mouse_sens;
    int flip_x, flip_y;
} Config;

static void clamp_config(Config *c) {
    if (c->area_w < 10.0) c->area_w = 10.0;
    if (c->area_h < 10.0) c->area_h = 10.0;
    if (c->mon_w < 0.001) c->mon_w = 0.001;
    if (c->mon_h < 0.001) c->mon_h = 0.001;
    if (c->p_gamma < 0.2) c->p_gamma = 0.2;
    if (c->out_hz < 0) c->out_hz = 0;
    if (c->out_hz > 1000) c->out_hz = 1000;
}

static int setup_pointer_uinput(int ufd, int mode) {
    struct uinput_setup us;
    memset(&us, 0, sizeof(us));
    us.id.bustype = BUS_USB;
    us.id.vendor = 0x2d1f;
    us.id.product = (uint16_t)(0x0020 + mode);

    if (mode == 1) {
        ioctl(ufd, UI_SET_EVBIT, EV_KEY);
        ioctl(ufd, UI_SET_KEYBIT, BTN_TOOL_PEN);
        ioctl(ufd, UI_SET_KEYBIT, BTN_TOOL_RUBBER);
        ioctl(ufd, UI_SET_KEYBIT, BTN_TOUCH);
        ioctl(ufd, UI_SET_KEYBIT, BTN_STYLUS);
        ioctl(ufd, UI_SET_KEYBIT, BTN_STYLUS2);

        ioctl(ufd, UI_SET_EVBIT, EV_ABS);
        ioctl(ufd, UI_SET_ABSBIT, ABS_X);
        ioctl(ufd, UI_SET_ABSBIT, ABS_Y);
        ioctl(ufd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);
        ioctl(ufd, UI_SET_ABSBIT, ABS_PRESSURE);
        ioctl(ufd, UI_SET_ABSBIT, ABS_TILT_X);
        ioctl(ufd, UI_SET_ABSBIT, ABS_TILT_Y);
        ioctl(ufd, UI_SET_ABSBIT, ABS_DISTANCE);

        struct uinput_abs_setup ax = {0}, ay = {0}, ap = {0}, atx = {0}, aty = {0}, ad = {0};
        ax.code = ABS_X; ax.absinfo.minimum = 0; ax.absinfo.maximum = OUT_MAX; ax.absinfo.resolution = 100;
        ay.code = ABS_Y; ay.absinfo.minimum = 0; ay.absinfo.maximum = OUT_MAX; ay.absinfo.resolution = 100;
        ap.code = ABS_PRESSURE; ap.absinfo.minimum = 0; ap.absinfo.maximum = 4095;
        atx.code = ABS_TILT_X; atx.absinfo.minimum = -63; atx.absinfo.maximum = 63;
        aty.code = ABS_TILT_Y; aty.absinfo.minimum = -63; aty.absinfo.maximum = 63;
        ad.code = ABS_DISTANCE; ad.absinfo.minimum = 0; ad.absinfo.maximum = 255;

        ioctl(ufd, UI_ABS_SETUP, &ax);
        ioctl(ufd, UI_ABS_SETUP, &ay);
        ioctl(ufd, UI_ABS_SETUP, &ap);
        ioctl(ufd, UI_ABS_SETUP, &atx);
        ioctl(ufd, UI_ABS_SETUP, &aty);
        ioctl(ufd, UI_ABS_SETUP, &ad);
        snprintf(us.name, UINPUT_MAX_NAME_SIZE, "Boox Note Air EMR Stylus");
    } else if (mode == 2) {
        ioctl(ufd, UI_SET_EVBIT, EV_KEY);
        ioctl(ufd, UI_SET_KEYBIT, BTN_LEFT);
        ioctl(ufd, UI_SET_KEYBIT, BTN_RIGHT);
        ioctl(ufd, UI_SET_KEYBIT, BTN_MIDDLE);
        ioctl(ufd, UI_SET_EVBIT, EV_REL);
        ioctl(ufd, UI_SET_RELBIT, REL_X);
        ioctl(ufd, UI_SET_RELBIT, REL_Y);
        snprintf(us.name, UINPUT_MAX_NAME_SIZE, "Boox Note Air Trackpad");
    } else {
        ioctl(ufd, UI_SET_EVBIT, EV_KEY);
        ioctl(ufd, UI_SET_KEYBIT, BTN_LEFT);
        ioctl(ufd, UI_SET_KEYBIT, BTN_RIGHT);
        ioctl(ufd, UI_SET_KEYBIT, BTN_MIDDLE);
        ioctl(ufd, UI_SET_EVBIT, EV_ABS);
        ioctl(ufd, UI_SET_ABSBIT, ABS_X);
        ioctl(ufd, UI_SET_ABSBIT, ABS_Y);
        ioctl(ufd, UI_SET_PROPBIT, INPUT_PROP_DIRECT);

        struct uinput_abs_setup ax = {0}, ay = {0};
        ax.code = ABS_X; ax.absinfo.minimum = 0; ax.absinfo.maximum = OUT_MAX;
        ay.code = ABS_Y; ay.absinfo.minimum = 0; ay.absinfo.maximum = OUT_MAX;
        ioctl(ufd, UI_ABS_SETUP, &ax);
        ioctl(ufd, UI_ABS_SETUP, &ay);
        snprintf(us.name, UINPUT_MAX_NAME_SIZE, "Boox Note Air EMR Studio");
    }

    ioctl(ufd, UI_DEV_SETUP, &us);
    return ioctl(ufd, UI_DEV_CREATE);
}

static int setup_macro_keyboard(void) {
    int kfd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (kfd < 0) return -1;

    static const int keys[] = {
        KEY_LEFTCTRL, KEY_LEFTSHIFT, KEY_LEFTALT,
        KEY_Z, KEY_Y, KEY_B, KEY_E, KEY_S, KEY_R,
        KEY_GRAVE, KEY_F2, KEY_TAB, KEY_ESC, KEY_SPACE,
        KEY_LEFTBRACE, KEY_RIGHTBRACE, KEY_MINUS, KEY_EQUAL,
        KEY_VOLUMEUP, KEY_VOLUMEDOWN, KEY_PLAYPAUSE, KEY_ENTER
    };

    ioctl(kfd, UI_SET_EVBIT, EV_KEY);
    for (size_t i = 0; i < sizeof(keys) / sizeof(keys[0]); i++) {
        ioctl(kfd, UI_SET_KEYBIT, keys[i]);
    }

    struct uinput_setup us;
    memset(&us, 0, sizeof(us));
    us.id.bustype = BUS_USB;
    us.id.vendor = 0x2d1f;
    us.id.product = 0x0099;
    snprintf(us.name, UINPUT_MAX_NAME_SIZE, "Boox Stream Deck Macro Pad");
    ioctl(kfd, UI_DEV_SETUP, &us);
    if (ioctl(kfd, UI_DEV_CREATE) < 0) {
        close(kfd);
        return -1;
    }
    return kfd;
}

typedef struct {
    int active;
    int keys[4];
    int nkeys;
    double release_at;
} PendingMacro;

static void release_macro(int kfd, PendingMacro *pm) {
    if (!pm->active || kfd < 0) {
        pm->active = 0;
        return;
    }
    EventBatch b = { .n = 0 };
    for (int i = pm->nkeys - 1; i >= 0; i--) {
        batch_add(&b, EV_KEY, (uint16_t)pm->keys[i], 0);
    }
    batch_add(&b, EV_SYN, SYN_REPORT, 0);
    (void)batch_flush(kfd, &b);
    pm->active = 0;
}

static void trigger_macro(int kfd, PendingMacro *pm, const char *name, double now) {
    if (kfd < 0) return;
    if (pm->active) release_macro(kfd, pm);

    int ks[4] = {0};
    int n = 0;
    double hold = 0.035;

    if (strcmp(name, "OSU_RETRY") == 0)       { ks[0] = KEY_GRAVE; n = 1; hold = 0.52; }
    else if (strcmp(name, "OSU_HUD") == 0)    { ks[0] = KEY_LEFTSHIFT; ks[1] = KEY_TAB; n = 2; }
    else if (strcmp(name, "OSU_RANDOM") == 0) { ks[0] = KEY_F2; n = 1; }
    else if (strcmp(name, "OSU_PAUSE") == 0)  { ks[0] = KEY_ESC; n = 1; }
    else if (strcmp(name, "UNDO") == 0)       { ks[0] = KEY_LEFTCTRL; ks[1] = KEY_Z; n = 2; }
    else if (strcmp(name, "REDO") == 0)       { ks[0] = KEY_LEFTCTRL; ks[1] = KEY_LEFTSHIFT; ks[2] = KEY_Z; n = 3; }
    else if (strcmp(name, "BRUSH_DN") == 0)   { ks[0] = KEY_LEFTBRACE; n = 1; }
    else if (strcmp(name, "BRUSH_UP") == 0)   { ks[0] = KEY_RIGHTBRACE; n = 1; }
    else if (strcmp(name, "TOOL_PEN") == 0)   { ks[0] = KEY_B; n = 1; }
    else if (strcmp(name, "TOOL_ERASER") == 0){ ks[0] = KEY_E; n = 1; }
    else if (strcmp(name, "SAVE") == 0)       { ks[0] = KEY_LEFTCTRL; ks[1] = KEY_S; n = 2; }
    else if (strcmp(name, "SPACE") == 0)      { ks[0] = KEY_SPACE; n = 1; }
    else if (strcmp(name, "VOL_UP") == 0)     { ks[0] = KEY_VOLUMEUP; n = 1; }
    else if (strcmp(name, "VOL_DN") == 0)     { ks[0] = KEY_VOLUMEDOWN; n = 1; }
    else return;

    EventBatch b = { .n = 0 };
    for (int i = 0; i < n; i++) {
        batch_add(&b, EV_KEY, (uint16_t)ks[i], 1);
        pm->keys[i] = ks[i];
    }
    batch_add(&b, EV_SYN, SYN_REPORT, 0);
    if (batch_flush(kfd, &b) == 0) {
        pm->nkeys = n;
        pm->release_at = now + hold;
        pm->active = 1;
    }
}

typedef struct {
    int last_ox, last_oy;
    int last_l, last_r, last_m;
    int tool_sent;
    int last_p, last_tx, last_ty, last_d;
    int has_prev_rel;
    double prev_mx, prev_my;
    double rem_x, rem_y;
} OutState;

static void send_output(int ufd, const Config *c, OutState *st,
                        double mx, double my, int touch, int pressure,
                        int tx, int ty, int dist, int stylus_btn, int rubber_btn,
                        int *out_cnt) {
    int eff_touch = (!c->no_click && touch && (pressure >= c->tip_thresh || c->tip_thresh <= 0)) ? 1 : 0;
    EventBatch b = { .n = 0 };
    OutState next = *st;

    if (c->mode == 2) {
        int want_r = (c->btn1_act == 1 && stylus_btn) ? 1 : 0;
        int want_m = (c->btn1_act == 2 && stylus_btn) ? 1 : 0;
        if (next.has_prev_rel) {
            double scale = c->mouse_sens * 4.5;
            next.rem_x += (mx - next.prev_mx) * scale;
            next.rem_y += (my - next.prev_my) * scale;
            int ix = (int)trunc(next.rem_x);
            int iy = (int)trunc(next.rem_y);
            next.rem_x -= ix;
            next.rem_y -= iy;
            if (ix != 0) batch_add(&b, EV_REL, REL_X, ix);
            if (iy != 0) batch_add(&b, EV_REL, REL_Y, iy);
        }
        next.prev_mx = mx;
        next.prev_my = my;
        next.has_prev_rel = 1;
        if (eff_touch != next.last_l) { batch_add(&b, EV_KEY, BTN_LEFT, eff_touch); next.last_l = eff_touch; }
        if (want_r != next.last_r)    { batch_add(&b, EV_KEY, BTN_RIGHT, want_r);   next.last_r = want_r; }
        if (want_m != next.last_m)    { batch_add(&b, EV_KEY, BTN_MIDDLE, want_m);  next.last_m = want_m; }
        if (b.n > 0) {
            batch_add(&b, EV_SYN, SYN_REPORT, 0);
            if (batch_flush(ufd, &b) == 0) {
                *st = next;
                (*out_cnt)++;
            }
        } else {
            *st = next;
        }
        return;
    }

    double nx = clampd((mx - c->off_x) / c->area_w, 0.0, 1.0);
    double ny = clampd((my - c->off_y) / c->area_h, 0.0, 1.0);
    if (c->flip_x) nx = 1.0 - nx;
    if (c->flip_y) ny = 1.0 - ny;

    double pad = 0.0003;
    double fx = c->mon_x0 + (pad + nx * (1.0 - 2.0 * pad)) * c->mon_w;
    double fy = c->mon_y0 + (pad + ny * (1.0 - 2.0 * pad)) * c->mon_h;
    int ox = (int)(clampd(fx, 0.0, 1.0) * OUT_MAX + 0.5);
    int oy = (int)(clampd(fy, 0.0, 1.0) * OUT_MAX + 0.5);

    if (c->mode == 1) {
        int want_tool = (rubber_btn || (c->btn1_act == 3 && stylus_btn)) ? 2 : 1;
        int want_s1 = (c->btn1_act == 1 && stylus_btn) ? 1 : 0;
        int want_s2 = (c->btn1_act == 2 && stylus_btn) ? 1 : 0;

        int adj_p = 0;
        if (eff_touch && pressure > 0) {
            double pn = clampd((double)(pressure - c->tip_thresh) / fmax(1.0, 4095.0 - c->tip_thresh), 0.0, 1.0);
            adj_p = (int)(pow(pn, c->p_gamma) * 4095.0 + 0.5);
        }

        if (next.tool_sent != want_tool) {
            if (next.tool_sent == 1) batch_add(&b, EV_KEY, BTN_TOOL_PEN, 0);
            if (next.tool_sent == 2) batch_add(&b, EV_KEY, BTN_TOOL_RUBBER, 0);
            batch_add(&b, EV_KEY, want_tool == 2 ? BTN_TOOL_RUBBER : BTN_TOOL_PEN, 1);
            next.tool_sent = want_tool;
        }
        if (ox != next.last_ox)       { batch_add(&b, EV_ABS, ABS_X, ox); next.last_ox = ox; }
        if (oy != next.last_oy)       { batch_add(&b, EV_ABS, ABS_Y, oy); next.last_oy = oy; }
        if (adj_p != next.last_p)     { batch_add(&b, EV_ABS, ABS_PRESSURE, adj_p); next.last_p = adj_p; }
        if (tx != next.last_tx)       { batch_add(&b, EV_ABS, ABS_TILT_X, tx); next.last_tx = tx; }
        if (ty != next.last_ty)       { batch_add(&b, EV_ABS, ABS_TILT_Y, ty); next.last_ty = ty; }
        if (dist != next.last_d)      { batch_add(&b, EV_ABS, ABS_DISTANCE, dist); next.last_d = dist; }
        if (eff_touch != next.last_l) { batch_add(&b, EV_KEY, BTN_TOUCH, eff_touch); next.last_l = eff_touch; }
        if (want_s1 != next.last_r)   { batch_add(&b, EV_KEY, BTN_STYLUS, want_s1);  next.last_r = want_s1; }
        if (want_s2 != next.last_m)   { batch_add(&b, EV_KEY, BTN_STYLUS2, want_s2); next.last_m = want_s2; }
        if (b.n > 0) {
            batch_add(&b, EV_SYN, SYN_REPORT, 0);
            if (batch_flush(ufd, &b) == 0) {
                *st = next;
                (*out_cnt)++;
            }
        }
    } else {
        int want_r = (c->btn1_act == 1 && stylus_btn) ? 1 : 0;
        int want_m = (c->btn1_act == 2 && stylus_btn) ? 1 : 0;
        if (ox != next.last_ox)       { batch_add(&b, EV_ABS, ABS_X, ox); next.last_ox = ox; }
        if (oy != next.last_oy)       { batch_add(&b, EV_ABS, ABS_Y, oy); next.last_oy = oy; }
        if (eff_touch != next.last_l) { batch_add(&b, EV_KEY, BTN_LEFT, eff_touch); next.last_l = eff_touch; }
        if (want_r != next.last_r)    { batch_add(&b, EV_KEY, BTN_RIGHT, want_r);   next.last_r = want_r; }
        if (want_m != next.last_m)    { batch_add(&b, EV_KEY, BTN_MIDDLE, want_m);  next.last_m = want_m; }
        if (b.n > 0) {
            batch_add(&b, EV_SYN, SYN_REPORT, 0);
            if (batch_flush(ufd, &b) == 0) {
                *st = next;
                (*out_cnt)++;
            }
        }
    }
}

static void release_pen(int ufd, const Config *c, OutState *st) {
    EventBatch b = { .n = 0 };
    OutState next = *st;
    if (next.last_l) { batch_add(&b, EV_KEY, c->mode == 1 ? BTN_TOUCH : BTN_LEFT, 0); next.last_l = 0; }
    if (next.last_r) { batch_add(&b, EV_KEY, c->mode == 1 ? BTN_STYLUS : BTN_RIGHT, 0); next.last_r = 0; }
    if (next.last_m) { batch_add(&b, EV_KEY, c->mode == 1 ? BTN_STYLUS2 : BTN_MIDDLE, 0); next.last_m = 0; }
    if (c->mode == 1) {
        if (next.last_p) { batch_add(&b, EV_ABS, ABS_PRESSURE, 0); next.last_p = 0; }
        if (next.tool_sent == 1) { batch_add(&b, EV_KEY, BTN_TOOL_PEN, 0); next.tool_sent = 0; }
        if (next.tool_sent == 2) { batch_add(&b, EV_KEY, BTN_TOOL_RUBBER, 0); next.tool_sent = 0; }
    }
    next.has_prev_rel = 0;
    if (b.n > 0) {
        batch_add(&b, EV_SYN, SYN_REPORT, 0);
        if (batch_flush(ufd, &b) == 0) {
            *st = next;
        }
    } else {
        st->has_prev_rel = 0;
    }
}

int main(int argc, char **argv) {
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);
    signal(SIGPIPE, SIG_IGN);
    fcntl(STDOUT_FILENO, F_SETFL, fcntl(STDOUT_FILENO, F_GETFL, 0) | O_NONBLOCK);

    Config cfg = {
        .mode = 0, .rot = 90, .area_w = 96.0, .area_h = 54.0,
        .off_x = 30.6, .off_y = 22.0,
        .mon_x0 = 0.0, .mon_y0 = 0.0, .mon_w = 1.0, .mon_h = 1.0,
        .no_click = 1, .filter_type = 0, .filter_p1 = 0.15, .filter_p2 = 0.90,
        .out_hz = 0, .btn1_act = 0, .p_gamma = 1.0, .tip_thresh = 0,
        .mouse_sens = 1.5, .flip_x = 0, .flip_y = 0
    };
    char adb_target[128] = "AUTO";
    char event_dev[128] = "/dev/input/event2";

    if (argc >= 22) {
        cfg.mode        = atoi(argv[1]);
        cfg.rot         = atoi(argv[2]);
        cfg.area_w      = atof(argv[3]);
        cfg.area_h      = atof(argv[4]);
        cfg.off_x       = atof(argv[5]);
        cfg.off_y       = atof(argv[6]);
        cfg.mon_x0      = atof(argv[7]);
        cfg.mon_y0      = atof(argv[8]);
        cfg.mon_w       = atof(argv[9]);
        cfg.mon_h       = atof(argv[10]);
        cfg.no_click    = atoi(argv[11]);
        cfg.filter_type = atoi(argv[12]);
        cfg.filter_p1   = atof(argv[13]);
        cfg.filter_p2   = atof(argv[14]);
        cfg.out_hz      = atoi(argv[15]);
        cfg.btn1_act    = atoi(argv[16]);
        cfg.p_gamma     = atof(argv[17]);
        cfg.tip_thresh  = atoi(argv[18]);
        cfg.mouse_sens  = atof(argv[19]);
        cfg.flip_x      = atoi(argv[20]);
        cfg.flip_y      = atoi(argv[21]);
        clamp_config(&cfg);
    }
    if (argc >= 23 && argv[22][0] != '\0') {
        snprintf(adb_target, sizeof(adb_target), "%s", argv[22]);
    }
    if (argc >= 24 && argv[23][0] != '\0') {
        snprintf(event_dev, sizeof(event_dev), "%s", argv[23]);
    }

    int ufd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (ufd < 0) {
        write_line_nb(1, "ERR uinput:%s\n", strerror(errno));
        return 2;
    }
    if (setup_pointer_uinput(ufd, cfg.mode) < 0) {
        write_line_nb(1, "ERR uinput_create:%s\n", strerror(errno));
        close(ufd);
        return 3;
    }
    int kfd = setup_macro_keyboard();

    int pfd[2];
    if (pipe(pfd) < 0) {
        write_line_nb(1, "ERR pipe:%s\n", strerror(errno));
        if (kfd >= 0) { ioctl(kfd, UI_DEV_DESTROY); close(kfd); }
        ioctl(ufd, UI_DEV_DESTROY);
        close(ufd);
        return 4;
    }

    pid_t pid = fork();
    if (pid < 0) {
        write_line_nb(1, "ERR fork:%s\n", strerror(errno));
        close(pfd[0]);
        close(pfd[1]);
        if (kfd >= 0) { ioctl(kfd, UI_DEV_DESTROY); close(kfd); }
        ioctl(ufd, UI_DEV_DESTROY);
        close(ufd);
        return 5;
    }
    if (pid == 0) {
        prctl(PR_SET_PDEATHSIG, SIGTERM);
        close(pfd[0]);
        dup2(pfd[1], STDOUT_FILENO);
        close(pfd[1]);
        if (strcmp(adb_target, "AUTO") != 0) {
            execlp("adb", "adb", "-s", adb_target, "exec-out", "cat", event_dev, (char *)NULL);
        } else {
            execlp("adb", "adb", "exec-out", "cat", event_dev, (char *)NULL);
        }
        _exit(127);
    }
    close(pfd[1]);
    int afd = pfd[0];
    fcntl(afd, F_SETFL, O_NONBLOCK);
    fcntl(STDIN_FILENO, F_SETFL, O_NONBLOCK);

    write_line_nb(1, "READY\n");

    uint8_t rbuf[sizeof(struct raw_ev64) * 128];
    size_t rlen = 0;
    char ibuf[1024];
    size_t ilen = 0;

    int raw_x = -1, raw_y = -1, prev_rx = -1, prev_ry = -1;
    int raw_p = 0, raw_dist = 0, raw_tx = 0, raw_ty = 0;
    int touch_state = 0, stylus_btn1 = 0, stylus_btn2 = 0;
    int tool_pen_in = 0, rubber_btn = 0, saw_tool_ev = 0, tool_out_pending = 0;
    OutState st = { .last_ox = -1, .last_oy = -1, .last_p = -1, .last_tx = 999, .last_ty = 999, .last_d = -1 };
    PendingMacro pm = {0};

    double filt_x = 0.0, filt_y = 0.0, disp_x = 0.0, disp_y = 0.0;
    double edx = 0.0, edy = 0.0;
    double last_ev_t = 0.0, last_hw_t = 0.0, prev_xy_t = 0.0;
    double next_out_t = 0.0, last_out_t = 0.0;
    int pen_active = 0;
    int telem_enabled = 1;
    int idle_pos_sent = 1;

    double stat_t = now_sec();
    double pos_t = stat_t;
    int raw_cnt = 0, xy_cnt = 0, out_cnt = 0;
    double sum_dt = 0.0, sum_dt2 = 0.0, max_dt = 0.0;
    int dt_n = 0;

    while (running) {
        double now_loop = now_sec();
        int timeout_ms = 45;
        if (cfg.out_hz > 0 && pen_active) {
            if (next_out_t <= 0.0) {
                double period = 1.0 / (double)cfg.out_hz;
                next_out_t = now_loop + period;
                last_out_t = now_loop;
            }
            double rem_ms = (next_out_t - now_loop) * 1000.0;
            timeout_ms = (rem_ms <= 0.0) ? 0 : (int)ceil(rem_ms);
            if (timeout_ms > 45) timeout_ms = 45;
        }
        if (pm.active) {
            double mrem = (pm.release_at - now_loop) * 1000.0;
            int mt = (mrem <= 0.0) ? 0 : (int)ceil(mrem);
            if (mt > 10) mt = 10;
            if (mt < timeout_ms) timeout_ms = mt;
        }

        struct pollfd fds[2];
        fds[0].fd = afd;          fds[0].events = POLLIN;
        fds[1].fd = STDIN_FILENO; fds[1].events = POLLIN;

        int pr = poll(fds, 2, timeout_ms);
        double t = now_sec();

        if (pm.active && t >= pm.release_at) {
            release_macro(kfd, &pm);
        }

        if (pr > 0) {
            if (fds[1].revents & (POLLIN | POLLHUP)) {
                if (ilen >= sizeof(ibuf) - 1) ilen = 0;
                ssize_t n = read(STDIN_FILENO, ibuf + ilen, sizeof(ibuf) - 1 - ilen);
                if (n > 0) {
                    ilen += (size_t)n;
                    ibuf[ilen] = '\0';
                    char *nl;
                    while ((nl = strchr(ibuf, '\n')) != NULL) {
                        *nl = '\0';
                        if (strncmp(ibuf, "CFG ", 4) == 0) {
                            Config nc = cfg;
                            if (sscanf(ibuf + 4,
                                "%d %lf %lf %lf %lf %lf %lf %lf %lf %d %d %lf %lf %d %d %lf %d %lf %d %d",
                                &nc.rot, &nc.area_w, &nc.area_h, &nc.off_x, &nc.off_y,
                                &nc.mon_x0, &nc.mon_y0, &nc.mon_w, &nc.mon_h,
                                &nc.no_click, &nc.filter_type, &nc.filter_p1, &nc.filter_p2,
                                &nc.out_hz, &nc.btn1_act, &nc.p_gamma, &nc.tip_thresh,
                                &nc.mouse_sens, &nc.flip_x, &nc.flip_y) == 20) {
                                clamp_config(&nc);
                                if (nc.out_hz != cfg.out_hz) {
                                    next_out_t = 0.0;
                                    last_out_t = t;
                                }
                                cfg = nc;
                            }
                        } else if (strncmp(ibuf, "MACRO ", 6) == 0) {
                            trigger_macro(kfd, &pm, ibuf + 6, t);
                        } else if (strncmp(ibuf, "TELEM ", 6) == 0) {
                            int en = atoi(ibuf + 6) ? 1 : 0;
                            if (en && !telem_enabled) {
                                stat_t = t;
                                pos_t = t;
                                raw_cnt = 0; xy_cnt = 0; out_cnt = 0;
                                sum_dt = 0.0; sum_dt2 = 0.0; max_dt = 0.0; dt_n = 0;
                                idle_pos_sent = 0;
                            }
                            telem_enabled = en;
                        } else if (strcmp(ibuf, "QUIT") == 0) {
                            running = 0;
                        }
                        size_t rem = ilen - (size_t)((nl - ibuf) + 1);
                        memmove(ibuf, nl + 1, rem);
                        ilen = rem;
                        ibuf[ilen] = '\0';
                    }
                } else if (n == 0) {
                    running = 0;
                }
            }

            if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
                ssize_t n = read(afd, rbuf + rlen, sizeof(rbuf) - rlen);
                if (n > 0) {
                    rlen += (size_t)n;
                    size_t pos = 0;
                    while (pos + sizeof(struct raw_ev64) <= rlen) {
                        struct raw_ev64 ev;
                        memcpy(&ev, rbuf + pos, sizeof(ev));
                        pos += sizeof(ev);

                        if (ev.type == EV_ABS) {
                            if (ev.code == ABS_X) raw_x = ev.value;
                            else if (ev.code == ABS_Y) raw_y = ev.value;
                            else if (ev.code == ABS_PRESSURE) raw_p = ev.value;
                            else if (ev.code == ABS_DISTANCE) raw_dist = ev.value;
                            else if (ev.code == ABS_TILT_X) raw_tx = ev.value;
                            else if (ev.code == ABS_TILT_Y) raw_ty = ev.value;
                        } else if (ev.type == EV_KEY) {
                            if (ev.code == BTN_TOUCH) touch_state = ev.value ? 1 : 0;
                            else if (ev.code == BTN_STYLUS) stylus_btn1 = ev.value ? 1 : 0;
                            else if (ev.code == BTN_STYLUS2) stylus_btn2 = ev.value ? 1 : 0;
                            else if (ev.code == BTN_TOOL_PEN || ev.code == BTN_TOOL_BRUSH) {
                                saw_tool_ev = 1;
                                tool_pen_in = ev.value ? 1 : 0;
                                if (!tool_pen_in && !rubber_btn) tool_out_pending = 1;
                                else if (tool_pen_in) tool_out_pending = 0;
                            } else if (ev.code == BTN_TOOL_RUBBER) {
                                saw_tool_ev = 1;
                                rubber_btn = ev.value ? 1 : 0;
                                if (!rubber_btn && !tool_pen_in) tool_out_pending = 1;
                                else if (rubber_btn) tool_out_pending = 0;
                            }
                        } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                            if (saw_tool_ev && tool_out_pending) {
                                tool_out_pending = 0;
                                pen_active = 0;
                                prev_xy_t = 0.0;
                                last_hw_t = 0.0;
                                next_out_t = 0.0;
                                raw_p = 0;
                                touch_state = 0;
                                stylus_btn1 = 0;
                                stylus_btn2 = 0;
                                release_pen(ufd, &cfg, &st);
                                if (telem_enabled) {
                                    write_line_nb(0, "POS %.1f %.1f 0 0 0\n", filt_x, filt_y);
                                    idle_pos_sent = 1;
                                }
                                continue;
                            }
                            if (raw_x < 0 || raw_y < 0) continue;
                            raw_cnt++;

                            double hw_t = (double)ev.sec + (double)ev.usec * 1e-6;
                            double hw_dt = (last_hw_t > 0.0 && hw_t > last_hw_t) ? (hw_t - last_hw_t) : (t - last_ev_t);
                            last_hw_t = hw_t;

                            if (raw_x != prev_rx || raw_y != prev_ry) {
                                xy_cnt++;
                                prev_rx = raw_x;
                                prev_ry = raw_y;
                                if (pen_active && prev_xy_t > 0.0) {
                                    double dt_ms = (t - prev_xy_t) * 1000.0;
                                    if (dt_ms >= 0.0 && dt_ms < 50.0) {
                                        sum_dt += dt_ms;
                                        sum_dt2 += dt_ms * dt_ms;
                                        if (dt_ms > max_dt) max_dt = dt_ms;
                                        dt_n++;
                                    }
                                }
                                prev_xy_t = t;
                            }

                            double mx, my;
                            if (cfg.rot == 90) {
                                mx = (RAW_MAX_Y - raw_y) / UNITS_PER_MM;
                                my = raw_x / UNITS_PER_MM;
                            } else if (cfg.rot == 270) {
                                mx = raw_y / UNITS_PER_MM;
                                my = (RAW_MAX_X - raw_x) / UNITS_PER_MM;
                            } else if (cfg.rot == 180) {
                                mx = (RAW_MAX_X - raw_x) / UNITS_PER_MM;
                                my = (RAW_MAX_Y - raw_y) / UNITS_PER_MM;
                            } else {
                                mx = raw_x / UNITS_PER_MM;
                                my = raw_y / UNITS_PER_MM;
                            }

                            if (!pen_active || hw_dt > 0.12) {
                                filt_x = mx; filt_y = my;
                                disp_x = mx; disp_y = my;
                                edx = 0.0; edy = 0.0;
                                st.has_prev_rel = 0;
                            } else if (cfg.filter_type == 0) {
                                /* Raw 0ms */
                                filt_x = mx; filt_y = my;
                            } else if (cfg.filter_type == 1) {
                                /* Radial Follow */
                                double r_in = fmax(0.0, cfg.filter_p1);
                                double r_out = fmax(r_in + 0.02, cfg.filter_p2);
                                double d = hypot(mx - filt_x, my - filt_y);
                                if (d > r_in) {
                                    double u = clampd((d - r_in) / (r_out - r_in), 0.0, 1.0);
                                    double s = u * u * (3.0 - 2.0 * u);
                                    filt_x += s * (mx - filt_x);
                                    filt_y += s * (my - filt_y);
                                }
                            } else if (cfg.filter_type == 2) {
                                /* 1-Euro Filter */
                                double dts = clampd(hw_dt, 0.0005, 0.05);
                                double ad = alpha_1euro(dts, 1.0);
                                edx += ad * (((mx - filt_x) / dts) - edx);
                                edy += ad * (((my - filt_y) / dts) - edy);
                                double speed = hypot(edx, edy);
                                double cutoff = fmax(0.5, cfg.filter_p1) + fmax(0.0, cfg.filter_p2) * speed;
                                double a = alpha_1euro(dts, cutoff);
                                filt_x += a * (mx - filt_x);
                                filt_y += a * (my - filt_y);
                            } else {
                                /* Anti-Chatter */
                                double d = hypot(mx - filt_x, my - filt_y);
                                double th = fmax(0.0, cfg.filter_p1) * 1.2;
                                if (th <= 0.001) {
                                    filt_x = mx; filt_y = my;
                                } else {
                                    double a = (d > th * 3.0) ? 1.0 : clampd(d / (d + th), 0.15, 1.0);
                                    filt_x += a * (mx - filt_x);
                                    filt_y += a * (my - filt_y);
                                }
                            }

                            last_ev_t = t;
                            pen_active = 1;
                            idle_pos_sent = 0;

                            if (cfg.out_hz == 0) {
                                disp_x = filt_x; disp_y = filt_y;
                                int stylus_btn = (stylus_btn1 || stylus_btn2) ? 1 : 0;
                                send_output(ufd, &cfg, &st, disp_x, disp_y,
                                            touch_state, raw_p, raw_tx, raw_ty, raw_dist,
                                            stylus_btn, rubber_btn, &out_cnt);
                            }
                        }
                    }
                    if (pos > 0) {
                        memmove(rbuf, rbuf + pos, rlen - pos);
                        rlen -= pos;
                    }
                } else if (n == 0) {
                    write_line_nb(1, "ERR adb_disconnected\n");
                    break;
                }
            }
        }

        if (pen_active && (t - last_ev_t) > 0.15) {
            pen_active = 0;
            prev_xy_t = 0.0;
            last_hw_t = 0.0;
            next_out_t = 0.0;
            raw_p = 0;
            touch_state = 0;
            stylus_btn1 = 0;
            stylus_btn2 = 0;
            tool_pen_in = 0;
            rubber_btn = 0;
            release_pen(ufd, &cfg, &st);
            if (telem_enabled) {
                write_line_nb(0, "POS %.1f %.1f 0 0 0\n", filt_x, filt_y);
                idle_pos_sent = 1;
            }
        }

        if (cfg.out_hz > 0 && pen_active) {
            double period = 1.0 / (double)cfg.out_hz;
            if (next_out_t <= 0.0) {
                next_out_t = t + period;
                last_out_t = t;
            }
            if (t >= next_out_t) {
                double dt_out = clampd(t - last_out_t, 0.0005, 0.05);
                next_out_t += period;
                if (t - next_out_t > 2.0 * period) next_out_t = t + period;
                last_out_t = t;

                double dx = filt_x - disp_x;
                double dy = filt_y - disp_y;
                if (hypot(dx, dy) < 0.02) {
                    disp_x = filt_x; disp_y = filt_y;
                } else {
                    double a = 1.0 - exp(-dt_out / 0.003);
                    disp_x += dx * a;
                    disp_y += dy * a;
                }
                int stylus_btn = (stylus_btn1 || stylus_btn2) ? 1 : 0;
                send_output(ufd, &cfg, &st, disp_x, disp_y,
                            touch_state, raw_p, raw_tx, raw_ty, raw_dist,
                            stylus_btn, rubber_btn, &out_cnt);
            }
        }

        if (telem_enabled) {
            if (pen_active) {
                if (t - pos_t >= 0.05) {
                    write_line_nb(0, "POS %.1f %.1f %d %d %d\n", filt_x, filt_y, pen_active, raw_p, raw_dist);
                    pos_t = t;
                }
            } else if (!idle_pos_sent) {
                write_line_nb(0, "POS %.1f %.1f 0 0 0\n", filt_x, filt_y);
                idle_pos_sent = 1;
                pos_t = t;
            }

            if (t - stat_t >= 0.25) {
                double dt_w = t - stat_t;
                int rhz = (int)(raw_cnt / dt_w + 0.5);
                int xyhz = (int)(xy_cnt / dt_w + 0.5);
                int ohz = (int)(out_cnt / dt_w + 0.5);
                double avg_ms = 0.0, jit_ms = 0.0;
                if (dt_n > 0) {
                    avg_ms = sum_dt / dt_n;
                    double var = (sum_dt2 / dt_n) - (avg_ms * avg_ms);
                    jit_ms = var > 0.0 ? sqrt(var) : 0.0;
                }
                write_line_nb(0, "STAT %d %d %d %.2f %.2f %.2f\n", rhz, xyhz, ohz, avg_ms, jit_ms, max_dt);
                raw_cnt = 0; xy_cnt = 0; out_cnt = 0;
                sum_dt = 0.0; sum_dt2 = 0.0; max_dt = 0.0; dt_n = 0;
                stat_t = t;
            }
        }
    }

    release_macro(kfd, &pm);
    release_pen(ufd, &cfg, &st);
    kill(pid, SIGTERM);
    waitpid(pid, NULL, 0);
    close(afd);
    if (kfd >= 0) { ioctl(kfd, UI_DEV_DESTROY); close(kfd); }
    ioctl(ufd, UI_DEV_DESTROY);
    close(ufd);
    return 0;
}
