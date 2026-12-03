#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include <errno.h>
#include <math.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define _WIN32_WINNT 0x0A00
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <mmsystem.h>

#define EV_SYN          0x00
#define EV_KEY          0x01
#define EV_ABS          0x03
#define SYN_REPORT      0

#define ABS_X           0x00
#define ABS_Y           0x01
#define ABS_PRESSURE    0x18
#define ABS_DISTANCE    0x19
#define ABS_TILT_X      0x1a
#define ABS_TILT_Y      0x1b

#define BTN_TOOL_PEN    0x140
#define BTN_TOOL_RUBBER 0x141
#define BTN_TOOL_BRUSH  0x142
#define BTN_TOUCH       0x14a
#define BTN_STYLUS      0x14b
#define BTN_STYLUS2     0x14c
#else
#include <fcntl.h>
#include <linux/input.h>
#include <linux/uhid.h>
#include <linux/uinput.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#endif

#include "boox_wacom.h"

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

_Static_assert(sizeof(struct raw_ev64) == 24, "raw_ev64 must be 24 bytes");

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
    double raw_max_x, raw_max_y;
    int raw_max_p;
} Config;

typedef struct {
    int last_ox, last_oy;
    int last_l, last_r, last_m;
    int tool_sent;
    int last_p, last_tx, last_ty, last_d;
    int has_prev_rel;
    double prev_mx, prev_my;
    double rem_x, rem_y;
} OutState;

typedef struct {
    int active;
    int keys[4];
    int nkeys;
    double release_at;
} PendingMacro;

static double clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static double alpha_1euro(double dt, double cutoff) {
    double tau = 1.0 / (2.0 * M_PI * fmax(0.1, cutoff));
    return 1.0 / (1.0 + tau / fmax(0.0005, dt));
}

static void clamp_config(Config *c) {
    if (c->area_w < 10.0) c->area_w = 10.0;
    if (c->area_h < 10.0) c->area_h = 10.0;
    if (c->mon_w < 0.001) c->mon_w = 0.001;
    if (c->mon_h < 0.001) c->mon_h = 0.001;
    if (c->p_gamma < 0.2) c->p_gamma = 0.2;
    if (c->out_hz < 0) c->out_hz = 0;
    if (c->out_hz > 1000) c->out_hz = 1000;
    if (c->raw_max_x < 1000.0) c->raw_max_x = RAW_MAX_X;
    if (c->raw_max_y < 1000.0) c->raw_max_y = RAW_MAX_Y;
    if (c->raw_max_p < 100) c->raw_max_p = 4095;
}

static void raw_to_mm(const Config *c, int raw_x, int raw_y, double *mx, double *my) {
    if (c->rot == 90) {
        *mx = (c->raw_max_y - raw_y) / UNITS_PER_MM;
        *my = raw_x / UNITS_PER_MM;
    } else if (c->rot == 270) {
        *mx = raw_y / UNITS_PER_MM;
        *my = (c->raw_max_x - raw_x) / UNITS_PER_MM;
    } else if (c->rot == 180) {
        *mx = (c->raw_max_x - raw_x) / UNITS_PER_MM;
        *my = (c->raw_max_y - raw_y) / UNITS_PER_MM;
    } else {
        *mx = raw_x / UNITS_PER_MM;
        *my = raw_y / UNITS_PER_MM;
    }
}

static void mm_to_norm(const Config *c, double mx, double my, double *fx, double *fy) {
    double nx = clampd((mx - c->off_x) / c->area_w, 0.0, 1.0);
    double ny = clampd((my - c->off_y) / c->area_h, 0.0, 1.0);
    if (c->flip_x) nx = 1.0 - nx;
    if (c->flip_y) ny = 1.0 - ny;

    double pad = 0.0003;
    *fx = clampd(c->mon_x0 + (pad + nx * (1.0 - 2.0 * pad)) * c->mon_w, 0.0, 1.0);
    *fy = clampd(c->mon_y0 + (pad + ny * (1.0 - 2.0 * pad)) * c->mon_h, 0.0, 1.0);
}

static void apply_filter(const Config *c, double mx, double my, double hw_dt,
                         int pen_active, double *filt_x, double *filt_y,
                         double *disp_x, double *disp_y,
                         double *edx, double *edy, int *has_prev_rel) {
    if (!pen_active || hw_dt > 0.12) {
        *filt_x = mx; *filt_y = my;
        *disp_x = mx; *disp_y = my;
        *edx = 0.0; *edy = 0.0;
        *has_prev_rel = 0;
    } else if (c->filter_type == 0) {
        *filt_x = mx; *filt_y = my;
    } else if (c->filter_type == 1) {
        double r_in = fmax(0.0, c->filter_p1);
        double r_out = fmax(r_in + 0.02, c->filter_p2);
        double d = hypot(mx - *filt_x, my - *filt_y);
        if (d > r_in) {
            double u = clampd((d - r_in) / (r_out - r_in), 0.0, 1.0);
            double s = u * u * (3.0 - 2.0 * u);
            *filt_x += s * (mx - *filt_x);
            *filt_y += s * (my - *filt_y);
        }
    } else if (c->filter_type == 2) {
        double dts = clampd(hw_dt, 0.0005, 0.05);
        double ad = alpha_1euro(dts, 1.0);
        *edx += ad * (((mx - *filt_x) / dts) - *edx);
        *edy += ad * (((my - *filt_y) / dts) - *edy);
        double speed = hypot(*edx, *edy);
        double cutoff = fmax(0.5, c->filter_p1) + fmax(0.0, c->filter_p2) * speed;
        double a = alpha_1euro(dts, cutoff);
        *filt_x += a * (mx - *filt_x);
        *filt_y += a * (my - *filt_y);
    } else {
        double d = hypot(mx - *filt_x, my - *filt_y);
        double th = fmax(0.0, c->filter_p1) * 1.2;
        if (th <= 0.001) {
            *filt_x = mx; *filt_y = my;
        } else {
            double a = (d > th * 3.0) ? 1.0 : clampd(d / (d + th), 0.15, 1.0);
            *filt_x += a * (mx - *filt_x);
            *filt_y += a * (my - *filt_y);
        }
    }
}

static int run_self_test(void) {
    Config c = {
        .mode = 0, .rot = 0, .area_w = 5.0, .area_h = 5.0,
        .off_x = 10.0, .off_y = 20.0,
        .mon_x0 = 0.0, .mon_y0 = 0.0, .mon_w = 0.0, .mon_h = 0.0,
        .no_click = 1, .filter_type = 0, .filter_p1 = 0.15, .filter_p2 = 0.90,
        .out_hz = 2000, .btn1_act = 0, .p_gamma = 0.05, .tip_thresh = 0,
        .mouse_sens = 1.5, .flip_x = 0, .flip_y = 0
    };
    clamp_config(&c);
    if (c.area_w < 10.0 || c.area_h < 10.0 || c.mon_w < 0.001 || c.p_gamma < 0.2 || c.out_hz > 1000 ||
        c.raw_max_x < 1000.0 || c.raw_max_y < 1000.0 || c.raw_max_p < 100) {
        fprintf(stderr, "clamp_config failed\n");
        return 1;
    }

    double mx = 0.0, my = 0.0;
    Config rc = { .rot = 0, .raw_max_x = RAW_MAX_X, .raw_max_y = RAW_MAX_Y, .raw_max_p = 4095 };
    raw_to_mm(&rc, 1000, 2000, &mx, &my);
    if (fabs(mx - 10.0) > 1e-6 || fabs(my - 20.0) > 1e-6) {
        fprintf(stderr, "raw_to_mm rot=0 failed\n");
        return 2;
    }
    rc.rot = 90;
    raw_to_mm(&rc, 1000, 0, &mx, &my);
    if (fabs(mx - (RAW_MAX_Y / 100.0)) > 1e-6 || fabs(my - 10.0) > 1e-6) {
        fprintf(stderr, "raw_to_mm rot=90 failed\n");
        return 3;
    }
    rc.rot = 180;
    raw_to_mm(&rc, 0, 0, &mx, &my);
    if (fabs(mx - (RAW_MAX_X / 100.0)) > 1e-6 || fabs(my - (RAW_MAX_Y / 100.0)) > 1e-6) {
        fprintf(stderr, "raw_to_mm rot=180 failed\n");
        return 4;
    }
    rc.rot = 270;
    raw_to_mm(&rc, 0, 500, &mx, &my);
    if (fabs(mx - 5.0) > 1e-6 || fabs(my - (RAW_MAX_X / 100.0)) > 1e-6) {
        fprintf(stderr, "raw_to_mm rot=270 failed\n");
        return 5;
    }
    Config rc13 = { .rot = 90, .raw_max_x = 27034.0, .raw_max_y = 20275.0, .raw_max_p = 4095 };
    raw_to_mm(&rc13, 1000, 0, &mx, &my);
    if (fabs(mx - 202.75) > 1e-6 || fabs(my - 10.0) > 1e-6) {
        fprintf(stderr, "raw_to_mm 13.3in rot=90 failed\n");
        return 12;
    }

    Config mc = {
        .area_w = 100.0, .area_h = 50.0, .off_x = 10.0, .off_y = 20.0,
        .mon_x0 = 0.5, .mon_y0 = 0.0, .mon_w = 0.5, .mon_h = 1.0,
        .flip_x = 1, .flip_y = 0
    };
    double fx = 0.0, fy = 0.0;
    mm_to_norm(&mc, 10.0, 20.0, &fx, &fy);
    if (fx < 0.99 || fy > 0.01) {
        fprintf(stderr, "mm_to_norm flip_x failed: fx=%f fy=%f\n", fx, fy);
        return 6;
    }

    for (int ft = 0; ft <= 3; ft++) {
        Config fc = { .filter_type = ft, .filter_p1 = (ft == 2 ? 3.5 : 0.15), .filter_p2 = (ft == 2 ? 0.35 : 0.90) };
        double fltx = 0.0, flty = 0.0, dx = 0.0, dy = 0.0, edx = 0.0, edy = 0.0;
        int rel = 1;
        apply_filter(&fc, 50.0, 40.0, 0.0033, 0, &fltx, &flty, &dx, &dy, &edx, &edy, &rel);
        if (fabs(fltx - 50.0) > 1e-6 || fabs(flty - 40.0) > 1e-6 || rel != 0) {
            fprintf(stderr, "apply_filter init failed for type %d\n", ft);
            return 7;
        }
        apply_filter(&fc, 55.0, 44.0, 0.0033, 1, &fltx, &flty, &dx, &dy, &edx, &edy, &rel);
        if (isnan(fltx) || isnan(flty) || fltx < 50.0 || fltx > 55.0) {
            fprintf(stderr, "apply_filter step failed for type %d\n", ft);
            return 8;
        }
    }

    if (sizeof(WACOM_CTL672_RDESC) != 228) {
        fprintf(stderr, "WACOM_CTL672_RDESC size invalid\n");
        return 9;
    }

    uint8_t wrep[10];
    wacom_ctl672_build_report(wrep, 100.0, 50.0, 1, 1, 4095, 0,
                              1, 0, 0, 0, 0, 1.0, 0, 0, 0, 4095);
    int wx = (int)wrep[2] | ((int)wrep[3] << 8);
    int wy = (int)wrep[4] | ((int)wrep[5] << 8);
    int wp = (int)wrep[6] | ((int)wrep[7] << 8);
    if (wrep[0] != 0x02 || wrep[1] != 0xE1 || wx != 10000 || wy != 5000 || wp != CTL672_MAX_P) {
        fprintf(stderr, "wacom_ctl672_build_report active failed: flags=0x%02x x=%d y=%d p=%d\n",
                wrep[1], wx, wy, wp);
        return 10;
    }

    wacom_ctl672_build_report(wrep, 100.0, 50.0, 0, 0, 0, 0,
                              0, 0, 0, 0, 0, 1.0, 0, 0, 0, 4095);
    if (wrep[0] != 0x02 || wrep[1] != 0x00 || wrep[2] != 0 || wrep[6] != 0) {
        fprintf(stderr, "wacom_ctl672_build_report lift-off failed\n");
        return 11;
    }

    printf("SELF_TEST_OK\n");
    return 0;
}

#ifdef _WIN32

static volatile LONG running = 1;
static CRITICAL_SECTION state_cs;
static CRITICAL_SECTION out_cs;
static LARGE_INTEGER qpc_freq;

static double now_sec(void) {
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart / (double)qpc_freq.QuadPart;
}

static void write_line_win(const char *fmt, ...) {
    char buf[256];
    va_list ap;
    va_start(ap, fmt);
    int len = vsnprintf(buf, sizeof(buf), fmt, ap);
    va_end(ap);
    if (len <= 0) return;
    EnterCriticalSection(&out_cs);
    fputs(buf, stdout);
    fflush(stdout);
    LeaveCriticalSection(&out_cs);
}

#if defined(PT_PEN) && defined(PEN_MASK_PRESSURE) && defined(POINTER_FEEDBACK_DEFAULT)
#define HAVE_SYNTHETIC_PEN 1
typedef HSYNTHETICPOINTERDEVICE (WINAPI *PFN_CreateSyntheticPointerDevice)(
    POINTER_INPUT_TYPE pointerType, ULONG maxCount, POINTER_FEEDBACK_MODE mode);
typedef BOOL (WINAPI *PFN_InjectSyntheticPointerInput)(
    HSYNTHETICPOINTERDEVICE device, const POINTER_TYPE_INFO *pointerInfo, UINT32 count);
typedef VOID (WINAPI *PFN_DestroySyntheticPointerDevice)(
    HSYNTHETICPOINTERDEVICE device);

static PFN_CreateSyntheticPointerDevice pCreateSynth = NULL;
static PFN_InjectSyntheticPointerInput pInjectSynth = NULL;
static PFN_DestroySyntheticPointerDevice pDestroySynth = NULL;
static HSYNTHETICPOINTERDEVICE g_pen_dev = NULL;
#else
#define HAVE_SYNTHETIC_PEN 0
#endif

static void init_win_apis(int mode) {
    HMODULE u32 = GetModuleHandleA("user32.dll");
    if (u32) {
        typedef BOOL (WINAPI *PFN_SetProcessDpiAwarenessContext)(HANDLE);
        PFN_SetProcessDpiAwarenessContext pDpiCtx = NULL;
        FARPROC fp = GetProcAddress(u32, "SetProcessDpiAwarenessContext");
        if (fp) {
            memcpy(&pDpiCtx, &fp, sizeof(pDpiCtx));
            if (!pDpiCtx((HANDLE)(intptr_t)-4)) {
                pDpiCtx((HANDLE)(intptr_t)-3);
            }
        } else {
            SetProcessDPIAware();
        }
#if HAVE_SYNTHETIC_PEN
        if (mode == 1) {
            FARPROC f1 = GetProcAddress(u32, "CreateSyntheticPointerDevice");
            FARPROC f2 = GetProcAddress(u32, "InjectSyntheticPointerInput");
            FARPROC f3 = GetProcAddress(u32, "DestroySyntheticPointerDevice");
            if (f1 && f2 && f3) {
                memcpy(&pCreateSynth, &f1, sizeof(pCreateSynth));
                memcpy(&pInjectSynth, &f2, sizeof(pInjectSynth));
                memcpy(&pDestroySynth, &f3, sizeof(pDestroySynth));
                g_pen_dev = pCreateSynth(PT_PEN, 1, POINTER_FEEDBACK_DEFAULT);
            }
        }
#else
        (void)mode;
#endif
    }
}

static void release_macro(PendingMacro *pm) {
    if (!pm->active) return;
    INPUT ins[4];
    int cnt = 0;
    for (int i = pm->nkeys - 1; i >= 0 && cnt < 4; i--) {
        memset(&ins[cnt], 0, sizeof(INPUT));
        ins[cnt].type = INPUT_KEYBOARD;
        ins[cnt].ki.wVk = (WORD)pm->keys[i];
        ins[cnt].ki.dwFlags = KEYEVENTF_KEYUP;
        cnt++;
    }
    if (cnt > 0) SendInput((UINT)cnt, ins, sizeof(INPUT));
    pm->active = 0;
}

static void trigger_macro(PendingMacro *pm, const char *name, double now) {
    if (pm->active) release_macro(pm);

    int ks[4] = {0};
    int n = 0;
    double hold = 0.035;

    if (strcmp(name, "OSU_RETRY") == 0)       { ks[0] = VK_OEM_3; n = 1; hold = 0.52; }
    else if (strcmp(name, "OSU_HUD") == 0)    { ks[0] = VK_LSHIFT; ks[1] = VK_TAB; n = 2; }
    else if (strcmp(name, "OSU_RANDOM") == 0) { ks[0] = VK_F2; n = 1; }
    else if (strcmp(name, "OSU_PAUSE") == 0)  { ks[0] = VK_ESCAPE; n = 1; }
    else if (strcmp(name, "UNDO") == 0)       { ks[0] = VK_LCONTROL; ks[1] = 'Z'; n = 2; }
    else if (strcmp(name, "REDO") == 0)       { ks[0] = VK_LCONTROL; ks[1] = VK_LSHIFT; ks[2] = 'Z'; n = 3; }
    else if (strcmp(name, "BRUSH_DN") == 0)   { ks[0] = VK_OEM_4; n = 1; }
    else if (strcmp(name, "BRUSH_UP") == 0)   { ks[0] = VK_OEM_6; n = 1; }
    else if (strcmp(name, "TOOL_PEN") == 0)   { ks[0] = 'B'; n = 1; }
    else if (strcmp(name, "TOOL_ERASER") == 0){ ks[0] = 'E'; n = 1; }
    else if (strcmp(name, "SAVE") == 0)       { ks[0] = VK_LCONTROL; ks[1] = 'S'; n = 2; }
    else if (strcmp(name, "SPACE") == 0)      { ks[0] = VK_SPACE; n = 1; }
    else if (strcmp(name, "VOL_UP") == 0)     { ks[0] = VK_VOLUME_UP; n = 1; }
    else if (strcmp(name, "VOL_DN") == 0)     { ks[0] = VK_VOLUME_DOWN; n = 1; }
    else return;

    INPUT ins[4];
    for (int i = 0; i < n; i++) {
        memset(&ins[i], 0, sizeof(INPUT));
        ins[i].type = INPUT_KEYBOARD;
        ins[i].ki.wVk = (WORD)ks[i];
        pm->keys[i] = ks[i];
    }
    SendInput((UINT)n, ins, sizeof(INPUT));
    pm->nkeys = n;
    pm->release_at = now + hold;
    pm->active = 1;
}

static void send_output_win(const Config *c, OutState *st, UsbipWacomServer *usbip_srv,
                            double mx, double my, int touch, int pressure,
                            int tx, int ty, int dist, int stylus_btn1, int stylus_btn2,
                            int rubber_btn, int *out_cnt) {
    if (c->mode == 3) {
        if (usbip_srv) {
            uint8_t rep[10];
            wacom_ctl672_build_report(rep, mx, my, 1, touch, pressure, dist,
                                      stylus_btn1, stylus_btn2, rubber_btn,
                                      c->no_click, c->btn1_act, c->p_gamma, c->tip_thresh,
                                      c->flip_x, c->flip_y, c->raw_max_p);
            usbip_wacom_push_report(usbip_srv, rep);
            st->tool_sent = 1;
            (*out_cnt)++;
        }
        return;
    }
    int stylus_btn = (stylus_btn1 || stylus_btn2) ? 1 : 0;
    (void)dist;
    int eff_touch = (!c->no_click && touch && (pressure >= c->tip_thresh || c->tip_thresh <= 0)) ? 1 : 0;

    if (c->mode == 2) {
        int want_r = (c->btn1_act == 1 && stylus_btn) ? 1 : 0;
        int want_m = (c->btn1_act == 2 && stylus_btn) ? 1 : 0;
        DWORD flags = 0;
        LONG dx = 0, dy = 0;
        if (st->has_prev_rel) {
            double scale = c->mouse_sens * 4.5;
            st->rem_x += (mx - st->prev_mx) * scale;
            st->rem_y += (my - st->prev_my) * scale;
            int ix = (int)trunc(st->rem_x);
            int iy = (int)trunc(st->rem_y);
            st->rem_x -= ix;
            st->rem_y -= iy;
            if (ix != 0 || iy != 0) {
                flags |= MOUSEEVENTF_MOVE;
                dx = (LONG)ix;
                dy = (LONG)iy;
            }
        }
        st->prev_mx = mx; st->prev_my = my; st->has_prev_rel = 1;
        if (eff_touch != st->last_l) { flags |= eff_touch ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; st->last_l = eff_touch; }
        if (want_r != st->last_r)    { flags |= want_r ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP; st->last_r = want_r; }
        if (want_m != st->last_m)    { flags |= want_m ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; st->last_m = want_m; }
        if (flags) {
            INPUT in;
            memset(&in, 0, sizeof(in));
            in.type = INPUT_MOUSE;
            in.mi.dx = dx;
            in.mi.dy = dy;
            in.mi.dwFlags = flags;
            SendInput(1, &in, sizeof(INPUT));
            (*out_cnt)++;
        }
        return;
    }

    double fx = 0.0, fy = 0.0;
    mm_to_norm(c, mx, my, &fx, &fy);

#if HAVE_SYNTHETIC_PEN
    if (c->mode == 1 && g_pen_dev && pInjectSynth) {
        int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
        int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
        int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
        int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (vw < 1) vw = 1;
        if (vh < 1) vh = 1;
        LONG px = (LONG)(vx + fx * (double)(vw - 1) + 0.5);
        LONG py = (LONG)(vy + fy * (double)(vh - 1) + 0.5);

        int adj_p = 0;
        if (eff_touch && pressure > 0) {
            double pmax = (double)(c->raw_max_p > 0 ? c->raw_max_p : 4095);
            double pn = clampd((double)(pressure - c->tip_thresh) / fmax(1.0, pmax - c->tip_thresh), 0.0, 1.0);
            adj_p = (int)(pow(pn, c->p_gamma) * 1024.0 + 0.5);
        }

        POINTER_FLAGS pflags = POINTER_FLAG_INRANGE;
        if (eff_touch && !st->last_l) pflags |= POINTER_FLAG_INCONTACT | POINTER_FLAG_DOWN;
        else if (!eff_touch && st->last_l) pflags |= POINTER_FLAG_UP;
        else if (eff_touch) pflags |= POINTER_FLAG_INCONTACT | POINTER_FLAG_UPDATE;
        else pflags |= POINTER_FLAG_UPDATE;

        PEN_FLAGS pen_flags = PEN_FLAG_NONE;
        if ((c->btn1_act == 1 || c->btn1_act == 2) && stylus_btn) pen_flags |= PEN_FLAG_BARREL;
        if (rubber_btn || (c->btn1_act == 3 && stylus_btn)) pen_flags |= PEN_FLAG_ERASER;

        POINTER_TYPE_INFO pti;
        memset(&pti, 0, sizeof(pti));
        pti.type = PT_PEN;
        pti.penInfo.pointerInfo.pointerType = PT_PEN;
        pti.penInfo.pointerInfo.pointerId = 1;
        pti.penInfo.pointerInfo.pointerFlags = pflags;
        pti.penInfo.pointerInfo.ptPixelLocation.x = px;
        pti.penInfo.pointerInfo.ptPixelLocation.y = py;
        pti.penInfo.penFlags = pen_flags;
        pti.penInfo.penMask = PEN_MASK_PRESSURE | PEN_MASK_TILT_X | PEN_MASK_TILT_Y;
        pti.penInfo.pressure = (UINT32)(adj_p < 0 ? 0 : (adj_p > 1024 ? 1024 : adj_p));
        pti.penInfo.tiltX = (INT32)(tx < -90 ? -90 : (tx > 90 ? 90 : tx));
        pti.penInfo.tiltY = (INT32)(ty < -90 ? -90 : (ty > 90 ? 90 : ty));

        pInjectSynth(g_pen_dev, &pti, 1);
        st->tool_sent = 1;
        st->last_ox = (int)px;
        st->last_oy = (int)py;
        st->last_l = eff_touch;
        st->last_p = adj_p;
        st->last_tx = tx;
        st->last_ty = ty;
        (*out_cnt)++;
        return;
    }
#else
    (void)tx; (void)ty; (void)rubber_btn;
#endif

    int ox = (int)(fx * OUT_MAX + 0.5);
    int oy = (int)(fy * OUT_MAX + 0.5);
    int want_r = (c->btn1_act == 1 && stylus_btn) ? 1 : 0;
    int want_m = (c->btn1_act == 2 && stylus_btn) ? 1 : 0;
    DWORD flags = 0;
    if (ox != st->last_ox || oy != st->last_oy) {
        flags |= MOUSEEVENTF_MOVE | MOUSEEVENTF_ABSOLUTE | MOUSEEVENTF_VIRTUALDESK;
        st->last_ox = ox;
        st->last_oy = oy;
    }
    if (eff_touch != st->last_l) { flags |= eff_touch ? MOUSEEVENTF_LEFTDOWN : MOUSEEVENTF_LEFTUP; st->last_l = eff_touch; }
    if (want_r != st->last_r)    { flags |= want_r ? MOUSEEVENTF_RIGHTDOWN : MOUSEEVENTF_RIGHTUP; st->last_r = want_r; }
    if (want_m != st->last_m)    { flags |= want_m ? MOUSEEVENTF_MIDDLEDOWN : MOUSEEVENTF_MIDDLEUP; st->last_m = want_m; }
    if (flags) {
        INPUT in;
        memset(&in, 0, sizeof(in));
        in.type = INPUT_MOUSE;
        in.mi.dx = (LONG)ox;
        in.mi.dy = (LONG)oy;
        in.mi.dwFlags = flags;
        SendInput(1, &in, sizeof(INPUT));
        (*out_cnt)++;
    }
}

static void release_pen_win(const Config *c, OutState *st, UsbipWacomServer *usbip_srv) {
    if (c->mode == 3) {
        if (usbip_srv && st->tool_sent) {
            uint8_t rep[10];
            wacom_ctl672_build_report(rep, 0.0, 0.0, 0, 0, 0, 0,
                                      0, 0, 0, c->no_click, c->btn1_act,
                                      c->p_gamma, c->tip_thresh, c->flip_x, c->flip_y, c->raw_max_p);
            usbip_wacom_push_report(usbip_srv, rep);
            st->tool_sent = 0;
        }
        st->last_l = 0; st->last_r = 0; st->last_m = 0; st->has_prev_rel = 0;
        return;
    }
#if HAVE_SYNTHETIC_PEN
    if (c->mode == 1 && g_pen_dev && pInjectSynth && st->tool_sent) {
        POINTER_TYPE_INFO pti;
        memset(&pti, 0, sizeof(pti));
        pti.type = PT_PEN;
        pti.penInfo.pointerInfo.pointerType = PT_PEN;
        pti.penInfo.pointerInfo.pointerId = 1;
        pti.penInfo.pointerInfo.pointerFlags = st->last_l ? POINTER_FLAG_UP : POINTER_FLAG_UPDATE;
        pti.penInfo.pointerInfo.ptPixelLocation.x = st->last_ox >= 0 ? st->last_ox : 0;
        pti.penInfo.pointerInfo.ptPixelLocation.y = st->last_oy >= 0 ? st->last_oy : 0;
        pti.penInfo.penMask = PEN_MASK_PRESSURE;
        pti.penInfo.pressure = 0;
        pInjectSynth(g_pen_dev, &pti, 1);
        st->tool_sent = 0;
        st->last_l = 0;
        st->last_p = 0;
        st->has_prev_rel = 0;
        return;
    }
#else
    (void)c;
#endif
    DWORD flags = 0;
    if (st->last_l) { flags |= MOUSEEVENTF_LEFTUP; st->last_l = 0; }
    if (st->last_r) { flags |= MOUSEEVENTF_RIGHTUP; st->last_r = 0; }
    if (st->last_m) { flags |= MOUSEEVENTF_MIDDLEUP; st->last_m = 0; }
    st->has_prev_rel = 0;
    if (flags) {
        INPUT in;
        memset(&in, 0, sizeof(in));
        in.type = INPUT_MOUSE;
        in.mi.dwFlags = flags;
        SendInput(1, &in, sizeof(INPUT));
    }
}

typedef struct {
    Config cfg;
    OutState st;
    PendingMacro pm;
    UsbipWacomServer usbip_srv;
    HANDLE hPipeRead;
    HANDLE hJob;

    int raw_x, raw_y, prev_rx, prev_ry;
    int raw_p, raw_dist, raw_tx, raw_ty;
    int touch_state, stylus_btn1, stylus_btn2;
    int tool_pen_in, rubber_btn, saw_tool_ev, tool_out_pending;

    double filt_x, filt_y, disp_x, disp_y;
    double edx, edy;
    double last_ev_t, last_hw_t, prev_xy_t;
    double next_out_t, last_out_t;
    int pen_active;
    int telem_enabled;
    int idle_pos_sent;

    double stat_t, pos_t;
    int raw_cnt, xy_cnt, out_cnt;
    double sum_dt, sum_dt2, max_dt;
    int dt_n;
} WinState;

static void kill_adb_child(WinState *ws) {
    if (ws->hJob) {
        CloseHandle(ws->hJob);
        ws->hJob = NULL;
    }
}

static DWORD WINAPI adb_reader_thread(LPVOID param) {
    WinState *ws = (WinState *)param;
    uint8_t rbuf[sizeof(struct raw_ev64) * 128];
    size_t rlen = 0;

    while (InterlockedCompareExchange(&running, 1, 1) == 1) {
        DWORD n = 0;
        BOOL ok = ReadFile(ws->hPipeRead, rbuf + rlen, (DWORD)(sizeof(rbuf) - rlen), &n, NULL);
        if (!ok || n == 0) {
            if (InterlockedCompareExchange(&running, 1, 1) == 1) {
                write_line_win("ERR adb_disconnected\n");
                InterlockedExchange(&running, 0);
            }
            break;
        }
        rlen += (size_t)n;
        double t = now_sec();
        size_t pos = 0;

        EnterCriticalSection(&state_cs);
        while (pos + sizeof(struct raw_ev64) <= rlen) {
            struct raw_ev64 ev;
            memcpy(&ev, rbuf + pos, sizeof(ev));
            pos += sizeof(ev);

            if (ev.type == EV_ABS) {
                if (ev.code == ABS_X) ws->raw_x = ev.value;
                else if (ev.code == ABS_Y) ws->raw_y = ev.value;
                else if (ev.code == ABS_PRESSURE) ws->raw_p = ev.value;
                else if (ev.code == ABS_DISTANCE) ws->raw_dist = ev.value;
                else if (ev.code == ABS_TILT_X) ws->raw_tx = ev.value;
                else if (ev.code == ABS_TILT_Y) ws->raw_ty = ev.value;
            } else if (ev.type == EV_KEY) {
                if (ev.code == BTN_TOUCH) ws->touch_state = ev.value ? 1 : 0;
                else if (ev.code == BTN_STYLUS) ws->stylus_btn1 = ev.value ? 1 : 0;
                else if (ev.code == BTN_STYLUS2) ws->stylus_btn2 = ev.value ? 1 : 0;
                else if (ev.code == BTN_TOOL_PEN || ev.code == BTN_TOOL_BRUSH) {
                    ws->saw_tool_ev = 1;
                    ws->tool_pen_in = ev.value ? 1 : 0;
                    if (!ws->tool_pen_in && !ws->rubber_btn) ws->tool_out_pending = 1;
                    else if (ws->tool_pen_in) ws->tool_out_pending = 0;
                } else if (ev.code == BTN_TOOL_RUBBER) {
                    ws->saw_tool_ev = 1;
                    ws->rubber_btn = ev.value ? 1 : 0;
                    if (!ws->rubber_btn && !ws->tool_pen_in) ws->tool_out_pending = 1;
                    else if (ws->rubber_btn) ws->tool_out_pending = 0;
                }
            } else if (ev.type == EV_SYN && ev.code == SYN_REPORT) {
                if (ws->saw_tool_ev && ws->tool_out_pending) {
                    ws->tool_out_pending = 0;
                    ws->pen_active = 0;
                    ws->prev_xy_t = 0.0;
                    ws->last_hw_t = 0.0;
                    ws->next_out_t = 0.0;
                    ws->raw_p = 0;
                    ws->touch_state = 0;
                    ws->stylus_btn1 = 0;
                    ws->stylus_btn2 = 0;
                    release_pen_win(&ws->cfg, &ws->st, ws->cfg.mode == 3 ? &ws->usbip_srv : NULL);
                    if (ws->telem_enabled) {
                        write_line_win("POS %.1f %.1f 0 0 0\n", ws->filt_x, ws->filt_y);
                        ws->idle_pos_sent = 1;
                    }
                    continue;
                }
                if (ws->raw_x < 0 || ws->raw_y < 0) continue;
                ws->raw_cnt++;

                double hw_t = (double)ev.sec + (double)ev.usec * 1e-6;
                double hw_dt = (ws->last_hw_t > 0.0 && hw_t > ws->last_hw_t) ? (hw_t - ws->last_hw_t) : (t - ws->last_ev_t);
                ws->last_hw_t = hw_t;

                if (ws->raw_x != ws->prev_rx || ws->raw_y != ws->prev_ry) {
                    ws->xy_cnt++;
                    ws->prev_rx = ws->raw_x;
                    ws->prev_ry = ws->raw_y;
                    if (ws->pen_active && ws->prev_xy_t > 0.0) {
                        double dt_ms = (t - ws->prev_xy_t) * 1000.0;
                        if (dt_ms >= 0.0 && dt_ms < 50.0) {
                            ws->sum_dt += dt_ms;
                            ws->sum_dt2 += dt_ms * dt_ms;
                            if (dt_ms > ws->max_dt) ws->max_dt = dt_ms;
                            ws->dt_n++;
                        }
                    }
                    ws->prev_xy_t = t;
                }

                double mx = 0.0, my = 0.0;
                raw_to_mm(&ws->cfg, ws->raw_x, ws->raw_y, &mx, &my);
                apply_filter(&ws->cfg, mx, my, hw_dt, ws->pen_active,
                             &ws->filt_x, &ws->filt_y, &ws->disp_x, &ws->disp_y,
                             &ws->edx, &ws->edy, &ws->st.has_prev_rel);

                ws->last_ev_t = t;
                ws->pen_active = 1;
                ws->idle_pos_sent = 0;

                if (ws->cfg.out_hz == 0) {
                    ws->disp_x = ws->filt_x;
                    ws->disp_y = ws->filt_y;
                    send_output_win(&ws->cfg, &ws->st, ws->cfg.mode == 3 ? &ws->usbip_srv : NULL,
                                    ws->disp_x, ws->disp_y,
                                    ws->touch_state, ws->raw_p, ws->raw_tx, ws->raw_ty, ws->raw_dist,
                                    ws->stylus_btn1, ws->stylus_btn2, ws->rubber_btn, &ws->out_cnt);
                }
            }
        }
        LeaveCriticalSection(&state_cs);

        if (pos > 0) {
            memmove(rbuf, rbuf + pos, rlen - pos);
            rlen -= pos;
        }
    }
    return 0;
}

static DWORD WINAPI stdin_reader_thread(LPVOID param) {
    WinState *ws = (WinState *)param;
    char line[1024];
    while (fgets(line, sizeof(line), stdin) != NULL) {
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        double t = now_sec();
        EnterCriticalSection(&state_cs);
        if (strncmp(line, "CFG ", 4) == 0) {
            Config nc = ws->cfg;
            if (sscanf(line + 4,
                "%d %lf %lf %lf %lf %lf %lf %lf %lf %d %d %lf %lf %d %d %lf %d %lf %d %d",
                &nc.rot, &nc.area_w, &nc.area_h, &nc.off_x, &nc.off_y,
                &nc.mon_x0, &nc.mon_y0, &nc.mon_w, &nc.mon_h,
                &nc.no_click, &nc.filter_type, &nc.filter_p1, &nc.filter_p2,
                &nc.out_hz, &nc.btn1_act, &nc.p_gamma, &nc.tip_thresh,
                &nc.mouse_sens, &nc.flip_x, &nc.flip_y) == 20) {
                clamp_config(&nc);
                if (nc.out_hz != ws->cfg.out_hz) {
                    ws->next_out_t = 0.0;
                    ws->last_out_t = t;
                }
                ws->cfg = nc;
            }
        } else if (strncmp(line, "MACRO ", 6) == 0) {
            trigger_macro(&ws->pm, line + 6, t);
        } else if (strncmp(line, "TELEM ", 6) == 0) {
            int en = atoi(line + 6) ? 1 : 0;
            if (en && !ws->telem_enabled) {
                ws->stat_t = t;
                ws->pos_t = t;
                ws->raw_cnt = 0; ws->xy_cnt = 0; ws->out_cnt = 0;
                ws->sum_dt = 0.0; ws->sum_dt2 = 0.0; ws->max_dt = 0.0; ws->dt_n = 0;
                ws->idle_pos_sent = 0;
            }
            ws->telem_enabled = en;
        } else if (strcmp(line, "QUIT") == 0) {
            InterlockedExchange(&running, 0);
            kill_adb_child(ws);
            LeaveCriticalSection(&state_cs);
            return 0;
        }
        LeaveCriticalSection(&state_cs);
    }
    InterlockedExchange(&running, 0);
    EnterCriticalSection(&state_cs);
    kill_adb_child(ws);
    LeaveCriticalSection(&state_cs);
    return 0;
}

static DWORD WINAPI usbip_server_thread(LPVOID param) {
    WinState *ws = (WinState *)param;
    usbip_wacom_serve_loop(&ws->usbip_srv);
    return 0;
}

static BOOL WINAPI on_ctrl(DWORD ctrl_type) {
    (void)ctrl_type;
    InterlockedExchange(&running, 0);
    return TRUE;
}

int main(int argc, char **argv) {
    if (argc >= 2 && strcmp(argv[1], "--self-test") == 0) {
        return run_self_test();
    }
    if (argc >= 3 && strcmp(argv[1], "--test-usbip") == 0) {
        return usbip_wacom_run_test_server((uint16_t)atoi(argv[2]));
    }

    QueryPerformanceFrequency(&qpc_freq);
    InitializeCriticalSection(&state_cs);
    InitializeCriticalSection(&out_cs);
    setvbuf(stdout, NULL, _IONBF, 0);
    SetConsoleCtrlHandler(on_ctrl, TRUE);
    timeBeginPeriod(1);

    WinState ws;
    memset(&ws, 0, sizeof(ws));
    ws.cfg = (Config){
        .mode = 0, .rot = 90, .area_w = 96.0, .area_h = 54.0,
        .off_x = 30.6, .off_y = 22.0,
        .mon_x0 = 0.0, .mon_y0 = 0.0, .mon_w = 1.0, .mon_h = 1.0,
        .no_click = 1, .filter_type = 0, .filter_p1 = 0.15, .filter_p2 = 0.90,
        .out_hz = 0, .btn1_act = 0, .p_gamma = 1.0, .tip_thresh = 0,
        .mouse_sens = 1.5, .flip_x = 0, .flip_y = 0,
        .raw_max_x = RAW_MAX_X, .raw_max_y = RAW_MAX_Y, .raw_max_p = 4095
    };
    ws.raw_x = -1; ws.raw_y = -1; ws.prev_rx = -1; ws.prev_ry = -1;
    ws.st.last_ox = -1; ws.st.last_oy = -1; ws.st.last_p = -1;
    ws.st.last_tx = 999; ws.st.last_ty = 999; ws.st.last_d = -1;
    ws.telem_enabled = 1;
    ws.idle_pos_sent = 1;

    char adb_target[128] = "AUTO";
    char event_dev[128] = "/dev/input/event2";

    if (argc >= 22) {
        ws.cfg.mode        = atoi(argv[1]);
        ws.cfg.rot         = atoi(argv[2]);
        ws.cfg.area_w      = atof(argv[3]);
        ws.cfg.area_h      = atof(argv[4]);
        ws.cfg.off_x       = atof(argv[5]);
        ws.cfg.off_y       = atof(argv[6]);
        ws.cfg.mon_x0      = atof(argv[7]);
        ws.cfg.mon_y0      = atof(argv[8]);
        ws.cfg.mon_w       = atof(argv[9]);
        ws.cfg.mon_h       = atof(argv[10]);
        ws.cfg.no_click    = atoi(argv[11]);
        ws.cfg.filter_type = atoi(argv[12]);
        ws.cfg.filter_p1   = atof(argv[13]);
        ws.cfg.filter_p2   = atof(argv[14]);
        ws.cfg.out_hz      = atoi(argv[15]);
        ws.cfg.btn1_act    = atoi(argv[16]);
        ws.cfg.p_gamma     = atof(argv[17]);
        ws.cfg.tip_thresh  = atoi(argv[18]);
        ws.cfg.mouse_sens  = atof(argv[19]);
        ws.cfg.flip_x      = atoi(argv[20]);
        ws.cfg.flip_y      = atoi(argv[21]);
        if (argc >= 25 && argv[24][0] != '\0') ws.cfg.raw_max_x = atof(argv[24]);
        if (argc >= 26 && argv[25][0] != '\0') ws.cfg.raw_max_y = atof(argv[25]);
        if (argc >= 27 && argv[26][0] != '\0') ws.cfg.raw_max_p = atoi(argv[26]);
        clamp_config(&ws.cfg);
    }
    if (argc >= 23 && argv[22][0] != '\0') {
        snprintf(adb_target, sizeof(adb_target), "%s", argv[22]);
    }
    if (argc >= 24 && argv[23][0] != '\0') {
        snprintf(event_dev, sizeof(event_dev), "%s", argv[23]);
    }

    init_win_apis(ws.cfg.mode);

    int wsa_started = 0;
    HANDLE hUsbipThread = NULL;
    if (ws.cfg.mode == 3) {
        WSADATA wsa;
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            write_line_win("ERR usbip_bind_failed\n");
            timeEndPeriod(1);
            return 6;
        }
        wsa_started = 1;
        usbip_wacom_init(&ws.usbip_srv, USBIP_DEFAULT_PORT, 0);
        if (usbip_wacom_bind(&ws.usbip_srv) != 0) {
            usbip_wacom_destroy(&ws.usbip_srv);
            WSACleanup();
            write_line_win("ERR usbip_bind_failed\n");
            timeEndPeriod(1);
            return 6;
        }
        hUsbipThread = CreateThread(NULL, 0, usbip_server_thread, &ws, 0, NULL);
    }

    SECURITY_ATTRIBUTES sa;
    memset(&sa, 0, sizeof(sa));
    sa.nLength = sizeof(sa);
    sa.bInheritHandle = TRUE;

    HANDLE hPipeWrite = NULL;
    if (!CreatePipe(&ws.hPipeRead, &hPipeWrite, &sa, 65536)) {
        write_line_win("ERR pipe_failed\n");
        timeEndPeriod(1);
        return 4;
    }
    SetHandleInformation(ws.hPipeRead, HANDLE_FLAG_INHERIT, 0);

    ws.hJob = CreateJobObjectA(NULL, NULL);
    if (ws.hJob) {
        JOBOBJECT_EXTENDED_LIMIT_INFORMATION jeli;
        memset(&jeli, 0, sizeof(jeli));
        jeli.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
        SetInformationJobObject(ws.hJob, JobObjectExtendedLimitInformation, &jeli, sizeof(jeli));
    }

    char cmdline[512];
    if (strcmp(adb_target, "AUTO") != 0) {
        snprintf(cmdline, sizeof(cmdline), "adb -s \"%s\" exec-out cat \"%s\"", adb_target, event_dev);
    } else {
        snprintf(cmdline, sizeof(cmdline), "adb exec-out cat \"%s\"", event_dev);
    }

    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    memset(&si, 0, sizeof(si));
    memset(&pi, 0, sizeof(pi));
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdOutput = hPipeWrite;
    si.hStdError = GetStdHandle(STD_ERROR_HANDLE);
    si.hStdInput = INVALID_HANDLE_VALUE;

    if (!CreateProcessA(NULL, cmdline, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL, NULL, &si, &pi)) {
        CloseHandle(hPipeWrite);
        CloseHandle(ws.hPipeRead);
        kill_adb_child(&ws);
        if (ws.cfg.mode == 3) {
            usbip_wacom_stop(&ws.usbip_srv);
            if (hUsbipThread) { WaitForSingleObject(hUsbipThread, 1000); CloseHandle(hUsbipThread); }
            usbip_wacom_destroy(&ws.usbip_srv);
            if (wsa_started) WSACleanup();
        }
        write_line_win("ERR adb_spawn_failed\n");
        timeEndPeriod(1);
        return 4;
    }
    CloseHandle(hPipeWrite);
    if (ws.hJob) AssignProcessToJobObject(ws.hJob, pi.hProcess);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);

    ws.stat_t = now_sec();
    ws.pos_t = ws.stat_t;
    write_line_win("READY\n");

    HANDLE hAdbThread = CreateThread(NULL, 0, adb_reader_thread, &ws, 0, NULL);
    if (hAdbThread) SetThreadPriority(hAdbThread, THREAD_PRIORITY_HIGHEST);
    HANDLE hStdinThread = CreateThread(NULL, 0, stdin_reader_thread, &ws, 0, NULL);

    while (InterlockedCompareExchange(&running, 1, 1) == 1) {
        double t = now_sec();
        DWORD sleep_ms = 20;

        EnterCriticalSection(&state_cs);
        if (ws.pm.active && t >= ws.pm.release_at) {
            release_macro(&ws.pm);
        }
        if (ws.pen_active && (t - ws.last_ev_t) > 0.15) {
            ws.pen_active = 0;
            ws.prev_xy_t = 0.0;
            ws.last_hw_t = 0.0;
            ws.next_out_t = 0.0;
            ws.raw_p = 0;
            ws.touch_state = 0;
            ws.stylus_btn1 = 0;
            ws.stylus_btn2 = 0;
            ws.tool_pen_in = 0;
            ws.rubber_btn = 0;
            release_pen_win(&ws.cfg, &ws.st, ws.cfg.mode == 3 ? &ws.usbip_srv : NULL);
            if (ws.telem_enabled) {
                write_line_win("POS %.1f %.1f 0 0 0\n", ws.filt_x, ws.filt_y);
                ws.idle_pos_sent = 1;
            }
        }
        if (ws.cfg.out_hz > 0 && ws.pen_active) {
            double period = 1.0 / (double)ws.cfg.out_hz;
            if (ws.next_out_t <= 0.0) {
                ws.next_out_t = t + period;
                ws.last_out_t = t;
            }
            if (t >= ws.next_out_t) {
                double dt_out = clampd(t - ws.last_out_t, 0.0005, 0.05);
                ws.next_out_t += period;
                if (t - ws.next_out_t > 2.0 * period) ws.next_out_t = t + period;
                ws.last_out_t = t;

                double dx = ws.filt_x - ws.disp_x;
                double dy = ws.filt_y - ws.disp_y;
                if (hypot(dx, dy) < 0.02) {
                    ws.disp_x = ws.filt_x; ws.disp_y = ws.filt_y;
                } else {
                    double a = 1.0 - exp(-dt_out / 0.003);
                    ws.disp_x += dx * a;
                    ws.disp_y += dy * a;
                }
                send_output_win(&ws.cfg, &ws.st, ws.cfg.mode == 3 ? &ws.usbip_srv : NULL,
                                ws.disp_x, ws.disp_y,
                                ws.touch_state, ws.raw_p, ws.raw_tx, ws.raw_ty, ws.raw_dist,
                                ws.stylus_btn1, ws.stylus_btn2, ws.rubber_btn, &ws.out_cnt);
            }
            sleep_ms = 1;
        } else if (ws.pm.active) {
            sleep_ms = 5;
        }

        if (ws.telem_enabled) {
            if (ws.pen_active) {
                if (t - ws.pos_t >= 0.05) {
                    write_line_win("POS %.1f %.1f %d %d %d\n", ws.filt_x, ws.filt_y, ws.pen_active, ws.raw_p, ws.raw_dist);
                    ws.pos_t = t;
                }
            } else if (!ws.idle_pos_sent) {
                write_line_win("POS %.1f %.1f 0 0 0\n", ws.filt_x, ws.filt_y);
                ws.idle_pos_sent = 1;
                ws.pos_t = t;
            }

            if (t - ws.stat_t >= 0.25) {
                double dt_w = t - ws.stat_t;
                int rhz = (int)(ws.raw_cnt / dt_w + 0.5);
                int xyhz = (int)(ws.xy_cnt / dt_w + 0.5);
                int ohz = (int)(ws.out_cnt / dt_w + 0.5);
                double avg_ms = 0.0, jit_ms = 0.0;
                if (ws.dt_n > 0) {
                    avg_ms = ws.sum_dt / ws.dt_n;
                    double var = (ws.sum_dt2 / ws.dt_n) - (avg_ms * avg_ms);
                    jit_ms = var > 0.0 ? sqrt(var) : 0.0;
                }
                write_line_win("STAT %d %d %d %.2f %.2f %.2f\n", rhz, xyhz, ohz, avg_ms, jit_ms, ws.max_dt);
                ws.raw_cnt = 0; ws.xy_cnt = 0; ws.out_cnt = 0;
                ws.sum_dt = 0.0; ws.sum_dt2 = 0.0; ws.max_dt = 0.0; ws.dt_n = 0;
                ws.stat_t = t;
            }
        }
        LeaveCriticalSection(&state_cs);
        Sleep(sleep_ms);
    }

    EnterCriticalSection(&state_cs);
    kill_adb_child(&ws);
    release_macro(&ws.pm);
    release_pen_win(&ws.cfg, &ws.st, ws.cfg.mode == 3 ? &ws.usbip_srv : NULL);
    LeaveCriticalSection(&state_cs);

    if (ws.cfg.mode == 3) {
        usbip_wacom_stop(&ws.usbip_srv);
        if (hUsbipThread) {
            WaitForSingleObject(hUsbipThread, 1000);
            CloseHandle(hUsbipThread);
        }
        usbip_wacom_destroy(&ws.usbip_srv);
        if (wsa_started) WSACleanup();
    }

    if (ws.hPipeRead) {
        CancelIoEx(ws.hPipeRead, NULL);
        CloseHandle(ws.hPipeRead);
    }
    if (hAdbThread) {
        WaitForSingleObject(hAdbThread, 2000);
        CloseHandle(hAdbThread);
    }
    if (hStdinThread) {
        WaitForSingleObject(hStdinThread, 100);
        CloseHandle(hStdinThread);
    }
#if HAVE_SYNTHETIC_PEN
    if (g_pen_dev && pDestroySynth) {
        pDestroySynth(g_pen_dev);
        g_pen_dev = NULL;
    }
#endif
    DeleteCriticalSection(&state_cs);
    DeleteCriticalSection(&out_cs);
    timeEndPeriod(1);
    return 0;
}

#else /* Linux uinput backend */

static volatile sig_atomic_t running = 1;
static void on_sig(int s) { (void)s; running = 0; }

static double now_sec(void) {
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (double)ts.tv_sec + (double)ts.tv_nsec * 1e-9;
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

static int setup_uhid_wacom(void) {
    int fd = open("/dev/uhid", O_RDWR | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return -1;

    struct uhid_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = UHID_CREATE2;
    snprintf((char *)ev.u.create2.name, sizeof(ev.u.create2.name), "Wacom One by Wacom M Pen");
    snprintf((char *)ev.u.create2.phys, sizeof(ev.u.create2.phys), "usb-boox-0/input0");
    snprintf((char *)ev.u.create2.uniq, sizeof(ev.u.create2.uniq), "BOOX-NA2-CTL672");
    ev.u.create2.rd_size = (uint16_t)sizeof(WACOM_CTL672_RDESC);
    memcpy(ev.u.create2.rd_data, WACOM_CTL672_RDESC, sizeof(WACOM_CTL672_RDESC));
    ev.u.create2.bus = BUS_USB;
    ev.u.create2.vendor = WACOM_VID;
    ev.u.create2.product = WACOM_CTL672_PID;
    ev.u.create2.version = 0x0100;
    ev.u.create2.country = 0;

    if (write(fd, &ev, sizeof(ev)) < 0) {
        int saved = errno;
        close(fd);
        errno = saved;
        return -2;
    }
    return fd;
}

static void drain_uhid_events(int uhid_fd) {
    if (uhid_fd < 0) return;
    struct uhid_event ev;
    while (read(uhid_fd, &ev, sizeof(ev)) == (ssize_t)sizeof(ev)) {
        if (ev.type == UHID_GET_REPORT) {
            struct uhid_event rep;
            memset(&rep, 0, sizeof(rep));
            rep.type = UHID_GET_REPORT_REPLY;
            rep.u.get_report_reply.id = ev.u.get_report.id;
            rep.u.get_report_reply.err = 0;
            rep.u.get_report_reply.size = 2;
            rep.u.get_report_reply.data[0] = ev.u.get_report.rnum;
            rep.u.get_report_reply.data[1] = 0x02;
            if (write(uhid_fd, &rep, sizeof(rep)) < 0) {}
        } else if (ev.type == UHID_SET_REPORT) {
            struct uhid_event rep;
            memset(&rep, 0, sizeof(rep));
            rep.type = UHID_SET_REPORT_REPLY;
            rep.u.set_report_reply.id = ev.u.set_report.id;
            rep.u.set_report_reply.err = 0;
            if (write(uhid_fd, &rep, sizeof(rep)) < 0) {}
        }
    }
}

static void send_uhid_report(int uhid_fd, const uint8_t rep[10]) {
    if (uhid_fd < 0) return;
    struct uhid_event ev;
    memset(&ev, 0, sizeof(ev));
    ev.type = UHID_INPUT2;
    ev.u.input2.size = 10;
    memcpy(ev.u.input2.data, rep, 10);
    if (write(uhid_fd, &ev, sizeof(ev)) < 0) {}
}

static void send_output(int ufd, int uhid_fd, const Config *c, OutState *st,
                        double mx, double my, int touch, int pressure,
                        int tx, int ty, int dist, int stylus_btn1, int stylus_btn2,
                        int rubber_btn, int *out_cnt) {
    if (c->mode == 3) {
        if (uhid_fd >= 0) {
            uint8_t rep[10];
            wacom_ctl672_build_report(rep, mx, my, 1, touch, pressure, dist,
                                      stylus_btn1, stylus_btn2, rubber_btn,
                                      c->no_click, c->btn1_act, c->p_gamma, c->tip_thresh,
                                      c->flip_x, c->flip_y, c->raw_max_p);
            send_uhid_report(uhid_fd, rep);
            st->tool_sent = 1;
            (*out_cnt)++;
        }
        return;
    }
    int stylus_btn = (stylus_btn1 || stylus_btn2) ? 1 : 0;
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

    double fx = 0.0, fy = 0.0;
    mm_to_norm(c, mx, my, &fx, &fy);
    int ox = (int)(fx * OUT_MAX + 0.5);
    int oy = (int)(fy * OUT_MAX + 0.5);

    if (c->mode == 1) {
        int want_tool = (rubber_btn || (c->btn1_act == 3 && stylus_btn)) ? 2 : 1;
        int want_s1 = (c->btn1_act == 1 && stylus_btn) ? 1 : 0;
        int want_s2 = (c->btn1_act == 2 && stylus_btn) ? 1 : 0;

        int adj_p = 0;
        if (eff_touch && pressure > 0) {
            double pmax = (double)(c->raw_max_p > 0 ? c->raw_max_p : 4095);
            double pn = clampd((double)(pressure - c->tip_thresh) / fmax(1.0, pmax - c->tip_thresh), 0.0, 1.0);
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

static void release_pen(int ufd, int uhid_fd, const Config *c, OutState *st) {
    if (c->mode == 3) {
        if (uhid_fd >= 0 && st->tool_sent) {
            uint8_t rep[10];
            wacom_ctl672_build_report(rep, 0.0, 0.0, 0, 0, 0, 0,
                                      0, 0, 0, c->no_click, c->btn1_act,
                                      c->p_gamma, c->tip_thresh, c->flip_x, c->flip_y, c->raw_max_p);
            send_uhid_report(uhid_fd, rep);
            st->tool_sent = 0;
        }
        st->last_l = 0; st->last_r = 0; st->last_m = 0; st->has_prev_rel = 0;
        return;
    }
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
    if (argc >= 2 && strcmp(argv[1], "--self-test") == 0) {
        return run_self_test();
    }
    if (argc >= 3 && strcmp(argv[1], "--test-usbip") == 0) {
        return usbip_wacom_run_test_server((uint16_t)atoi(argv[2]));
    }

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
        .mouse_sens = 1.5, .flip_x = 0, .flip_y = 0,
        .raw_max_x = RAW_MAX_X, .raw_max_y = RAW_MAX_Y, .raw_max_p = 4095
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
        if (argc >= 25 && argv[24][0] != '\0') cfg.raw_max_x = atof(argv[24]);
        if (argc >= 26 && argv[25][0] != '\0') cfg.raw_max_y = atof(argv[25]);
        if (argc >= 27 && argv[26][0] != '\0') cfg.raw_max_p = atoi(argv[26]);
        clamp_config(&cfg);
    }
    if (argc >= 23 && argv[22][0] != '\0') {
        snprintf(adb_target, sizeof(adb_target), "%s", argv[22]);
    }
    if (argc >= 24 && argv[23][0] != '\0') {
        snprintf(event_dev, sizeof(event_dev), "%s", argv[23]);
    }

    int ufd = -1;
    int uhid_fd = -1;
    if (cfg.mode == 3) {
        uhid_fd = setup_uhid_wacom();
        if (uhid_fd < 0) {
            write_line_nb(1, "ERR uhid:%s\n", strerror(errno));
            return 6;
        }
    } else {
        ufd = open("/dev/uinput", O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        if (ufd < 0) {
            write_line_nb(1, "ERR uinput:%s\n", strerror(errno));
            return 2;
        }
        if (setup_pointer_uinput(ufd, cfg.mode) < 0) {
            write_line_nb(1, "ERR uinput_create:%s\n", strerror(errno));
            close(ufd);
            return 3;
        }
    }
    int kfd = setup_macro_keyboard();

    int pfd[2];
    if (pipe(pfd) < 0) {
        write_line_nb(1, "ERR pipe:%s\n", strerror(errno));
        if (kfd >= 0) { ioctl(kfd, UI_DEV_DESTROY); close(kfd); }
        if (uhid_fd >= 0) { struct uhid_event uev = { .type = UHID_DESTROY }; if (write(uhid_fd, &uev, sizeof(uev)) < 0) {} close(uhid_fd); }
        if (ufd >= 0) { ioctl(ufd, UI_DEV_DESTROY); close(ufd); }
        return 4;
    }

    pid_t pid = fork();
    if (pid < 0) {
        write_line_nb(1, "ERR fork:%s\n", strerror(errno));
        close(pfd[0]);
        close(pfd[1]);
        if (kfd >= 0) { ioctl(kfd, UI_DEV_DESTROY); close(kfd); }
        if (uhid_fd >= 0) { struct uhid_event uev = { .type = UHID_DESTROY }; if (write(uhid_fd, &uev, sizeof(uev)) < 0) {} close(uhid_fd); }
        if (ufd >= 0) { ioctl(ufd, UI_DEV_DESTROY); close(ufd); }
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

        struct pollfd fds[3];
        int nfds = 2;
        fds[0].fd = afd;          fds[0].events = POLLIN;
        fds[1].fd = STDIN_FILENO; fds[1].events = POLLIN;
        if (uhid_fd >= 0) {
            fds[2].fd = uhid_fd; fds[2].events = POLLIN;
            nfds = 3;
        }

        int pr = poll(fds, (nfds_t)nfds, timeout_ms);
        double t = now_sec();

        if (pm.active && t >= pm.release_at) {
            release_macro(kfd, &pm);
        }

        if (pr > 0) {
            if (nfds == 3 && (fds[2].revents & POLLIN)) {
                drain_uhid_events(uhid_fd);
            }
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
                                release_pen(ufd, uhid_fd, &cfg, &st);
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

                            double mx = 0.0, my = 0.0;
                            raw_to_mm(&cfg, raw_x, raw_y, &mx, &my);
                            apply_filter(&cfg, mx, my, hw_dt, pen_active,
                                         &filt_x, &filt_y, &disp_x, &disp_y,
                                         &edx, &edy, &st.has_prev_rel);

                            last_ev_t = t;
                            pen_active = 1;
                            idle_pos_sent = 0;

                            if (cfg.out_hz == 0) {
                                disp_x = filt_x; disp_y = filt_y;
                                send_output(ufd, uhid_fd, &cfg, &st, disp_x, disp_y,
                                            touch_state, raw_p, raw_tx, raw_ty, raw_dist,
                                            stylus_btn1, stylus_btn2, rubber_btn, &out_cnt);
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
            release_pen(ufd, uhid_fd, &cfg, &st);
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
                send_output(ufd, uhid_fd, &cfg, &st, disp_x, disp_y,
                            touch_state, raw_p, raw_tx, raw_ty, raw_dist,
                            stylus_btn1, stylus_btn2, rubber_btn, &out_cnt);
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
    release_pen(ufd, uhid_fd, &cfg, &st);
    close(afd);
    kill(pid, SIGTERM);
    for (int w = 0; w < 20; w++) {
        if (waitpid(pid, NULL, WNOHANG) != 0) {
            pid = -1;
            break;
        }
        struct timespec ts = { .tv_sec = 0, .tv_nsec = 10000000L };
        nanosleep(&ts, NULL);
    }
    if (pid > 0) {
        kill(pid, SIGKILL);
        waitpid(pid, NULL, 0);
    }
    if (kfd >= 0) { ioctl(kfd, UI_DEV_DESTROY); close(kfd); }
    if (uhid_fd >= 0) {
        struct uhid_event uev;
        memset(&uev, 0, sizeof(uev));
        uev.type = UHID_DESTROY;
        if (write(uhid_fd, &uev, sizeof(uev)) < 0) {}
        close(uhid_fd);
    }
    if (ufd >= 0) { ioctl(ufd, UI_DEV_DESTROY); close(ufd); }
    return 0;
}
#endif
