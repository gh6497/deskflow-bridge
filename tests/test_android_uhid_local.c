/* Local Android UHID wire regression using a regular file as /dev/uhid.
 * SPDX-License-Identifier: Apache-2.0 */
#include "bridge.h"
#include "uhid_local.h"

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define CHECK(value) do { \
    if (!(value)) { fprintf(stderr, "FAIL %d: %s\n", __LINE__, #value); return 1; } \
} while (0)

int main(void)
{
    char path[] = "/tmp/deskflow-bridge-android-uhid-XXXXXX";
    int seed = mkstemp(path);
    CHECK(seed >= 0);
    close(seed);

    struct otg_android_uhid hid;
    CHECK(otg_android_uhid_open(&hid, OTG_MOUSE_ABSOLUTE, path));
    struct otg_bridge bridge;
    const struct otg_android_pointer_features features = {
        OTG_ANDROID_AXIS_COMMON, OTG_ANDROID_HOVER_PUCK,
    };
    CHECK(!otg_bridge_open_transport_with_options(
        &bridge, otg_android_uhid_ops(), &hid, 1080, 1920,
        OTG_MOUSE_ABSOLUTE, &features));
    CHECK(otg_bridge_ready(&bridge));

    otg_bridge_enter(&bridge, 100, 200, 0);
    otg_bridge_key(&bridge, 'a', true);
    otg_bridge_mouse_move(&bridge, 500, 700);
    CHECK(!(hid.registered & (1U << OTG_HID_ID_WHEEL)));
    otg_bridge_mouse_wheel(&bridge, 500, 700);
    CHECK((hid.registered & (1U << OTG_HID_ID_WHEEL)) &&
          hid.fds[OTG_HID_ID_WHEEL] >= 0);
    otg_bridge_key(&bridge, 'a', false);
    otg_bridge_leave(&bridge);
    otg_bridge_close(&bridge);

    int file = open(path, O_RDONLY);
    CHECK(file >= 0);
    unsigned char header[4];
    CHECK(read(file, header, sizeof(header)) == (ssize_t)sizeof(header));
    CHECK(header[0] == 11 && header[1] == 0 && header[2] == 0 && header[3] == 0);
    close(file);
    unlink(path);
    return 0;
}
