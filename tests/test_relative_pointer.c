/* Relative pointer compensation model regression tests.
 * SPDX-License-Identifier: Apache-2.0 */
#include "relative_pointer.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>

#define CHECK(condition) do { \
    if (!(condition)) { \
        fprintf(stderr, "FAIL %d: %s\n", __LINE__, #condition); \
        return 1; \
    } \
} while (0)

static int test_base_gain(void)
{
    const struct otg_relative_pointer_config config = {
        .enabled = true, .pointer_speed = 0, .cursor_scale = 1.0,
        .legacy_acceleration = false,
    };
    struct otg_relative_pointer pointer;
    otg_relative_pointer_init(&pointer, &config, 0.0, 0.0);
    CHECK(fabs(otg_relative_pointer_first_gain(&pointer) - 2.0416) < 0.0001);
    const struct otg_relative_pointer_move move =
        otg_relative_pointer_plan(&pointer, -100.0, 0.0, 0, 32767);
    CHECK(move.hid_x == -49 && move.hid_y == 0 && !move.no_op);
    otg_relative_pointer_apply(&pointer, move, 0);
    CHECK(fabs(pointer.cooked_x + 100.0) < 0.1);
    return 0;
}

static int test_cursor_scale_and_acceleration(void)
{
    const struct otg_relative_pointer_config config = {
        .enabled = true, .pointer_speed = -1, .cursor_scale = 1.75,
        .legacy_acceleration = false,
    };
    struct otg_relative_pointer pointer;
    otg_relative_pointer_init(&pointer, &config, 0.0, 0.0);
    CHECK(otg_relative_pointer_first_gain(&pointer) > 3.20 &&
          otg_relative_pointer_first_gain(&pointer) < 3.22);

    double target = 0.0;
    for (unsigned i = 0; i < 40; ++i) {
        target += 40.0;
        const uint64_t time_ns = (uint64_t)i * 8000000ULL;
        const struct otg_relative_pointer_move move = otg_relative_pointer_plan(
            &pointer, target - pointer.cooked_x, 0.0, time_ns, 32767);
        CHECK(!move.no_op);
        otg_relative_pointer_apply(&pointer, move, time_ns);
    }
    CHECK(fabs(pointer.cooked_x - target) < 4.0);
    return 0;
}

static int test_legacy_model_and_raw_motion(void)
{
    const struct otg_relative_pointer_config config = {
        .enabled = true, .pointer_speed = 0, .cursor_scale = 1.0,
        .legacy_acceleration = true,
    };
    struct otg_relative_pointer pointer;
    otg_relative_pointer_init(&pointer, &config, 30.0, 40.0);
    CHECK(fabs(otg_relative_pointer_first_gain(&pointer) - 1.0) < 0.0001);
    otg_relative_pointer_record_raw(&pointer, 20, -10, 0);
    CHECK(pointer.cooked_x == 30.0 && pointer.cooked_y == 40.0);
    return 0;
}

int main(void)
{
    CHECK(!test_base_gain());
    CHECK(!test_cursor_scale_and_acceleration());
    CHECK(!test_legacy_model_and_raw_motion());
    puts("relative_pointer: all tests passed");
    return 0;
}
