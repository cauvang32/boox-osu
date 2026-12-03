#ifndef BOOX_WACOM_H
#define BOOX_WACOM_H

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
typedef SOCKET wacom_sock_t;
#define WACOM_INVALID_SOCK INVALID_SOCKET
#define wacom_close_sock(s) closesocket(s)
#else
#include <arpa/inet.h>
#include <errno.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
typedef int wacom_sock_t;
#define WACOM_INVALID_SOCK (-1)
#define wacom_close_sock(s) close(s)
#endif

#define WACOM_VID         0x056Au
#define WACOM_CTL672_PID  0x037Bu
#define CTL672_MAX_X      21600
#define CTL672_MAX_Y      13500
#define CTL672_MAX_P      2047
#define USBIP_DEFAULT_PORT 3240

/* Official Wacom One by Wacom (CTL-472/CTL-672) 228-byte HID Report Descriptor */
static const uint8_t WACOM_CTL672_RDESC[228] = {
    0x05, 0x01, 0x09, 0x02, 0xa1, 0x01, 0x85, 0x01, 0x09, 0x01, 0xa1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x05, 0x15, 0x00, 0x25, 0x01, 0x95, 0x05,
    0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x03, 0x81, 0x01, 0x05, 0x01,
    0x09, 0x30, 0x09, 0x31, 0x15, 0x81, 0x25, 0x7f, 0x75, 0x08, 0x95, 0x02,
    0x81, 0x06, 0xc0, 0xc0, 0x06, 0x0d, 0xff, 0x09, 0x01, 0xa1, 0x01, 0x85,
    0x02, 0xa1, 0x00, 0x06, 0x00, 0xff, 0x09, 0x01, 0x15, 0x00, 0x26, 0xff,
    0x00, 0x75, 0x08, 0x95, 0x09, 0x81, 0x02, 0xc0, 0x09, 0x01, 0x85, 0x02,
    0x95, 0x01, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x03, 0x95, 0x01, 0xb1, 0x02,
    0x09, 0x01, 0x85, 0x04, 0x95, 0x01, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x05,
    0x95, 0x01, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x10, 0x95, 0x02, 0xb1, 0x02,
    0x09, 0x01, 0x85, 0x11, 0x95, 0x10, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x13,
    0x95, 0x01, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x14, 0x95, 0x0d, 0xb1, 0x02,
    0x09, 0x01, 0x85, 0x15, 0x95, 0x0e, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x21,
    0x95, 0x01, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x22, 0x95, 0x01, 0xb1, 0x02,
    0x09, 0x01, 0x85, 0x23, 0x95, 0x0e, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x30,
    0x96, 0x02, 0x00, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x31, 0x96, 0x09, 0x01,
    0xb1, 0x02, 0x09, 0x01, 0x85, 0x32, 0x96, 0x08, 0x01, 0xb1, 0x02, 0x09,
    0x01, 0x85, 0x24, 0x95, 0x1f, 0xb1, 0x02, 0x09, 0x01, 0x85, 0x25, 0x95,
    0x04, 0xb1, 0x1f, 0x85, 0xc0, 0x09, 0x00, 0x95, 0x09, 0x81, 0x02, 0xc0
};

static inline double wacom_clampd(double v, double lo, double hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static inline void wacom_ctl672_build_report(
    uint8_t out[10], double mx, double my, int pen_in,
    int touch, int pressure, int dist,
    int stylus_btn1, int stylus_btn2, int rubber_btn,
    int no_click, int btn1_act, double p_gamma, int tip_thresh,
    int flip_x, int flip_y, int raw_max_p)
{
    memset(out, 0, 10);
    out[0] = 0x02;
    if (!pen_in) {
        return;
    }

    int wx = (int)llround(wacom_clampd(mx * 100.0, 0.0, (double)CTL672_MAX_X));
    int wy = (int)llround(wacom_clampd(my * 100.0, 0.0, (double)CTL672_MAX_Y));
    if (flip_x) wx = CTL672_MAX_X - wx;
    if (flip_y) wy = CTL672_MAX_Y - wy;

    int eff_touch = (!no_click && touch && (pressure >= tip_thresh || tip_thresh <= 0)) ? 1 : 0;
    int adj_p = 0;
    if (eff_touch && pressure > 0) {
        double pmax = (double)(raw_max_p > 0 ? raw_max_p : 4095);
        double pn = wacom_clampd((double)(pressure - tip_thresh) / fmax(1.0, pmax - tip_thresh), 0.0, 1.0);
        adj_p = (int)(pow(pn, p_gamma) * (double)CTL672_MAX_P + 0.5);
        if (adj_p < 0) adj_p = 0;
        if (adj_p > CTL672_MAX_P) adj_p = CTL672_MAX_P;
    }

    uint8_t flags = 0xE0; /* bit7: range/HighConfidence, bit6: prox, bit5: rdy */
    if (eff_touch) flags |= 0x01;
    if (btn1_act == 1) {
        if (stylus_btn1) flags |= 0x02;
        if (stylus_btn2) flags |= 0x04;
    } else if (btn1_act == 2) {
        if (stylus_btn1 || stylus_btn2) flags |= 0x04;
    } else if (btn1_act == 3) {
        if (stylus_btn1 || stylus_btn2) flags |= 0x08;
    }
    if (rubber_btn) flags |= 0x08;

    double dval = eff_touch ? 63.0 : wacom_clampd(63.0 - ((double)dist / 4.0), 0.0, 63.0);

    out[1] = flags;
    out[2] = (uint8_t)(wx & 0xff);
    out[3] = (uint8_t)((wx >> 8) & 0xff);
    out[4] = (uint8_t)(wy & 0xff);
    out[5] = (uint8_t)((wy >> 8) & 0xff);
    out[6] = (uint8_t)(adj_p & 0xff);
    out[7] = (uint8_t)((adj_p >> 8) & 0xff);
    out[8] = (uint8_t)(dval + 0.5);
    out[9] = 0x00;
}

/* ==================== USB/IP v1.1.1 Virtual Wacom CTL-672 Server ==================== */

#define USBIP_VERSION        0x0111u
#define USBIP_OP_REQ_DEVLIST 0x8005u
#define USBIP_OP_REP_DEVLIST 0x0005u
#define USBIP_OP_REQ_IMPORT  0x8003u
#define USBIP_OP_REP_IMPORT  0x0003u
#define USBIP_CMD_SUBMIT     0x00000001u
#define USBIP_CMD_UNLINK     0x00000002u
#define USBIP_RET_SUBMIT     0x00000003u
#define USBIP_RET_UNLINK     0x00000004u

#define USBIP_MAX_PENDING_IN 16

typedef struct {
    uint32_t seqnum;
    uint32_t devid;
    int32_t buf_len;
} UsbipPendingUrb;

typedef struct {
    wacom_sock_t listen_fd;
    wacom_sock_t client_fd;
    uint16_t port;
    volatile int stop;
    int test_mode;

    UsbipPendingUrb pending_in[USBIP_MAX_PENDING_IN];
    int pending_count;
    uint8_t queued_report[10];
    int has_queued_report;

#ifdef _WIN32
    CRITICAL_SECTION lock;
#else
    pthread_mutex_t lock;
#endif
} UsbipWacomServer;

static inline void usbip_lock(UsbipWacomServer *s) {
#ifdef _WIN32
    EnterCriticalSection(&s->lock);
#else
    pthread_mutex_lock(&s->lock);
#endif
}

static inline void usbip_unlock(UsbipWacomServer *s) {
#ifdef _WIN32
    LeaveCriticalSection(&s->lock);
#else
    pthread_mutex_unlock(&s->lock);
#endif
}

static inline void put_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)((v >> 8) & 0xff);
    p[1] = (uint8_t)(v & 0xff);
}

static inline void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)((v >> 24) & 0xff);
    p[1] = (uint8_t)((v >> 16) & 0xff);
    p[2] = (uint8_t)((v >> 8) & 0xff);
    p[3] = (uint8_t)(v & 0xff);
}

static inline uint16_t get_be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static inline uint32_t get_be32(const uint8_t *p) {
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int sock_recv_exact(wacom_sock_t fd, uint8_t *buf, size_t len) {
    size_t got = 0;
    while (got < len) {
#ifdef _WIN32
        int r = recv(fd, (char *)(buf + got), (int)(len - got), 0);
        if (r <= 0) return -1;
#else
        ssize_t r = recv(fd, buf + got, len - got, 0);
        if (r < 0 && errno == EINTR) continue;
        if (r <= 0) return -1;
#endif
        got += (size_t)r;
    }
    return 0;
}

static int sock_send_all(wacom_sock_t fd, const uint8_t *buf, size_t len) {
    size_t sent = 0;
    while (sent < len) {
#ifdef _WIN32
        int w = send(fd, (const char *)(buf + sent), (int)(len - sent), 0);
        if (w <= 0) return -1;
#else
        ssize_t w = send(fd, buf + sent, len - sent, MSG_NOSIGNAL);
        if (w < 0 && errno == EINTR) continue;
        if (w <= 0) return -1;
#endif
        sent += (size_t)w;
    }
    return 0;
}

static void fill_usbip_device_info(uint8_t buf[312]) {
    memset(buf, 0, 312);
    snprintf((char *)buf, 256, "/sys/devices/pci0000:00/0000:00:14.0/usb1/1-1");
    snprintf((char *)(buf + 256), 32, "1-1");
    put_be32(buf + 288, 1);                /* busnum */
    put_be32(buf + 292, 2);                /* devnum */
    put_be32(buf + 296, 2);                /* USB_SPEED_FULL */
    put_be16(buf + 300, WACOM_VID);        /* idVendor */
    put_be16(buf + 302, WACOM_CTL672_PID); /* idProduct */
    put_be16(buf + 304, 0x0100);           /* bcdDevice */
    buf[306] = 0;                          /* bDeviceClass */
    buf[307] = 0;                          /* bDeviceSubClass */
    buf[308] = 0;                          /* bDeviceProtocol */
    buf[309] = 1;                          /* bConfigurationValue */
    buf[310] = 1;                          /* bNumConfigurations */
    buf[311] = 1;                          /* bNumInterfaces */
}

static int send_usbip_ret_submit(wacom_sock_t fd, uint32_t seqnum,
                                 int32_t status, const uint8_t *data, int32_t len) {
    uint8_t hdr[48];
    memset(hdr, 0, sizeof(hdr));
    put_be32(hdr + 0, USBIP_RET_SUBMIT);
    put_be32(hdr + 4, seqnum);
    put_be32(hdr + 8, 0);
    put_be32(hdr + 12, 0);
    put_be32(hdr + 16, 0);
    put_be32(hdr + 20, (uint32_t)status);
    put_be32(hdr + 24, (uint32_t)(data ? len : len));
    if (sock_send_all(fd, hdr, sizeof(hdr)) < 0) return -1;
    if (data && len > 0) {
        if (sock_send_all(fd, data, (size_t)len) < 0) return -1;
    }
    return 0;
}

static int send_usbip_ret_unlink(wacom_sock_t fd, uint32_t seqnum, int32_t status) {
    uint8_t hdr[48];
    memset(hdr, 0, sizeof(hdr));
    put_be32(hdr + 0, USBIP_RET_UNLINK);
    put_be32(hdr + 4, seqnum);
    put_be32(hdr + 20, (uint32_t)status);
    return sock_send_all(fd, hdr, sizeof(hdr));
}

static size_t build_usb_string_desc(uint8_t *dst, size_t max_len, const char *ascii) {
    size_t slen = strlen(ascii);
    size_t total = 2 + slen * 2;
    if (total > max_len) total = max_len;
    if (total < 2) return 0;
    dst[0] = (uint8_t)total;
    dst[1] = 0x03;
    for (size_t i = 0; i < slen && (2 + i * 2 + 1) < total; i++) {
        dst[2 + i * 2] = (uint8_t)ascii[i];
        dst[2 + i * 2 + 1] = 0x00;
    }
    return total;
}

static int handle_ep0_control(wacom_sock_t fd, uint32_t seqnum,
                              const uint8_t setup[8], int32_t buf_len) {
    static const uint8_t DEV_DESC[18] = {
        18, 0x01, 0x00, 0x02, 0x00, 0x00, 0x00, 64,
        0x6A, 0x05, 0x7B, 0x03, 0x00, 0x01,
        1, 2, 3, 1
    };
    static const uint8_t CFG_DESC[34] = {
        /* Configuration */
        9, 0x02, 34, 0, 1, 1, 0, 0x80, 50,
        /* Interface 0: HID */
        9, 0x04, 0, 0, 1, 0x03, 0x00, 0x00, 0,
        /* HID Descriptor */
        9, 0x21, 0x11, 0x01, 0x00, 1, 0x22,
        (uint8_t)(sizeof(WACOM_CTL672_RDESC) & 0xff),
        (uint8_t)((sizeof(WACOM_CTL672_RDESC) >> 8) & 0xff),
        /* Endpoint 1 IN Interrupt (10 bytes, 1ms) */
        7, 0x05, 0x81, 0x03, 10, 0, 1
    };
    static const uint8_t LANG_DESC[4] = { 4, 0x03, 0x09, 0x04 };

    uint8_t bmRequestType = setup[0];
    uint8_t bRequest = setup[1];
    uint16_t wValue = (uint16_t)(setup[2] | ((uint16_t)setup[3] << 8));
    uint16_t wLength = (uint16_t)(setup[6] | ((uint16_t)setup[7] << 8));
    int is_in = (bmRequestType & 0x80) != 0;

    if (is_in && (bmRequestType & 0x60) == 0x00 && bRequest == 0x06) {
        uint8_t desc_type = (uint8_t)(wValue >> 8);
        uint8_t desc_idx = (uint8_t)(wValue & 0xff);
        const uint8_t *src = NULL;
        size_t src_len = 0;
        uint8_t str_buf[64];

        if (desc_type == 0x01) {
            src = DEV_DESC; src_len = sizeof(DEV_DESC);
        } else if (desc_type == 0x02) {
            src = CFG_DESC; src_len = sizeof(CFG_DESC);
        } else if (desc_type == 0x03) {
            if (desc_idx == 0) { src = LANG_DESC; src_len = sizeof(LANG_DESC); }
            else if (desc_idx == 1) { src = str_buf; src_len = build_usb_string_desc(str_buf, sizeof(str_buf), "Wacom Co.,Ltd."); }
            else if (desc_idx == 2) { src = str_buf; src_len = build_usb_string_desc(str_buf, sizeof(str_buf), "CTL-672"); }
            else if (desc_idx == 3) { src = str_buf; src_len = build_usb_string_desc(str_buf, sizeof(str_buf), "BOOX-NA2-001"); }
        } else if (desc_type == 0x21) {
            src = CFG_DESC + 18; src_len = 9;
        } else if (desc_type == 0x22) {
            src = WACOM_CTL672_RDESC; src_len = sizeof(WACOM_CTL672_RDESC);
        }

        if (!src) {
            return send_usbip_ret_submit(fd, seqnum, -32, NULL, 0);
        }
        size_t want = src_len;
        if (wLength < want) want = wLength;
        if (buf_len >= 0 && (size_t)buf_len < want) want = (size_t)buf_len;
        return send_usbip_ret_submit(fd, seqnum, 0, src, (int32_t)want);
    }

    if (is_in && (bmRequestType & 0x60) == 0x00 && bRequest == 0x00) {
        uint8_t st[2] = {0, 0};
        int32_t want = (buf_len >= 2 && wLength >= 2) ? 2 : 0;
        return send_usbip_ret_submit(fd, seqnum, 0, st, want);
    }

    if (is_in && (bmRequestType & 0x60) == 0x20 && bRequest == 0x01) {
        /* HID GET_REPORT */
        uint8_t rbuf[16];
        memset(rbuf, 0, sizeof(rbuf));
        rbuf[0] = (uint8_t)(wValue & 0xff);
        rbuf[1] = 0x02;
        int32_t want = wLength < (uint16_t)sizeof(rbuf) ? (int32_t)wLength : (int32_t)sizeof(rbuf);
        if (buf_len >= 0 && buf_len < want) want = buf_len;
        return send_usbip_ret_submit(fd, seqnum, 0, rbuf, want);
    }

    if (!is_in) {
        /* SET_CONFIGURATION, SET_INTERFACE, CLEAR_FEATURE, HID SET_IDLE/SET_REPORT */
        return send_usbip_ret_submit(fd, seqnum, 0, NULL, 0);
    }

    return send_usbip_ret_submit(fd, seqnum, -32, NULL, 0);
}

static void usbip_wacom_init(UsbipWacomServer *s, uint16_t port, int test_mode) {
    memset(s, 0, sizeof(*s));
    s->listen_fd = WACOM_INVALID_SOCK;
    s->client_fd = WACOM_INVALID_SOCK;
    s->port = port ? port : USBIP_DEFAULT_PORT;
    s->test_mode = test_mode;
#ifdef _WIN32
    InitializeCriticalSection(&s->lock);
#else
    pthread_mutex_init(&s->lock, NULL);
#endif
}

static int usbip_wacom_bind(UsbipWacomServer *s) {
    wacom_sock_t lfd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (lfd == WACOM_INVALID_SOCK) return -1;

    int yes = 1;
    setsockopt(lfd, SOL_SOCKET, SO_REUSEADDR, (const char *)&yes, sizeof(yes));

    struct sockaddr_in addr;
    memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    addr.sin_port = htons(s->port);

    if (bind(lfd, (struct sockaddr *)&addr, sizeof(addr)) != 0 ||
        listen(lfd, 4) != 0) {
        wacom_close_sock(lfd);
        return -1;
    }
    s->listen_fd = lfd;
    return 0;
}

static void usbip_wacom_stop(UsbipWacomServer *s) {
    s->stop = 1;
    usbip_lock(s);
    if (s->client_fd != WACOM_INVALID_SOCK) {
        wacom_close_sock(s->client_fd);
        s->client_fd = WACOM_INVALID_SOCK;
    }
    usbip_unlock(s);
    if (s->listen_fd != WACOM_INVALID_SOCK) {
        wacom_close_sock(s->listen_fd);
        s->listen_fd = WACOM_INVALID_SOCK;
    }
}

static void usbip_wacom_destroy(UsbipWacomServer *s) {
    usbip_wacom_stop(s);
#ifdef _WIN32
    DeleteCriticalSection(&s->lock);
#else
    pthread_mutex_destroy(&s->lock);
#endif
}

static inline void usbip_wacom_push_report(UsbipWacomServer *s, const uint8_t rep[10]) {
    usbip_lock(s);
    if (s->client_fd != WACOM_INVALID_SOCK && s->pending_count > 0) {
        UsbipPendingUrb urb = s->pending_in[0];
        if (s->pending_count > 1) {
            memmove(&s->pending_in[0], &s->pending_in[1],
                    (size_t)(s->pending_count - 1) * sizeof(UsbipPendingUrb));
        }
        s->pending_count--;
        int32_t send_len = (urb.buf_len > 0 && urb.buf_len < 10) ? urb.buf_len : 10;
        if (send_usbip_ret_submit(s->client_fd, urb.seqnum, 0, rep, send_len) < 0) {
            wacom_close_sock(s->client_fd);
            s->client_fd = WACOM_INVALID_SOCK;
            s->pending_count = 0;
        }
    } else {
        memcpy(s->queued_report, rep, 10);
        s->has_queued_report = 1;
    }
    usbip_unlock(s);
}

static void usbip_serve_imported(UsbipWacomServer *s, wacom_sock_t cfd) {
    usbip_lock(s);
    if (s->client_fd != WACOM_INVALID_SOCK) {
        wacom_close_sock(s->client_fd);
    }
    s->client_fd = cfd;
    s->pending_count = 0;
    s->has_queued_report = 0;
    usbip_unlock(s);

    uint8_t hdr[48];
    while (!s->stop && sock_recv_exact(cfd, hdr, sizeof(hdr)) == 0) {
        uint32_t cmd = get_be32(hdr + 0);
        uint32_t seqnum = get_be32(hdr + 4);
        uint32_t devid = get_be32(hdr + 8);
        uint32_t dir = get_be32(hdr + 12);
        uint32_t ep = get_be32(hdr + 16);

        if (cmd == USBIP_CMD_SUBMIT) {
            int32_t buf_len = (int32_t)get_be32(hdr + 24);
            uint8_t setup[8];
            memcpy(setup, hdr + 40, 8);

            if (dir == 0 && buf_len > 0) {
                uint8_t *tmp = (uint8_t *)malloc((size_t)buf_len);
                if (!tmp || sock_recv_exact(cfd, tmp, (size_t)buf_len) < 0) {
                    free(tmp);
                    break;
                }
                free(tmp);
            }

            if (ep == 0) {
                usbip_lock(s);
                int r = handle_ep0_control(cfd, seqnum, setup, buf_len);
                usbip_unlock(s);
                if (r < 0) break;
            } else if (ep == 1 && dir == 1) {
                if (s->test_mode) {
                    uint8_t rep[10];
                    wacom_ctl672_build_report(rep, 100.0, 50.0, 1, 1, 2048, 0,
                                              0, 0, 0, 0, 0, 1.0, 0, 0, 0, 4095);
                    int32_t send_len = (buf_len > 0 && buf_len < 10) ? buf_len : 10;
                    usbip_lock(s);
                    int r = send_usbip_ret_submit(cfd, seqnum, 0, rep, send_len);
                    usbip_unlock(s);
                    if (r < 0) break;
                } else {
                    usbip_lock(s);
                    if (s->has_queued_report) {
                        uint8_t rep[10];
                        memcpy(rep, s->queued_report, 10);
                        s->has_queued_report = 0;
                        int32_t send_len = (buf_len > 0 && buf_len < 10) ? buf_len : 10;
                        int r = send_usbip_ret_submit(cfd, seqnum, 0, rep, send_len);
                        usbip_unlock(s);
                        if (r < 0) break;
                    } else if (s->pending_count < USBIP_MAX_PENDING_IN) {
                        UsbipPendingUrb *u = &s->pending_in[s->pending_count++];
                        u->seqnum = seqnum;
                        u->devid = devid;
                        u->buf_len = buf_len;
                        usbip_unlock(s);
                    } else {
                        usbip_unlock(s);
                    }
                }
            } else {
                usbip_lock(s);
                int r = send_usbip_ret_submit(cfd, seqnum, -32, NULL, 0);
                usbip_unlock(s);
                if (r < 0) break;
            }
        } else if (cmd == USBIP_CMD_UNLINK) {
            uint32_t target_seq = get_be32(hdr + 20);
            int removed = 0;
            usbip_lock(s);
            for (int i = 0; i < s->pending_count; i++) {
                if (s->pending_in[i].seqnum == target_seq) {
                    if (i + 1 < s->pending_count) {
                        memmove(&s->pending_in[i], &s->pending_in[i + 1],
                                (size_t)(s->pending_count - i - 1) * sizeof(UsbipPendingUrb));
                    }
                    s->pending_count--;
                    removed = 1;
                    break;
                }
            }
            int r = send_usbip_ret_unlink(cfd, seqnum, removed ? -104 : 0);
            usbip_unlock(s);
            if (r < 0) break;
        } else {
            break;
        }
    }

    usbip_lock(s);
    if (s->client_fd == cfd) {
        wacom_close_sock(s->client_fd);
        s->client_fd = WACOM_INVALID_SOCK;
    } else {
        wacom_close_sock(cfd);
    }
    s->pending_count = 0;
    usbip_unlock(s);
}

static void usbip_wacom_serve_loop(UsbipWacomServer *s) {
    while (!s->stop && s->listen_fd != WACOM_INVALID_SOCK) {
        wacom_sock_t cfd = accept(s->listen_fd, NULL, NULL);
        if (cfd == WACOM_INVALID_SOCK) {
            if (s->stop) break;
            continue;
        }
        int nodelay = 1;
        setsockopt(cfd, IPPROTO_TCP, TCP_NODELAY, (const char *)&nodelay, sizeof(nodelay));

        uint8_t op_hdr[8];
        if (sock_recv_exact(cfd, op_hdr, sizeof(op_hdr)) != 0) {
            wacom_close_sock(cfd);
            continue;
        }
        uint16_t ver = get_be16(op_hdr + 0);
        uint16_t code = get_be16(op_hdr + 2);
        if (ver != USBIP_VERSION) {
            wacom_close_sock(cfd);
            continue;
        }

        if (code == USBIP_OP_REQ_DEVLIST) {
            uint8_t rep[328];
            memset(rep, 0, sizeof(rep));
            put_be16(rep + 0, USBIP_VERSION);
            put_be16(rep + 2, USBIP_OP_REP_DEVLIST);
            put_be32(rep + 4, 0);
            put_be32(rep + 8, 1);
            fill_usbip_device_info(rep + 12);
            rep[324] = 0x03; /* HID interface class */
            rep[325] = 0x00;
            rep[326] = 0x00;
            rep[327] = 0x00;
            sock_send_all(cfd, rep, sizeof(rep));
            wacom_close_sock(cfd);
        } else if (code == USBIP_OP_REQ_IMPORT) {
            uint8_t busid[32];
            if (sock_recv_exact(cfd, busid, sizeof(busid)) != 0) {
                wacom_close_sock(cfd);
                continue;
            }
            busid[31] = '\0';
            if (strcmp((const char *)busid, "1-1") == 0) {
                uint8_t rep[320];
                put_be16(rep + 0, USBIP_VERSION);
                put_be16(rep + 2, USBIP_OP_REP_IMPORT);
                put_be32(rep + 4, 0);
                fill_usbip_device_info(rep + 8);
                if (sock_send_all(cfd, rep, sizeof(rep)) == 0) {
                    usbip_serve_imported(s, cfd);
                    if (s->test_mode) break;
                } else {
                    wacom_close_sock(cfd);
                }
            } else {
                uint8_t rep[8];
                put_be16(rep + 0, USBIP_VERSION);
                put_be16(rep + 2, USBIP_OP_REP_IMPORT);
                put_be32(rep + 4, 1);
                sock_send_all(cfd, rep, sizeof(rep));
                wacom_close_sock(cfd);
            }
        } else {
            wacom_close_sock(cfd);
        }
    }
}

static inline int usbip_wacom_run_test_server(uint16_t port) {
#ifdef _WIN32
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) return 1;
#endif
    UsbipWacomServer srv;
    usbip_wacom_init(&srv, port, 1);
    if (usbip_wacom_bind(&srv) != 0) {
        usbip_wacom_destroy(&srv);
#ifdef _WIN32
        WSACleanup();
#endif
        return 2;
    }
    printf("USBIP_READY %u\n", (unsigned)srv.port);
    fflush(stdout);
    usbip_wacom_serve_loop(&srv);
    usbip_wacom_destroy(&srv);
#ifdef _WIN32
    WSACleanup();
#endif
    return 0;
}

#endif /* BOOX_WACOM_H */
