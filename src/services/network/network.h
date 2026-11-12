#pragma once

#include <QDBusMessage>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

namespace island {

class DBusProperties;

// NetworkManager summary: primary connection, Wi-Fi radio and signal.
class Network : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool available READ available NOTIFY changed)
    Q_PROPERTY(bool connected READ connected NOTIFY changed)
    // "wifi" | "ethernet" | "vpn" | "other" | "" (none)
    Q_PROPERTY(QString primaryType READ primaryType NOTIFY changed)
    Q_PROPERTY(QString connectionName READ connectionName NOTIFY changed)
    Q_PROPERTY(bool hasWifi READ hasWifi NOTIFY changed)
    Q_PROPERTY(bool wifiEnabled READ wifiEnabled NOTIFY changed)
    Q_PROPERTY(QString ssid READ ssid NOTIFY changed)
    Q_PROPERTY(int strength READ strength NOTIFY changed) // 0..100
    Q_PROPERTY(QString iconName READ iconName NOTIFY changed)
    // Visible Wi-Fi networks, strongest per SSID: [{ ssid, strength, secured,
    // known, active }], sorted active first, then by strength.
    Q_PROPERTY(QVariantList networks READ networks NOTIFY networksChanged)
    Q_PROPERTY(bool connecting READ connecting NOTIFY networksChanged)
    Q_PROPERTY(QString lastError READ lastError NOTIFY networksChanged)
    // Ethernet and Wi-Fi devices: [{ path, interface, type ("ethernet" |
    // "wifi"), state ("connected" | "connecting" | "disconnecting" |
    // "disconnected" | "unavailable" | "unmanaged" | "failed"), connection
    // (active profile name), activePath, hwAddress, speed (Mbps, 0 unknown),
    // ip4, gateway, dns, ip6 }]. Refreshed while watching.
    Q_PROPERTY(QVariantList devices READ devices NOTIFY networksChanged)
    // Saved profiles (not the ones NetworkManager only mirrors, like docker
    // bridges): [{ path, id, type ("ethernet" | "wifi" | "vpn" | "other"),
    // rawType, autoconnect, active, activePath, ssid, device }], active
    // first, then by type and name.
    Q_PROPERTY(QVariantList connections READ connections NOTIFY networksChanged)
    Q_PROPERTY(QString hostname READ hostname NOTIFY changed)

public:
    static Network* create(QQmlEngine*, QJSEngine*);

    bool available() const;
    bool connected() const;
    QString primaryType() const;
    QString connectionName() const;
    bool hasWifi() const { return m_hasWifi; }
    bool wifiEnabled() const;
    QString ssid() const { return m_ssid; }
    int strength() const { return m_strength; }
    QString iconName() const;

    Q_INVOKABLE void setWifiEnabled(bool enabled);

    QVariantList networks() const { return m_networks; }
    bool connecting() const { return m_connecting; }
    QString lastError() const { return m_lastError; }

    // Asks the Wi-Fi device to rescan; `networks` updates when it finishes.
    Q_INVOKABLE void scan();
    // Known networks reconnect with their saved profile; new ones are added
    // (with `password` for secured networks).
    Q_INVOKABLE void connectTo(const QString& ssid, const QString& password = {});
    Q_INVOKABLE void disconnectWifi();
    // Joins a network that does not broadcast its name.
    Q_INVOKABLE void connectHidden(const QString& ssid, const QString& password = {});
    // Deletes the saved profile of a Wi-Fi network.
    Q_INVOKABLE void forgetWifi(const QString& ssid);
    // The lists refresh only while someone looks at them; calls nest (each
    // true needs its false).
    Q_INVOKABLE void setWatching(bool watching);

    QVariantList devices() const { return m_deviceList; }
    QVariantList connections() const { return m_connectionList; }
    QString hostname() const;

    // Brings a profile up, on `device` or wherever it fits.
    Q_INVOKABLE void activate(const QString& connectionPath, const QString& devicePath = {});
    Q_INVOKABLE void deactivate(const QString& activePath);
    // Like `nmcli device connect`: the best saved profile for the device.
    Q_INVOKABLE void connectDevice(const QString& devicePath);
    Q_INVOKABLE void disconnectDevice(const QString& devicePath);
    // Deletes a saved profile.
    Q_INVOKABLE void forget(const QString& connectionPath);
    // The editable part of a profile: { id, type, autoconnect, ssid,
    // secured, ipv4Method ("auto" | "manual" | "disabled"), ipv4Address
    // ("192.168.1.5/24"), ipv4Gateway, ipv4Dns ("1.1.1.1, 9.9.9.9"),
    // ipv6Method ("auto" | "manual" | "disabled"), ipv6Address, ipv6Gateway,
    // ipv6Dns }. Empty when the profile is gone.
    Q_INVOKABLE QVariantMap connectionSettings(const QString& connectionPath) const;
    // Writes those fields back (plus `password` to change a Wi-Fi key).
    // Returns a message when a field is invalid; otherwise the result
    // arrives as `saveFinished`.
    Q_INVOKABLE QString saveConnection(const QString& connectionPath, const QVariantMap& fields);
    Q_INVOKABLE void setHostname(const QString& name);

signals:
    void changed();
    void networksChanged();
    void saveFinished(bool ok, const QString& error);

private slots:
    void onSettingsSignal();

private:
    explicit Network(QObject* parent = nullptr);
    void call(const QDBusMessage& msg);
    void refreshDetails(const QList<QPair<QString, QVariantMap>>& saved);
    void sync();
    void syncDevices();
    void syncActive();
    void syncWireless();
    void refreshNetworks();
    QString wifiDevicePath() const;

    DBusProperties* m_root = nullptr;
    QPointer<DBusProperties> m_active;
    QPointer<DBusProperties> m_wireless;
    QPointer<DBusProperties> m_ap;
    DBusProperties* m_settings = nullptr;
    QHash<QString, DBusProperties*> m_devices;
    QVariantList m_deviceList;
    QVariantList m_connectionList;
    bool m_hasWifi = false;
    QString m_ssid;
    int m_strength = 0;
    QTimer m_debounce;
    QTimer m_networksDebounce;
    QVariantList m_networks;
    QHash<QString, QString> m_apBySsid;      // ssid -> strongest access point
    QHash<QString, QString> m_knownBySsid;   // ssid -> saved connection
    bool m_connecting = false;
    bool m_watching = false;
    int m_watchers = 0;
    QString m_lastError;
};

} // namespace island
