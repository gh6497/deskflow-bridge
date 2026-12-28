/* Actual C bridge -> Windows queue/map, with no USB or Bluetooth access.
 * SPDX-License-Identifier: Apache-2.0 */
#include "ble_win_queue.h"
extern "C" {
#include "bridge.h"
}
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define CHECK(test) do { if (!(test)) { std::fprintf(stderr, "FAIL line %d: %s\n", __LINE__, #test); std::exit(1); } } while (0)
using namespace otg_ble_win_detail;

// These must never be used by an external-transport bridge.
extern "C" bool aoa_hid_init(aoa_hid *) { std::abort(); }
extern "C" bool aoa_hid_unregister_all(aoa_hid *) { std::abort(); }
extern "C" bool aoa_hid_open(aoa_hid *, const char *) { std::abort(); }
extern "C" void aoa_hid_destroy(aoa_hid *) { std::abort(); }
extern "C" bool aoa_hid_register(aoa_hid *, uint16_t, const uint8_t *, uint16_t) { std::abort(); }
extern "C" bool aoa_hid_send(aoa_hid *, uint16_t, const uint8_t *, uint16_t) { std::abort(); }
extern "C" bool aoa_hid_poll(aoa_hid *) { std::abort(); }
extern "C" bool aoa_hid_is_disconnected(const aoa_hid *) { std::abort(); }

struct Fake {
    Queue queue;
    std::vector<uint8_t> map;
    unsigned registered = 0, closed = 0;
    bool ready = false;
};
static bool register_report(void *ctx, uint16_t id, const uint8_t *desc, uint16_t size)
{
    auto& f = *static_cast<Fake *>(ctx);
    CHECK(f.registered < BLE_BRIDGE_INPUT_COUNT && id == ble_report_id(f.registered++));
    CHECK(id != 2 || (desc[1] == 0x0d && desc[3] == 1 && (desc[7] == 0x20 || desc[7] == 0x21)));
    const auto start = f.map.size();
    if (!append_descriptor(f.map, desc, size, static_cast<uint8_t>(id))) return false;
    if (id == AOA_HID_ID_MOUSE) {
        // 4.14 consumes Touch Pad X/Y as MT finger input. The Puck must get
        // its own Digitizers usage page inside a pass-through application.
        const uint8_t prefix[] = {5, 0x0c, 9, 1, 0xa1, 1, 0x85, 2, 5, 0x0d, 9, 0x21, 0xa1, 0};
        CHECK(f.map.size() >= start + sizeof(prefix));
        CHECK(!std::memcmp(f.map.data() + start, prefix, sizeof(prefix)));
    }
    if (id == OTG_HID_ID_TOUCH && !append_wheel_descriptor(f.map)) return false;
    return true;
}
static bool send(void *ctx, uint16_t id, const uint8_t *data, uint16_t size)
{
    auto& f = *static_cast<Fake *>(ctx);
    CHECK(f.ready && size == ble_report_size(id));
    Report report{id, {}, false, 1};
    std::memcpy(report.bytes.data(), data, size);
    return f.queue.push(report);
}
static bool poll(void *) { return true; }
static bool ready(void *ctx) { return static_cast<Fake *>(ctx)->ready; }
static void close(void *ctx) { ++static_cast<Fake *>(ctx)->closed; }

int main()
{
    Fake f;
    const uint16_t cornerX = static_cast<uint16_t>(1079U * 32767U / 2339U);
    otg_bridge bridge;
    const otg_hid_transport_ops ops = {register_report, send, poll, ready, close, nullptr, nullptr, false};
    CHECK(otg_bridge_open_transport(&bridge, &ops, &f, 1080, 2340, OTG_MOUSE_ABSOLUTE_TOUCH) == 0);
    otg_bridge_set_ble_pointer(&bridge);
    CHECK(f.registered == 3 && f.map[6] == 0x85 && f.map[7] == 1 && f.map.size() <= 512);
    CHECK(!otg_bridge_ready(&bridge));
    otg_bridge_enter(&bridge, 10, 20, 0);
    otg_bridge_key(&bridge, 'a', true);
    CHECK(f.queue.empty()); // unsubscribed reports never queue for replay
    otg_bridge_reset_input(&bridge);
    f.ready = true;
    otg_bridge_reset_input(&bridge);
    CHECK(f.queue.pop().bytes == (std::array<uint8_t, OTG_REPORT_MAX_SIZE>{}));
    CHECK(f.queue.pop().bytes[0] == 0);

    otg_bridge_enter(&bridge, 0, 0, 0);
    CHECK(f.queue.pop().bytes[0] == 2); // hover, not press
    CHECK(f.queue.pop().id == 1);
    otg_bridge_mouse_move(&bridge, 10, 10);
    otg_bridge_mouse_move(&bridge, 1079, 2339);
    CHECK(f.queue.size() == 1);
    otg_bridge_mouse_button(&bridge, 1, true);
    otg_bridge_key(&bridge, 'a', true);
    otg_bridge_key(&bridge, 'a', false);
    otg_bridge_mouse_wheel(&bridge, 0, 120);
    otg_bridge_leave(&bridge);
    auto move = f.queue.pop();
    CHECK(move.id == AOA_HID_ID_MOUSE && move.bytes[0] == 2 && move.bytes[1] == 0);
    CHECK(move.bytes[2] == static_cast<uint8_t>(cornerX) &&
        move.bytes[3] == static_cast<uint8_t>(cornerX >> 8) &&
        move.bytes[4] == 0xff && move.bytes[5] == 0x7f);
    auto down = f.queue.pop();
    CHECK(down.id == OTG_HID_ID_TOUCH && down.bytes[1] == 1 && down.bytes[7] == 1 &&
          down.bytes[3] == 0xff && down.bytes[4] == 0x7f && down.bytes[5] == 0xff && down.bytes[6] == 0x7f);
    auto hover = f.queue.pop();
    CHECK(hover.id == 2 && hover.bytes[0] == 2 && !hover.bytes[1]);
    CHECK(f.queue.pop().bytes[2] == 4); // a down remains before a up
    CHECK(f.queue.pop().bytes[2] == 0);
    CHECK(f.queue.pop().id == OTG_HID_ID_TOUCH); // Contact maintained during wheel input.
    const auto wheel = f.queue.pop();
    CHECK(wheel.id == OTG_HID_ID_WHEEL && wheel.bytes[3] == 1 && wheel.bytes[4] == 0);
    auto up = f.queue.pop();
    CHECK(up.id == OTG_HID_ID_TOUCH && up.bytes[1] == 0 && up.bytes[7] == 0);
    CHECK(f.queue.pop().bytes[1] == 0); // buttons released before ending range
    CHECK(f.queue.pop().bytes[0] == 0);
    CHECK(f.queue.empty());

    f.ready = false;
    otg_bridge_key(&bridge, 'b', true);
    CHECK(f.queue.empty());
    otg_bridge_reset_input(&bridge);
    f.ready = true;
    otg_bridge_reset_input(&bridge);
    CHECK(f.queue.pop().bytes == (std::array<uint8_t, OTG_REPORT_MAX_SIZE>{}));
    CHECK(f.queue.pop().bytes[0] == 0);

    const struct otg_android_pointer_features legacy = {
        OTG_ANDROID_AXIS_PER_AXIS, OTG_ANDROID_HOVER_STYLUS
    };
    otg_bridge_set_android_features(&bridge, &legacy);
    otg_bridge_enter(&bridge, 810, 660, 0);
    const auto pen = f.queue.pop();
    CHECK(pen.id == AOA_HID_ID_MOUSE && pen.bytes[0] == OTG_HID_POINTER_STYLUS_IN_RANGE);
    CHECK(f.queue.pop().id == AOA_HID_ID_KEYBOARD);
    otg_bridge_mouse_button(&bridge, 1, true);
    const auto tap = f.queue.pop();
    CHECK(tap.id == OTG_HID_ID_TOUCH && tap.bytes[1] == 1 && tap.bytes[7] == 1);
    CHECK(!std::memcmp(pen.bytes.data() + 2, tap.bytes.data() + 3, 4));
    CHECK(f.queue.pop().bytes[0] == OTG_HID_POINTER_STYLUS_IN_RANGE);
    otg_bridge_mouse_button(&bridge, 1, false);
    CHECK(f.queue.pop().bytes[1] == 0); // touch up
    CHECK(f.queue.pop().bytes[0] == 0); // reset hover at an unchanged location
    CHECK(f.queue.pop().bytes == pen.bytes);
    otg_bridge_mouse_wheel(&bridge, 0, 120);
    const auto scroll = f.queue.pop();
    CHECK(scroll.id == OTG_HID_ID_WHEEL && scroll.bytes[3] == 1 && scroll.bytes[4] == 0);
    otg_bridge_leave(&bridge);
    CHECK(f.queue.pop().bytes[0] == 0);
    CHECK(f.queue.empty());
    otg_bridge_close(&bridge);
    otg_bridge_close(&bridge);
    CHECK(f.closed == 1);
    Fake legacy_fake;
    CHECK(otg_bridge_open_transport_with_options(
        &bridge, &ops, &legacy_fake, 1080, 2340, OTG_MOUSE_ABSOLUTE_TOUCH, &legacy) == 0);
    CHECK(legacy_fake.registered == 3 && legacy_fake.map == f.map);
    otg_bridge_close(&bridge);
    std::puts("PASS: C bridge descriptors, HID encoding, ordered queued input, readiness reset and close");
    return 0;
}
