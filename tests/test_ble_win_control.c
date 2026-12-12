/* GUI control framing/state regression; no Windows/Bluetooth access.
 * SPDX-License-Identifier: Apache-2.0 */
#include "ble_control.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

static bool feed(struct otg_ble_control *c, const char *text)
{
    return otg_ble_control_feed(c, text, strlen(text));
}
int main(void)
{
    struct otg_ble_control c = {0};
    assert(feed(&c, "pa")); assert(c.phase == OTG_BLE_ACTIVE);
    assert(feed(&c, "use\n")); assert(c.phase == OTG_BLE_PAUSING);
    assert(!feed(&c, "resume\tlocalhost\t24800\tandroid\t1080\t1920\tnormal\n"));
    c.used = 0; c.phase = OTG_BLE_IDLE;
    const char *resume = "resume\t127.0.0.2\t24801\tphone-2\t540\t1170\thome\tnormal\tnormal\tnormal\t17\t100\tauto\n";
    for (size_t i = 0; i < strlen(resume); ++i) assert(otg_ble_control_feed(&c, resume + i, 1));
    assert(c.phase == OTG_BLE_ACTIVE && c.port == 24801 && c.width == 540 && c.height == 1170);
    assert(!strcmp(c.host, "127.0.0.2") && !strcmp(c.name, "phone-2"));
    assert(c.middle_button_home);
    assert(!c.right_button_back);
    assert(c.sensitivity_centi == 100);
    assert(!strcmp(c.android_profile, "auto"));
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, "resume\tlocalhost\t24800\tandroid\t1080\t1920\thome\tback\tnormal\tnormal\t17\t100\tlegacy-pointer\n"));
    assert(c.middle_button_home && c.right_button_back);
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, "resume\tlocalhost\t24800\tandroid\t1080\t1920\tnormal\tnormal\tnormal\tnormal\t17\t100\tstandard-pointer\n"));
    assert(!c.middle_button_home && !c.right_button_back);
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, "resume\tlocalhost\t24800\tandroid\t1080\t1920\tnormal\tback\tnormal\tnormal\t17\t100\tauto\n"));
    assert(!c.middle_button_home && c.right_button_back);
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, "resume\tlocalhost\t24800\tandroid\t1080\t1920\tnormal\tnormal\tswipe-up\tswipe-down\t17\t100\tauto\n"));
    assert(c.side_button_1_action == 1 && c.side_button_2_action == 2);
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, "resume\tlocalhost\t24800\tandroid\t1080\t1920\thome\tback\tswipe-up\tswipe-down\t25\t100\tlegacy-pointer\n"));
    assert(c.side_swipe_distance_percent == 25);
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, "resume\tlocalhost\t24800\tandroid\t1080\t1920\thome\tback\tswipe-up\tswipe-down\t25\t250\tstandard-pointer\n"));
    assert(c.sensitivity_centi == 250);
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, "resume\tlocalhost\t24800\tandroid\t1080\t1920\thome\tback\tswipe-up\tswipe-down\t25\t250\tlegacy-pointer\n"));
    assert(!strcmp(c.android_profile, "legacy-pointer"));
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, "discover\tlocalhost\t24800\tandroid\t1080\t1920\thome\tnormal\tnormal\tnormal\t17\t100\tauto\n") && c.discover);
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, resume));
    assert(!c.discover);
    assert(c.middle_button_home && !c.right_button_back);
    const char *invalid[] = {
        "resume\tx\t0\tphone\t10\t20\tnormal\n", "resume\tx\t65536\tphone\t10\t20\tnormal\n",
        "resume\tx\t24800\tphone\t32768\t20\tnormal\n", "resume\tx\t+12\tphone\t10\t20\tnormal\n",
        "resume\tx\t12\tbad name\t10\t20\tnormal\n", "resume\t\t12\tp\t10\t20\tnormal\n",
        "resume\tx\t12\tp\t10\t20\textra\n", "resume\tx\t12\tp\t10\t20\tbad\n",
        "resume\tx\t12\tp\t10\t20\tnormal\thome\n",
        "resume\tx\t12\tp\t10\t20\tnormal\t\n",
        "resume\tx\t12\tp\t10\t20\tnormal\tnormal\tswipe\tnormal\n",
        "resume\tx\t12\tp\t10\t20\tnormal\tnormal\tswipe-up\tswipe-down\t0\n",
        "resume\tx\t12\tp\t10\t20\thome\tback\textra\n",
        "resume\tx\t12\tp\t10\t20\tnormal\tnormal\tnormal\tnormal\t17\t100\tunknown\n",
        "wat\n", "pause\r\n"
    };
    for (unsigned i = 0; i < sizeof(invalid)/sizeof(invalid[0]); ++i) {
        memset(&c, 0, sizeof(c)); c.phase = OTG_BLE_IDLE;
        assert(!feed(&c, invalid[i])); assert(c.phase == OTG_BLE_IDLE);
    }
    memset(&c, 0, sizeof(c));
    c.discover = true;
    assert(feed(&c, "attach\tlocalhost\t24800\tPixel\t720\t1600\tnormal\tnormal\tswipe-down\tnormal\t37\t240\tlegacy-pointer\n"));
    assert(c.attached && !c.discover && c.width == 720 && c.height == 1600);
    assert(!c.right_button_back && c.side_button_1_action == 2 && !c.side_button_2_action);
    assert(c.side_swipe_distance_percent == 37 && c.sensitivity_centi == 240 &&
           !strcmp(c.android_profile, "legacy-pointer"));
    assert(!feed(&c, "attach\tx\t12\tPhone\t2\t3\n"));
    memset(&c, 0, sizeof(c));
    c.discover = c.right_button_back = true;
    c.sensitivity_centi = 350;
    assert(feed(&c, "attach\tx\t12\tPhone\t2\t3\tnormal\tback\tnormal\tnormal\t17\t350\tlegacy-pointer\n"));
    assert(c.attached && c.right_button_back && c.sensitivity_centi == 350 &&
           !strcmp(c.android_profile, "legacy-pointer"));
    memset(&c, 0, sizeof(c));
    c.discover = true;
    const char *attach_adb = "attach\tx\t12\tPhone\t2\t3\tnormal\tback\tnormal\tnormal\t17\t100\tstandard-pointer\t";
    assert(feed(&c, attach_adb));
    assert(!c.attached && !c.adb_pending); /* A partial line must not start Deskflow. */
    assert(feed(&c, "6\t1\t6164622070617468\t5b3a3a315d3a35353535\t736572766572\t352e30\t1234\tswipe\n"));
    assert(c.attached && c.adb_pending && !strcmp(c.android_profile, "standard-pointer"));
    assert(c.adb.audio && c.adb.audio_gain_db == 6 && c.adb.clipboard && !c.adb.unlock_with_space);
    assert(!strcmp(c.adb.path, "adb path") && !strcmp(c.adb.target, "[::1]:5555"));
    assert(!strcmp(c.adb.server, "server") && !strcmp(c.adb.version, "5.0"));
    assert(!strcmp(c.adb.unlock_pin, "1234"));
    c.phase = OTG_BLE_IDLE;
    assert(feed(&c, resume));
    assert(c.adb_pending && c.adb.audio && c.adb.clipboard); /* Resume may arrive before application. */
    const char *invalid_adb[] = {
        "13\t0\t61\t62\t63\t64\t\tspace\n", // Gain out of range.
        "off\t0\t61\t00\t\t\t1234\tspace\n", // Embedded NUL in target.
        "off\t0\t61\t62\t\t\t12x4\tspace\n", // Invalid PIN.
        "off\t1\t61\t62\t63\t\t\tspace\n", // Missing scrcpy version.
        "off\t0\t61\t\t\t\t1234\tspace\n", // Missing ADB target.
    };
    for (unsigned i = 0; i < sizeof(invalid_adb) / sizeof(invalid_adb[0]); ++i) {
        memset(&c, 0, sizeof(c));
        c.discover = true;
        assert(feed(&c, attach_adb) && !feed(&c, invalid_adb[i]));
        assert(!c.attached && !c.adb_pending);
    }
    memset(&c, 0, sizeof(c));
    char long_line[sizeof(c.line) + 1]; memset(long_line, 'x', sizeof(long_line));
    assert(!otg_ble_control_feed(&c, long_line, sizeof(long_line)));
    memset(&c, 0, sizeof(c));
    const char nul[] = {'p','a','u','s','e',0,'\n'};
    assert(!otg_ble_control_feed(&c, nul, sizeof(nul)));
    memset(&c, 0, sizeof(c));
    assert(feed(&c, "pause\nstop\n")); assert(c.stop);
    puts("PASS: Windows BLE GUI control parser");
    return 0;
}
