"""Fake NetworkManager, BlueZ and UPower for testing without the hardware.

Run on a private bus that island-shell uses as its *system* bus (see
fake-system.sh). Objects, roughly as the real daemons expose them:

  NetworkManager: a Wi-Fi device with 4 access points ("CasaWiFi" is saved
    and active, "Cafe" is open, "Vecino" and "Oficina" are secured), an
    Ethernet device (eth0, plugged in, down) with a saved "Cable" profile, a
    VPN profile, an external docker0 profile; Activate/Deactivate/
    AddAndActivateConnection, Disconnect, RequestScan, profile GetSettings/
    Update/Delete, SaveHostname
  BlueZ: adapter hci0 (powered), "WH-1000XM4" headphones (paired,
    connected, 10% battery); discovery adds a "Xbox Controller"
  UPower: laptop battery at 12% discharging, the headphones at 10% and a
    gamepad at 80%

Every call is printed, so tests can check what the shell asked for.
"""
import dbus
import dbus.service
from dbus.mainloop.glib import DBusGMainLoop
from gi.repository import GLib

DBusGMainLoop(set_as_default=True)
bus = dbus.SessionBus()  # the private "system" bus
PROPS = "org.freedesktop.DBus.Properties"


def log(*args):
    print(*args, flush=True)


class Obj(dbus.service.Object):
    """An object with properties on any number of interfaces."""

    def __init__(self, path, props):
        super().__init__(bus, path)
        self.path = path
        self.props = props  # {interface: {name: value}}

    @dbus.service.method(PROPS, in_signature="ss", out_signature="v")
    def Get(self, iface, name):
        return self.props[iface][name]

    @dbus.service.method(PROPS, in_signature="s", out_signature="a{sv}")
    def GetAll(self, iface):
        return dbus.Dictionary(self.props.get(iface, {}), signature="sv")

    @dbus.service.method(PROPS, in_signature="ssv")
    def Set(self, iface, name, value):
        log("Set", self.path, iface, name, value)
        self.update(iface, **{name: value})

    @dbus.service.signal(PROPS, signature="sa{sv}as")
    def PropertiesChanged(self, iface, changed, invalidated):
        pass

    def update(self, iface, **changes):
        self.props[iface].update(changes)
        self.PropertiesChanged(iface, dbus.Dictionary(changes, signature="sv"), [])


O = dbus.ObjectPath
NM = "org.freedesktop.NetworkManager"
NMP = "/org/freedesktop/NetworkManager"
NONE = O("/")

aps = {}
for i, (ssid, strength, secured) in enumerate(
        [("CasaWiFi", 82, True), ("Cafe", 55, False), ("Vecino", 40, True), ("Oficina", 20, True)], 1):
    aps[ssid] = Obj(f"{NMP}/AccessPoint/{i}", {NM + ".AccessPoint": {
        "Ssid": dbus.ByteArray(ssid.encode()), "Strength": dbus.Byte(strength),
        "Flags": dbus.UInt32(1 if secured else 0), "WpaFlags": dbus.UInt32(0),
        "RsnFlags": dbus.UInt32(0x188 if secured else 0)}})


def ip4(path, address, prefix, gateway, dns):
    return Obj(path, {NM + ".IP4Config": {
        "AddressData": dbus.Array([dbus.Dictionary({"address": address, "prefix": dbus.UInt32(prefix)},
                                                   signature="sv")], signature="a{sv}"),
        "Gateway": gateway,
        "NameserverData": dbus.Array([dbus.Dictionary({"address": dns}, signature="sv")], signature="a{sv}")}})


wifi_ip = ip4(f"{NMP}/IP4Config/1", "192.168.1.42", 24, "192.168.1.1", "192.168.1.1")
eth_ip = ip4(f"{NMP}/IP4Config/2", "10.0.0.7", 8, "10.0.0.1", "1.1.1.1")

active = Obj(f"{NMP}/ActiveConnection/1", {NM + ".Connection.Active": {
    "Id": "CasaWiFi", "Type": "802-11-wireless", "Connection": O(f"{NMP}/Settings/1"),
    "Devices": dbus.Array([O(f"{NMP}/Devices/1")], signature="o")}})
eth_active = Obj(f"{NMP}/ActiveConnection/2", {NM + ".Connection.Active": {
    "Id": "Cable", "Type": "802-3-ethernet", "Connection": O(f"{NMP}/Settings/2"),
    "Devices": dbus.Array([O(f"{NMP}/Devices/2")], signature="o")}})


def active_list():
    out = []
    if wifi.props[NM + ".Device"]["State"] == 100:
        out.append(O(active.path))
    if eth.props[NM + ".Device"]["State"] == 100:
        out.append(O(eth_active.path))
    return dbus.Array(out, signature="o")


def refresh_root(**changes):
    root.update(NM, ActiveConnections=active_list(), **changes)


class WifiDevice(Obj):
    @dbus.service.method(NM + ".Device.Wireless", out_signature="ao")
    def GetAllAccessPoints(self):
        return dbus.Array([O(ap.path) for ap in aps.values()], signature="o")

    @dbus.service.method(NM + ".Device.Wireless", in_signature="a{sv}")
    def RequestScan(self, options):
        log("RequestScan")

    @dbus.service.method(NM + ".Device")
    def Disconnect(self):
        log("Disconnect")
        self.update(NM + ".Device.Wireless", ActiveAccessPoint=NONE)
        self.update(NM + ".Device", State=dbus.UInt32(30), ActiveConnection=NONE, Ip4Config=NONE)
        refresh_root(PrimaryConnection=NONE, PrimaryConnectionType="", State=dbus.UInt32(20))


class EthDevice(Obj):
    @dbus.service.method(NM + ".Device")
    def Disconnect(self):
        log("Disconnect eth0")
        eth_down()


wifi = device = WifiDevice(f"{NMP}/Devices/1", {
    NM + ".Device": {"DeviceType": dbus.UInt32(2), "Interface": "wlan0", "State": dbus.UInt32(100),
                     "ActiveConnection": O(active.path), "Ip4Config": O(wifi_ip.path), "Ip6Config": NONE,
                     "HwAddress": "AA:BB:CC:00:00:01", "Managed": True},
    NM + ".Device.Wireless": {"ActiveAccessPoint": O(aps["CasaWiFi"].path)}})
eth = EthDevice(f"{NMP}/Devices/2", {
    NM + ".Device": {"DeviceType": dbus.UInt32(1), "Interface": "eth0", "State": dbus.UInt32(30),
                     "ActiveConnection": NONE, "Ip4Config": NONE, "Ip6Config": NONE,
                     "HwAddress": "AA:BB:CC:00:00:02", "Managed": True},
    NM + ".Device.Wired": {"Speed": dbus.UInt32(1000), "Carrier": True}})

saved = {}  # id -> Connection
settings_obj = None


def ip_group():
    return {"method": "auto", "address-data": dbus.Array([], signature="a{sv}"),
            "dns": dbus.Array([], signature="u")}


class Connection(Obj):
    def __init__(self, path, conn_id, kind, ssid=None, secured=False, flags=0):
        super().__init__(path, {NM + ".Settings.Connection": {"Flags": dbus.UInt32(flags)}})
        self.id = conn_id
        self.settings = {"connection": {"id": conn_id, "type": kind, "uuid": f"uuid-{conn_id}"},
                         "ipv4": ip_group(), "ipv6": ip_group()}
        if ssid:
            self.settings["802-11-wireless"] = {"ssid": dbus.ByteArray(ssid.encode())}
            if secured:
                self.settings["802-11-wireless-security"] = {"key-mgmt": "wpa-psk"}
        if kind == "802-3-ethernet":
            self.settings["ipv4"]["dns"] = dbus.Array([dbus.UInt32(0x08080808)], signature="u")

    @dbus.service.method(NM + ".Settings.Connection", out_signature="a{sa{sv}}")
    def GetSettings(self):
        return dbus.Dictionary({k: dbus.Dictionary(v, signature="sv") for k, v in self.settings.items()},
                               signature="sa{sv}")

    @dbus.service.method(NM + ".Settings.Connection", in_signature="a{sa{sv}}")
    def Update(self, settings):
        ip = settings.get("ipv4", {})
        addr = [f"{a['address']}/{int(a['prefix'])}" for a in ip.get("address-data", [])]
        psk = settings.get("802-11-wireless-security", {}).get("psk", "")
        log("Update", self.id, "->", settings["connection"]["id"],
            "autoconnect=" + str(bool(settings["connection"].get("autoconnect", True))),
            "ipv4=" + str(ip.get("method")), "addr=" + ",".join(addr),
            "gw=" + str(ip.get("gateway", "")), "dns=" + ",".join(str(d) for d in ip.get("dns-data", [])),
            "legacy=" + str("addresses" in ip or "dns" in ip),
            "ipv6=" + str(settings.get("ipv6", {}).get("method")),
            "psk=" + ("set" if psk else "none"))
        self.settings = {k: dict(v) for k, v in settings.items()}
        self.id = str(settings["connection"]["id"])
        self.Updated()

    @dbus.service.method(NM + ".Settings.Connection")
    def Delete(self):
        log("Delete", self.id)
        key = next(k for k, c in saved.items() if c is self)
        del saved[key]
        settings_obj.ConnectionRemoved(O(self.path))
        self.remove_from_connection()

    @dbus.service.signal(NM + ".Settings.Connection")
    def Updated(self):
        pass


def add_saved(conn_id, kind, **kw):
    saved[conn_id] = Connection(f"{NMP}/Settings/{len(saved) + 1 + len(removed)}", conn_id, kind, **kw)
    return saved[conn_id]


removed = []
add_saved("CasaWiFi", "802-11-wireless", ssid="CasaWiFi", secured=True)
add_saved("Cable", "802-3-ethernet")
add_saved("docker0", "bridge", flags=0x8)  # external: the shell hides it
add_saved("Oficina VPN", "vpn")


class Settings(Obj):
    @dbus.service.method(NM + ".Settings", out_signature="ao")
    def ListConnections(self):
        return dbus.Array([O(c.path) for c in saved.values()], signature="o")

    @dbus.service.method(NM + ".Settings", in_signature="s")
    def SaveHostname(self, name):
        log("SaveHostname", name)
        self.update(NM + ".Settings", Hostname=name)

    @dbus.service.signal(NM + ".Settings", signature="o")
    def ConnectionRemoved(self, path):
        pass


settings_obj = Settings(f"{NMP}/Settings", {NM + ".Settings": {"Hostname": "fakehost"}})


def ssid_of(conn):
    return bytes(conn.settings.get("802-11-wireless", {}).get("ssid", b"")).decode()


def activate(ssid):
    conn = next(c for c in saved.values() if ssid_of(c) == ssid)
    active.update(NM + ".Connection.Active", Id=conn.id, Connection=O(conn.path))
    wifi.update(NM + ".Device.Wireless", ActiveAccessPoint=O(aps[ssid].path))
    wifi.update(NM + ".Device", State=dbus.UInt32(100), ActiveConnection=O(active.path),
                Ip4Config=O(wifi_ip.path))
    refresh_root(PrimaryConnection=O(active.path), PrimaryConnectionType="802-11-wireless",
                 State=dbus.UInt32(70))


def eth_up():
    eth.update(NM + ".Device", State=dbus.UInt32(100), ActiveConnection=O(eth_active.path),
               Ip4Config=O(eth_ip.path))
    refresh_root(PrimaryConnection=O(eth_active.path), PrimaryConnectionType="802-3-ethernet",
                 State=dbus.UInt32(70))


def eth_down():
    eth.update(NM + ".Device", State=dbus.UInt32(30), ActiveConnection=NONE, Ip4Config=NONE)
    refresh_root(PrimaryConnection=NONE, PrimaryConnectionType="", State=dbus.UInt32(20))


class Root(Obj):
    @dbus.service.method(NM, in_signature="ooo", out_signature="o")
    def ActivateConnection(self, connection, dev, specific):
        cable = saved.get("Cable")
        if connection == "/" or (cable and connection == cable.path):
            log("ActivateConnection", "Cable" if connection != "/" else "auto", dev)
            eth_up()
            return O(eth_active.path)
        conn = next(c for c in saved.values() if c.path == connection)
        log("ActivateConnection", conn.id)
        if ssid_of(conn):
            activate(ssid_of(conn))
        return O(active.path)

    @dbus.service.method(NM, in_signature="o")
    def DeactivateConnection(self, path):
        log("DeactivateConnection", path)
        if path == eth_active.path:
            eth_down()

    @dbus.service.method(NM, in_signature="a{sa{sv}}oo", out_signature="oo")
    def AddAndActivateConnection(self, settings, dev, ap):
        ssid = bytes(settings["802-11-wireless"]["ssid"]).decode()
        psk = settings.get("802-11-wireless-security", {}).get("psk", "")
        hidden = bool(settings["802-11-wireless"].get("hidden", False))
        log("AddAndActivateConnection", ssid, "psk=" + ("set" if psk else "none"), "hidden=" + str(hidden))
        if hidden:
            add_saved(ssid, "802-11-wireless", ssid=ssid, secured=bool(psk))
            return O(saved[ssid].path), O(active.path)
        if ssid != "Cafe" and psk != "secreto":
            raise dbus.DBusException("Secrets were required, but not provided",
                                     name="org.freedesktop.NetworkManager.AgentManager.NoSecrets")
        add_saved(ssid, "802-11-wireless", ssid=ssid, secured=bool(psk))
        activate(ssid)
        return O(saved[ssid].path), O(active.path)


root = Root(NMP, {NM: {
    "WirelessEnabled": True, "WirelessHardwareEnabled": True, "State": dbus.UInt32(70),
    "PrimaryConnection": O(active.path), "PrimaryConnectionType": "802-11-wireless",
    "ActiveConnections": dbus.Array([O(active.path)], signature="o"),
    "AllDevices": dbus.Array([O(wifi.path), O(eth.path)], signature="o")}})

# ---- BlueZ -----------------------------------------------------------------

BZ = "org.bluez"
OM = "org.freedesktop.DBus.ObjectManager"
bt_objects = {}


class BtDevice(Obj):
    @dbus.service.method(BZ + ".Device1")
    def Connect(self):
        log("Bluetooth Connect", self.props[BZ + ".Device1"]["Alias"])
        self.update(BZ + ".Device1", Connected=True)

    @dbus.service.method(BZ + ".Device1")
    def Disconnect(self):
        log("Bluetooth Disconnect", self.props[BZ + ".Device1"]["Alias"])
        self.update(BZ + ".Device1", Connected=False)

    @dbus.service.method(BZ + ".Device1")
    def Pair(self):
        log("Bluetooth Pair", self.props[BZ + ".Device1"]["Alias"])
        self.update(BZ + ".Device1", Paired=True)


class Adapter(Obj):
    @dbus.service.method(BZ + ".Adapter1")
    def StartDiscovery(self):
        log("StartDiscovery")
        self.update(BZ + ".Adapter1", Discovering=True)
        GLib.timeout_add(800, add_controller)

    @dbus.service.method(BZ + ".Adapter1")
    def StopDiscovery(self):
        log("StopDiscovery")
        self.update(BZ + ".Adapter1", Discovering=False)


class Manager(dbus.service.Object):
    def __init__(self):
        super().__init__(bus, "/")

    @dbus.service.method(OM, out_signature="a{oa{sa{sv}}}")
    def GetManagedObjects(self):
        return {O(p): o.props for p, o in bt_objects.items()}

    @dbus.service.signal(OM, signature="oa{sa{sv}}")
    def InterfacesAdded(self, path, interfaces):
        pass


manager = Manager()
bt_objects["/org/bluez/hci0"] = Adapter("/org/bluez/hci0", {BZ + ".Adapter1": {
    "Powered": True, "Discovering": False, "Alias": "PC"}})
bt_objects["/org/bluez/hci0/dev_AA"] = BtDevice("/org/bluez/hci0/dev_AA", {
    BZ + ".Device1": {"Alias": "WH-1000XM4", "Icon": "audio-headphones", "Paired": True, "Connected": True},
    BZ + ".Battery1": {"Percentage": dbus.Byte(10)}})


def add_controller():
    path = "/org/bluez/hci0/dev_BB"
    if path not in bt_objects:
        bt_objects[path] = BtDevice(path, {BZ + ".Device1": {
            "Alias": "Xbox Controller", "Icon": "input-gaming", "Paired": False, "Connected": False}})
        manager.InterfacesAdded(O(path), bt_objects[path].props)
        log("InterfacesAdded Xbox Controller")
    return False

# ---- UPower ----------------------------------------------------------------

UP = "org.freedesktop.UPower"
UPD = UP + ".Device"


def up_device(path, **props):
    return Obj(path, {UPD: props})


display = up_device(f"/org/freedesktop/UPower/devices/DisplayDevice", Type=dbus.UInt32(2), IsPresent=True,
                    Percentage=12.0, State=dbus.UInt32(2), PowerSupply=True, Model="")
devices = [
    up_device("/org/freedesktop/UPower/devices/battery_BAT0", Type=dbus.UInt32(2), IsPresent=True,
              Percentage=12.0, State=dbus.UInt32(2), PowerSupply=True, Model="BAT0"),
    up_device("/org/freedesktop/UPower/devices/headset_dev_AA", Type=dbus.UInt32(19), IsPresent=True,
              Percentage=10.0, State=dbus.UInt32(2), PowerSupply=False, Model="WH-1000XM4"),
    up_device("/org/freedesktop/UPower/devices/gaming_input_1", Type=dbus.UInt32(12), IsPresent=True,
              Percentage=80.0, State=dbus.UInt32(2), PowerSupply=False, Model="DualSense"),
]


class UPowerRoot(Obj):
    @dbus.service.method(UP, out_signature="ao")
    def EnumerateDevices(self):
        return dbus.Array([O(d.path) for d in devices], signature="o")


UPowerRoot("/org/freedesktop/UPower", {UP: {"OnBattery": True}})

names = [dbus.service.BusName(n, bus) for n in (NM, BZ, UP)]
log("fake system services ready")
GLib.MainLoop().run()
