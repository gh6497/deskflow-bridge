/* Relative-mode edge pinning. Models Android's pointer
 * (screen clamp + speed-dependent gain) behind a mock transport and checks
 * that the device pointer ends on the edge the Deskflow server clamped to.
 * SPDX-License-Identifier: Apache-2.0 */
#include "bridge.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x);exit(1);}} while(0)
#define W 1080
#define H 2340

/* Device pointer: gain 3 for fast reports (|d| >= 64), 1 for slow ones, clamped to the screen. */
static int rx, ry, nreports, sum_x, sum_y, buttons_missing, wheel;
static int gain(int d) { return abs(d) >= 64 ? 3 : 1; }
static int clampi(int v, int hi) { return v < 0 ? 0 : v > hi ? hi : v; }
static int expect_buttons;

bool aoa_hid_init(struct aoa_hid *a){memset(a,0,sizeof(*a));return true;}
bool aoa_hid_open(struct aoa_hid *a,const char *s){(void)a;(void)s;return true;}
void aoa_hid_destroy(struct aoa_hid *a){(void)a;}
bool aoa_hid_register(struct aoa_hid *a,uint16_t id,const uint8_t *d,uint16_t s){(void)d;(void)s;a->registered|=1U<<id;return true;}
bool aoa_hid_unregister_all(struct aoa_hid *a){a->registered=0;return true;}
bool aoa_hid_poll(struct aoa_hid *a){(void)a;return true;}
bool aoa_hid_is_disconnected(const struct aoa_hid *a){(void)a;return false;}
bool aoa_hid_send(struct aoa_hid *a,uint16_t id,const uint8_t *d,uint16_t size)
{
    (void)a;
    if (id != AOA_HID_ID_MOUSE || size != AOA_MOUSE_REPORT_SIZE) return true;
    int dx = (int8_t)d[1], dy = (int8_t)d[2];
    rx = clampi(rx + dx * gain(dx), W - 1);
    ry = clampi(ry + dy * gain(dy), H - 1);
    sum_x += dx; sum_y += dy; nreports++; wheel += (int8_t)d[3];
    if (expect_buttons && !(d[0] & 1) && (dx || dy)) buttons_missing++;
    return true;
}

static void open_at(struct otg_bridge *b, int x, int y)
{
    CHECK(!otg_bridge_open(b, "mock", W, H, OTG_MOUSE_RELATIVE));
    otg_bridge_enter(b, x, y, 0);
    sum_x = sum_y = nreports = buttons_missing = wheel = 0;
    expect_buttons = 0;
}

/* Walk the logical (server) position in slow steps, as a Deskflow server does. */
static void walk(struct otg_bridge *b, int x0, int y0, int x1, int y1, int step)
{
    int x = x0, y = y0;
    while (x != x1 || y != y1) {
        x += abs(x1 - x) < step ? x1 - x : (x1 > x ? step : -step);
        y += abs(y1 - y) < step ? y1 - y : (y1 > y ? step : -step);
        otg_bridge_mouse_move(b, (int16_t)x, (int16_t)y);
    }
}

/* The fast entry warp overshoots, so the device pointer sits right of the logical one. */
static void test_left_edge_after_overshoot(void)
{
    struct otg_bridge b; open_at(&b, 200, 100);
    CHECK(rx > 200);
    walk(&b, 200, 100, 0, 100, 10);
    CHECK(rx == 0);
    otg_bridge_close(&b);
}

static void test_all_edges_and_corners(void)
{
    static const int pts[][2] = {{0,500},{W-1,500},{300,0},{300,H-1},{0,0},{W-1,0},{0,H-1},{W-1,H-1}};
    for (unsigned i = 0; i < sizeof(pts)/sizeof(pts[0]); ++i) {
        struct otg_bridge b; open_at(&b, 400, 800);
        walk(&b, 400, 800, pts[i][0], pts[i][1], 10);
        if (pts[i][0] == 0 || pts[i][0] == W - 1) CHECK(rx == pts[i][0]);
        if (pts[i][1] == 0 || pts[i][1] == H - 1) CHECK(ry == pts[i][1]);
        otg_bridge_close(&b);
    }
}

/* One DMMV is all the server sends once it clamps: arrival must pin by itself. */
static void test_single_event_arrival(void)
{
    struct otg_bridge b; open_at(&b, 600, 1000);
    otg_bridge_mouse_move(&b, 0, 1000);
    CHECK(rx == 0);
    otg_bridge_close(&b);
}

static void test_no_pin_in_interior(void)
{
    struct otg_bridge b; open_at(&b, 400, 800);
    walk(&b, 400, 800, 700, 1200, 10);
    CHECK(sum_x == 300 && sum_y == 400);
    otg_bridge_close(&b);
}

static void test_no_repeat_while_sliding_on_edge(void)
{
    struct otg_bridge b; open_at(&b, 5, 800);
    otg_bridge_mouse_move(&b, 0, 800);   /* arrival: pins */
    int x_after = sum_x;
    walk(&b, 0, 800, 0, 1200, 10);       /* slide: only y moves */
    CHECK(sum_x == x_after && sum_y == 400);
    otg_bridge_close(&b);
}

static void test_pin_is_bounded(void)
{
    struct otg_bridge b; open_at(&b, 5, 800);
    int before = nreports;
    otg_bridge_mouse_move(&b, 0, 800);
    CHECK(nreports - before <= (W + 126) / 127 + 1);  /* one short burst, once */
    otg_bridge_close(&b);
}

static void test_drag_keeps_button_and_wheel_untouched(void)
{
    struct otg_bridge b; open_at(&b, 200, 800);
    otg_bridge_mouse_button(&b, 1, true);
    expect_buttons = 1;
    walk(&b, 200, 800, 0, 800, 10);
    CHECK(buttons_missing == 0 && rx == 0);
    otg_bridge_mouse_button(&b, 1, false);
    otg_bridge_mouse_wheel(&b, 0, 120);
    CHECK(wheel == 1);
    otg_bridge_close(&b);
}

static void test_inactive_ignored(void)
{
    struct otg_bridge b; open_at(&b, 200, 800);
    otg_bridge_leave(&b);
    int before = nreports;
    otg_bridge_mouse_move(&b, 0, 800);
    CHECK(nreports == before);
    otg_bridge_close(&b);
}

int main(void)
{
    test_left_edge_after_overshoot();
    test_all_edges_and_corners();
    test_single_event_arrival();
    test_no_pin_in_interior();
    test_no_repeat_while_sliding_on_edge();
    test_pin_is_bounded();
    test_drag_keeps_button_and_wheel_untouched();
    test_inactive_ignored();
    puts("edge_pin: all tests passed");
    return 0;
}
