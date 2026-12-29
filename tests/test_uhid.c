/* scrcpy wire / bridge regression over local sockets, never Android or USB.
 * Protocol references: scrcpy control_msg / device_msg and HID descriptors.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <winsock2.h>
typedef SOCKET df_socket;
static int df_socket_init(void) { WSADATA data; return WSAStartup(MAKEWORD(2, 2), &data); }
static void df_socket_cleanup(void) { WSACleanup(); }
static void df_close_socket(df_socket fd) { closesocket(fd); }
#else
#include <sys/socket.h>
#include <sys/select.h>
#include <time.h>
#include <unistd.h>
typedef int df_socket;
static int df_socket_init(void) { return 0; }
static void df_socket_cleanup(void) {}
static void df_close_socket(df_socket fd) { close(fd); }
#endif
#include "uhid.h"
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #x); exit(1); } } while (0)

static int socket_suppress_sigpipe(df_socket fd)
{
#ifdef SO_NOSIGPIPE
    int one = 1;
    return setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &one, sizeof(one));
#else
    (void)fd;
    return 0;
#endif
}
static int df_socket_wait_timeout(df_socket fd, int ms)
{
    fd_set set; FD_ZERO(&set); FD_SET(fd, &set);
    struct timeval timeout = {ms / 1000, (ms % 1000) * 1000};
    return select((int)fd + 1, &set, NULL, NULL, &timeout);
}
static int io_read_full(df_socket fd, void *data, size_t size)
{
    char *p = data;
    while (size) {
        int n = (int)recv(fd, p, (int)size, 0);
        if (n <= 0) return 0;
        p += n; size -= (size_t)n;
    }
    return 1;
}
static int io_write_full(df_socket fd, const void *data, size_t size)
{
    const char *p = data;
    while (size) {
        int flags = 0;
#ifdef MSG_NOSIGNAL
        flags = MSG_NOSIGNAL;
#endif
        int n = (int)send(fd, p, (int)size, flags);
        if (n <= 0) return -1;
        p += n; size -= (size_t)n;
    }
    return 0;
}

/* The UHID path must never open or send to an AOA device. */
bool aoa_hid_init(struct aoa_hid *a) { (void)a; abort(); }
bool aoa_hid_open(struct aoa_hid *a, const char *s) { (void)a; (void)s; abort(); }
void aoa_hid_destroy(struct aoa_hid *a) { (void)a; abort(); }
bool aoa_hid_unregister_all(struct aoa_hid *a) { (void)a; abort(); }
bool aoa_hid_register(struct aoa_hid *a, uint16_t id, const uint8_t *p, uint16_t n)
{ (void)a; (void)id; (void)p; (void)n; abort(); }
bool aoa_hid_send(struct aoa_hid *a, uint16_t id, const uint8_t *p, uint16_t n)
{ (void)a; (void)id; (void)p; (void)n; abort(); }
bool aoa_hid_poll(struct aoa_hid *a) { (void)a; abort(); }
bool aoa_hid_is_disconnected(const struct aoa_hid *a) { (void)a; abort(); }

static void pair(df_socket fds[2])
{
#ifdef _WIN32
    df_socket listener = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a = {0};
    a.sin_family = AF_INET; a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    CHECK(bind(listener, (struct sockaddr *)&a, sizeof(a)) == 0);
    CHECK(listen(listener, 1) == 0);
    int n = sizeof(a);
    CHECK(!getsockname(listener, (struct sockaddr *)&a, &n));
    fds[0] = socket(AF_INET, SOCK_STREAM, 0);
    CHECK(!connect(fds[0], (struct sockaddr *)&a, sizeof(a)));
    fds[1] = accept(listener, NULL, NULL); df_close_socket(listener);
#else
    CHECK(!socketpair(AF_UNIX, SOCK_STREAM, 0, fds));
#endif
    CHECK(!socket_suppress_sigpipe(fds[1]));
}

static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static void read_create_fields(df_socket fd, unsigned id, enum otg_mouse_mode mode,
                               const uint8_t header[8])
{
    const bool absolute = mode != OTG_MOUSE_RELATIVE;
    uint8_t name[128], length[2], desc[4096];
    CHECK(header[0] == 12 && be16(header + 1) == id && header[7] < 128);
    const bool temporary = mode == OTG_MOUSE_ABSOLUTE_MOUSE || mode == OTG_MOUSE_ABSOLUTE_TOUCH;
    CHECK(be16(header + 5) == (id == OTG_UHID_ID_WHEEL ? 3 : id == OTG_HID_ID_TOUCH ? 2 :
                              id == 2 && temporary ? 1 : 0));
    CHECK(io_read_full(fd, name, header[7]) == 1);
    CHECK(!memcmp(name, "Deskflow UHID ", 14));
    CHECK(io_read_full(fd, length, 2) == 1);
    unsigned size = be16(length);
    CHECK(size >= 6 && size <= sizeof(desc));
    CHECK(io_read_full(fd, desc, size) == 1);
    CHECK(desc[0] == 5);
    if (id == 1) CHECK(desc[1] == 1 && desc[3] == 6); /* Keyboard */
    else if (id == 2) {
        CHECK(desc[1] == (absolute ? 0x0d : 1) && desc[3] == (absolute ? 1 : 2));
        if (absolute) {
            CHECK(size >= 8 && desc[6] == 9);
            /* The default Android profile uses a Digitizer Puck for every
             * absolute UHID pointer mode. Stylus remains covered by the
             * explicit legacy-profile bridge tests. */
            CHECK(desc[7] == 0x21);
        }
    }
    else if (id == OTG_UHID_ID_WHEEL) {
        CHECK(desc[1] == 1 && desc[3] == 2); /* Standard Mouse */
    }
    else if (id == OTG_HID_ID_TOUCH) {
        CHECK(desc[1] == 0x0d && desc[3] == 4); /* Touch Screen */
    }
    else {
        /* Only System Wake Up (0x83); neither Power Down (0x81) nor Sleep
         * (0x82) is exposed. One data bit and seven constant padding bits. */
        const uint8_t wake[] = {5,1,9,0x80,0xa1,1,0x15,0,0x25,1,9,0x83,
                               0x75,1,0x95,1,0x81,2,0x75,7,0x95,1,0x81,3,0xc0};
        CHECK(id == OTG_UHID_ID_WAKE && size == sizeof(wake) && !memcmp(desc, wake, size));
    }
}

static void read_create(df_socket fd, unsigned id, enum otg_mouse_mode mode)
{
    uint8_t header[8];
    CHECK(io_read_full(fd, header, sizeof(header)) == 1);
    read_create_fields(fd, id, mode, header);
}

static void bridge_wire(enum otg_mouse_mode mode)
{
    const bool absolute = mode != OTG_MOUSE_RELATIVE;
    df_socket fds[2]; pair(fds);
    struct otg_clipboard_channel channel;
    struct otg_uhid hid;
    struct otg_bridge bridge;
    CHECK(!otg_clipboard_channel_open(&channel, (intptr_t)fds[0]));
    otg_uhid_init(&hid, &channel, mode);
    CHECK(!otg_bridge_open_transport(&bridge, otg_uhid_ops(), &hid, 1080, 2340, mode));
    read_create(fds[1], 1, mode); read_create(fds[1], 2, mode);
    read_create(fds[1], OTG_UHID_ID_WAKE, mode);
    CHECK(otg_bridge_ready(&bridge));
    CHECK(!df_socket_wait_timeout(fds[1], 0)); /* Registration does not wake. */
    CHECK(otg_uhid_wake(&hid));
    CHECK(otg_uhid_wake(&hid)); /* Repeated entry is a wake-only press/release. */
    /* Absolute transport carries authoritative corner coordinates. Relative
     * mode is covered at registration without flooding the socket with warp. */
    if (absolute) {
        otg_bridge_enter(&bridge, 0, 0, 0);
        otg_bridge_key(&bridge, 'a', true);
        CHECK(bridge.keys[4]);
        CHECK(otg_uhid_wake(&hid));
        CHECK(bridge.keys[4]); /* Wake device must not modify real keyboard state. */
        otg_bridge_mouse_move(&bridge, 1079, 2339);
        otg_bridge_mouse_button(&bridge, 1, true);
        otg_bridge_mouse_wheel(&bridge, -120, 120);
    }
    otg_bridge_close(&bridge);
    channel.control_resume_ms = 0;
    for (unsigned poll = 0; poll < 8 && otg_control_channel_pending(&channel); ++poll) {
        channel.control_resume_ms = 0;
        CHECK(!otg_control_channel_flush(&channel));
    }
    CHECK(!otg_control_channel_pending(&channel));
    unsigned destroyed = 0, key_down = 0, key_release = 0, corner = 0, drag = 0, wheel = 0, out = 0;
    unsigned wake_down = 0, wake_up = 0;
    bool wake_held = false;
    const unsigned all_destroyed = (1U << 1) | (1U << 2) | (1U << OTG_UHID_ID_WAKE) |
        (absolute ? (1U << OTG_UHID_ID_WHEEL) : 0);
    while (destroyed != all_destroyed) {
        uint8_t header[5], report[OTG_REPORT_MAX_SIZE];
        CHECK(io_read_full(fds[1], header, 3) == 1);
        unsigned id = be16(header + 1);
        CHECK(id >= 1 && id <= OTG_UHID_ID_WHEEL);
        if (header[0] == 12) {
            uint8_t create_header[8];
            memcpy(create_header, header, 3);
            CHECK(io_read_full(fds[1], create_header + 3, 5) == 1);
            CHECK(absolute && id == OTG_UHID_ID_WHEEL && !destroyed);
            read_create_fields(fds[1], id, mode, create_header);
            continue;
        }
        if (header[0] == 14) { CHECK(!wake_held); destroyed |= 1U << id; continue; }
        CHECK(header[0] == 13 && !destroyed);
        unsigned size = id == OTG_UHID_ID_WAKE ? 1 : id == OTG_UHID_ID_WHEEL ? 5 :
            id == AOA_HID_ID_MOUSE ? (absolute ? OTG_POINTER_REPORT_SIZE : 5) : OTG_TOUCH_REPORT_SIZE;
        CHECK(io_read_full(fds[1], header + 3, 2) == 1 && be16(header + 3) == size);
        CHECK(io_read_full(fds[1], report, size) == 1);
        if (wake_held) CHECK(id == OTG_UHID_ID_WAKE && !report[0]);
        if (id == OTG_UHID_ID_WAKE) {
            CHECK(report[0] <= 1);
            wake_held = report[0] != 0;
            if (wake_held) ++wake_down;
            else ++wake_up;
            continue;
        }
        if (id == 1) {
            CHECK(report[2] != 0x28); /* No synthetic Enter for wake-only input. */
            if (report[2] == 4) ++key_down;
            if (key_down && !memcmp(report, "\0\0\0\0\0\0\0\0", 8)) ++key_release;
        } else if (id == OTG_UHID_ID_WHEEL) {
            CHECK(absolute && !report[0] && !report[1] && !report[2]);
            CHECK(report[3] == 1 && report[4] == 0xff);
            ++wheel;
        } else {
            const uint16_t corner_x = (uint16_t)((uint32_t)1079 * 32767 / 2339);
            if (report[2] == (uint8_t)corner_x && report[3] == (uint8_t)(corner_x >> 8) &&
                report[4] == 0xff && report[5] == 0x7f) ++corner;
            if (report[0] == 3 && report[1] == 1) ++drag;
            if (absolute && id == AOA_HID_ID_MOUSE)
                CHECK(!report[OTG_POINTER_WHEEL_OFFSET] && !report[OTG_POINTER_PAN_OFFSET]);
            if (!report[0] && !report[1]) ++out;
        }
    }
    if (absolute) CHECK(key_down && key_release && corner && drag && wheel && out);
    CHECK(wake_down == (absolute ? 3U : 2U) && wake_up == wake_down + 1 && !wake_held);
    CHECK(!hid.registered);
    CHECK(!otg_uhid_wake(&hid));
    otg_clipboard_channel_close(&channel);
    df_close_socket(fds[0]); df_close_socket(fds[1]);
}

static void read_input(df_socket fd, unsigned id, uint8_t report[OTG_REPORT_MAX_SIZE])
{
    uint8_t header[5];
    CHECK(io_read_full(fd, header, sizeof(header)) == 1);
    const unsigned size = id == AOA_HID_ID_MOUSE ? OTG_POINTER_REPORT_SIZE :
        id == OTG_UHID_ID_WHEEL ? 5 : OTG_TOUCH_REPORT_SIZE;
    CHECK(header[0] == 13 && be16(header + 1) == id && be16(header + 3) == size);
    CHECK(io_read_full(fd, report, size) == 1);
}

static void read_mouse_input(df_socket fd, uint8_t report[OTG_REPORT_MAX_SIZE])
{
    read_input(fd, AOA_HID_ID_MOUSE, report);
}

static void temporary_mouse_wire(enum otg_mouse_mode mode)
{
    const bool touch = mode == OTG_MOUSE_ABSOLUTE_TOUCH;
    df_socket fds[2]; pair(fds);
    struct otg_clipboard_channel channel;
    struct otg_uhid hid;
    struct otg_bridge bridge;
    CHECK(!otg_clipboard_channel_open(&channel, (intptr_t)fds[0]));
    otg_uhid_init(&hid, &channel, mode);
    CHECK(!otg_bridge_open_transport(&bridge, otg_uhid_ops(), &hid, 1080, 2340, mode));
    read_create(fds[1], 1, mode);
    read_create(fds[1], OTG_UHID_ID_WAKE, mode);
    if (touch) read_create(fds[1], OTG_HID_ID_TOUCH, mode);
    CHECK(otg_bridge_ready(&bridge));
    CHECK(!df_socket_wait_timeout(fds[1], 0));

    for (unsigned entry = 0; entry < 2; ++entry) {
        otg_bridge_set_touch_rotation(&bridge, (uint8_t)entry);
        otg_bridge_enter(&bridge, 0, 0, 0);
        read_create(fds[1], 2, mode);
        CHECK(channel.control_resume_ms);
        /* Keep the real CREATE hold active throughout a burst, regardless of scheduling. */
        channel.control_resume_ms = UINT64_MAX;
        for (int16_t x = 1; x <= 128; ++x) otg_bridge_mouse_move(&bridge, x, 0);
        otg_bridge_mouse_wheel(&bridge, -120, 120);
        for (int16_t x = 127; x >= 0; --x) otg_bridge_mouse_move(&bridge, x, 0);
        CHECK(otg_bridge_ready(&bridge));
        if (touch) {
            /* A click without mouse movement must restore hover at the same position. */
            otg_bridge_mouse_button(&bridge, 1, true);
            otg_bridge_mouse_button(&bridge, 1, false);
        }
        otg_bridge_mouse_button(&bridge, 1, true);
        for (int step = 1; step <= 128; ++step)
            otg_bridge_mouse_move(&bridge, (int16_t)(1079 * step / 128), (int16_t)(2339 * step / 128));
        if (touch && entry) otg_bridge_mouse_button(&bridge, 1, false);
        otg_bridge_leave(&bridge); /* Also release the held contact on the first entry. */
        CHECK(otg_bridge_ready(&bridge));
        CHECK(!df_socket_wait_timeout(fds[1], 0));
        channel.control_resume_ms = 0;
        for (unsigned poll = 0; poll < 8 && otg_control_channel_pending(&channel); ++poll) {
            channel.control_resume_ms = 0;
            CHECK(!otg_control_channel_flush(&channel));
        }
        CHECK(!otg_control_channel_pending(&channel));

        uint8_t report[OTG_REPORT_MAX_SIZE];
        const uint8_t hover_at_origin[OTG_POINTER_REPORT_SIZE] = {2};
        read_mouse_input(fds[1], report);
        CHECK(!memcmp(report, hover_at_origin, sizeof(report)));
        read_input(fds[1], 1, report);
        const uint16_t wheel_x = (uint16_t)(128U * 32767U / 2339U);
        read_mouse_input(fds[1], report);
        CHECK(!memcmp(report, (const uint8_t[OTG_POINTER_REPORT_SIZE]){
            2, 0, (uint8_t)wheel_x, (uint8_t)(wheel_x >> 8), 0, 0, 0, 0, 0, 0},
            OTG_POINTER_REPORT_SIZE));
        read_create(fds[1], OTG_UHID_ID_WHEEL, mode);
        read_mouse_input(fds[1], report);
        CHECK(!memcmp(report, (const uint8_t[OTG_POINTER_REPORT_SIZE]){
            2, 0, (uint8_t)wheel_x, (uint8_t)(wheel_x >> 8), 0, 0, 0, 0, 0, 0},
            OTG_POINTER_REPORT_SIZE));
        read_input(fds[1], OTG_UHID_ID_WHEEL, report);
        CHECK(!memcmp(report, (const uint8_t[]){0, 0, 0, 1, 255}, 5));
        read_mouse_input(fds[1], report);
        CHECK(!memcmp(report, (const uint8_t[OTG_POINTER_REPORT_SIZE]){
            2, 0, 0, 0, 0, 0, 0, 0, 0, 0}, OTG_POINTER_REPORT_SIZE));
        if (touch) {
            read_input(fds[1], OTG_HID_ID_TOUCH, report);
            CHECK(report[1] == 1 && report[7] == 1);
            read_mouse_input(fds[1], report);
            CHECK(!memcmp(report, hover_at_origin, sizeof(report)));
            read_input(fds[1], OTG_HID_ID_TOUCH, report);
            CHECK(report[1] == 0 && report[7] == 0);
            read_mouse_input(fds[1], report);
            CHECK(!memcmp(report, (const uint8_t[OTG_POINTER_REPORT_SIZE]){0},
                          OTG_POINTER_REPORT_SIZE));
            read_mouse_input(fds[1], report);
            CHECK(!memcmp(report, hover_at_origin, sizeof(report)));
        }
        if (touch) {
            read_input(fds[1], OTG_HID_ID_TOUCH, report);
            CHECK(report[0] == 1 && report[1] == 1 && report[7] == 1);
            CHECK(report[3] == (entry ? 0xff : 0) && report[4] == (entry ? 0x7f : 0));
        }
        read_mouse_input(fds[1], report);
        CHECK(report[0] == (touch ? 2 : 3) && report[1] == (touch ? 0 : 1));
        if (touch) read_input(fds[1], OTG_HID_ID_TOUCH, report);
        else read_mouse_input(fds[1], report);
        if (touch) {
            CHECK(report[1] == 1 && report[7] == 1);
            CHECK(report[3] == (entry ? 0 : 0xff) && report[4] == (entry ? 0 : 0x7f));
            read_input(fds[1], OTG_HID_ID_TOUCH, report);
            CHECK(report[1] == 0 && report[7] == 0);
            CHECK(report[3] == (entry ? 0 : 0xff) && report[4] == (entry ? 0 : 0x7f));
        } else {
            CHECK(report[0] == 3 && report[1] == 1);
        }
        read_mouse_input(fds[1], report); CHECK(report[0] == 2 && !report[1]);
        CHECK(report[4] == 0xff && report[5] == 0x7f);
        read_mouse_input(fds[1], report); CHECK(!report[0] && !report[1]);
        CHECK(io_read_full(fds[1], report, 3) == 1 && report[0] == 14 &&
              be16(report + 1) == OTG_UHID_ID_WHEEL);
        CHECK(io_read_full(fds[1], report, 3) == 1 && report[0] == 14 && be16(report + 1) == 2);
        CHECK(!df_socket_wait_timeout(fds[1], 0));
    }
    otg_bridge_close(&bridge);
    CHECK(!hid.registered);
    otg_clipboard_channel_close(&channel);
    df_close_socket(fds[0]); df_close_socket(fds[1]);
}

static unsigned copies;
static void on_text(void *ud, const char *text, size_t size)
{ (void)ud; CHECK(size == 1 && text[0] == 'x'); ++copies; }

static void multiplex(void)
{
    df_socket fds[2]; pair(fds);
    struct otg_clipboard_channel c;
    CHECK(!otg_clipboard_channel_open(&c, (intptr_t)fds[0]));
    c.shared_uhid = true;
    /* winsock2.h/rpcndr.h defines `small` as a macro, so keep another name. */
    int sndbuf = 4096;
    CHECK(!setsockopt(fds[0], SOL_SOCKET, SO_SNDBUF, (const char *)&sndbuf, sizeof(sndbuf)));
    size_t text_size = 200000;
    char *text = malloc(text_size); CHECK(text); memset(text, 'a', text_size);
    CHECK(!otg_clipboard_channel_set(&c, text, text_size));
    free(text);
    CHECK(!otg_control_channel_flush(&c));
    /* Force a partial clipboard message before a HID press and release. */
    const uint8_t press[] = {13, 0, 1, 0, 8, 0, 0, 4, 0, 0, 0, 0, 0};
    uint8_t release[sizeof(press)]; memcpy(release, press, sizeof(press)); release[7] = 0;
    CHECK(!otg_control_channel_send(&c, press, sizeof(press)));
    CHECK(!otg_control_channel_send(&c, release, sizeof(release)));
    size_t total = text_size + 14 + sizeof(press) * 2, got = 0;
    uint8_t *wire = malloc(total); CHECK(wire);
    for (unsigned i = 0; got < total && i < 2000; ++i) {
        CHECK(!otg_control_channel_flush(&c));
        if (df_socket_wait_timeout(fds[1], 1) > 0) {
            int n = (int)recv(fds[1], (char *)wire + got, (int)(total - got), 0);
            CHECK(n > 0); got += (size_t)n;
        }
    }
    CHECK(got == total && wire[0] == 9 && otg_clipboard_be32(wire + 10) == text_size);
    for (size_t i = 14; i < 14 + text_size; ++i) CHECK(wire[i] == 'a');
    CHECK(!memcmp(wire + 14 + text_size, press, sizeof(press)));
    CHECK(!memcmp(wire + 14 + text_size + sizeof(press), release, sizeof(release)));
    uint8_t messages[] = {2, 0, 1, 0, 1, 2, 1, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 'x'};
    memcpy(messages + 7, wire + 1, 8); free(wire);
    /* Fragmented output/ACK/text share one reader; LED output isn't clipboard. */
    for (size_t i = 0; i < sizeof(messages); ++i) {
        CHECK(!io_write_full(fds[1], messages + i, 1));
        CHECK(!otg_clipboard_channel_poll(&c, on_text, NULL));
    }
    CHECK(copies == 1 && !otg_clipboard_channel_busy(&c));
    CHECK(!otg_clipboard_channel_set(&c, "timeout", 7));
    CHECK(!otg_control_channel_flush(&c)); c.deadline_ms = 0;
    CHECK(otg_clipboard_channel_poll(&c, on_text, NULL) == 1);
    CHECK(c.ready && c.clipboard_disabled && !otg_clipboard_channel_busy(&c));
    CHECK(!otg_control_channel_send(&c, press, sizeof(press))); /* HID survives clipboard failure. */
    df_close_socket(fds[1]);
    CHECK(otg_clipboard_channel_poll(&c, on_text, NULL) == -1 && !c.ready);
    otg_clipboard_channel_close(&c); df_close_socket(fds[0]);
}

static void motion_clipboard_order(void)
{
    df_socket fds[2]; pair(fds);
    struct otg_clipboard_channel channel;
    CHECK(!otg_clipboard_channel_open(&channel, (intptr_t)fds[0]));
    channel.control_resume_ms = UINT64_MAX;
    uint8_t motion[] = {13, 0, AOA_HID_ID_MOUSE, 0, OTG_POINTER_REPORT_SIZE,
                        2, 0, 1, 0, 0, 0, 0, 0, 0, 0};
    CHECK(!otg_control_channel_send_latest(&channel, motion, sizeof(motion), AOA_HID_ID_MOUSE));
    CHECK(!otg_clipboard_channel_set(&channel, "x", 1));
    motion[7] = 2;
    CHECK(!otg_control_channel_send_latest(&channel, motion, sizeof(motion), AOA_HID_ID_MOUSE));
    motion[7] = 3;
    CHECK(!otg_control_channel_send_latest(&channel, motion, sizeof(motion), AOA_HID_ID_MOUSE));
    channel.control_resume_ms = 0;
    CHECK(!otg_control_channel_flush(&channel));
    CHECK(!otg_control_channel_pending(&channel));

    uint8_t report[OTG_REPORT_MAX_SIZE], clipboard[15];
    read_input(fds[1], AOA_HID_ID_MOUSE, report);
    CHECK(report[2] == 1);
    CHECK(io_read_full(fds[1], clipboard, sizeof(clipboard)) == 1);
    CHECK(clipboard[0] == 9 && otg_clipboard_be32(clipboard + 10) == 1 && clipboard[14] == 'x');
    read_input(fds[1], AOA_HID_ID_MOUSE, report);
    CHECK(report[2] == 3 && !df_socket_wait_timeout(fds[1], 0));
    otg_clipboard_channel_close(&channel);
    df_close_socket(fds[0]); df_close_socket(fds[1]);
}

static void backpressure(void)
{
    df_socket fds[2]; pair(fds);
    struct otg_clipboard_channel c;
    CHECK(!otg_clipboard_channel_open(&c, (intptr_t)fds[0]));
    int sndbuf = 1024;
    CHECK(!setsockopt(fds[0], SOL_SOCKET, SO_SNDBUF, (const char *)&sndbuf, sizeof(sndbuf)));
    uint8_t data[4096] = {13};
    unsigned i;
    for (i = 0; i < 4096; ++i)
        if (otg_control_channel_send(&c, data, sizeof(data))) break;
    CHECK(i < 4096 && !c.ready); /* Bounded failure, never drop a release silently. */
    df_close_socket(fds[0]); df_close_socket(fds[1]);
    pair(fds);
    CHECK(!otg_clipboard_channel_open(&c, (intptr_t)fds[0]));
    CHECK(!setsockopt(fds[0], SOL_SOCKET, SO_SNDBUF, (const char *)&sndbuf, sizeof(sndbuf)));
    while (!c.tx) CHECK(!otg_control_channel_send(&c, data, sizeof(data)));
    c.tx_deadline_ms = 0;
    CHECK(otg_control_channel_flush(&c) == -1 && !c.ready);
    df_close_socket(fds[0]); df_close_socket(fds[1]);
}

int main(void)
{
    CHECK(!df_socket_init());
    bridge_wire(OTG_MOUSE_ABSOLUTE);
    temporary_mouse_wire(OTG_MOUSE_ABSOLUTE_MOUSE);
    temporary_mouse_wire(OTG_MOUSE_ABSOLUTE_TOUCH);
    bridge_wire(OTG_MOUSE_RELATIVE);
    multiplex(); motion_clipboard_order(); backpressure();
    df_socket_cleanup();
    puts("PASS: UHID descriptors/reports/release, entry bursts, shared partial writes, LED/ACK/text, timeout/EOF/backpressure");
    return 0;
}
