/* SPDX-License-Identifier: MIT */
#ifndef NTNATIVE_WHEEL_DIAGNOSTIC_H
#define NTNATIVE_WHEEL_DIAGNOSTIC_H
#include <stdbool.h>
#include <stdint.h>
/* Native host fixture diagnostics, not exported to PE. Owner thread only.
 * Observations are bounded and contain no guest data or host paths. */
struct nt_wheel_axis_trace {
    int delta, attempted, converted, suppressed, enqueued;
    int x,y,screen_x,screen_y;
    uint32_t conversion_error;
};
struct nt_wheel_trace {
    uint32_t target, last_id;
    unsigned polls, polled, poll_empty, seen, matched;
    int enabled, popup, direction, x,y;
    uint32_t event_type,which;
    unsigned queue_before,queue_after;
    bool queue_overflow;
    struct nt_wheel_axis_trace vertical,horizontal;
};
bool nt_runtime_wheel_trace_begin(uint32_t target);
bool nt_runtime_wheel_trace_end(struct nt_wheel_trace *out);
#endif
