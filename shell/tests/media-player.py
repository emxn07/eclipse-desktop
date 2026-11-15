#!/usr/bin/env python3
"""A stand-in media player for testing the media panel: speaks MPRIS on the session bus.

    media-player.py NAME TITLE ARTIST ART_URL [--paused]

Prints every command it receives (PlayPause, Next, Previous), one per line.
"""
import sys

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

name, title, artist, art = sys.argv[1:5]
state = {"status": "Paused" if "--paused" in sys.argv else "Playing"}
ROOT, PLAYER = "org.mpris.MediaPlayer2", "org.mpris.MediaPlayer2.Player"


class Player(dbus.service.Object):
    def props(self, iface):
        if iface == ROOT:
            return {"Identity": name, "CanQuit": False, "CanRaise": False, "HasTrackList": False}
        return {"PlaybackStatus": state["status"], "CanPlay": True, "CanPause": True, "CanGoNext": True, "CanGoPrevious": True,
                "Metadata": dbus.Dictionary({"xesam:title": title, "xesam:artist": dbus.Array([artist], signature="s"),
                                             "mpris:artUrl": art, "mpris:trackid": dbus.ObjectPath("/track/1")}, signature="sv")}

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="ss", out_signature="v")
    def Get(self, iface, prop):
        return self.props(iface)[prop]

    @dbus.service.method(dbus.PROPERTIES_IFACE, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        return self.props(iface)

    @dbus.service.method(PLAYER)
    def PlayPause(self):
        state["status"] = "Paused" if state["status"] == "Playing" else "Playing"
        print("PlayPause ->", state["status"], flush=True)

    @dbus.service.method(PLAYER)
    def Next(self):
        print("Next", flush=True)

    @dbus.service.method(PLAYER)
    def Previous(self):
        print("Previous", flush=True)


DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()
keep = dbus.service.BusName("org.mpris.MediaPlayer2.eclipsetest_" + name.lower().replace(" ", "_"), bus)
Player(bus, "/org/mpris/MediaPlayer2")
print("ready", flush=True)
GLib.MainLoop().run()
