/* A pointer for tests, through wlr-virtual-pointer (the compositor treats it like a mouse).
 * Test tool only; never installed.
 *
 *   pointerdrag W H drag X1 Y1 X2 Y2   press the left button at (X1, Y1), move to (X2, Y2) in
 *                                      small steps, let go
 *   pointerdrag W H click X Y          a left click at (X, Y)
 *   pointerdrag W H move X Y           only move there (motion, as a mouse sends; a warp may send none)
 *
 * W x H is the size of the whole screen layout, in the same (logical) units as the points.
 */
#define _GNU_SOURCE
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <wayland-client.h>

#include "wlr-virtual-pointer-unstable-v1-client-protocol.h"

static struct wl_seat*                          seat;
static struct zwlr_virtual_pointer_manager_v1* manager;

static void global(void* d, struct wl_registry* r, uint32_t name, const char* iface, uint32_t v) {
    (void)d;
    if (!strcmp(iface, wl_seat_interface.name)) seat = wl_registry_bind(r, name, &wl_seat_interface, 1);
    else if (!strcmp(iface, zwlr_virtual_pointer_manager_v1_interface.name))
        manager = wl_registry_bind(r, name, &zwlr_virtual_pointer_manager_v1_interface, 1);
    (void)v;
}
static void global_remove(void* d, struct wl_registry* r, uint32_t name) { (void)d, (void)r, (void)name; }
static const struct wl_registry_listener listener = {global, global_remove};

static struct wl_display*               dpy;
static struct zwlr_virtual_pointer_v1* ptr;
static uint32_t                         t = 1000, W, H;

static void move_to(double x, double y) {
    zwlr_virtual_pointer_v1_motion_absolute(ptr, t += 8, (uint32_t)x, (uint32_t)y, W, H);
    zwlr_virtual_pointer_v1_frame(ptr);
    wl_display_roundtrip(dpy);
    usleep(16000);
}
static uint32_t which = BTN_LEFT;
static void button(int down) {
    zwlr_virtual_pointer_v1_button(ptr, t += 8, which, down ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED);
    zwlr_virtual_pointer_v1_frame(ptr);
    wl_display_roundtrip(dpy);
    usleep(30000);
}

int main(int argc, char** argv) {
    if (argc < 6) { fputs("usage: pointerdrag W H drag X1 Y1 X2 Y2 | pointerdrag W H click|rclick|move X Y\n", stderr); return 2; }
    dpy = wl_display_connect(NULL);
    if (!dpy) { fputs("pointerdrag: no compositor\n", stderr); return 1; }
    struct wl_registry* reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &listener, NULL);
    wl_display_roundtrip(dpy);
    if (!manager) { fputs("pointerdrag: the compositor has no virtual-pointer support\n", stderr); return 1; }
    ptr = zwlr_virtual_pointer_manager_v1_create_virtual_pointer(manager, seat);
    W = (uint32_t)atoi(argv[1]), H = (uint32_t)atoi(argv[2]);
    const double x1 = atof(argv[4]), y1 = atof(argv[5]);
    move_to(x1, y1);
    usleep(100000);
    if (!strcmp(argv[3], "rclick")) which = BTN_RIGHT;
    if (!strcmp(argv[3], "click") || !strcmp(argv[3], "rclick")) {
        button(1);
        button(0);
    } else if (!strcmp(argv[3], "drag") && argc >= 8) {
        const double x2 = atof(argv[6]), y2 = atof(argv[7]);
        button(1);
        for (int i = 1; i <= 20; i++) move_to(x1 + (x2 - x1) * i / 20, y1 + (y2 - y1) * i / 20);
        usleep(100000);
        button(0);
    }
    usleep(100000);
    zwlr_virtual_pointer_v1_destroy(ptr);
    wl_display_roundtrip(dpy);
    return 0;
}
