/* Windows adapter's bounded HID queue; caller serializes access. SPDX-License-Identifier: Apache-2.0 */
#pragma once
#include "ble_reports.h"
#include <array>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <vector>

namespace otg_ble_win_detail {
// Fallback for Windows 10 and adapters which do not expose negotiated
// connection parameters. Windows 11 uses the live interval when available.
inline constexpr auto fallback_state_interval = std::chrono::milliseconds(30);
inline constexpr auto fallback_motion_interval = std::chrono::milliseconds(15);

inline constexpr std::chrono::microseconds connection_interval(uint16_t units)
{
    return std::chrono::microseconds(units * 1250);
}
struct Report {
    uint16_t id = 0;
    std::array<uint8_t, OTG_REPORT_MAX_SIZE> bytes{};
    bool movement = false;
    uint64_t epoch = 0;
};

/* The worker has already waited for completion. Count that wait toward the
 * motion period, but keep the post-completion guard for state transitions. */
inline auto next_notification_time(const Report& report,
    std::chrono::steady_clock::time_point submitted, std::chrono::steady_clock::time_point completed,
    std::chrono::microseconds motion_interval, std::chrono::microseconds state_interval)
{
    return report.movement ? submitted + motion_interval : completed + state_interval;
}

class Queue {
    std::deque<Report> reports;
    std::array<uint8_t, OTG_REPORT_MAX_SIZE> last_mouse{};
    std::array<uint8_t, OTG_REPORT_MAX_SIZE> last_touch{};
    bool mouse_seen = false;
public:
    static constexpr size_t capacity = 64;
    bool push(Report report)
    {
        if (!ble_valid_report(report.id, report.bytes.data(), ble_report_size(report.id))) return false;
        if (report.id == AOA_HID_ID_MOUSE && ble_has_wheel(report.bytes.data())) {
            Report pointer{AOA_HID_ID_MOUSE, {}, false, report.epoch};
            Report wheel{OTG_HID_ID_WHEEL, {}, false, report.epoch};
            ble_split_wheel_report(report.bytes.data(), pointer.bytes.data(), wheel.bytes.data());
            const bool need_pointer = !mouse_seen || pointer.bytes != last_mouse;
            bool coalesce_pointer = false;
            if (need_pointer) {
                pointer.movement = mouse_seen && pointer.bytes[0] == last_mouse[0] &&
                    pointer.bytes[1] == last_mouse[1];
                coalesce_pointer = pointer.movement && !reports.empty() && reports.back().movement &&
                    reports.back().id == pointer.id &&
                    reports.back().epoch == pointer.epoch &&
                    reports.back().bytes[0] == pointer.bytes[0] &&
                    reports.back().bytes[1] == pointer.bytes[1];
            }
            const size_t needed = (need_pointer && !coalesce_pointer) ? 2 : 1;
            if (reports.size() + needed > capacity) return false;
            if (need_pointer) {
                if (coalesce_pointer) reports.back() = pointer;
                else reports.push_back(pointer);
                last_mouse = pointer.bytes;
                mouse_seen = true;
            }
            reports.push_back(wheel);
            return true;
        }
        report.movement = false;
        if (report.id == AOA_HID_ID_MOUSE) {
            report.movement = mouse_seen && report.bytes[0] == last_mouse[0] &&
                report.bytes[1] == last_mouse[1];
        } else if (report.id == OTG_HID_ID_TOUCH) {
            report.movement = ble_drag_motion(last_touch.data(), report.bytes.data());
        }
        if (report.movement && !reports.empty() && reports.back().movement &&
            reports.back().id == report.id &&
            reports.back().epoch == report.epoch &&
            reports.back().bytes[0] == report.bytes[0] &&
            reports.back().bytes[1] == report.bytes[1]) {
            reports.back() = report;
        } else {
            if (reports.size() == capacity) return false;
            reports.push_back(report);
        }
        if (report.id == AOA_HID_ID_MOUSE) { last_mouse = report.bytes; mouse_seen = true; }
        if (report.id == OTG_HID_ID_TOUCH) last_touch = report.bytes;
        return true;
    }
    bool empty() const { return reports.empty(); }
    size_t size() const { return reports.size(); }
    const Report& front() const { return reports.front(); }
    Report pop() { auto report = reports.front(); reports.pop_front(); return report; }
    void clear() { reports.clear(); mouse_seen = false; last_mouse = {}; last_touch = {}; }
};

/* Keep any already-issued notification outside this queue in flight. The
 * worker must finish it before these releases; no old queued press survives. */
inline void queue_releases(Queue& queue,
                           std::array<uint8_t, OTG_REPORT_MAX_SIZE> mouse,
                           std::array<uint8_t, OTG_REPORT_MAX_SIZE> touch,
                           uint64_t epoch, bool can_send)
{
    queue.clear();
    if (!can_send) return;
    mouse[OTG_POINTER_BUTTONS_OFFSET] = 0;
    mouse[OTG_POINTER_PADDING_OFFSET] = mouse[OTG_POINTER_PADDING_OFFSET + 1] = 0;
    mouse[OTG_POINTER_WHEEL_OFFSET] = mouse[OTG_POINTER_PAN_OFFSET] = 0;
    mouse[0] &= 2 | OTG_HID_POINTER_STYLUS_IN_RANGE;
    queue.push({1, {}, false, epoch});
    touch[0] = 1;
    touch[1] = touch[7] = 0;
    queue.push({OTG_HID_ID_TOUCH, touch, false, epoch});
    queue.push({2, mouse, false, epoch});
    mouse[0] = 0;
    queue.push({2, mouse, false, epoch});
}

/* HOGP combines the application collections under unique Report References. */
inline bool append_descriptor(std::vector<uint8_t>& map,
    const uint8_t *desc, size_t size, uint8_t id)
{
    uint8_t collection[BLE_REPORT_MAP_MAX];
    const auto length = ble_hogp_descriptor(id, desc, size, collection);
    if (!length || map.size() + length > BLE_REPORT_MAP_MAX) return false;
    map.insert(map.end(), collection, collection + length);
    return true;
}

inline bool append_wheel_descriptor(std::vector<uint8_t>& map)
{
    uint8_t collection[BLE_REPORT_MAP_MAX];
    const auto length = ble_wheel_hogp_descriptor(collection);
    if (!length || map.size() + length > BLE_REPORT_MAP_MAX) return false;
    map.insert(map.end(), collection, collection + length);
    return true;
}
}
