/* Open-loop Android relative pointer model, based on AOSP CursorInputMapper.
 * SPDX-License-Identifier: Apache-2.0 */
#define _POSIX_C_SOURCE 200809L

#include "relative_pointer.h"

#include <math.h>
#include <string.h>

#define STOP_TIME_NS 500000000ULL
#define ASSUME_STOPPED_NS 40000000ULL
#define HISTORY_HORIZON_NS 100000000ULL

static const int SENSITIVITY_FACTORS[] = {
    1, 2, 4, 6, 7, 8, 9, 10, 11, 12, 13, 14, 16, 18, 20,
};
static const double CURVE_MAX_SPEED[] = {32.002, 52.83, 119.124, INFINITY};
static const double CURVE_BASE_GAIN[] = {3.19, 4.79, 7.28, 15.04};
static const double CURVE_RECIPROCAL[] = {0.0, -51.254, -182.737, -1107.556};

static double safe_scale(const struct otg_relative_pointer *pointer)
{
    return pointer->config.cursor_scale > 0.0 && isfinite(pointer->config.cursor_scale) ?
        pointer->config.cursor_scale : 1.0;
}

static int clamped_speed(const struct otg_relative_pointer *pointer)
{
    if (pointer->config.pointer_speed < -7) return -7;
    if (pointer->config.pointer_speed > 7) return 7;
    return pointer->config.pointer_speed;
}

static double common_factor(const struct otg_relative_pointer *pointer)
{
    return 0.64 * SENSITIVITY_FACTORS[clamped_speed(pointer) + 7] / 10.0;
}

static double first_gain(const struct otg_relative_pointer *pointer)
{
    if (pointer->config.legacy_acceleration) {
        return safe_scale(pointer) * pow(2.0, clamped_speed(pointer) / 4.0);
    }
    return safe_scale(pointer) * common_factor(pointer) * 3.19;
}

static double gain_for_speed(const struct otg_relative_pointer *pointer,
                             double speed_mm_per_s)
{
    if (pointer->config.legacy_acceleration) {
        const double scale = pow(2.0, clamped_speed(pointer) / 4.0);
        const double speed = isfinite(speed_mm_per_s) && speed_mm_per_s > 0.0 ?
            speed_mm_per_s / 25.4 * 800.0 * scale : 0.0;
        double boost = 1.0;
        if (speed >= 3000.0) boost = 3.0;
        else if (speed > 500.0) boost = 1.0 + (speed - 500.0) / 2500.0 * 2.0;
        return safe_scale(pointer) * scale * boost;
    }

    const double speed = isfinite(speed_mm_per_s) && speed_mm_per_s > 0.0 ?
        speed_mm_per_s : 0.0;
    const double factor = safe_scale(pointer) * common_factor(pointer);
    unsigned segment = 0;
    while (segment < 3 && speed > CURVE_MAX_SPEED[segment]) ++segment;
    const double reciprocal = factor * CURVE_RECIPROCAL[segment];
    const double base = factor * CURVE_BASE_GAIN[segment];
    return reciprocal == 0.0 ? base : base + reciprocal / speed;
}

static unsigned samples_after(const struct otg_relative_pointer *pointer,
                              uint64_t time_ns, double dx, double dy,
                              struct otg_relative_pointer_sample *out)
{
    const bool idle = !pointer->have_last_move ||
        time_ns - pointer->last_move_ns >= STOP_TIME_NS;
    unsigned count = 0;
    if (!idle && time_ns - pointer->last_move_ns <= ASSUME_STOPPED_NS) {
        count = pointer->sample_count;
        memcpy(out, pointer->samples, count * sizeof(*out));
    }
    const double scale = safe_scale(pointer);
    const double x = (idle ? 0.0 : pointer->raw_x) + dx * scale;
    const double y = (idle ? 0.0 : pointer->raw_y) + dy * scale;
    if (count && out[count - 1].time_ns == time_ns) --count;
    out[count++] = (struct otg_relative_pointer_sample){time_ns, x, y};
    while (count > 1 && time_ns - out[0].time_ns > HISTORY_HORIZON_NS) {
        memmove(out, out + 1, (count - 1) * sizeof(*out));
        --count;
    }
    while (count > OTG_RELATIVE_POINTER_HISTORY) {
        memmove(out, out + 1, (count - 1) * sizeof(*out));
        --count;
    }
    return count;
}

static double velocity(const struct otg_relative_pointer_sample *samples,
                       unsigned count, bool x_axis)
{
    if (count < 2) return 0.0;
    const double newest = (double)samples[count - 1].time_ns;
    if (count == 2) {
        const double delta = x_axis ? samples[1].x - samples[0].x :
                                      samples[1].y - samples[0].y;
        const double elapsed = (double)(samples[1].time_ns - samples[0].time_ns);
        return elapsed > 0.0 ? delta / (elapsed * 1e-9) : 0.0;
    }
    double sx = 0.0, sy = 0.0, sx2 = 0.0, sx3 = 0.0, sx4 = 0.0;
    double sxy = 0.0, sx2y = 0.0;
    for (unsigned i = 0; i < count; ++i) {
        const double xi = -((newest - (double)samples[i].time_ns) * 1e-9);
        const double yi = x_axis ? samples[i].x : samples[i].y;
        const double xi2 = xi * xi;
        sx += xi; sy += yi; sx2 += xi2; sx3 += xi2 * xi;
        sx4 += xi2 * xi2; sxy += xi * yi; sx2y += xi2 * yi;
    }
    const double n = (double)count;
    const double s_xx = sx2 - sx * sx / n;
    const double s_xy = sxy - sx * sy / n;
    const double s_xx2 = sx3 - sx * sx2 / n;
    const double s_x2y = sx2y - sx2 * sy / n;
    const double s_x2x2 = sx4 - sx2 * sx2 / n;
    const double denominator = s_xx * s_x2x2 - s_xx2 * s_xx2;
    return denominator == 0.0 ? 0.0 :
        (s_xy * s_x2x2 - s_x2y * s_xx2) / denominator;
}

static void predict(const struct otg_relative_pointer *pointer,
                    uint64_t time_ns, double dx, double dy,
                    double *out_x, double *out_y)
{
    struct otg_relative_pointer_sample samples[OTG_RELATIVE_POINTER_HISTORY + 1];
    const unsigned count = samples_after(pointer, time_ns, dx, dy, samples);
    const double speed_px_per_s = hypot(velocity(samples, count, true),
                                        velocity(samples, count, false));
    const double gain = gain_for_speed(pointer, speed_px_per_s / 800.0 * 25.4);
    *out_x = dx * gain;
    *out_y = dy * gain;
}

void otg_relative_pointer_init(struct otg_relative_pointer *pointer,
                               const struct otg_relative_pointer_config *config,
                               double x, double y)
{
    memset(pointer, 0, sizeof(*pointer));
    pointer->config.enabled = config && config->enabled;
    pointer->config.pointer_speed = config ? config->pointer_speed : 0;
    pointer->config.cursor_scale = config ? config->cursor_scale : 1.0;
    pointer->config.legacy_acceleration = config && config->legacy_acceleration;
    pointer->cooked_x = x;
    pointer->cooked_y = y;
}

void otg_relative_pointer_reset(struct otg_relative_pointer *pointer,
                                double x, double y)
{
    const struct otg_relative_pointer_config config = pointer->config;
    otg_relative_pointer_init(pointer, &config, x, y);
}

void otg_relative_pointer_clear_velocity(struct otg_relative_pointer *pointer)
{
    pointer->sample_count = 0;
    pointer->raw_x = 0.0;
    pointer->raw_y = 0.0;
    pointer->last_move_ns = 0;
    pointer->have_last_move = false;
}

void otg_relative_pointer_set_position(struct otg_relative_pointer *pointer,
                                       double x, double y)
{
    pointer->cooked_x = x;
    pointer->cooked_y = y;
}

double otg_relative_pointer_first_gain(const struct otg_relative_pointer *pointer)
{
    return first_gain(pointer);
}

struct otg_relative_pointer_move otg_relative_pointer_plan(
    const struct otg_relative_pointer *pointer, double error_x, double error_y,
    uint64_t now_ns, int32_t max_delta)
{
    struct otg_relative_pointer_move result = {0, 0, true};
    if (max_delta < 1) max_delta = 1;
    const double want = hypot(error_x, error_y);
    if (want < 0.5) return result;
    double lo = 0.0, hi = 1.0 / first_gain(pointer);
    for (unsigned i = 0; i < 30; ++i) {
        const double k = (lo + hi) / 2.0;
        double moved_x, moved_y;
        predict(pointer, now_ns, error_x * k, error_y * k, &moved_x, &moved_y);
        if (hypot(moved_x, moved_y) < want) lo = k;
        else hi = k;
    }
    const double k = (lo + hi) / 2.0;
    result.hid_x = (int32_t)llround(error_x * k);
    result.hid_y = (int32_t)llround(error_y * k);
    if (result.hid_x > max_delta) result.hid_x = max_delta;
    if (result.hid_x < -max_delta) result.hid_x = -max_delta;
    if (result.hid_y > max_delta) result.hid_y = max_delta;
    if (result.hid_y < -max_delta) result.hid_y = -max_delta;
    result.no_op = result.hid_x == 0 && result.hid_y == 0;
    return result;
}

void otg_relative_pointer_apply(struct otg_relative_pointer *pointer,
                                struct otg_relative_pointer_move move,
                                uint64_t sent_at_ns)
{
    if (move.no_op) return;
    double dx, dy;
    predict(pointer, sent_at_ns, move.hid_x, move.hid_y, &dx, &dy);
    pointer->cooked_x += dx;
    pointer->cooked_y += dy;
    const unsigned count = samples_after(pointer, sent_at_ns,
                                         move.hid_x, move.hid_y,
                                         pointer->samples);
    pointer->sample_count = count;
    pointer->raw_x = pointer->samples[count - 1].x;
    pointer->raw_y = pointer->samples[count - 1].y;
    pointer->last_move_ns = sent_at_ns;
    pointer->have_last_move = true;
}

void otg_relative_pointer_record_raw(struct otg_relative_pointer *pointer,
                                     int32_t dx, int32_t dy, uint64_t sent_at_ns)
{
    if (!dx && !dy) return;
    const unsigned count = samples_after(pointer, sent_at_ns, dx, dy,
                                         pointer->samples);
    pointer->sample_count = count;
    pointer->raw_x = pointer->samples[count - 1].x;
    pointer->raw_y = pointer->samples[count - 1].y;
    pointer->last_move_ns = sent_at_ns;
    pointer->have_last_move = true;
}
