/*
 * aoa_hid.c - see aoa_hid.h.
 *
 * SPDX-License-Identifier: Apache-2.0
 */

#ifndef _WIN32
#define _POSIX_C_SOURCE 200809L
#endif

#include "aoa_hid.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <time.h>
#endif

/* AOAv2 HID control requests (source.android.com/devices/accessories/aoa2). */
#define AOA_REQUEST_REGISTER_HID        54
#define AOA_REQUEST_UNREGISTER_HID      55
#define AOA_REQUEST_SET_HID_REPORT_DESC 56
#define AOA_REQUEST_SEND_HID_EVENT      57
/* All four requests are host-to-device (direction bit clear). */
#define AOA_HID_REQUEST_TYPE ((uint8_t)LIBUSB_REQUEST_TYPE_VENDOR)

#define AOA_TIMEOUT_MS 1000
#define AOA_HID_ID_LIMIT 32
#define AOA_HID_START_ATTEMPTS 10
#define AOA_HID_SETTLE_MS 40

static void wait_for_hid_worker(unsigned ms)
{
#ifdef _WIN32
    Sleep(ms);
#else
    nanosleep(&(const struct timespec){.tv_nsec = ms * 1000000L}, NULL);
#endif
}

static bool hid_start_retryable(int error)
{
#ifdef _WIN32
    /* libusb-win32 can report an endpoint stall as a generic I/O error. */
    if (error == LIBUSB_ERROR_IO) return true;
#endif
    return error == LIBUSB_ERROR_PIPE;
}

#define LOG_ERR(...)  fprintf(stderr, "ERROR: " __VA_ARGS__)
#define LOG_WARN(...) fprintf(stderr, "WARN:  " __VA_ARGS__)
#define LOG_INFO(...) fprintf(stderr, "INFO:  " __VA_ARGS__)
#define LOG_DBG(...)  fprintf(stderr, "DEBUG: " __VA_ARGS__)

bool aoa_hid_init(struct aoa_hid *a)
{
    memset(a, 0, sizeof(*a));
    int r = libusb_init(&a->ctx);
    if (r < 0) {
        LOG_ERR("libusb_init: %s\n", libusb_strerror(r));
        return false;
    }
    return true;
}

void aoa_hid_destroy(struct aoa_hid *a)
{
    aoa_hid_close(a);
    if (a->ctx) {
        libusb_exit(a->ctx);
        a->ctx = NULL;
    }
}

/*
 * Read an ASCII USB string descriptor (mirrors scrcpy's read_string()).
 */
static char *read_string(libusb_device_handle *handle, uint8_t index)
{
    unsigned char buf[128];
    int r = libusb_get_string_descriptor_ascii(handle, index, buf,
                                               (int)sizeof(buf));
    if (r < 0) {
        return NULL;
    }
    char *s = malloc((size_t)r + 1);
    if (!s) {
        return NULL;
    }
    memcpy(s, buf, (size_t)r);
    s[r] = '\0';
    return s;
}

/*
 * One eligible USB device (has a readable serial number).
 */
struct usb_candidate {
    libusb_device *device;
    char *serial;
    uint16_t vid;
    uint16_t pid;
};

bool aoa_hid_open(struct aoa_hid *a, const char *serial)
{
    libusb_device **list = NULL;
    ssize_t count = libusb_get_device_list(a->ctx, &list);
    if (count < 0) {
        LOG_ERR("libusb_get_device_list: %s\n", libusb_strerror((int)count));
        return false;
    }

    struct usb_candidate *cands = calloc((size_t)count, sizeof(*cands));
    size_t ncand = 0;
    if (!cands) {
        libusb_free_device_list(list, 1);
        return false;
    }

    for (ssize_t i = 0; i < count; ++i) {
        libusb_device *dev = list[i];
        struct libusb_device_descriptor desc;
        if (libusb_get_device_descriptor(dev, &desc) < 0 || !desc.iSerialNumber) {
            continue; /* skip devices without a serial number */
        }

        libusb_device_handle *h = NULL;
        if (libusb_open(dev, &h) < 0) {
            continue; /* expected: some devices are not openable */
        }

        char *s = read_string(h, desc.iSerialNumber);
        libusb_close(h);

        if (!s) {
            continue;
        }

        cands[ncand].device = libusb_ref_device(dev);
        cands[ncand].serial = s;
        cands[ncand].vid = desc.idVendor;
        cands[ncand].pid = desc.idProduct;
        ++ncand;
    }

    /* Log every candidate so the user can pick a serial with -s. */
    for (size_t i = 0; i < ncand; ++i) {
        LOG_INFO("USB device: serial=%s  vid=0x%04x  pid=0x%04x\n",
                 cands[i].serial, (unsigned)cands[i].vid,
                 (unsigned)cands[i].pid);
    }

    struct usb_candidate *chosen = NULL;
    if (serial) {
        for (size_t i = 0; i < ncand; ++i) {
            if (strcmp(serial, cands[i].serial) == 0) {
                chosen = &cands[i];
                break;
            }
        }
        if (!chosen) {
            LOG_ERR("no USB device with serial \"%s\"\n", serial);
        }
    } else if (ncand == 1) {
        chosen = &cands[0];
    } else if (ncand == 0) {
        LOG_ERR("could not find any Android USB device\n");
    } else {
        LOG_ERR("multiple USB devices found, select one with -s/--serial "
                "(see the list above)\n");
    }

    bool ok = false;
    if (chosen) {
        int r = libusb_open(chosen->device, &a->handle);
        if (r < 0) {
            LOG_ERR("open device '%s': %s\n", chosen->serial,
                    libusb_strerror(r));
        } else {
            a->device = libusb_ref_device(chosen->device);
            LOG_INFO("opened device serial=%s\n", chosen->serial);
            ok = true;
        }
    }

    for (size_t i = 0; i < ncand; ++i) {
        libusb_unref_device(cands[i].device);
        free(cands[i].serial);
    }
    free(cands);
    libusb_free_device_list(list, 1);
    return ok;
}

void aoa_hid_close(struct aoa_hid *a)
{
    if (a->handle) {
        (void)aoa_hid_unregister_all(a);
        libusb_close(a->handle);
        a->handle = NULL;
    }
    a->registered = a->starting = 0;
    a->settle_input = false;
    if (a->device) {
        libusb_unref_device(a->device);
        a->device = NULL;
    }
}

/*
 * Mirrors scrcpy's sc_aoa_register_hid().
 */
static bool register_hid(struct aoa_hid *a, uint16_t id, uint16_t report_size)
{
    uint8_t bmRequestType = AOA_HID_REQUEST_TYPE;
    int r = libusb_control_transfer(a->handle, bmRequestType,
                                    AOA_REQUEST_REGISTER_HID,
                                    id,        /* wValue: accessory HID id */
                                    report_size, /* wIndex: report desc size */
                                    NULL, 0, AOA_TIMEOUT_MS);
    if (r < 0) {
        LOG_ERR("REGISTER_HID(%u): %s\n", id, libusb_strerror(r));
        return false;
    }
    return true;
}

/*
 * Mirrors scrcpy's sc_aoa_set_hid_report_desc().
 */
static bool set_hid_report_desc(struct aoa_hid *a, uint16_t id,
                                const uint8_t *desc, uint16_t desc_size)
{
    uint8_t bmRequestType = AOA_HID_REQUEST_TYPE;
    /* libusb handles multi-packet splitting internally. */
    int r = libusb_control_transfer(
        a->handle, bmRequestType, AOA_REQUEST_SET_HID_REPORT_DESC,
        id, 0, (unsigned char *)desc, desc_size, AOA_TIMEOUT_MS);
    if (r < 0) {
        LOG_ERR("SET_HID_REPORT_DESC(%u): %s\n", id, libusb_strerror(r));
        return false;
    }
    return true;
}

static bool unregister_hid(struct aoa_hid *a, uint16_t id)
{
    int r = libusb_control_transfer(a->handle, AOA_HID_REQUEST_TYPE,
        AOA_REQUEST_UNREGISTER_HID, id, 0, NULL, 0, AOA_TIMEOUT_MS);
    /* The Android worker can be between the pending and active HID lists. */
    if (hid_start_retryable(r) && (a->starting & (UINT32_C(1) << id))) {
        wait_for_hid_worker(4);
        r = libusb_control_transfer(a->handle, AOA_HID_REQUEST_TYPE,
            AOA_REQUEST_UNREGISTER_HID, id, 0, NULL, 0, AOA_TIMEOUT_MS);
    }
    if (r < 0 && r != LIBUSB_ERROR_NO_DEVICE && r != LIBUSB_ERROR_NOT_FOUND) {
        LOG_WARN("UNREGISTER_HID(%u): %s\n", id, libusb_strerror(r));
        return false;
    }
    a->registered &= ~(UINT32_C(1) << id);
    a->starting &= ~(UINT32_C(1) << id);
    return true;
}

bool aoa_hid_unregister_all(struct aoa_hid *a)
{
    a->settle_input = false;
    bool ok = true;
    for (uint16_t id = 1; id < AOA_HID_ID_LIMIT; ++id) {
        if ((a->registered & (UINT32_C(1) << id)) && !unregister_hid(a, id)) ok = false;
    }
    return ok;
}

bool aoa_hid_register(struct aoa_hid *a, uint16_t id,
                      const uint8_t *report_desc, uint16_t report_desc_size)
{
    if (!id || id >= AOA_HID_ID_LIMIT || !register_hid(a, id, report_desc_size)) return false;
    const uint32_t bit = UINT32_C(1) << id;
    a->registered |= bit;
    if (!set_hid_report_desc(a, id, report_desc, report_desc_size)) {
        (void)unregister_hid(a, id);
        return false;
    }
    a->starting |= bit;
    return true;
}

bool aoa_hid_send(struct aoa_hid *a, uint16_t id,
                  const uint8_t *data, uint16_t size)
{
    if (a->disconnected || !a->handle || id >= AOA_HID_ID_LIMIT ||
        !(a->registered & (UINT32_C(1) << id))) {
        return false;
    }
    const uint32_t bit = UINT32_C(1) << id;
    if (a->settle_input) {
        /* USB can acknowledge input before Android opens the new input nodes. */
        a->settle_input = false;
        wait_for_hid_worker(AOA_HID_SETTLE_MS);
    }
    int r;
    for (unsigned attempt = 1;; ++attempt) {
        r = libusb_control_transfer(a->handle, AOA_HID_REQUEST_TYPE,
            AOA_REQUEST_SEND_HID_EVENT, id, 0, (unsigned char *)data, size, AOA_TIMEOUT_MS);
        if (!hid_start_retryable(r) || !(a->starting & bit) || attempt == AOA_HID_START_ATTEMPTS) break;
        wait_for_hid_worker(4);
    }
    a->starting &= ~bit;
    if (r < 0) {
        LOG_ERR("SEND_HID_EVENT(%u): %s\n", id, libusb_strerror(r));
        if (r == LIBUSB_ERROR_NO_DEVICE || r == LIBUSB_ERROR_NOT_FOUND) {
            a->disconnected = true;
            LOG_INFO("USB device disconnected\n");
        }
        return false;
    }
    return true;
}

bool aoa_hid_is_disconnected(const struct aoa_hid *a)
{
    return a->disconnected;
}

bool aoa_hid_poll(struct aoa_hid *a)
{
    if (a->disconnected) {
        return false;
    }
    if (!a->device || !a->ctx) {
        return true; /* nothing to check */
    }

    libusb_device **list = NULL;
    ssize_t count = libusb_get_device_list(a->ctx, &list);
    if (count < 0) {
        /* could not enumerate; assume still connected rather than
         * tearing down a working session on a transient error. */
        return true;
    }

    bool found = false;
    for (ssize_t i = 0; i < count; ++i) {
        if (list[i] == a->device) {
            found = true;
            break;
        }
    }
    libusb_free_device_list(list, 1);

    if (!found) {
        a->disconnected = true;
        LOG_INFO("USB device disconnected\n");
        return false;
    }
    return true;
}
