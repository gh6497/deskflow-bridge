/* Direct Linux UHID transport for an Android shell/root process.
 * The report descriptors and reports are supplied by bridge.c, so this file
 * only implements the uhid_event wire format and device lifetime.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef _GNU_SOURCE
#define _GNU_SOURCE
#endif

#include "uhid_local.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __ANDROID__
#include <android/log.h>
#define UHID_LOG(...) __android_log_print(ANDROID_LOG_INFO, "DeskflowUHID", __VA_ARGS__)
#define UHID_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "DeskflowUHID", __VA_ARGS__)
#else
#define UHID_LOG(...) ((void)0)
#define UHID_LOGE(...) ((void)0)
#endif

#define UHID_START 2
#define UHID_OPEN 4
#define UHID_CREATE2 11
#define UHID_INPUT2 12
#define UHID_TEARDOWN_SETTLE_MS 100

#define UHID_NAME_SIZE 128
#define UHID_PHYS_SIZE 64
#define UHID_UNIQ_SIZE 64
#define UHID_CREATE2_HEADER_SIZE \
    (UHID_NAME_SIZE + UHID_PHYS_SIZE + UHID_UNIQ_SIZE + 2 + 2 + 4 + 4 + 4 + 4)
#define UHID_MAX_DESCRIPTOR_SIZE 4096
#define UHID_CREATE2_PACKET_SIZE (4 + UHID_CREATE2_HEADER_SIZE + UHID_MAX_DESCRIPTOR_SIZE)
#define UHID_INPUT2_PACKET_SIZE (4 + 2 + UHID_MAX_DESCRIPTOR_SIZE)

#define UHID_OFFSET_PHYS (4 + UHID_NAME_SIZE)
#define UHID_OFFSET_UNIQ (UHID_OFFSET_PHYS + UHID_PHYS_SIZE)
#define UHID_OFFSET_RD_SIZE (UHID_OFFSET_UNIQ + UHID_UNIQ_SIZE)
#define UHID_OFFSET_BUS (UHID_OFFSET_RD_SIZE + 2)
#define UHID_OFFSET_DESCRIPTOR (4 + UHID_CREATE2_HEADER_SIZE)
#define UHID_BUS_USB 3

#define UHID_VENDOR 0x1209

static void put_le16(uint8_t *dst, uint16_t value)
{
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
}

static void put_le32(uint8_t *dst, uint32_t value)
{
    dst[0] = (uint8_t)value;
    dst[1] = (uint8_t)(value >> 8);
    dst[2] = (uint8_t)(value >> 16);
    dst[3] = (uint8_t)(value >> 24);
}

static void put_fixed_string(uint8_t *packet, size_t offset, size_t size,
                             const char *value)
{
    if (!value) return;
    size_t length = strlen(value);
    if (length >= size) length = size - 1;
    memcpy(packet + offset, value, length);
}

static int write_all(int fd, const void *data, size_t size)
{
    const uint8_t *bytes = data;
    size_t written = 0;
    while (written < size) {
        ssize_t result = write(fd, bytes + written, size - written);
        if (result > 0) {
            written += (size_t)result;
            continue;
        }
        if (result < 0 && errno == EINTR) continue;
        return -1;
    }
    return 0;
}

static uint64_t monotonic_ms(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000U + (uint64_t)ts.tv_nsec / 1000000U;
}

static void wait_for_kernel_ready(int fd)
{
    struct pollfd descriptor = { .fd = fd, .events = POLLIN };
    uint8_t event[UHID_CREATE2_PACKET_SIZE];
    const uint64_t deadline = monotonic_ms() + 300;
    bool saw_start = false;
    (void)saw_start;
    for (;;) {
        const uint64_t now = monotonic_ms();
        if (now >= deadline) {
            UHID_LOG("ready timeout fd=%d start=%s, continuing", fd,
                     saw_start ? "yes" : "no");
            return;
        }
        descriptor.revents = 0;
        const int timeout = (int)(deadline - now);
        const int result = poll(&descriptor, 1, timeout);
        if (result <= 0 || !(descriptor.revents & POLLIN)) {
            UHID_LOG("ready poll ended fd=%d result=%d revents=0x%x start=%s", fd,
                     result, descriptor.revents, saw_start ? "yes" : "no");
            return;
        }
        const ssize_t consumed = read(fd, event, sizeof(event));
        if (consumed < 4) {
            UHID_LOGE("ready read fd=%d bytes=%zd errno=%d", fd, consumed, errno);
            return;
        }
        const unsigned type = event[0] | ((unsigned)event[1] << 8) |
                              ((unsigned)event[2] << 16) | ((unsigned)event[3] << 24);
        UHID_LOG("ready event fd=%d type=%u bytes=%zd", fd, type, consumed);
        if (type == UHID_START) saw_start = true;
        if (type == UHID_OPEN) return;
    }
}

static bool create_device(struct otg_android_uhid *hid, uint16_t id,
                          const char *name, const char *uniq,
                          uint16_t product, const uint8_t *descriptor,
                          uint16_t descriptor_size)
{
    if (!hid || id == 0 || id > OTG_HID_ID_WHEEL ||
        hid->registered & (1U << id) || !descriptor || !descriptor_size ||
        descriptor_size > UHID_MAX_DESCRIPTOR_SIZE) return false;

    const int fd = open(hid->device_path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        UHID_LOGE("open for id=%u failed errno=%d", id, errno);
        return false;
    }

    uint8_t packet[UHID_CREATE2_PACKET_SIZE] = {0};
    put_le32(packet, UHID_CREATE2);
    put_fixed_string(packet, 4, UHID_NAME_SIZE, name);
    put_fixed_string(packet, UHID_OFFSET_UNIQ, UHID_UNIQ_SIZE, uniq);
    put_le16(packet + UHID_OFFSET_RD_SIZE, descriptor_size);
    put_le16(packet + UHID_OFFSET_BUS, UHID_BUS_USB);
    put_le32(packet + UHID_OFFSET_BUS + 2, UHID_VENDOR);
    put_le32(packet + UHID_OFFSET_BUS + 6, product);
    memcpy(packet + UHID_OFFSET_DESCRIPTOR, descriptor, descriptor_size);
    UHID_LOG("create id=%u name=%s desc=%u fd=%d", id, name, descriptor_size, fd);
    if (write_all(fd, packet, sizeof(packet)) != 0) {
        UHID_LOGE("create write failed id=%u errno=%d", id, errno);
        close(fd);
        return false;
    }
    wait_for_kernel_ready(fd);
    hid->fds[id] = fd;
    hid->registered |= 1U << id;
    return true;
}

static bool destroy_device(struct otg_android_uhid *hid, uint16_t id)
{
    if (!hid || id > OTG_HID_ID_WHEEL || !(hid->registered & (1U << id))) return true;
    const int fd = hid->fds[id];
    hid->registered &= ~(1U << id);
    hid->fds[id] = -1;
    /* Closing /dev/uhid automatically unregisters the device.  Sending an
     * explicit UHID_DESTROY first can leave Android's input device alive while
     * the next CREATE2 is already being processed, which briefly exposes two
     * pointers after a bridge restart. */
    return close(fd) == 0;
}

static void settle_after_destroy(bool destroyed)
{
    if (destroyed) usleep(UHID_TEARDOWN_SETTLE_MS * 1000U);
}

static bool send_input(struct otg_android_uhid *hid, uint16_t id,
                       const uint8_t *data, uint16_t size)
{
    if (!hid || id > OTG_HID_ID_WHEEL || !(hid->registered & (1U << id)) || !data || !size ||
        size > UHID_MAX_DESCRIPTOR_SIZE) return false;
    const int fd = hid->fds[id];
    uint8_t packet[UHID_INPUT2_PACKET_SIZE] = {0};
    put_le32(packet, UHID_INPUT2);
    put_le16(packet + 4, size);
    memcpy(packet + 6, data, size);
    const bool ok = write_all(fd, packet, sizeof(packet)) == 0;
    if (!ok) UHID_LOGE("input write failed id=%u errno=%d", id, errno);
    return ok;
}

static bool deferred_mouse(const struct otg_android_uhid *hid)
{
    return hid->mouse_mode == OTG_MOUSE_ABSOLUTE_MOUSE ||
           hid->mouse_mode == OTG_MOUSE_ABSOLUTE_TOUCH;
}

static const uint8_t WAKE_REPORT_DESC[] = {
    0x05, 0x01, 0x09, 0x80, 0xA1, 0x01, 0x15, 0x00,
    0x25, 0x01, 0x09, 0x83, 0x75, 0x01, 0x95, 0x01,
    0x81, 0x02, 0x75, 0x07, 0x95, 0x01, 0x81, 0x03, 0xC0,
};

static const uint8_t WHEEL_REPORT_DESC[] = {
    0x05, 0x01, 0x09, 0x02, 0xA1, 0x01, 0x09, 0x01, 0xA1, 0x00,
    0x05, 0x09, 0x19, 0x01, 0x29, 0x07, 0x15, 0x00, 0x25, 0x01,
    0x95, 0x07, 0x75, 0x01, 0x81, 0x02, 0x95, 0x01, 0x75, 0x01,
    0x81, 0x01, 0x05, 0x01, 0x09, 0x30, 0x09, 0x31, 0x09, 0x38,
    0x15, 0x81, 0x25, 0x7F, 0x75, 0x08, 0x95, 0x03, 0x81, 0x06,
    0x05, 0x0C, 0x0A, 0x38, 0x02, 0x15, 0x81, 0x25, 0x7F,
    0x75, 0x08, 0x95, 0x01, 0x81, 0x06, 0xC0, 0xC0,
};

static bool register_report(void *ctx, uint16_t id, const uint8_t *descriptor,
                            uint16_t descriptor_size)
{
    struct otg_android_uhid *hid = ctx;
    if (id == AOA_HID_ID_MOUSE && deferred_mouse(hid)) {
        if (!descriptor || descriptor_size > sizeof(hid->deferred_mouse_desc)) return false;
        memcpy(hid->deferred_mouse_desc, descriptor, descriptor_size);
        hid->deferred_mouse_size = descriptor_size;
    } else {
        if (!create_device(hid, id, id == AOA_HID_ID_KEYBOARD ?
                "Deskflow keyboard" : id == OTG_HID_ID_TOUCH ?
                "Deskflow touchscreen" : "Deskflow pointer",
                id == AOA_HID_ID_KEYBOARD ? "deskflow-kbd" :
                id == OTG_HID_ID_TOUCH ? "deskflow-touch" : "deskflow-pointer",
                id, descriptor, descriptor_size)) return false;
    }
    if (id == AOA_HID_ID_MOUSE &&
        !(hid->registered & (1U << OTG_ANDROID_UHID_ID_WAKE))) {
        return create_device(hid, OTG_ANDROID_UHID_ID_WAKE, "Deskflow wake",
                             "deskflow-wake", 4, WAKE_REPORT_DESC,
                             sizeof(WAKE_REPORT_DESC));
    }
    return true;
}

static bool send_report(void *ctx, uint16_t id, const uint8_t *data, uint16_t size)
{
    struct otg_android_uhid *hid = ctx;
    if (hid->wheel_mouse && id == AOA_HID_ID_MOUSE && hid->mouse_mode != OTG_MOUSE_RELATIVE &&
        size == OTG_POINTER_REPORT_SIZE &&
        (data[OTG_POINTER_WHEEL_OFFSET] || data[OTG_POINTER_PAN_OFFSET])) {
        if (!(hid->registered & (1U << OTG_HID_ID_WHEEL)) &&
            !create_device(hid, OTG_HID_ID_WHEEL, "Deskflow wheel", "deskflow-wheel",
                           5, WHEEL_REPORT_DESC, sizeof(WHEEL_REPORT_DESC))) return false;
        uint8_t pointer[OTG_POINTER_REPORT_SIZE];
        memcpy(pointer, data, sizeof(pointer));
        pointer[OTG_POINTER_WHEEL_OFFSET] = 0;
        pointer[OTG_POINTER_PAN_OFFSET] = 0;
        if (!send_report(hid, id, pointer, sizeof(pointer))) return false;
        const uint8_t wheel[OTG_WHEEL_REPORT_SIZE] = {
            0, 0, 0, data[OTG_POINTER_WHEEL_OFFSET], data[OTG_POINTER_PAN_OFFSET],
        };
        return send_input(hid, OTG_HID_ID_WHEEL, wheel, sizeof(wheel));
    }
    if (id == AOA_HID_ID_MOUSE && deferred_mouse(hid) &&
        !(hid->registered & (1U << id))) {
        if (!size || !(data[0] & 0x02)) return true;
        if (!create_device(hid, id, "Deskflow pointer", "deskflow-pointer", id,
                           hid->deferred_mouse_desc, hid->deferred_mouse_size)) return false;
    }
    return send_input(hid, id, data, size);
}

static bool poll_transport(void *ctx)
{
    const struct otg_android_uhid *hid = ctx;
    return hid && hid->registered != 0;
}

static bool ready(void *ctx)
{
    const struct otg_android_uhid *hid = ctx;
    if (!hid) return false;
    const uint32_t required = (1U << AOA_HID_ID_KEYBOARD) |
        (1U << OTG_ANDROID_UHID_ID_WAKE);
    if (hid->mouse_mode == OTG_MOUSE_ABSOLUTE_TOUCH)
        return (hid->registered & required) == required &&
               hid->deferred_mouse_size != 0 &&
               (hid->registered & (1U << OTG_HID_ID_TOUCH));
    if (!deferred_mouse(hid))
        return (hid->registered & (required | (1U << AOA_HID_ID_MOUSE))) ==
               (required | (1U << AOA_HID_ID_MOUSE));
    return (hid->registered & required) == required && hid->deferred_mouse_size != 0;
}

static void close_transport(void *ctx)
{
    struct otg_android_uhid *hid = ctx;
    if (!hid) return;
    const bool had_devices = hid->registered != 0;
    if (had_devices) {
        const uint8_t released_keyboard[OTG_KEYBOARD_REPORT_SIZE] = {0};
        const uint8_t released_wake = 0;
        (void)send_input(hid, AOA_HID_ID_KEYBOARD, released_keyboard,
                         sizeof(released_keyboard));
        (void)send_input(hid, OTG_ANDROID_UHID_ID_WAKE, &released_wake,
                         sizeof(released_wake));
        for (uint16_t id = 1; id <= OTG_HID_ID_WHEEL; ++id)
            (void)destroy_device(hid, id);
    }
    for (uint16_t id = 1; id <= OTG_HID_ID_WHEEL; ++id) {
        if (hid->fds[id] >= 0) close(hid->fds[id]);
        hid->fds[id] = -1;
    }
    hid->registered = 0;
    settle_after_destroy(had_devices);
}

static const char *identity(void *ctx)
{
    (void)ctx;
    return NULL;
}

static bool end_pointer(void *ctx)
{
    struct otg_android_uhid *hid = ctx;
    if (!hid || !deferred_mouse(hid)) return true;
    const bool had_pointer = (hid->registered & (1U << OTG_HID_ID_WHEEL)) != 0 ||
        (hid->registered & (1U << AOA_HID_ID_MOUSE)) != 0;
    bool ok = true;
    if (hid->registered & (1U << OTG_HID_ID_WHEEL))
        ok = destroy_device(hid, OTG_HID_ID_WHEEL) && ok;
    if (hid->registered & (1U << AOA_HID_ID_MOUSE))
        ok = destroy_device(hid, AOA_HID_ID_MOUSE) && ok;
    settle_after_destroy(had_pointer);
    return ok;
}

static const struct otg_hid_transport_ops OPS = {
    .register_report = register_report,
    .send = send_report,
    .poll = poll_transport,
    .ready = ready,
    .close = close_transport,
    .identity = identity,
    .end_pointer = end_pointer,
    .wide_relative = true,
};

bool otg_android_uhid_open(struct otg_android_uhid *hid,
                           enum otg_mouse_mode mouse_mode,
                           const char *path)
{
    if (!hid) return false;
    memset(hid, 0, sizeof(*hid));
    for (unsigned id = 0; id <= OTG_HID_ID_WHEEL; ++id) hid->fds[id] = -1;
    const char *device_path = path && *path ? path : "/dev/uhid";
    if (snprintf(hid->device_path, sizeof(hid->device_path), "%s", device_path) < 0 ||
        strlen(device_path) >= sizeof(hid->device_path)) return false;
    const int probe = open(hid->device_path, O_RDWR | O_CLOEXEC);
    if (probe < 0) {
        UHID_LOGE("open %s failed errno=%d", hid->device_path, errno);
        fprintf(stderr, "ERROR: cannot open Android UHID device %s: %s\n",
                hid->device_path, strerror(errno));
        return false;
    }
    UHID_LOG("UHID path %s is accessible fd=%d", hid->device_path, probe);
    close(probe);
    hid->mouse_mode = mouse_mode;
    hid->wheel_mouse = true;
    return true;
}

void otg_android_uhid_set_wheel_enabled(struct otg_android_uhid *hid, bool enabled)
{
    if (hid) hid->wheel_mouse = enabled;
}

void otg_android_uhid_close(struct otg_android_uhid *hid)
{
    close_transport(hid);
}

bool otg_android_uhid_wake(struct otg_android_uhid *hid)
{
    const uint8_t pressed = 1;
    const uint8_t released = 0;
    return send_input(hid, OTG_ANDROID_UHID_ID_WAKE, &pressed, 1) &&
           send_input(hid, OTG_ANDROID_UHID_ID_WAKE, &released, 1);
}

double otg_android_uhid_cursor_scale(const struct otg_android_uhid *hid)
{
    (void)hid;
    FILE *input = popen("dumpsys input", "r");
    if (!input) return 1.0;
    char line[512];
    bool pointer_device = false;
    double scale = 1.0;
    while (fgets(line, sizeof(line), input)) {
        if (!strncmp(line, "  Device ", 9) || !strncmp(line, "Device ", 7))
            pointer_device = strstr(line, ": Deskflow UHID pointer") != NULL;
        if (!pointer_device) continue;
        const char *field = strstr(line, "XScale:");
        if (field) {
            char *end = NULL;
            const double parsed = strtod(field + 7, &end);
            if (end != field + 7 && parsed > 0.0) {
                scale = parsed;
                break;
            }
        }
    }
    (void)pclose(input);
    return scale;
}

const struct otg_hid_transport_ops *otg_android_uhid_ops(void)
{
    return &OPS;
}
