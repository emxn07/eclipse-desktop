/* minimize-client: a window that asks to be minimised after a second, the way Electron and
 * Chromium do (unconditionally, whatever the compositor says it supports), then waits.
 * Test tool only (see minimize-test.sh); never installed. Prints each configure it gets.
 */
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <poll.h>
#include <unistd.h>
#include <wayland-client.h>

#include "xdg-shell-client-protocol.h"

static struct wl_compositor* comp;
static struct wl_shm*        shm;
static struct xdg_wm_base*   wm;
static int                   configured;

static void global(void* d, struct wl_registry* r, uint32_t n, const char* i, uint32_t v) {
    if (!strcmp(i, wl_compositor_interface.name)) comp = wl_registry_bind(r, n, &wl_compositor_interface, 4);
    else if (!strcmp(i, wl_shm_interface.name)) shm = wl_registry_bind(r, n, &wl_shm_interface, 1);
    else if (!strcmp(i, xdg_wm_base_interface.name)) wm = wl_registry_bind(r, n, &xdg_wm_base_interface, 1);
}
static void global_remove(void* d, struct wl_registry* r, uint32_t n) {}
static const struct wl_registry_listener reg_l = {global, global_remove};
static void ping(void* d, struct xdg_wm_base* b, uint32_t s) { xdg_wm_base_pong(b, s); }
static const struct xdg_wm_base_listener wm_l = {ping};
static void surf_conf(void* d, struct xdg_surface* s, uint32_t serial) {
    xdg_surface_ack_configure(s, serial);
    configured = 1;
}
static const struct xdg_surface_listener surf_l = {surf_conf};
static void top_conf(void* d, struct xdg_toplevel* t, int32_t w, int32_t h, struct wl_array* states) {
    printf("configure %dx%d states:", w, h);
    uint32_t* s;
    wl_array_for_each(s, states) printf(" %u", *s);
    printf("\n");
    fflush(stdout);
}
static void top_close(void* d, struct xdg_toplevel* t) {}
static const struct xdg_toplevel_listener top_l = {top_conf, top_close};

int main(void) {
    struct wl_display* dpy = wl_display_connect(NULL);
    if (!dpy) return 1;
    struct wl_registry* reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &reg_l, NULL);
    wl_display_roundtrip(dpy);
    if (!comp || !shm || !wm) return 1;
    xdg_wm_base_add_listener(wm, &wm_l, NULL);
    struct wl_surface*   surf = wl_compositor_create_surface(comp);
    struct xdg_surface*  xs   = xdg_wm_base_get_xdg_surface(wm, surf);
    struct xdg_toplevel* top  = xdg_surface_get_toplevel(xs);
    xdg_surface_add_listener(xs, &surf_l, NULL);
    xdg_toplevel_add_listener(top, &top_l, NULL);
    xdg_toplevel_set_title(top, "minimize-test");
    xdg_toplevel_set_app_id(top, "minimize-test");
    wl_surface_commit(surf);
    while (!configured) wl_display_dispatch(dpy);

    const int w = 300, h = 200, stride = w * 4;
    int       fd = memfd_create("buf", MFD_CLOEXEC);
    if (ftruncate(fd, stride * h) < 0) return 1;
    uint32_t* px = mmap(NULL, stride * h, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    for (int i = 0; i < w * h; i++) px[i] = 0xff3366cc;
    struct wl_shm_pool* pool = wl_shm_create_pool(shm, fd, stride * h);
    struct wl_buffer*   buf  = wl_shm_pool_create_buffer(pool, 0, w, h, stride, WL_SHM_FORMAT_XRGB8888);
    wl_surface_attach(surf, buf, 0, 0);
    wl_surface_commit(surf);
    wl_display_roundtrip(dpy);
    printf("mapped\n");
    fflush(stdout);

    sleep(1);
    xdg_toplevel_set_minimized(top);
    wl_display_flush(dpy);
    printf("asked to be minimised\n");
    fflush(stdout);

    time_t end = time(NULL) + 8;
    while (time(NULL) < end) {
        struct pollfd p = {wl_display_get_fd(dpy), POLLIN, 0};
        wl_display_flush(dpy);
        if (poll(&p, 1, 200) > 0) wl_display_dispatch(dpy);
        else wl_display_dispatch_pending(dpy);
    }
    return 0;
}
