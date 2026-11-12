#include "network.h"

#include "dbusproperties.h"
#include "dbusutil.h"

#include <QCoreApplication>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusPendingCallWatcher>
#include <QDBusPendingReply>
#include <QDBusMetaType>
#include <QHostAddress>
#include <QJSEngine>
#include <QRegularExpression>
#include <QtEndian>

using NmSettings = QMap<QString, QVariantMap>;
Q_DECLARE_METATYPE(NmSettings)

namespace island {

namespace {
const QString kService = QStringLiteral("org.freedesktop.NetworkManager");
const QString kRootPath = QStringLiteral("/org/freedesktop/NetworkManager");
constexpr uint kStateConnectedSite = 60;
constexpr uint kDeviceTypeEthernet = 1;
constexpr uint kDeviceTypeWifi = 2;
const QString kSettingsPath = QStringLiteral("/org/freedesktop/NetworkManager/Settings");
// Settings.Connection Flags: profiles NetworkManager generated for devices
// it does not manage (docker bridges, tailscale, lo).
constexpr uint kFlagExternal = 0x8;
} // namespace

Network* Network::create(QQmlEngine*, QJSEngine*) {
    static auto* network = new Network(QCoreApplication::instance());
    QJSEngine::setObjectOwnership(network, QJSEngine::CppOwnership);
    return network;
}

Network::Network(QObject* parent) : QObject(parent) {
    qDBusRegisterMetaType<NmSettings>();
    qDBusRegisterMetaType<QList<QVariantMap>>();
    qDBusRegisterMetaType<QList<uint>>();
    qDBusRegisterMetaType<QList<QByteArray>>();
    m_networksDebounce.setSingleShot(true);
    m_networksDebounce.setInterval(300);
    connect(&m_networksDebounce, &QTimer::timeout, this, &Network::refreshNetworks);
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(50);
    connect(&m_debounce, &QTimer::timeout, this, &Network::sync);
    m_root = new DBusProperties(QDBusConnection::systemBus(), kService, kRootPath, kService, this);
    connect(m_root, &DBusProperties::changed, &m_debounce, qOverload<>(&QTimer::start));
    m_settings = new DBusProperties(QDBusConnection::systemBus(), kService, kSettingsPath,
                                    kService + QLatin1String(".Settings"), this);
    connect(m_settings, &DBusProperties::changed, &m_debounce, qOverload<>(&QTimer::start));
    auto bus = QDBusConnection::systemBus();
    const auto settingsIface = kService + QLatin1String(".Settings");
    bus.connect(kService, kSettingsPath, settingsIface, QStringLiteral("NewConnection"), this,
                SLOT(onSettingsSignal()));
    bus.connect(kService, kSettingsPath, settingsIface, QStringLiteral("ConnectionRemoved"), this,
                SLOT(onSettingsSignal()));
    bus.connect(kService, QString(), settingsIface + QLatin1String(".Connection"), QStringLiteral("Updated"),
                this, SLOT(onSettingsSignal()));
}

void Network::onSettingsSignal() {
    if (m_watching)
        m_networksDebounce.start();
}

QString Network::hostname() const {
    return m_settings->value(QStringLiteral("Hostname")).toString();
}

void Network::sync() {
    syncDevices();
    syncActive();
    emit changed();
    if (m_watching)
        m_networksDebounce.start();
}

void Network::setWatching(bool watching) {
    m_watchers = std::max(0, m_watchers + (watching ? 1 : -1));
    m_watching = m_watchers > 0;
    if (watching) {
        refreshNetworks();
        scan();
    }
}

void Network::syncDevices() {
    const auto paths = dbus::toPaths(m_root->value(QStringLiteral("AllDevices")));
    for (auto it = m_devices.begin(); it != m_devices.end();) {
        if (!paths.contains(it.key())) {
            it.value()->deleteLater();
            it = m_devices.erase(it);
        } else {
            ++it;
        }
    }
    for (const auto& path : paths) {
        if (m_devices.contains(path))
            continue;
        auto* dev = new DBusProperties(QDBusConnection::systemBus(), kService, path,
                                       kService + QLatin1String(".Device"), this);
        connect(dev, &DBusProperties::changed, &m_debounce, qOverload<>(&QTimer::start));
        m_devices.insert(path, dev);
    }
    m_hasWifi = std::ranges::any_of(m_devices, [](const DBusProperties* d) {
        return d->value(QStringLiteral("DeviceType")).toUInt() == kDeviceTypeWifi;
    });
}

void Network::syncActive() {
    const auto path = dbus::toPath(m_root->value(QStringLiteral("PrimaryConnection")));
    const bool none = path.isEmpty() || path == u"/";
    if (none) {
        delete m_active;
    } else if (!m_active || m_active->path() != path) {
        delete m_active;
        m_active = new DBusProperties(QDBusConnection::systemBus(), kService, path,
                                      kService + QLatin1String(".Connection.Active"), this);
        connect(m_active, &DBusProperties::changed, &m_debounce, qOverload<>(&QTimer::start));
    }
    syncWireless();
}

void Network::syncWireless() {
    QString devicePath;
    if (m_active && primaryType() == u"wifi") {
        const auto devices = dbus::toPaths(m_active->value(QStringLiteral("Devices")));
        devicePath = devices.value(0);
    }
    if (devicePath.isEmpty()) {
        delete m_wireless;
        delete m_ap;
        m_ssid.clear();
        m_strength = 0;
        return;
    }
    if (!m_wireless || m_wireless->path() != devicePath) {
        delete m_wireless;
        m_wireless = new DBusProperties(QDBusConnection::systemBus(), kService, devicePath,
                                        kService + QLatin1String(".Device.Wireless"), this);
        connect(m_wireless, &DBusProperties::changed, &m_debounce, qOverload<>(&QTimer::start));
    }
    const auto apPath = dbus::toPath(m_wireless->value(QStringLiteral("ActiveAccessPoint")));
    if (apPath.isEmpty() || apPath == u"/") {
        delete m_ap;
    } else if (!m_ap || m_ap->path() != apPath) {
        delete m_ap;
        m_ap = new DBusProperties(QDBusConnection::systemBus(), kService, apPath,
                                  kService + QLatin1String(".AccessPoint"), this);
        connect(m_ap, &DBusProperties::changed, &m_debounce, qOverload<>(&QTimer::start));
    }
    m_ssid = m_ap ? QString::fromUtf8(m_ap->value(QStringLiteral("Ssid")).toByteArray()) : QString();
    m_strength = m_ap ? static_cast<int>(m_ap->value(QStringLiteral("Strength")).toUInt()) : 0;
}

bool Network::available() const {
    return m_root->ready();
}

bool Network::connected() const {
    return m_root->value(QStringLiteral("State")).toUInt() >= kStateConnectedSite;
}

QString Network::primaryType() const {
    const auto type = m_root->value(QStringLiteral("PrimaryConnectionType")).toString();
    if (type.isEmpty())
        return {};
    if (type == u"802-11-wireless")
        return QStringLiteral("wifi");
    if (type == u"802-3-ethernet")
        return QStringLiteral("ethernet");
    if (type == u"vpn" || type == u"wireguard")
        return QStringLiteral("vpn");
    return QStringLiteral("other");
}

QString Network::connectionName() const {
    return m_active ? m_active->value(QStringLiteral("Id")).toString() : QString();
}

bool Network::wifiEnabled() const {
    return m_root->value(QStringLiteral("WirelessEnabled")).toBool();
}

QString Network::iconName() const {
    if (!connected())
        return QStringLiteral("network-offline-symbolic");
    const auto type = primaryType();
    if (type == u"wifi") {
        const char* level = m_strength > 75 ? "excellent" : m_strength > 50 ? "good"
                            : m_strength > 25 ? "ok" : "weak";
        return QStringLiteral("network-wireless-signal-%1-symbolic").arg(QLatin1String(level));
    }
    if (type == u"vpn")
        return QStringLiteral("network-vpn-symbolic");
    return QStringLiteral("network-wired-symbolic");
}

void Network::setWifiEnabled(bool enabled) {
    m_root->set(QStringLiteral("WirelessEnabled"), enabled);
}

QString Network::wifiDevicePath() const {
    for (auto it = m_devices.cbegin(); it != m_devices.cend(); ++it)
        if (it.value()->value(QStringLiteral("DeviceType")).toUInt() == kDeviceTypeWifi)
            return it.key();
    return {};
}

namespace {

QDBusMessage nmCall(const QString& path, const QString& iface, const QString& method,
                    const QVariantList& args = {}) {
    auto msg = QDBusMessage::createMethodCall(kService, path, iface, method);
    msg.setArguments(args);
    return msg;
}

// Properties of one object, synchronously but with a short timeout: used
// only while building the network list, a handful of calls.
QVariantMap getAll(const QString& path, const QString& iface) {
    auto msg = QDBusMessage::createMethodCall(kService, path, QStringLiteral("org.freedesktop.DBus.Properties"),
                                              QStringLiteral("GetAll"));
    msg.setArguments({iface});
    const auto reply = QDBusConnection::systemBus().call(msg, QDBus::Block, 1500);
    return reply.type() == QDBusMessage::ReplyMessage ? dbus::toMap(reply.arguments().value(0)) : QVariantMap();
}

} // namespace

void Network::refreshNetworks() {
    auto bus = QDBusConnection::systemBus();

    // Saved profiles; Wi-Fi ones by SSID.
    m_knownBySsid.clear();
    QList<QPair<QString, QVariantMap>> saved;
    const auto list = bus.call(nmCall(kSettingsPath, kService + QLatin1String(".Settings"),
                                      QStringLiteral("ListConnections")),
                               QDBus::Block, 1500);
    for (const auto& path : dbus::cast<QList<QDBusObjectPath>>(list.arguments().value(0))) {
        const auto flags = getAll(path.path(), kService + QLatin1String(".Settings.Connection"))
                               .value(QStringLiteral("Flags"))
                               .toUInt();
        if (flags & kFlagExternal)
            continue;
        const auto reply = bus.call(nmCall(path.path(), kService + QLatin1String(".Settings.Connection"),
                                           QStringLiteral("GetSettings")),
                                    QDBus::Block, 1500);
        const auto settings = dbus::cast<NmSettings>(reply.arguments().value(0));
        const auto conn = settings.value(QStringLiteral("connection"));
        const auto wifi = settings.value(QStringLiteral("802-11-wireless"));
        const auto ssid = QString::fromUtf8(wifi.value(QStringLiteral("ssid")).toByteArray());
        if (!ssid.isEmpty())
            m_knownBySsid.insert(ssid, path.path());
        saved.append({path.path(), QVariantMap{
            {QStringLiteral("id"), conn.value(QStringLiteral("id"))},
            {QStringLiteral("type"), conn.value(QStringLiteral("type"))},
            {QStringLiteral("autoconnect"), conn.value(QStringLiteral("autoconnect"), true)},
            {QStringLiteral("device"), conn.value(QStringLiteral("interface-name"))},
            {QStringLiteral("ssid"), ssid},
        }});
    }
    refreshDetails(saved);

    const auto device = wifiDevicePath();
    if (device.isEmpty()) {
        if (!m_networks.isEmpty())
            m_networks.clear();
        emit networksChanged();
        return;
    }

    // Visible access points, strongest per SSID.
    const auto aps = bus.call(nmCall(device, kService + QLatin1String(".Device.Wireless"),
                                     QStringLiteral("GetAllAccessPoints")),
                              QDBus::Block, 1500);
    struct Ap {
        QString path;
        int strength;
        bool secured;
    };
    QHash<QString, Ap> best;
    for (const auto& ap : dbus::cast<QList<QDBusObjectPath>>(aps.arguments().value(0))) {
        const auto props = getAll(ap.path(), kService + QLatin1String(".AccessPoint"));
        const auto ssid = QString::fromUtf8(props.value(QStringLiteral("Ssid")).toByteArray());
        if (ssid.isEmpty())
            continue; // hidden network
        const int strength = static_cast<int>(props.value(QStringLiteral("Strength")).toUInt());
        const bool secured = props.value(QStringLiteral("WpaFlags")).toUInt() != 0 ||
                             props.value(QStringLiteral("RsnFlags")).toUInt() != 0 ||
                             (props.value(QStringLiteral("Flags")).toUInt() & 0x1);
        if (!best.contains(ssid) || best[ssid].strength < strength)
            best.insert(ssid, {ap.path(), strength, secured});
    }

    m_apBySsid.clear();
    QVariantList out;
    for (auto it = best.cbegin(); it != best.cend(); ++it) {
        m_apBySsid.insert(it.key(), it->path);
        out.append(QVariantMap{
            {QStringLiteral("ssid"), it.key()},
            {QStringLiteral("strength"), it->strength},
            {QStringLiteral("secured"), it->secured},
            {QStringLiteral("known"), m_knownBySsid.contains(it.key())},
            {QStringLiteral("active"), it.key() == m_ssid && connected()},
        });
    }
    std::ranges::sort(out, [](const QVariant& a, const QVariant& b) {
        const auto ma = a.toMap();
        const auto mb = b.toMap();
        if (ma.value(QStringLiteral("active")) != mb.value(QStringLiteral("active")))
            return ma.value(QStringLiteral("active")).toBool();
        return ma.value(QStringLiteral("strength")).toInt() > mb.value(QStringLiteral("strength")).toInt();
    });
    m_networks = out;
    emit networksChanged();
}

void Network::scan() {
    const auto device = wifiDevicePath();
    if (device.isEmpty())
        return;
    QDBusConnection::systemBus().asyncCall(nmCall(device, kService + QLatin1String(".Device.Wireless"),
                                                  QStringLiteral("RequestScan"), {QVariantMap()}));
    // Results arrive as access points come and go; refresh after a moment.
    QTimer::singleShot(3000, this, &Network::refreshNetworks);
}

void Network::connectTo(const QString& ssid, const QString& password) {
    const auto device = wifiDevicePath();
    if (device.isEmpty())
        return;
    QDBusMessage msg;
    if (const auto known = m_knownBySsid.value(ssid); !known.isEmpty()) {
        msg = nmCall(kRootPath, kService, QStringLiteral("ActivateConnection"),
                     {QVariant::fromValue(QDBusObjectPath(known)), QVariant::fromValue(QDBusObjectPath(device)),
                      QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")))});
    } else {
        NmSettings settings;
        settings[QStringLiteral("802-11-wireless")] = {{QStringLiteral("ssid"), ssid.toUtf8()}};
        if (!password.isEmpty())
            settings[QStringLiteral("802-11-wireless-security")] = {
                {QStringLiteral("key-mgmt"), QStringLiteral("wpa-psk")},
                {QStringLiteral("psk"), password}};
        const auto ap = m_apBySsid.value(ssid, QStringLiteral("/"));
        msg = nmCall(kRootPath, kService, QStringLiteral("AddAndActivateConnection"),
                     {QVariant::fromValue(settings), QVariant::fromValue(QDBusObjectPath(device)),
                      QVariant::fromValue(QDBusObjectPath(ap))});
    }
    m_connecting = true;
    m_lastError.clear();
    emit networksChanged();
    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        m_connecting = false;
        if (w->isError())
            m_lastError = w->error().message();
        emit networksChanged();
        m_networksDebounce.start();
    });
}

void Network::disconnectWifi() {
    const auto device = wifiDevicePath();
    if (!device.isEmpty())
        QDBusConnection::systemBus().asyncCall(
            nmCall(device, kService + QLatin1String(".Device"), QStringLiteral("Disconnect")));
}

namespace {

QString typeName(const QString& raw) {
    if (raw == u"802-11-wireless")
        return QStringLiteral("wifi");
    if (raw == u"802-3-ethernet")
        return QStringLiteral("ethernet");
    if (raw == u"vpn" || raw == u"wireguard")
        return QStringLiteral("vpn");
    return QStringLiteral("other");
}

QString stateName(uint state) {
    if (state == 100)
        return QStringLiteral("connected");
    if (state > 30 && state < 100)
        return QStringLiteral("connecting");
    if (state == 110)
        return QStringLiteral("disconnecting");
    if (state == 120)
        return QStringLiteral("failed");
    if (state == 30)
        return QStringLiteral("disconnected");
    if (state == 20)
        return QStringLiteral("unavailable");
    return QStringLiteral("unmanaged");
}

// "address/prefix" of the first entry of an address-data list.
QString firstAddress(const QVariant& data) {
    const auto list = dbus::cast<QList<QVariantMap>>(data);
    if (list.isEmpty())
        return {};
    const auto& a = list.first();
    return a.value(QStringLiteral("address")).toString() + u'/' +
           QString::number(a.value(QStringLiteral("prefix")).toUInt());
}

QString joinNameservers(const QVariantMap& ip4, const QVariantMap& ip6) {
    QStringList out;
    for (const auto& n : dbus::cast<QList<QVariantMap>>(ip4.value(QStringLiteral("NameserverData"))))
        out.append(n.value(QStringLiteral("address")).toString());
    for (const auto& raw : dbus::cast<QList<QByteArray>>(ip6.value(QStringLiteral("Nameservers")))) {
        if (raw.size() != 16)
            continue;
        Q_IPV6ADDR addr;
        std::copy(raw.cbegin(), raw.cend(), addr.c);
        out.append(QHostAddress(addr).toString());
    }
    return out.join(QStringLiteral(", "));
}

int typeOrder(const QString& type) {
    return type == u"ethernet" ? 0 : type == u"wifi" ? 1 : type == u"vpn" ? 2 : 3;
}

} // namespace

void Network::refreshDetails(const QList<QPair<QString, QVariantMap>>& saved) {
    // Active connections by their profile.
    QHash<QString, QString> activeByProfile;
    for (const auto& path : dbus::toPaths(m_root->value(QStringLiteral("ActiveConnections")))) {
        const auto props = getAll(path, kService + QLatin1String(".Connection.Active"));
        const auto profile = dbus::toPath(props.value(QStringLiteral("Connection")));
        if (!profile.isEmpty())
            activeByProfile.insert(profile, path);
    }

    QVariantList connections;
    for (const auto& [path, info] : saved) {
        auto entry = info;
        const auto raw = info.value(QStringLiteral("type")).toString();
        if (raw == u"loopback")
            continue;
        entry.insert(QStringLiteral("path"), path);
        entry.insert(QStringLiteral("rawType"), raw);
        entry.insert(QStringLiteral("type"), typeName(raw));
        entry.insert(QStringLiteral("active"), activeByProfile.contains(path));
        entry.insert(QStringLiteral("activePath"), activeByProfile.value(path));
        connections.append(entry);
    }
    std::ranges::sort(connections, [](const QVariant& a, const QVariant& b) {
        const auto ma = a.toMap();
        const auto mb = b.toMap();
        const bool aa = ma.value(QStringLiteral("active")).toBool();
        const bool ab = mb.value(QStringLiteral("active")).toBool();
        if (aa != ab)
            return aa;
        const int ta = typeOrder(ma.value(QStringLiteral("type")).toString());
        const int tb = typeOrder(mb.value(QStringLiteral("type")).toString());
        if (ta != tb)
            return ta < tb;
        return ma.value(QStringLiteral("id")).toString().localeAwareCompare(
                   mb.value(QStringLiteral("id")).toString()) < 0;
    });
    m_connectionList = connections;

    QVariantList devices;
    for (auto it = m_devices.cbegin(); it != m_devices.cend(); ++it) {
        const auto* dev = it.value();
        const uint type = dev->value(QStringLiteral("DeviceType")).toUInt();
        if (type != kDeviceTypeEthernet && type != kDeviceTypeWifi)
            continue;
        const auto activePath = dbus::toPath(dev->value(QStringLiteral("ActiveConnection")));
        const bool hasActive = !activePath.isEmpty() && activePath != u"/";
        QVariantMap entry{
            {QStringLiteral("path"), it.key()},
            {QStringLiteral("interface"), dev->value(QStringLiteral("Interface"))},
            {QStringLiteral("type"), type == kDeviceTypeWifi ? QStringLiteral("wifi") : QStringLiteral("ethernet")},
            {QStringLiteral("state"), stateName(dev->value(QStringLiteral("State")).toUInt())},
            {QStringLiteral("activePath"), hasActive ? activePath : QString()},
            {QStringLiteral("hwAddress"), dev->value(QStringLiteral("HwAddress"))},
        };
        QString connection;
        if (hasActive)
            connection = getAll(activePath, kService + QLatin1String(".Connection.Active"))
                             .value(QStringLiteral("Id"))
                             .toString();
        entry.insert(QStringLiteral("connection"), connection);
        int speed = 0;
        if (type == kDeviceTypeEthernet)
            speed = static_cast<int>(
                getAll(it.key(), kService + QLatin1String(".Device.Wired")).value(QStringLiteral("Speed")).toUInt());
        entry.insert(QStringLiteral("speed"), speed);

        QVariantMap ip4;
        QVariantMap ip6;
        const auto ip4Path = dbus::toPath(dev->value(QStringLiteral("Ip4Config")));
        const auto ip6Path = dbus::toPath(dev->value(QStringLiteral("Ip6Config")));
        if (hasActive && !ip4Path.isEmpty() && ip4Path != u"/")
            ip4 = getAll(ip4Path, kService + QLatin1String(".IP4Config"));
        if (hasActive && !ip6Path.isEmpty() && ip6Path != u"/")
            ip6 = getAll(ip6Path, kService + QLatin1String(".IP6Config"));
        entry.insert(QStringLiteral("ip4"), firstAddress(ip4.value(QStringLiteral("AddressData"))));
        entry.insert(QStringLiteral("ip6"), firstAddress(ip6.value(QStringLiteral("AddressData"))));
        auto gateway = ip4.value(QStringLiteral("Gateway")).toString();
        if (gateway.isEmpty())
            gateway = ip6.value(QStringLiteral("Gateway")).toString();
        entry.insert(QStringLiteral("gateway"), gateway);
        entry.insert(QStringLiteral("dns"), joinNameservers(ip4, ip6));
        devices.append(entry);
    }
    std::ranges::sort(devices, [](const QVariant& a, const QVariant& b) {
        const auto ma = a.toMap();
        const auto mb = b.toMap();
        const int ta = typeOrder(ma.value(QStringLiteral("type")).toString());
        const int tb = typeOrder(mb.value(QStringLiteral("type")).toString());
        if (ta != tb)
            return ta < tb;
        return ma.value(QStringLiteral("interface")).toString() < mb.value(QStringLiteral("interface")).toString();
    });
    m_deviceList = devices;
}

void Network::call(const QDBusMessage& msg) {
    m_lastError.clear();
    emit networksChanged();
    auto* watcher = new QDBusPendingCallWatcher(QDBusConnection::systemBus().asyncCall(msg), this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        if (w->isError())
            m_lastError = w->error().message();
        emit networksChanged();
        m_networksDebounce.start();
    });
}

void Network::activate(const QString& connectionPath, const QString& devicePath) {
    call(nmCall(kRootPath, kService, QStringLiteral("ActivateConnection"),
                {QVariant::fromValue(QDBusObjectPath(connectionPath)),
                 QVariant::fromValue(QDBusObjectPath(devicePath.isEmpty() ? QStringLiteral("/") : devicePath)),
                 QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")))}));
}

void Network::deactivate(const QString& activePath) {
    call(nmCall(kRootPath, kService, QStringLiteral("DeactivateConnection"),
                {QVariant::fromValue(QDBusObjectPath(activePath))}));
}

void Network::connectDevice(const QString& devicePath) {
    activate(QStringLiteral("/"), devicePath);
}

void Network::disconnectDevice(const QString& devicePath) {
    call(nmCall(devicePath, kService + QLatin1String(".Device"), QStringLiteral("Disconnect")));
}

void Network::forget(const QString& connectionPath) {
    call(nmCall(connectionPath, kService + QLatin1String(".Settings.Connection"), QStringLiteral("Delete")));
}

void Network::forgetWifi(const QString& ssid) {
    if (const auto path = m_knownBySsid.value(ssid); !path.isEmpty())
        forget(path);
}

void Network::connectHidden(const QString& ssid, const QString& password) {
    const auto device = wifiDevicePath();
    if (device.isEmpty() || ssid.isEmpty())
        return;
    NmSettings settings;
    settings[QStringLiteral("802-11-wireless")] = {{QStringLiteral("ssid"), ssid.toUtf8()},
                                                   {QStringLiteral("hidden"), true}};
    if (!password.isEmpty())
        settings[QStringLiteral("802-11-wireless-security")] = {
            {QStringLiteral("key-mgmt"), QStringLiteral("wpa-psk")}, {QStringLiteral("psk"), password}};
    call(nmCall(kRootPath, kService, QStringLiteral("AddAndActivateConnection"),
                {QVariant::fromValue(settings), QVariant::fromValue(QDBusObjectPath(device)),
                 QVariant::fromValue(QDBusObjectPath(QStringLiteral("/")))}));
}

void Network::setHostname(const QString& name) {
    call(nmCall(kSettingsPath, kService + QLatin1String(".Settings"), QStringLiteral("SaveHostname"),
                {name.trimmed()}));
}

namespace {

NmSettings fetchSettings(const QString& path, bool* ok = nullptr) {
    const auto reply = QDBusConnection::systemBus().call(
        nmCall(path, kService + QLatin1String(".Settings.Connection"), QStringLiteral("GetSettings")),
        QDBus::Block, 1500);
    if (ok)
        *ok = reply.type() == QDBusMessage::ReplyMessage;
    return dbus::cast<NmSettings>(reply.arguments().value(0));
}

// "auto" | "manual" | "disabled" from NetworkManager's ipvX.method.
QString methodName(const QString& method) {
    if (method == u"manual")
        return QStringLiteral("manual");
    if (method == u"disabled" || method == u"ignore")
        return QStringLiteral("disabled");
    return QStringLiteral("auto");
}

QString dnsOf(const QVariantMap& ip, bool v6) {
    auto list = dbus::toStringList(ip.value(QStringLiteral("dns-data")));
    if (list.isEmpty()) {
        if (v6) {
            for (const auto& raw : dbus::cast<QList<QByteArray>>(ip.value(QStringLiteral("dns")))) {
                if (raw.size() != 16)
                    continue;
                Q_IPV6ADDR addr;
                std::copy(raw.cbegin(), raw.cend(), addr.c);
                list.append(QHostAddress(addr).toString());
            }
        } else {
            for (uint raw : dbus::cast<QList<uint>>(ip.value(QStringLiteral("dns"))))
                list.append(QHostAddress(qFromBigEndian(raw)).toString());
        }
    }
    return list.join(QStringLiteral(", "));
}

} // namespace

QVariantMap Network::connectionSettings(const QString& connectionPath) const {
    bool ok = false;
    const auto settings = fetchSettings(connectionPath, &ok);
    if (!ok)
        return {};
    const auto conn = settings.value(QStringLiteral("connection"));
    const auto ip4 = settings.value(QStringLiteral("ipv4"));
    const auto ip6 = settings.value(QStringLiteral("ipv6"));
    const auto raw = conn.value(QStringLiteral("type")).toString();
    return {
        {QStringLiteral("id"), conn.value(QStringLiteral("id"))},
        {QStringLiteral("type"), typeName(raw)},
        {QStringLiteral("autoconnect"), conn.value(QStringLiteral("autoconnect"), true)},
        {QStringLiteral("ssid"), QString::fromUtf8(settings.value(QStringLiteral("802-11-wireless"))
                                                       .value(QStringLiteral("ssid"))
                                                       .toByteArray())},
        {QStringLiteral("secured"), settings.contains(QStringLiteral("802-11-wireless-security"))},
        {QStringLiteral("ipv4Method"), methodName(ip4.value(QStringLiteral("method")).toString())},
        {QStringLiteral("ipv4Address"), firstAddress(ip4.value(QStringLiteral("address-data")))},
        {QStringLiteral("ipv4Gateway"), ip4.value(QStringLiteral("gateway"))},
        {QStringLiteral("ipv4Dns"), dnsOf(ip4, false)},
        {QStringLiteral("ipv6Method"), methodName(ip6.value(QStringLiteral("method")).toString())},
        {QStringLiteral("ipv6Address"), firstAddress(ip6.value(QStringLiteral("address-data")))},
        {QStringLiteral("ipv6Gateway"), ip6.value(QStringLiteral("gateway"))},
        {QStringLiteral("ipv6Dns"), dnsOf(ip6, true)},
    };
}

namespace {

// Applies the editor's fields for one IP family to its settings group.
// Returns an error message for invalid input.
QString applyIp(QVariantMap& ip, const QVariantMap& fields, bool v6) {
    const auto key = [&](const char* name) {
        return QString(v6 ? u"ipv6" : u"ipv4") + QLatin1String(name);
    };
    const auto protocol = v6 ? QAbstractSocket::IPv6Protocol : QAbstractSocket::IPv4Protocol;
    const auto family = v6 ? QStringLiteral("IPv6") : QStringLiteral("IPv4");
    const auto method = fields.value(key("Method")).toString();

    // Replaced below in their current form; the legacy ones would win.
    ip.remove(QStringLiteral("addresses"));
    ip.remove(QStringLiteral("address-data"));
    ip.remove(QStringLiteral("gateway"));
    ip.remove(QStringLiteral("dns"));
    ip.remove(QStringLiteral("dns-data"));

    if (method == u"manual") {
        ip.insert(QStringLiteral("method"), QStringLiteral("manual"));
        // Not QHostAddress::parseSubnet: it drops the host part.
        const auto parts = fields.value(key("Address")).toString().trimmed().split(u'/');
        const QHostAddress address(parts.value(0));
        bool prefixOk = false;
        const int prefix = parts.value(1).toInt(&prefixOk);
        if (parts.size() != 2 || address.protocol() != protocol || !prefixOk || prefix <= 0 ||
            prefix > (v6 ? 128 : 32))
            return QObject::tr("%1 address must look like %2")
                .arg(family, v6 ? QStringLiteral("fd00::5/64") : QStringLiteral("192.168.1.5/24"));
        ip.insert(QStringLiteral("address-data"),
                  QVariant::fromValue(QList<QVariantMap>{{{QStringLiteral("address"), address.toString()},
                                                          {QStringLiteral("prefix"), uint(prefix)}}}));
        const auto gateway = fields.value(key("Gateway")).toString().trimmed();
        if (!gateway.isEmpty()) {
            if (QHostAddress(gateway).protocol() != protocol)
                return QObject::tr("%1 gateway is not a valid address").arg(family);
            ip.insert(QStringLiteral("gateway"), gateway);
        }
    } else if (method == u"disabled") {
        ip.insert(QStringLiteral("method"), v6 ? QStringLiteral("ignore") : QStringLiteral("disabled"));
    } else {
        ip.insert(QStringLiteral("method"), QStringLiteral("auto"));
    }

    QStringList dns;
    for (auto part : fields.value(key("Dns")).toString().split(QRegularExpression(QStringLiteral("[,\\s]+")),
                                                               Qt::SkipEmptyParts)) {
        if (QHostAddress(part).protocol() != protocol)
            return QObject::tr("%1 DNS server %2 is not a valid address").arg(family, part);
        dns.append(part);
    }
    if (!dns.isEmpty())
        ip.insert(QStringLiteral("dns-data"), dns);
    // Own DNS servers replace the ones DHCP hands out.
    ip.insert(QStringLiteral("ignore-auto-dns"), !dns.isEmpty() && method == u"auto");
    return {};
}

} // namespace

QString Network::saveConnection(const QString& connectionPath, const QVariantMap& fields) {
    bool ok = false;
    auto settings = fetchSettings(connectionPath, &ok);
    if (!ok)
        return tr("The connection no longer exists");

    auto& conn = settings[QStringLiteral("connection")];
    const auto id = fields.value(QStringLiteral("id")).toString().trimmed();
    if (id.isEmpty())
        return tr("The name cannot be empty");
    conn.insert(QStringLiteral("id"), id);
    conn.insert(QStringLiteral("autoconnect"), fields.value(QStringLiteral("autoconnect"), true).toBool());

    const auto raw = conn.value(QStringLiteral("type")).toString();
    if (raw != u"vpn" && raw != u"wireguard") {
        if (auto error = applyIp(settings[QStringLiteral("ipv4")], fields, false); !error.isEmpty())
            return error;
        if (auto error = applyIp(settings[QStringLiteral("ipv6")], fields, true); !error.isEmpty())
            return error;
    }

    const auto password = fields.value(QStringLiteral("password")).toString();
    if (!password.isEmpty()) {
        if (!settings.contains(QStringLiteral("802-11-wireless-security")))
            return tr("This network has no password");
        if (password.size() < 8)
            return tr("The password needs at least 8 characters");
        settings[QStringLiteral("802-11-wireless-security")].insert(QStringLiteral("psk"), password);
    }

    m_lastError.clear();
    emit networksChanged();
    // Without secrets in the update, NetworkManager keeps the saved ones.
    auto* watcher = new QDBusPendingCallWatcher(
        QDBusConnection::systemBus().asyncCall(nmCall(connectionPath, kService + QLatin1String(".Settings.Connection"),
                                                      QStringLiteral("Update"), {QVariant::fromValue(settings)})),
        this);
    connect(watcher, &QDBusPendingCallWatcher::finished, this, [this](QDBusPendingCallWatcher* w) {
        w->deleteLater();
        const auto error = w->isError() ? w->error().message() : QString();
        m_lastError = error;
        emit networksChanged();
        emit saveFinished(error.isEmpty(), error);
        m_networksDebounce.start();
    });
    return {};
}

} // namespace island
