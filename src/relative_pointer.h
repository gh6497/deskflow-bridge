/* Open-loop Android relative pointer model, based on AOSP CursorInputMapper.
 * SPDX-License-Identifier: Apache-2.0 */
#ifndef OTG_RELATIVE_POINTER_H
#define OTG_RELATIVE_POINTER_H

#include <stdbool.h>
#include <stdint.h>

#define OTG_RELATIVE_POINTER_HISTORY 20

struct otg_relative_pointer_config {
    bool enabled;
    int pointer_speed;
    double cursor_scale;
    bool legacy_acceleration;
};

struct otg_relative_pointer_sample {
    uint64_t time_ns;
    double x;
    double y;
};

struct otg_relative_pointer {
    struct otg_relative_pointer_config config;
    /* One spare slot is used while appending before the 20-sample trim. */
    struct otg_relative_pointer_sample samples[OTG_RELATIVE_POINTER_HISTORY + 1];
    unsigned sample_count;
    double raw_x;
    double raw_y;
    double cooked_x;
    double cooked_y;
    uint64_t last_move_ns;
    bool have_last_move;
};

struct otg_relative_pointer_move {
    int32_t hid_x;
    int32_t hid_y;
    bool no_op;
};

void otg_relative_pointer_init(struct otg_relative_pointer *pointer,
                               const struct otg_relative_pointer_config *config,
                               double x, double y);
void otg_relative_pointer_reset(struct otg_relative_pointer *pointer,
                                double x, double y);
void otg_relative_pointer_clear_velocity(struct otg_relative_pointer *pointer);
void otg_relative_pointer_set_position(struct otg_relative_pointer *pointer,
                                       double x, double y);

double otg_relative_pointer_first_gain(const struct otg_relative_pointer *pointer);
struct otg_relative_pointer_move otg_relative_pointer_plan(
    const struct otg_relative_pointer *pointer, double error_x, double error_y,
    uint64_t now_ns, int32_t max_delta);
void otg_relative_pointer_apply(struct otg_relative_pointer *pointer,
                                struct otg_relative_pointer_move move,
                                uint64_t sent_at_ns);
void otg_relative_pointer_record_raw(struct otg_relative_pointer *pointer,
                                     int32_t dx, int32_t dy, uint64_t sent_at_ns);

#endif
