/* typekeys: type text into the compositor named by WAYLAND_DISPLAY, through a virtual
 * keyboard. Test tool only (see lock-test.sh); never installed.
 *
 *   typekeys "hello" enter      words are typed; "enter", "backspace", "escape", "up", "down" are keys
 */
#define _GNU_SOURCE
#include <fcntl.h>
#include <linux/input-event-codes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <wayland-client.h>
#include <xkbcommon/xkbcommon.h>

#include "virtual-keyboard-unstable-v1-client-protocol.h"

static struct wl_seat*                          seat;
static struct zwp_virtual_keyboard_manager_v1* manager;

static void global(void* d, struct wl_registry* r, uint32_t name, const char* iface, uint32_t v) {
    if (!strcmp(iface, wl_seat_interface.name) && !seat) seat = wl_registry_bind(r, name, &wl_seat_interface, 1);
    else if (!strcmp(iface, zwp_virtual_keyboard_manager_v1_interface.name))
        manager = wl_registry_bind(r, name, &zwp_virtual_keyboard_manager_v1_interface, 1);
}
static void global_remove(void* d, struct wl_registry* r, uint32_t name) {}
static const struct wl_registry_listener listener = {global, global_remove};

static int keycode(char c) {
    static const char* rows[] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
    static const int   first[] = {KEY_1, KEY_Q, KEY_A, KEY_Z};
    for (int r = 0; r < 4; r++) {
        const char* p = strchr(rows[r], c);
        if (p && c) return first[r] + (int)(p - rows[r]);
    }
    return c == ' ' ? KEY_SPACE : c == '/' ? KEY_SLASH : c == '.' ? KEY_DOT : c == '-' ? KEY_MINUS : -1;
}

int main(int argc, char** argv) {
    struct wl_display* dpy = wl_display_connect(NULL);
    if (!dpy) { fputs("typekeys: no compositor\n", stderr); return 1; }
    struct wl_registry* reg = wl_display_get_registry(dpy);
    wl_registry_add_listener(reg, &listener, NULL);
    wl_display_roundtrip(dpy);
    if (!seat || !manager) { fputs("typekeys: the compositor has no virtual-keyboard support\n", stderr); return 1; }

    struct xkb_context* ctx = xkb_context_new(XKB_CONTEXT_NO_FLAGS);
    struct xkb_rule_names names = {.layout = "us"};
    struct xkb_keymap* map = xkb_keymap_new_from_names(ctx, &names, XKB_KEYMAP_COMPILE_NO_FLAGS);
    char*  text = xkb_keymap_get_as_string(map, XKB_KEYMAP_FORMAT_TEXT_V1);
    size_t size = strlen(text) + 1;
    int    fd   = memfd_create("keymap", MFD_CLOEXEC);
    if (fd < 0 || write(fd, text, size) != (ssize_t)size) return 1;

    struct zwp_virtual_keyboard_v1* kb = zwp_virtual_keyboard_manager_v1_create_virtual_keyboard(manager, seat);
    zwp_virtual_keyboard_v1_keymap(kb, WL_KEYBOARD_KEYMAP_FORMAT_XKB_V1, fd, (uint32_t)size);
    wl_display_roundtrip(dpy);

    uint32_t t = 1000;
    for (int i = 1; i < argc; i++) {
        int single = !strcmp(argv[i], "enter") ? KEY_ENTER : !strcmp(argv[i], "backspace") ? KEY_BACKSPACE
                   : !strcmp(argv[i], "escape") ? KEY_ESC : !strcmp(argv[i], "down") ? KEY_DOWN : !strcmp(argv[i], "up") ? KEY_UP : -1;
        for (const char* p = argv[i]; single >= 0 ? p == argv[i] : *p; p++) {
            int code = single >= 0 ? single : keycode(*p);
            if (code < 0) continue;
            zwp_virtual_keyboard_v1_key(kb, t += 10, (uint32_t)code, WL_KEYBOARD_KEY_STATE_PRESSED);
            zwp_virtual_keyboard_v1_key(kb, t += 10, (uint32_t)code, WL_KEYBOARD_KEY_STATE_RELEASED);
            wl_display_roundtrip(dpy);
            usleep(15000);
        }
    }
    wl_display_roundtrip(dpy);
    usleep(50000);
    return 0;
}
