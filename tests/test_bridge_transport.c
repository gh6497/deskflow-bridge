/* USB wire regression using an in-memory AOA device; no libusb calls.
 * SPDX-License-Identifier: Apache-2.0 */
#include "ble_reports.h"
#include "bridge.h"
#include "keymap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);exit(1);}} while(0)
static uint16_t last_id,last_size;
static uint8_t report[OTG_REPORT_MAX_SIZE];
static uint8_t mouse_report[AOA_ABSOLUTE_MOUSE_REPORT_SIZE];
static uint8_t touch_report[8];
static uint8_t mouse_descriptor[256];
static uint16_t mouse_descriptor_size;
static int registrations,reports,closes;
static unsigned unregistrations;
static uint16_t fail_registration;
static uint8_t keyboard_reports[256][8];
static unsigned keyboard_count;
static int fail_keyboard_report = -1;
static void check_hid_descriptor(const uint8_t *desc, size_t size, unsigned in_bits[16], unsigned out_bits[16]);
bool aoa_hid_init(struct aoa_hid *a){memset(a,0,sizeof(*a));return true;}
bool aoa_hid_open(struct aoa_hid *a,const char *serial){(void)a;CHECK(!strcmp(serial,"mock"));return true;}
void aoa_hid_destroy(struct aoa_hid *a)
{
    if (a->registered) aoa_hid_unregister_all(a);
    ++closes;
}
bool aoa_hid_register(struct aoa_hid *a,uint16_t id,const uint8_t *desc,uint16_t size)
{
    CHECK(id == AOA_HID_ID_KEYBOARD || id == AOA_HID_ID_MOUSE || id == OTG_HID_ID_TOUCH);
    CHECK(!(a->registered & (1U << id)));
    CHECK(size > 6 && desc[0] == 5);
    check_hid_descriptor(desc, size, NULL, NULL);
    if (id == AOA_HID_ID_MOUSE) {
        CHECK(size <= sizeof(mouse_descriptor));
        memcpy(mouse_descriptor, desc, size);
        mouse_descriptor_size = size;
    }
    if (id == fail_registration) return false;
    a->registered |= 1U << id;
    ++registrations;
    return true;
}
bool aoa_hid_unregister_all(struct aoa_hid *a)
{
    a->registered = 0;
    ++unregistrations;
    return true;
}
bool aoa_hid_send(struct aoa_hid *a,uint16_t id,const uint8_t *data,uint16_t size)
{
    CHECK(a->registered & (1U << id)); CHECK(size<=sizeof(report));last_id=id;last_size=size;
    memcpy(report,data,size);
    reports++;
    if (id == AOA_HID_ID_KEYBOARD) {
        CHECK(size == 8 && keyboard_count < 256);
        memcpy(keyboard_reports[keyboard_count++], data, size);
        if ((int)keyboard_count == fail_keyboard_report) return false;
    } else if (id == AOA_HID_ID_MOUSE) {
        memcpy(mouse_report, data, size);
    } else if (id == OTG_HID_ID_TOUCH) {
        CHECK(size == sizeof(touch_report));
        memcpy(touch_report, data, size);
    }
    return true;
}
bool aoa_hid_poll(struct aoa_hid *a){return !a->disconnected;}
bool aoa_hid_is_disconnected(const struct aoa_hid *a){return a->disconnected;}

static void test_usb_absolute_mouse_lifecycle(enum otg_mouse_mode mode)
{
    struct otg_bridge b;
    const bool touch = mode == OTG_MOUSE_ABSOLUTE_TOUCH;
    const unsigned devices = (1U << AOA_HID_ID_KEYBOARD) | (1U << AOA_HID_ID_MOUSE) |
                             (touch ? 1U << OTG_HID_ID_TOUCH : 0);
    const unsigned previous_unregistrations = unregistrations;
    registrations = 0;
    keyboard_count = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, mode));
    CHECK(b.aoa.registered == devices && otg_bridge_ready(&b));
    CHECK(mouse_descriptor_size > 7 && mouse_descriptor[0] == 5 &&
          mouse_descriptor[1] == 0x0d && mouse_descriptor[2] == 9 &&
          mouse_descriptor[3] == 1 &&
          mouse_descriptor[7] == 0x21);
    for (int entry = 0; entry < 3; ++entry) {
        int before = reports;
        otg_bridge_key(&b, 'b', true);
        otg_bridge_mouse_button(&b, 1, true);
        otg_bridge_mouse_move(&b, 40, 50);
        CHECK(reports == before);

        otg_bridge_enter(&b, 20, 30, DF_MOD_SHIFT);
        CHECK(b.active && mouse_report[0] == 2 && mouse_report[1] == 0);
        CHECK(last_id == AOA_HID_ID_KEYBOARD && report[0] == HID_MOD_LSHIFT && !report[2]);
        otg_bridge_mouse_button(&b, 1, true);
        otg_bridge_mouse_move(&b, 1079, 2339);
        if (touch) {
            CHECK(b.touch_down && touch_report[1] == 1 && touch_report[7] == 1);
        } else {
            CHECK(mouse_report[0] == 3 && mouse_report[1] == 1);
        }
        otg_bridge_key(&b, 'a', true);
        otg_bridge_leave(&b);
        CHECK(!b.active && !b.touch_down && !mouse_report[0] && !mouse_report[1]);
        if (touch) CHECK(!touch_report[1] && !touch_report[7]);
        CHECK(b.aoa.registered == devices && unregistrations == previous_unregistrations);
        CHECK(registrations == (touch ? 3 : 2) && otg_bridge_ready(&b));
    }
    otg_bridge_close(&b);
    CHECK(!b.aoa.registered && unregistrations == previous_unregistrations + 1);
}

static void test_usb_partial_registration(void)
{
    struct otg_bridge b;
    const unsigned before = unregistrations;
    fail_registration = OTG_HID_ID_TOUCH;
    CHECK(otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_ABSOLUTE_TOUCH) != 0);
    CHECK(!b.aoa.registered && !otg_bridge_ready(&b) && unregistrations == before + 1);
    fail_registration = 0;
}

static void test_relative_edge_anchor(void)
{
    struct otg_bridge b;
    reports = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_RELATIVE));
    otg_bridge_enter(&b, 540, 1170, 0);

    unsigned before = (unsigned)reports;
    otg_bridge_mouse_move(&b, 1079, 1170);
    CHECK(b.relative_edge_flags & OTG_RELATIVE_EDGE_MAX_X);
    CHECK((unsigned)reports > before);

    before = (unsigned)reports;
    otg_bridge_mouse_move(&b, 1079, 1170);
    CHECK((unsigned)reports == before);

    otg_bridge_mouse_move(&b, 1078, 1170);
    CHECK(!(b.relative_edge_flags & OTG_RELATIVE_EDGE_MAX_X));
    before = (unsigned)reports;
    otg_bridge_mouse_move(&b, 1079, 1170);
    CHECK(b.relative_edge_flags & OTG_RELATIVE_EDGE_MAX_X);
    CHECK((unsigned)reports > before);

    otg_bridge_mouse_move(&b, 0, 1170);
    CHECK(b.relative_edge_flags & OTG_RELATIVE_EDGE_MIN_X);
    CHECK(!(b.relative_edge_flags & OTG_RELATIVE_EDGE_MAX_X));
    before = (unsigned)reports;
    otg_bridge_mouse_move(&b, 0, 1170);
    CHECK((unsigned)reports == before);

    otg_bridge_mouse_move(&b, 0, 1);
    CHECK(!(b.relative_edge_flags & OTG_RELATIVE_EDGE_MIN_Y));
    otg_bridge_mouse_move(&b, 0, 0);
    CHECK(b.relative_edge_flags & OTG_RELATIVE_EDGE_MIN_Y);
    before = (unsigned)reports;
    otg_bridge_mouse_move(&b, 0, 0);
    CHECK((unsigned)reports == before);

    otg_bridge_mouse_move(&b, 0, 2338);
    CHECK(!(b.relative_edge_flags & OTG_RELATIVE_EDGE_MIN_Y));
    otg_bridge_mouse_move(&b, 0, 2339);
    CHECK(b.relative_edge_flags & OTG_RELATIVE_EDGE_MAX_Y);

    before = (unsigned)reports;
    otg_bridge_mouse_rel_move(&b, -1, 0);
    CHECK(b.relative_edge_flags & OTG_RELATIVE_EDGE_MAX_Y);
    CHECK((unsigned)reports == before + 1);

    otg_bridge_leave(&b);
    CHECK(b.relative_edge_flags == 0);
    otg_bridge_close(&b);
}

static bool report_has_key(const uint8_t *data, uint8_t key)
{
    for (unsigned i = 2; i < AOA_KEYBOARD_REPORT_SIZE; ++i) if (data[i] == key) return true;
    return false;
}

static void test_keypad(void)
{
    /* Deskflow KeyIDs for each physical key with Num Lock on and off. */
    static const struct {
        uint16_t number, navigation;
        uint8_t number_usage, navigation_usage;
    } keys[] = {
        {0xEFB0, 0xEF9E, HID_KEY_0, HID_KEY_INSERT},
        {0xEFB1, 0xEF9C, HID_KEY_1, HID_KEY_END},
        {0xEFB2, 0xEF99, HID_KEY_1 + 1, HID_KEY_DOWN},
        {0xEFB3, 0xEF9B, HID_KEY_1 + 2, HID_KEY_PAGEDOWN},
        {0xEFB4, 0xEF96, HID_KEY_1 + 3, HID_KEY_LEFT},
        {0xEFB5, 0xEF9D, HID_KEY_1 + 4, 0}, /* KP_Begin has no arrow. */
        {0xEFB6, 0xEF98, HID_KEY_1 + 5, HID_KEY_RIGHT},
        {0xEFB7, 0xEF95, HID_KEY_1 + 6, HID_KEY_HOME},
        {0xEFB8, 0xEF97, HID_KEY_1 + 7, HID_KEY_UP},
        {0xEFB9, 0xEF9A, HID_KEY_1 + 8, HID_KEY_PAGEUP},
        {0xEFAE, 0xEF9F, 0x37, HID_KEY_DELETE},
    };
    struct otg_bridge b;
    keyboard_count = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_ABSOLUTE));
    otg_bridge_enter(&b, 0, 0, 0x2000); /* Computer Num Lock already on. */
    for (unsigned i = 0; i < sizeof(keys) / sizeof(keys[0]); ++i) {
        otg_bridge_key_event(&b, keys[i].number, 42, 0x2000, false, true);
        CHECK(last_id == AOA_HID_ID_KEYBOARD && !report[0] && report[2] == keys[i].number_usage);
        otg_bridge_key_event(&b, keys[i].navigation, 42, 0, false, false);
        CHECK(!report[2]); /* Num Lock changed before release. */
        otg_bridge_key_event(&b, keys[i].navigation, 42, 0, true, true);
        CHECK(!report[0] && report[2] == keys[i].navigation_usage);
        otg_bridge_key_event(&b, keys[i].number, 42, 0, false, false);
        CHECK(!report[2]);
    }

    /* Both physical keys may hold the same Android usage. */
    otg_bridge_key_event(&b, '2', 3, 0, false, true);
    otg_bridge_key_event(&b, 0xEFB2, 80, 0, false, true);
    CHECK(report[2] == HID_KEY_1 + 1 && !report[3]);
    otg_bridge_key_event(&b, '2', 3, 0, false, false);
    CHECK(report[2] == HID_KEY_1 + 1);
    otg_bridge_key_event(&b, 0xEF99, 80, 0, false, false);
    CHECK(!report[2]);

    /* A legacy keypad digit still means a digit when Shift is held. */
    otg_bridge_key(&b, 0xEFE1, true);
    unsigned before = keyboard_count;
    otg_bridge_key_event(&b, 0xEFB2, 80, DF_MOD_SHIFT, false, true);
    CHECK(keyboard_count == before + 3);
    CHECK(!keyboard_reports[before + 1][0] && keyboard_reports[before + 1][2] == HID_KEY_1 + 1);
    CHECK(report[0] == HID_MOD_LSHIFT);
    otg_bridge_key_event(&b, 0xEFB2, 80, 0, false, false);
    otg_bridge_key_event(&b, 0xEF96, 80, DF_MOD_SHIFT, true, true);
    CHECK(report[0] == HID_MOD_LSHIFT && report[2] == HID_KEY_LEFT);
    otg_bridge_key_event(&b, 0xEF96, 80, 0, false, false);
    otg_bridge_key(&b, 0xEFE1, false);

    otg_bridge_key(&b, 0xEFE3, true);
    otg_bridge_key_event(&b, 0xEFB2, 80, DF_MOD_CONTROL, true, true);
    CHECK(report[0] == HID_MOD_LCTRL && report[2] == HID_KEY_1 + 1);
    otg_bridge_key_event(&b, 0xEFB2, 80, 0, false, false);
    otg_bridge_key(&b, 0xEFE3, false);
    otg_bridge_key(&b, 0xEFAC, true); /* KP_Separator is a comma on the US layout. */
    CHECK(!report[0] && report[2] == 0x36);
    otg_bridge_key(&b, 0xEFAC, false);
    otg_bridge_key(&b, 0xEF8D, true);
    CHECK(report[2] == HID_KEY_KP_ENTER);
    otg_bridge_key(&b, 0xEF8D, false);
    otg_bridge_close(&b);
    keyboard_count = 0;
}

static void test_us_symbol_mapping(void)
{
    struct otg_bridge b;
    registrations = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_ABSOLUTE));
    otg_bridge_enter(&b, 0, 0, 0);

    /* AltGr+Q on a German keyboard gives '@'; US needs Shift+2. */
    otg_bridge_key_event(&b, 0xEF7E, 1, 0, true, true);
    unsigned before = keyboard_count;
    otg_bridge_key_event(&b, '@', 2, DF_MOD_ALTGR, true, true);
    CHECK(keyboard_count == before + 3);
    CHECK(keyboard_reports[before][0] == HID_MOD_LSHIFT && keyboard_reports[before][2] == 0);
    CHECK(keyboard_reports[before + 1][0] == HID_MOD_LSHIFT && keyboard_reports[before + 1][2] == 0x1f);
    CHECK(report[0] == HID_MOD_RALT && report[2] == 0x1f);
    otg_bridge_key_event(&b, 0xEF7E, 1, 0, false, false);
    otg_bridge_key_event(&b, 'q', 2, 0, false, false); /* Release KeyID changed after AltGr. */
    CHECK(report[0] == 0 && report[2] == 0);

    /* Shift+top row on AZERTY produces a digit, unshifted on US. */
    otg_bridge_key(&b, 0xEFE1, true);
    before = keyboard_count;
    otg_bridge_key_event(&b, '1', 3, DF_MOD_SHIFT, true, true);
    CHECK(keyboard_count == before + 3);
    CHECK(keyboard_reports[before + 1][0] == 0 && keyboard_reports[before + 1][2] == HID_KEY_1);
    CHECK(report[0] == HID_MOD_LSHIFT);
    otg_bridge_key_event(&b, '1', 3, 0, false, false);
    otg_bridge_key(&b, 0xEFE1, false);

    /* Shortcuts and legacy events retain physical modifier semantics. */
    otg_bridge_key(&b, 0xEFE3, true);
    before = keyboard_count;
    otg_bridge_key_event(&b, '#', 4, DF_MOD_CONTROL, true, true);
    CHECK(keyboard_count == before + 1 && report[0] == HID_MOD_LCTRL);
    otg_bridge_key_event(&b, '#', 4, 0, false, false);
    otg_bridge_key(&b, 0xEFE3, false);
    before = keyboard_count;
    otg_bridge_key(&b, '#', true);
    CHECK(keyboard_count == before + 1 && report[0] == 0);
    otg_bridge_key_event(&b, '#', 4, 0, false, false);
    otg_bridge_key_event(&b, '@', 5, 0, true, true);
    otg_bridge_release_keyboard(&b);
    CHECK(!b.keys[0x20] && !b.key_buttons[0x20][0]);
    CHECK(!b.keys[0x1f] && !b.key_buttons[0x1f][0]);
    otg_bridge_close(&b);
}

static void check_shortcut(struct otg_bridge *b, uint8_t button, uint8_t usage)
{
    unsigned before = keyboard_count;
    uint8_t physical_keys[sizeof(b->keys)];
    memcpy(physical_keys, b->keys, sizeof(physical_keys));
    uint8_t physical_mods = b->hid_mods;
    otg_bridge_mouse_button(b, button, true);
    CHECK(keyboard_count == before + 4 && last_id == AOA_HID_ID_KEYBOARD);
    for (unsigned i = 0; i < 4; ++i) {
        const uint8_t *data = keyboard_reports[before + i];
        CHECK(data[0] == (i == 3 ? physical_mods : (physical_mods | HID_MOD_LGUI)));
        CHECK(report_has_key(data, usage) == (i == 1));
        CHECK(!report_has_key(data, HID_KEY_F13) && !report_has_key(data, HID_KEY_F14));
        for (unsigned j = 1; j < sizeof(b->keys); ++j)
            if (physical_keys[j]) CHECK(report_has_key(data, (uint8_t)j));
    }
    CHECK(!memcmp(b->keys, physical_keys, sizeof(physical_keys)) && b->hid_mods == physical_mods);
    CHECK(!b->mouse_buttons);
}

static void check_back_button(struct otg_bridge *b)
{
    unsigned before = reports;
    unsigned keyboard_before = keyboard_count;
    otg_bridge_mouse_button(b, 3, true);
    CHECK(reports == (int)before + 1 && keyboard_count == keyboard_before);
    CHECK(last_id == AOA_HID_ID_MOUSE &&
          (b->mouse_mode == OTG_MOUSE_RELATIVE ? mouse_report[0] == (1U << 3) :
           mouse_report[1] == (1U << 3)));
    CHECK(b->right_button_back_down && b->mouse_buttons == (1U << 3));
}

static void test_navigation_shortcuts(enum otg_mouse_mode mode)
{
    struct otg_bridge b;
    registrations = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, mode));
    CHECK(b.right_button_action == OTG_RIGHT_BUTTON_NORMAL);
    otg_bridge_set_right_button_action(&b, OTG_RIGHT_BUTTON_BACK);
    int before = reports;
    otg_bridge_mouse_button(&b, 3, true);
    CHECK(reports == before); /* Ignore input outside the phone. */
    otg_bridge_enter(&b, 0, 0, 0);
    check_back_button(&b);
    before = reports;
    otg_bridge_mouse_button(&b, 3, true);
    CHECK(reports == before); /* Duplicate down does not repeat Back. */
    otg_bridge_key(&b, 'a', true);
    CHECK(report[0] == 0 && report_has_key(report, HID_KEY_A)); /* No Meta left held. */
    before = reports;
    otg_bridge_mouse_button(&b, 3, false);
    otg_bridge_mouse_button(&b, 3, false);
    CHECK(reports == before + 1 && !report[1]); /* Release the Android Back side button. */
    otg_bridge_set_middle_button_action(&b, OTG_MIDDLE_BUTTON_HOME);
    check_shortcut(&b, 2, HID_KEY_ENTER);
    check_back_button(&b); /* Both mouse buttons may stay held. */
    otg_bridge_leave(&b);
    CHECK(!b.middle_button_home_down && !b.right_button_back_down);
    before = reports;
    otg_bridge_mouse_button(&b, 3, false);
    CHECK(reports == before);
    otg_bridge_enter(&b, 0, 0, 0);
    check_back_button(&b);
    otg_bridge_release_keyboard(&b);
    otg_bridge_mouse_button(&b, 3, false);
    CHECK((b.mouse_mode == OTG_MOUSE_RELATIVE ? mouse_report[0] == 0 :
           mouse_report[0] == 2 && !mouse_report[1]) &&
          !b.right_button_back_down);
    check_back_button(&b);
    otg_bridge_reset_input(&b);
    CHECK(!b.right_button_back_down && !b.hid_mods && !b.active);
    CHECK(b.right_button_action == OTG_RIGHT_BUTTON_BACK);
    otg_bridge_enter(&b, 0, 0, 0);
    check_back_button(&b);
    otg_bridge_set_right_button_action(&b, OTG_RIGHT_BUTTON_NORMAL);
    CHECK(!mouse_report[1] && !b.right_button_back_down);
    otg_bridge_mouse_button(&b, 3, true);
    CHECK(last_id == 2 && b.mouse_buttons == 2); /* Normal right click restored. */
    otg_bridge_mouse_button(&b, 3, false);
    CHECK(last_id == 2 && !b.mouse_buttons);
    otg_bridge_set_right_button_action(&b, (enum otg_right_button_action)99);
    CHECK(b.right_button_action == OTG_RIGHT_BUTTON_NORMAL);
    otg_bridge_set_right_button_action(&b, OTG_RIGHT_BUTTON_BACK);

    /* A physical Win/Ctrl and held letter survive all synthetic down/up phases. */
    otg_bridge_key(&b, 0xEFEB, true);
    otg_bridge_key(&b, 0xEFE3, true);
    otg_bridge_key(&b, 'a', true);
    check_back_button(&b);
    otg_bridge_mouse_button(&b, 3, false);
    otg_bridge_key(&b, 0xEFEB, false);
    CHECK(report[0] == HID_MOD_LCTRL && b.hid_mods == HID_MOD_LCTRL);
    otg_bridge_key(&b, 0xEFE3, false);

    /* Never release/repress a physically held shortcut key or cause rollover. */
    otg_bridge_key(&b, 0xEF08, true);
    before = reports;
    otg_bridge_mouse_button(&b, 3, true);
    CHECK(reports == before + 1 &&
          (b.mouse_mode == OTG_MOUSE_RELATIVE ? report[0] == (1U << 3) : mouse_report[1] == (1U << 3)) &&
          b.keys[HID_KEY_BACKSPACE]);
    otg_bridge_mouse_button(&b, 3, false);
    otg_bridge_key(&b, 0xEF08, false);
    for (uint32_t key = 'b'; key <= 'f'; ++key) otg_bridge_key(&b, key, true);
    before = reports;
    otg_bridge_mouse_button(&b, 3, true);
    CHECK(reports == before + 1 &&
          (b.mouse_mode == OTG_MOUSE_RELATIVE ? report[0] == (1U << 3) : mouse_report[1] == (1U << 3)) &&
          b.keys[HID_KEY_A]);
    otg_bridge_mouse_button(&b, 3, false);
    otg_bridge_release_keyboard(&b);

    /* A transport failure during chord down still attempts key-up then Meta-up. */
    fail_keyboard_report = (int)keyboard_count + 2;
    check_shortcut(&b, 2, HID_KEY_ENTER);
    fail_keyboard_report = -1;
    otg_bridge_mouse_button(&b, 2, false);
    check_shortcut(&b, 2, HID_KEY_ENTER);
    otg_bridge_close(&b);
    CHECK(!b.hid_mods && !b.right_button_back_down);
}

/* External mouse input must not overwrite the synthetic unlock swipe, send
 * navigation shortcuts, or accumulate actions for replay after PIN entry.
 * Only the latest server position is retained for cursor resynchronization. */
static void check_unlock_mouse_blocked(struct otg_bridge *b)
{
    int before = reports;
    int32_t x = b->mouse_x, y = b->mouse_y;
    uint8_t buttons = b->mouse_buttons;
    bool have_position = b->have_mouse_pos;
    otg_bridge_mouse_move(b, 900, 1800);
    otg_bridge_mouse_rel_move(b, -100, 100);
    for (uint8_t button = 1; button <= 5; ++button) {
        otg_bridge_mouse_button(b, button, true);
        otg_bridge_mouse_button(b, button, false);
    }
    otg_bridge_mouse_wheel(b, 180, -180);
    CHECK(reports == before);
    CHECK(b->mouse_x == x && b->mouse_y == y && b->mouse_buttons == buttons);
    CHECK(b->have_mouse_pos == have_position);
    CHECK(!b->middle_button_home_down && !b->right_button_back_down);
    CHECK(!b->residual_hscroll && !b->residual_vscroll);
}

static void unlock_tick_now(struct otg_bridge *b)
{
    b->unlock_due_ms = 0; /* Advance the state machine without real sleeps. */
    otg_bridge_unlock_tick(b);
}

static void open_unlock_bridge(struct otg_bridge *b, enum otg_mouse_mode mode)
{
    registrations = 0;
    keyboard_count = 0;
    CHECK(!otg_bridge_open(b, "mock", 1080, 2340, mode));
    CHECK(otg_bridge_set_unlock_pin(b, "1209"));
    otg_bridge_set_middle_button_action(b, OTG_MIDDLE_BUTTON_HOME);
    otg_bridge_set_right_button_action(b, OTG_RIGHT_BUTTON_BACK);
}

static void open_swipe_unlock_bridge(struct otg_bridge *b, enum otg_mouse_mode mode)
{
    open_unlock_bridge(b, mode);
    otg_bridge_set_unlock_with_space(b, false);
}

static void test_unlock_mouse_suppression(bool gated)
{
    struct otg_bridge b;
    open_swipe_unlock_bridge(&b, OTG_MOUSE_ABSOLUTE);
    otg_bridge_set_unlock_adb_gated(&b, gated);
    otg_bridge_enter(&b, 100, 200, 0);
    if (gated) {
        /* An unlocked/unknown ADB result must not disable normal mouse input. */
        CHECK(!b.unlock_pending);
        otg_bridge_unlock_adb_state(&b, false, true);
        otg_bridge_unlock_adb_state(&b, true, false);
        CHECK(!b.unlock_pending);
        otg_bridge_mouse_move(&b, 100, 200);
        CHECK(last_id == AOA_HID_ID_MOUSE && report[0] == 2);
        otg_bridge_mouse_button(&b, 1, true);
        otg_bridge_mouse_button(&b, 2, true);
        otg_bridge_mouse_button(&b, 3, true);
        otg_bridge_mouse_wheel(&b, 60, 60);
        otg_bridge_unlock_adb_state(&b, true, true);
        CHECK(!b.mouse_buttons); /* Release a pre-existing drag before unlocking. */
    }
    CHECK(b.unlock_pending);
    check_unlock_mouse_blocked(&b); /* Wake/animation delay. */
    unlock_tick_now(&b);
    CHECK(last_id == AOA_HID_ID_MOUSE && report[0] == 3 && report[1] == 1);
    CHECK(b.mouse_x == 540 && b.mouse_y == 2339);
    for (unsigned step = 1; step <= 12; ++step) {
        check_unlock_mouse_blocked(&b);
        unlock_tick_now(&b);
        if (step < 12) {
            CHECK(b.mouse_buttons == 1 && b.mouse_x == 540);
            CHECK(b.mouse_y == (int32_t)(2339 * (12 - step) / 12));
        }
    }
    CHECK(!b.mouse_buttons && b.mouse_x == 800 && b.mouse_y == 1900);
    check_unlock_mouse_blocked(&b); /* PIN animation delay. */
    unsigned before = keyboard_count;
    unlock_tick_now(&b);
    CHECK(!b.unlock_pending && keyboard_count == before + 10);
    const uint8_t usages[] = {HID_KEY_1, HID_KEY_1 + 1, HID_KEY_0,
                              HID_KEY_1 + 8, HID_KEY_ENTER};
    for (unsigned i = 0; i < 5; ++i) {
        CHECK(report_has_key(keyboard_reports[before + 2 * i], usages[i]));
        CHECK(!keyboard_reports[before + 2 * i + 1][2]);
    }
    int count = reports;
    otg_bridge_unlock_tick(&b);
    CHECK(reports == count); /* No buffered mouse input is replayed. */
    otg_bridge_mouse_wheel(&b, 60, 60);
    CHECK(reports == count); /* Suppressed fractional wheel input was discarded. */
    otg_bridge_mouse_move(&b, 400, 600);
    CHECK(b.mouse_x == 400 && b.mouse_y == 600 && report[0] == 2);
    otg_bridge_mouse_rel_move(&b, 10, -10);
    CHECK(b.mouse_x == 410 && b.mouse_y == 590);
    otg_bridge_mouse_button(&b, 1, true);
    CHECK(report[0] == 3 && report[1] == 1);
    otg_bridge_mouse_button(&b, 1, false);
    otg_bridge_mouse_wheel(&b, 60, 60);
    CHECK(report[OTG_POINTER_WHEEL_OFFSET] == 1 && report[OTG_POINTER_PAN_OFFSET] == 1);
    check_shortcut(&b, 2, HID_KEY_ENTER);
    check_back_button(&b);
    otg_bridge_close(&b);
}

static void test_unlock_mouse_cancellation(void)
{
    for (unsigned action = 0; action < 3; ++action) {
        struct otg_bridge b;
        open_swipe_unlock_bridge(&b, OTG_MOUSE_ABSOLUTE);
        otg_bridge_enter(&b, 100, 200, 0);
        unlock_tick_now(&b); /* Cancel with the synthetic swipe held down. */
        CHECK(b.mouse_buttons == 1);
        if (action == 0) otg_bridge_leave(&b);
        else if (action == 1) otg_bridge_reset_input(&b);
        else otg_bridge_close(&b);
        CHECK(!b.unlock_pending && !b.active && !b.mouse_buttons);
        CHECK(last_id == AOA_HID_ID_MOUSE && !report[0] && !report[1]);
        int before = reports;
        unlock_tick_now(&b);
        CHECK(reports == before); /* Cancelled PIN must never be sent later. */
        if (action != 2) {
            CHECK(otg_bridge_set_unlock_pin(&b, NULL));
            otg_bridge_enter(&b, 100, 200, 0);
            otg_bridge_mouse_move(&b, 400, 600);
            CHECK(b.mouse_x == 400 && b.mouse_y == 600 && report[0] == 2);
            otg_bridge_close(&b);
        }
    }
    struct otg_bridge b;
    open_swipe_unlock_bridge(&b, OTG_MOUSE_RELATIVE);
    otg_bridge_enter(&b, 100, 200, 0);
    CHECK(b.unlock_pending);
    check_unlock_mouse_blocked(&b);
    unlock_tick_now(&b); /* Swipe mode cannot unlock with relative mouse reports. */
    CHECK(!b.unlock_pending);
    otg_bridge_mouse_move(&b, 110, 210);
    CHECK(last_id == AOA_HID_ID_MOUSE && last_size == 5 && report[1] == 10 && report[2] == 10);
    otg_bridge_close(&b);
}

static void test_unlock_with_space(enum otg_mouse_mode mode, bool cancel)
{
    struct otg_bridge b;
    open_unlock_bridge(&b, mode);
    otg_bridge_set_unlock_adb_gated(&b, true);
    otg_bridge_enter(&b, 100, 200, 0);
    unsigned before = keyboard_count;
    otg_bridge_unlock_adb_state(&b, false, true);
    otg_bridge_unlock_adb_state(&b, true, false);
    unlock_tick_now(&b);
    CHECK(!b.unlock_pending && keyboard_count == before);
    otg_bridge_unlock_adb_state(&b, true, true);
    CHECK(b.unlock_pending);
    CHECK(keyboard_count == before + 2);
    CHECK(report_has_key(keyboard_reports[before], HID_KEY_ENTER)); /* Existing wake tap. */
    before = keyboard_count;
    int before_reports = reports;
    unlock_tick_now(&b);
    CHECK(b.unlock_pending && !b.mouse_buttons);
    CHECK(reports == before_reports + 2 && keyboard_count == before + 2);
    CHECK(report_has_key(keyboard_reports[before], HID_KEY_SPACE));
    CHECK(!keyboard_reports[before + 1][2]);
    before = keyboard_count;
    before_reports = reports;
    otg_bridge_mouse_move(&b, 150, 250);
    otg_bridge_mouse_button(&b, 1, true);
    CHECK(reports == before_reports);
    if (cancel) {
        otg_bridge_leave(&b);
        unlock_tick_now(&b);
        CHECK(!b.unlock_pending && keyboard_count == before);
    } else {
        unlock_tick_now(&b);
        const uint8_t usages[] = {HID_KEY_1, HID_KEY_1 + 1, HID_KEY_0,
                                  HID_KEY_1 + 8, HID_KEY_ENTER};
        CHECK(!b.unlock_pending && keyboard_count == before + 2 * sizeof(usages));
        CHECK(reports == before_reports + 2 * (int)sizeof(usages) + (mode == OTG_MOUSE_ABSOLUTE));
        CHECK(b.mouse_x == 150 && b.mouse_y == 250);
        for (unsigned i = 0; i < sizeof(usages); ++i) {
            CHECK(report_has_key(keyboard_reports[before + 2 * i], usages[i]));
            CHECK(!keyboard_reports[before + 2 * i + 1][2]);
        }
    }
    otg_bridge_close(&b);
}

static void check_pointer_position(int32_t x, int32_t y, int32_t w, int32_t h)
{
    CHECK(last_id == AOA_HID_ID_MOUSE && last_size == OTG_POINTER_REPORT_SIZE);
    CHECK(report[0] == 2 && !report[1] && !report[8] && !report[9]);
    uint16_t hx = (uint16_t)(report[2] | (uint16_t)report[3] << 8);
    uint16_t hy = (uint16_t)(report[4] | (uint16_t)report[5] << 8);
    const int32_t extent = w > h ? w : h;
    CHECK(hx == (extent > 1 ? (int32_t)((int64_t)x * 32767 / (extent - 1)) : 0));
    CHECK(hy == (extent > 1 ? (int32_t)((int64_t)y * 32767 / (extent - 1)) : 0));
}

static void test_sensitivity(void)
{
    struct otg_bridge b;
    registrations = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_ABSOLUTE));
    CHECK(otg_bridge_set_sensitivity(&b, 2.0));
    CHECK(!otg_bridge_set_sensitivity(&b, 0.0));
    CHECK(!otg_bridge_set_sensitivity(&b, 10.01));
    otg_bridge_enter(&b, 100, 200, 0);
    otg_bridge_mouse_move(&b, 101, 201);
    CHECK(b.server_x == 101 && b.server_y == 201 && b.mouse_x == 102 && b.mouse_y == 202);
    check_pointer_position(102, 202, 1080, 2340);
    otg_bridge_mouse_move(&b, 102, 201);
    CHECK(b.mouse_x == 104 && b.mouse_y == 202);
    otg_bridge_mouse_rel_move(&b, 1, 0);
    CHECK(b.server_x == 103 && b.mouse_x == 106);
    otg_bridge_close(&b);

    registrations = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_ABSOLUTE));
    CHECK(otg_bridge_set_sensitivity(&b, 1.5));
    otg_bridge_enter(&b, 100, 200, 0);
    otg_bridge_mouse_rel_move(&b, 1, 0);
    otg_bridge_mouse_rel_move(&b, 1, 0);
    otg_bridge_mouse_rel_move(&b, 1, 0);
    CHECK(b.server_x == 103 && b.mouse_x == 104); /* 1.5 + 1.5 + 1.5, retained as residual. */
    otg_bridge_close(&b);
}

static void test_legacy_profile_mapping(void)
{
    struct otg_bridge b;
    const struct otg_android_pointer_features legacy = {
        OTG_ANDROID_AXIS_PER_AXIS, OTG_ANDROID_HOVER_STYLUS
    };
    registrations = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_ABSOLUTE));
    otg_bridge_set_android_features(&b, &legacy);
    otg_bridge_enter(&b, 0, 0, 0);
    otg_bridge_mouse_move(&b, 1079, 0);
    CHECK(report[2] == 0xff && report[3] == 0x7f && !report[4] && !report[5]);
    otg_bridge_mouse_move(&b, 0, 2339);
    CHECK(!report[2] && !report[3] && report[4] == 0xff && report[5] == 0x7f);
    otg_bridge_mouse_move(&b, 1079, 2339);
    CHECK(otg_bridge_resize(&b, 2340, 1080));
    CHECK(report[2] == 0xff && report[3] == 0x7f && report[4] == 0xff && report[5] == 0x7f);
    CHECK(registrations == 2);
    otg_bridge_close(&b);
}

static void test_touch_pointer_alignment(void)
{
    struct otg_bridge b;
    const struct otg_android_pointer_features legacy = {
        OTG_ANDROID_AXIS_PER_AXIS, OTG_ANDROID_HOVER_STYLUS
    };
    registrations = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_ABSOLUTE_TOUCH));
    otg_bridge_enter(&b, 0, 0, 0);
    otg_bridge_mouse_move(&b, 1079, 2339);
    const uint16_t common_x = (uint16_t)(1079U * 32767U / 2339U);
    CHECK(mouse_report[2] == (uint8_t)common_x && mouse_report[3] == (uint8_t)(common_x >> 8) &&
          mouse_report[4] == 0xff && mouse_report[5] == 0x7f);
    otg_bridge_set_android_features(&b, &legacy);
    otg_bridge_mouse_move(&b, 1079, 2339);
    CHECK(mouse_report[2] == 0xff && mouse_report[3] == 0x7f &&
          mouse_report[4] == 0xff && mouse_report[5] == 0x7f);
    otg_bridge_mouse_button(&b, 1, true);
    CHECK(touch_report[1] == 1 && touch_report[7] == 1 &&
          touch_report[3] == 0xff && touch_report[4] == 0x7f &&
          touch_report[5] == 0xff && touch_report[6] == 0x7f);
    otg_bridge_mouse_button(&b, 1, false);
    otg_bridge_close(&b);
}

static void test_legacy_touch_descriptor(void)
{
    struct otg_bridge b;
    const struct otg_android_pointer_features legacy = {
        OTG_ANDROID_AXIS_PER_AXIS, OTG_ANDROID_HOVER_STYLUS
    };
    registrations = 0;
    CHECK(!otg_bridge_open_with_options(&b, "mock", 1080, 2340,
                                        OTG_MOUSE_ABSOLUTE_TOUCH, &legacy));
    CHECK(mouse_descriptor_size > 7 && mouse_descriptor[7] == 0x20);
    otg_bridge_close(&b);
}

static void test_unlock_cursor_tracking(void)
{
    struct otg_bridge b;
    open_swipe_unlock_bridge(&b, OTG_MOUSE_ABSOLUTE);
    otg_bridge_enter(&b, 100, 200, 0);
    int before = reports;
    otg_bridge_mouse_rel_move(&b, 30, -20); /* Wake delay: retain relative motion. */
    CHECK(reports == before);
    unlock_tick_now(&b);
    CHECK(b.mouse_x == 540 && b.mouse_y == 2339 && b.mouse_buttons == 1);
    before = reports;
    otg_bridge_mouse_rel_move(&b, 50, 40); /* Must not accumulate from swipe position. */
    CHECK(reports == before && b.mouse_x == 540 && b.mouse_y == 2339);
    for (unsigned step = 0; step < 12; ++step) unlock_tick_now(&b);
    CHECK(b.mouse_x == 180 && b.mouse_y == 220);
    check_pointer_position(180, 220, 1080, 2340);
    before = reports;
    otg_bridge_mouse_move(&b, 900, 1800); /* Authoritative position during PIN delay. */
    otg_bridge_mouse_rel_move(&b, 32767, -32768); /* Clamp, then reverse from edge. */
    otg_bridge_mouse_rel_move(&b, -10, 10);
    CHECK(reports == before);
    unlock_tick_now(&b);
    CHECK(!b.unlock_pending && b.mouse_x == 1069 && b.mouse_y == 10);
    check_pointer_position(1069, 10, 1080, 2340);
    otg_bridge_mouse_rel_move(&b, -9, 10);
    CHECK(b.mouse_x == 1060 && b.mouse_y == 20);
    check_pointer_position(1060, 20, 1080, 2340);
    otg_bridge_close(&b);
}

static void test_unlock_cursor_resize(void)
{
    /* Rotation can happen before, during or after the lock-screen swipe. */
    for (unsigned phase = 0; phase < 3; ++phase) {
        struct otg_bridge b;
        open_swipe_unlock_bridge(&b, OTG_MOUSE_ABSOLUTE);
        otg_bridge_enter(&b, 100, 200, 0);
        if (phase >= 1) unlock_tick_now(&b);
        if (phase >= 2)
            for (unsigned step = 0; step < 12; ++step) unlock_tick_now(&b);
        otg_bridge_mouse_move(&b, 1079, 2339);
        CHECK(otg_bridge_resize(&b, 2340, 1080));
        /* With no subsequent absolute event, relative motion must use the
         * rescaled server position rather than the synthetic swipe position. */
        otg_bridge_mouse_rel_move(&b, -10, -20);
        unsigned ticks = 0;
        while (b.unlock_pending && ticks++ < 15) unlock_tick_now(&b);
        CHECK(!b.unlock_pending && b.mouse_x == 2329 && b.mouse_y == 1059);
        check_pointer_position(2329, 1059, 2340, 1080);
        otg_bridge_close(&b);
    }
}

static void test_side_button_swipes(void)
{
    struct otg_bridge b;
    registrations = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_ABSOLUTE));
    otg_bridge_set_side_button_action(&b, 4, OTG_SIDE_BUTTON_SWIPE_UP);
    otg_bridge_set_side_button_action(&b, 5, OTG_SIDE_BUTTON_SWIPE_DOWN);
    otg_bridge_enter(&b, 540, 1000, 0);

    otg_bridge_mouse_button(&b, 4, true);
    CHECK(b.side_swipe_pending && b.mouse_buttons == 1 && report[0] == 3);
    CHECK(b.side_swipe_target_y == 603);
    for (unsigned i = 0; i < 24; ++i) {
        b.side_swipe_due_ms = 0;
        otg_bridge_unlock_tick(&b);
    }
    CHECK(!b.side_swipe_pending && !b.mouse_buttons);
    CHECK(b.mouse_x == 540 && b.mouse_y == 1000 && report[0] == 2);
    otg_bridge_mouse_button(&b, 4, false);

    otg_bridge_set_side_swipe_distance(&b, 25);
    otg_bridge_mouse_button(&b, 5, true);
    CHECK(b.side_swipe_pending && b.mouse_buttons == 1);
    CHECK(b.side_swipe_target_y == 1585);
    for (unsigned i = 0; i < 24; ++i) {
        b.side_swipe_due_ms = 0;
        otg_bridge_unlock_tick(&b);
    }
    CHECK(!b.side_swipe_pending && !b.mouse_buttons && b.mouse_y == 1000);
    otg_bridge_mouse_button(&b, 5, false);
    otg_bridge_close(&b);

    registrations = 0;
    CHECK(!otg_bridge_open(&b, "mock", 1080, 2340, OTG_MOUSE_RELATIVE));
    otg_bridge_set_side_button_action(&b, 4, OTG_SIDE_BUTTON_SWIPE_UP);
    otg_bridge_enter(&b, 540, 1000, 0);
    int before = reports;
    otg_bridge_mouse_button(&b, 4, true);
    otg_bridge_mouse_button(&b, 4, false);
    CHECK(reports == before + 2 && !b.side_swipe_pending && !b.mouse_buttons);
    otg_bridge_close(&b);
}


static void check_hid_descriptor(const uint8_t *desc, size_t size,
                                 unsigned in_bits[16], unsigned out_bits[16])
{
    int depth = 0;
    unsigned rep_id = 0, rep_size = 0, rep_count = 0;
    if (in_bits) memset(in_bits, 0, 16 * sizeof(in_bits[0]));
    if (out_bits) memset(out_bits, 0, 16 * sizeof(out_bits[0]));
    for (size_t i = 0; i < size; ) {
        const uint8_t b = desc[i];
        CHECK(b != 0xfe); /* No long items expected. */
        const size_t item_size = (b & 3u) == 3u ? 4u : (size_t)(b & 3u);
        CHECK(i + 1u + item_size <= size);
        unsigned val = 0;
        for (size_t j = 0; j < item_size; ++j)
            val |= (unsigned)desc[i + 1u + j] << (8u * j);
        const unsigned btype = (b >> 2u) & 3u;
        const unsigned btag = (b >> 4u) & 0xfu;
        if (btype == 1u) {
            if (btag == 7u) rep_size = val;
            else if (btag == 8u) rep_id = val;
            else if (btag == 9u) rep_count = val;
        } else if (btype == 0u) {
            if (btag == 10u) {
                ++depth;
            } else if (btag == 12u) {
                CHECK(depth > 0);
                --depth;
            } else if (btag == 8u && in_bits) {
                CHECK(rep_id < 16u);
                in_bits[rep_id] += rep_size * rep_count;
            } else if (btag == 9u && out_bits) {
                CHECK(rep_id < 16u);
                out_bits[rep_id] += rep_size * rep_count;
            }
        }
        i += 1u + item_size;
    }
    CHECK(depth == 0);
}

struct ble_map_capture {
    uint8_t map[BLE_REPORT_MAP_MAX];
    size_t size;
    unsigned count;
};

static bool ble_capture_register(void *ctx, uint16_t id, const uint8_t *desc, uint16_t size)
{
    struct ble_map_capture *c = ctx;
    uint8_t collection[BLE_REPORT_MAP_MAX];
    const size_t len = ble_hogp_descriptor(id, desc, size, collection);
    if (!len || c->size + len > sizeof(c->map)) return false;
    check_hid_descriptor(desc, size, NULL, NULL);
    check_hid_descriptor(collection, len, NULL, NULL);
    memcpy(c->map + c->size, collection, len);
    c->size += len;
    ++c->count;
    return true;
}
static bool ble_capture_send(void *ctx, uint16_t id, const uint8_t *data, uint16_t size)
{ (void)ctx; (void)id; (void)data; (void)size; return true; }
static bool ble_capture_poll(void *ctx) { (void)ctx; return true; }
static bool ble_capture_ready(void *ctx) { (void)ctx; return true; }
static void ble_capture_close(void *ctx) { (void)ctx; }

static void test_ble_report_map(void)
{
    static const struct otg_hid_transport_ops ops = {
        ble_capture_register, ble_capture_send, ble_capture_poll,
        ble_capture_ready, ble_capture_close, NULL, NULL, false,
    };
    const struct otg_android_pointer_features standard = {
        OTG_ANDROID_AXIS_COMMON, OTG_ANDROID_HOVER_PUCK,
    };
    const struct otg_android_pointer_features legacy = {
        OTG_ANDROID_AXIS_PER_AXIS, OTG_ANDROID_HOVER_STYLUS,
    };
    struct ble_map_capture std_cap = {0}, leg_cap = {0};
    struct otg_bridge b;
    CHECK(!otg_bridge_open_transport_with_options(
        &b, &ops, &std_cap, 1080, 2340, OTG_MOUSE_ABSOLUTE_TOUCH, &standard));
    otg_bridge_close(&b);
    CHECK(!otg_bridge_open_transport_with_options(
        &b, &ops, &leg_cap, 1080, 2340, OTG_MOUSE_ABSOLUTE_TOUCH, &legacy));
    otg_bridge_close(&b);
    CHECK(std_cap.count == BLE_BRIDGE_INPUT_COUNT && leg_cap.count == BLE_BRIDGE_INPUT_COUNT);
    CHECK(std_cap.size == leg_cap.size && !memcmp(std_cap.map, leg_cap.map, std_cap.size));
    unsigned in_bits[16], out_bits[16];
    check_hid_descriptor(std_cap.map, std_cap.size, in_bits, out_bits);
    CHECK(in_bits[AOA_HID_ID_KEYBOARD] == OTG_KEYBOARD_REPORT_SIZE * 8u);
    CHECK(out_bits[AOA_HID_ID_KEYBOARD] == 8u);
    CHECK(in_bits[AOA_HID_ID_MOUSE] == OTG_POINTER_REPORT_SIZE * 8u);
    CHECK(in_bits[OTG_HID_ID_TOUCH] == (OTG_TOUCH_REPORT_SIZE - 1u) * 8u);
}

int main(void)
{
    struct otg_bridge b;
    CHECK(!otg_bridge_open(&b,"mock",1080,2340,OTG_MOUSE_ABSOLUTE));
    CHECK(registrations==2 && reports==0 && otg_bridge_ready(&b));
    otg_bridge_enter(&b,0,0,0);CHECK(reports==2 && last_id==1 && last_size==8);
    otg_bridge_mouse_move(&b,1079,2339);
    check_pointer_position(1079,2339,1080,2340);
    otg_bridge_mouse_button(&b,1,true);CHECK(report[0]==3 && report[1]==1);
    otg_bridge_mouse_button(&b,3,true);CHECK(report[1]==3);
    otg_bridge_mouse_wheel(&b,120,120);CHECK(report[OTG_POINTER_WHEEL_OFFSET]==1 && report[OTG_POINTER_PAN_OFFSET]==1);
    otg_bridge_key(&b,'a',true);CHECK(last_id==1 && report[0]==0 && report[2]==4);
    otg_bridge_key(&b,'a',false);CHECK(report[2]==0);
    otg_bridge_key(&b,'a',true);
    CHECK(otg_bridge_resize(&b,2340,1080));
    CHECK(b.active && b.keys[4] && !b.mouse_buttons && registrations==2 && closes==0);
    CHECK(b.mouse_x==2339 && b.mouse_y==1079 && b.screen_w==2340 && b.screen_h==1080);
    check_pointer_position(2339,1079,2340,1080);
    otg_bridge_mouse_move(&b,0,0);CHECK(report[2]==0 && report[4]==0);
    otg_bridge_mouse_move(&b,2339,1079);check_pointer_position(2339,1079,2340,1080);
    int unchanged=reports;CHECK(otg_bridge_resize(&b,2340,1080) && reports==unchanged);
    CHECK(!otg_bridge_resize(&b,0,1080) && !otg_bridge_resize(&b,1080,32768) && reports==unchanged);
    CHECK(otg_bridge_resize(&b,1,1) && b.mouse_x==0 && b.mouse_y==0);
    CHECK(otg_bridge_resize(&b,1080,2340));
    otg_bridge_key(&b,'a',false);
    otg_bridge_leave(&b);CHECK(last_id==2 && report[0]==0 && report[1]==0);
    int before=reports;otg_bridge_mouse_move(&b,50,50);CHECK(reports==before);
    otg_bridge_close(&b);CHECK(closes==1);
    otg_bridge_close(&b);CHECK(closes==1);
    test_navigation_shortcuts(OTG_MOUSE_ABSOLUTE);
    test_navigation_shortcuts(OTG_MOUSE_RELATIVE);
    test_unlock_mouse_suppression(false);
    test_unlock_mouse_suppression(true);
    test_unlock_mouse_cancellation();
    test_unlock_with_space(OTG_MOUSE_ABSOLUTE, false);
    test_unlock_with_space(OTG_MOUSE_RELATIVE, false);
    test_unlock_with_space(OTG_MOUSE_ABSOLUTE, true);
    test_unlock_cursor_tracking();
    test_unlock_cursor_resize();
    test_side_button_swipes();
    test_sensitivity();
    test_legacy_profile_mapping();
    test_touch_pointer_alignment();
    test_legacy_touch_descriptor();
    test_us_symbol_mapping();
    test_keypad();
    test_usb_absolute_mouse_lifecycle(OTG_MOUSE_ABSOLUTE_MOUSE);
    test_usb_absolute_mouse_lifecycle(OTG_MOUSE_ABSOLUTE_TOUCH);
    test_usb_partial_registration();
    test_ble_report_map();
    test_relative_edge_anchor();
    puts("PASS: default USB descriptors, absolute coordinates, buttons, wheel, keyboard, Home/Back shortcuts, side-button swipes, unlock mouse suppression/cursor tracking/resize and close lifecycle");
    return 0;
}
