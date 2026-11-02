"""Fake MPRIS player for tests: fakeplayer.py [SECONDS] [NAME] [--no-skip].

Owns org.mpris.MediaPlayer2.NAME (default "fake"), plays "Clair de Lune" at
1:35, and prints PlayPause / Next / Previous calls. Next and Previous move
through a few tracks. --no-skip reports CanGoNext/CanGoPrevious false, like a
browser video.
"""
import sys

import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

PLAYER = "org.mpris.MediaPlayer2.Player"
DBusGMainLoop(set_as_default=True)
ARGS = [a for a in sys.argv[1:] if not a.startswith("--")]
SECONDS = int(ARGS[0]) if ARGS else 20
NAME = ARGS[1] if len(ARGS) > 1 else "fake"
SKIP = "--no-skip" not in sys.argv
TRACKS = [("Clair de Lune", "Claude Debussy"), ("Gymnopedie No. 1", "Erik Satie"),
          ("Spiegel im Spiegel", "Arvo Part")]


class Player(dbus.service.Object):
    def __init__(self, bus):
        super().__init__(bus, "/org/mpris/MediaPlayer2")
        self.status = "Playing"
        self.track = 0

    def metadata(self):
        return dbus.Dictionary({
            "mpris:trackid": dbus.ObjectPath(f"/t/{self.track}"),
            "xesam:title": TRACKS[self.track][0],
            "xesam:artist": dbus.Array([TRACKS[self.track][1]], signature="s"),
            "mpris:length": dbus.Int64(312_000_000),
        }, signature="sv")

    def player(self):
        return {"PlaybackStatus": self.status, "Metadata": self.metadata(),
                "Position": dbus.Int64(95_000_000), "Rate": 1.0, "CanGoNext": SKIP,
                "CanGoPrevious": SKIP, "CanSeek": True, "CanControl": True,
                "CanPlay": True, "CanPause": True}

    def root(self):
        return {"Identity": "FakePlayer" if NAME == "fake" else NAME, "DesktopEntry": NAME}

    @dbus.service.method("org.freedesktop.DBus.Properties", in_signature="ss", out_signature="v")
    def Get(self, interface, prop):
        return (self.player() if interface == PLAYER else self.root())[prop]

    @dbus.service.method("org.freedesktop.DBus.Properties", in_signature="s", out_signature="a{sv}")
    def GetAll(self, interface):
        return self.player() if interface == PLAYER else self.root()

    @dbus.service.signal("org.freedesktop.DBus.Properties", signature="sa{sv}as")
    def PropertiesChanged(self, interface, changed, invalidated):
        pass

    @dbus.service.method(PLAYER)
    def PlayPause(self):
        self.status = "Paused" if self.status == "Playing" else "Playing"
        print("PlayPause ->", self.status, flush=True)
        self.PropertiesChanged(PLAYER, {"PlaybackStatus": self.status}, [])

    @dbus.service.method(PLAYER)
    def Next(self):
        self.skip(1)
        print("Next ->", TRACKS[self.track][0], flush=True)

    @dbus.service.method(PLAYER)
    def Previous(self):
        self.skip(-1)
        print("Previous ->", TRACKS[self.track][0], flush=True)

    def skip(self, step):
        if not SKIP:
            return
        self.track = (self.track + step) % len(TRACKS)
        self.PropertiesChanged(PLAYER, {"Metadata": self.metadata()}, [])


bus = dbus.SessionBus()
name = dbus.service.BusName(f"org.mpris.MediaPlayer2.{NAME}", bus)
player = Player(bus)
loop = GLib.MainLoop()
GLib.timeout_add(SECONDS * 1000, loop.quit)
loop.run()
