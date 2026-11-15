#!/usr/bin/env python3
"""A stand-in tray app for testing the system tray: one icon and a small menu.

    tray-item.py [--pixmap] [--icon NAME]

It registers with whatever is the StatusNotifierWatcher (eclipsed, when the tray widget is
on the bar) and prints every request it receives, one per line. --pixmap sends raw pixels
instead of an icon name, the way Electron apps do. Choosing "Quit" from its menu ends it.
"""
import sys

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

ITEM = "org.kde.StatusNotifierItem"
MENU = "com.canonical.dbusmenu"
pixmap = "--pixmap" in sys.argv
icon = sys.argv[sys.argv.index("--icon") + 1] if "--icon" in sys.argv else "firefox"


def say(*words):
    print(*words, flush=True)


class Item(dbus.service.Object):
    def props(self):
        p = {"Id": "eclipse-test", "Title": "Eclipse test item", "Status": "Active", "Category": "ApplicationStatus",
             "Menu": dbus.ObjectPath("/MenuBar"), "ItemIsMenu": False, "IconName": "" if pixmap else icon}
        if pixmap:  # 24x24, opaque orange with a transparent border: A R G B bytes, top row first
            px = bytearray()
            for y in range(24):
                for x in range(24):
                    inside = 3 <= x < 21 and 3 <= y < 21
                    px += bytes((255, 250, 140, 30) if inside else (0, 0, 0, 0))
            p["IconPixmap"] = dbus.Array([dbus.Struct((dbus.Int32(24), dbus.Int32(24), dbus.ByteArray(bytes(px))))], signature="(iiay)")
        return p

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        say("GetAll", iface)
        return self.props()

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="ss", out_signature="v")
    def Get(self, iface, prop):
        return self.props()[prop]

    @dbus.service.method(ITEM, in_signature="ii")
    def Activate(self, x, y):
        say("Activate", x, y)

    @dbus.service.method(ITEM, in_signature="ii")
    def SecondaryActivate(self, x, y):
        say("SecondaryActivate", x, y)

    @dbus.service.method(ITEM, in_signature="ii")
    def ContextMenu(self, x, y):
        say("ContextMenu", x, y)

    @dbus.service.method(ITEM, in_signature="is")
    def Scroll(self, delta, orientation):
        say("Scroll", delta, orientation)


TREE = {
    0: [(1, {"label": "_Open the window"}),
        (2, {"label": "Show _notifications", "toggle-type": "checkmark", "toggle-state": dbus.Int32(1)}),
        (3, {"type": "separator"}),
        (4, {"label": "More", "children-display": "submenu"}),
        (5, {"label": "Not available right now", "enabled": False}),
        (6, {"label": "_Quit"})],
    4: [(41, {"label": "First thing"}), (42, {"label": "Second__thing"})],
}


class Menu(dbus.service.Object):
    @dbus.service.method(MENU, in_signature="iias", out_signature="u(ia{sv}av)")
    def GetLayout(self, parent, depth, names):
        say("GetLayout", parent)
        kids = [dbus.Struct((dbus.Int32(i), dbus.Dictionary(p, signature="sv"), dbus.Array([], signature="v")), signature="ia{sv}av")
                for i, p in TREE.get(int(parent), [])]
        return dbus.UInt32(1), dbus.Struct((dbus.Int32(parent), dbus.Dictionary({}, signature="sv"), dbus.Array(kids, signature="v")),
                                           signature="ia{sv}av")

    @dbus.service.method(MENU, in_signature="i", out_signature="b")
    def AboutToShow(self, ident):
        return False

    @dbus.service.method(MENU, in_signature="isvu")
    def Event(self, ident, kind, data, timestamp):
        say("Event", int(ident), kind)
        if int(ident) == 6:
            GLib.idle_add(loop.quit)


DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
item, menu = Item(bus, "/StatusNotifierItem"), Menu(bus, "/MenuBar")
loop = GLib.MainLoop()
try:
    bus.call_blocking("org.kde.StatusNotifierWatcher", "/StatusNotifierWatcher", "org.kde.StatusNotifierWatcher",
                      "RegisterStatusNotifierItem", "s", (bus.get_unique_name(),))
except dbus.DBusException as e:
    sys.exit(f"tray-item: no tray to register with ({e.get_dbus_name()})")
say("registered", bus.get_unique_name())
loop.run()
