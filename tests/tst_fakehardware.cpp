// Integration: Network, Bluetooth and Batteries against fake NetworkManager,
// BlueZ and UPower (scripts/testing/fake-system.py) on a private system bus.
// Skipped when dbus-daemon or python-dbus is missing.
#include "batteries.h"
#include "bluetooth.h"
#include "network.h"

#include <QGuiApplication>
#include <QProcess>
#include <QSignalSpy>
#include <QTest>

using namespace island;

class TestFakeHardware : public QObject {
    Q_OBJECT

    QProcess daemon;
    QProcess fake;
    Network* network = nullptr;
    Bluetooth* bluetooth = nullptr;
    Batteries* batteries = nullptr;

    QString logText;
    // Everything the fake printed so far.
    QString fakeLog() {
        logText += QString::fromUtf8(fake.readAllStandardOutput());
        return logText;
    }

    QVariantMap networkNamed(const QString& ssid) {
        for (const auto& v : network->networks())
            if (v.toMap().value(QStringLiteral("ssid")) == ssid)
                return v.toMap();
        return {};
    }

    QVariantMap profileNamed(const QString& id) {
        for (const auto& v : network->connections())
            if (v.toMap().value(QStringLiteral("id")) == id)
                return v.toMap();
        return {};
    }

    QVariantMap netDevice(const QString& iface) {
        for (const auto& v : network->devices())
            if (v.toMap().value(QStringLiteral("interface")) == iface)
                return v.toMap();
        return {};
    }

    QVariantMap deviceNamed(const QString& name) {
        for (const auto& v : bluetooth->devices())
            if (v.toMap().value(QStringLiteral("name")) == name)
                return v.toMap();
        return {};
    }

private slots:
    void initTestCase() {
        if (QProcess::execute(QStringLiteral("python3"), {QStringLiteral("-I"), QStringLiteral("-c"),
                                                          QStringLiteral("import dbus, gi")}) != 0)
            QSKIP("python-dbus / python-gobject not installed");
        daemon.start(QStringLiteral("dbus-daemon"),
                     {QStringLiteral("--config-file=" SOURCE_DIR "/scripts/nested/session.conf"),
                      QStringLiteral("--nofork"), QStringLiteral("--print-address")});
        if (!daemon.waitForStarted(3000) || !daemon.waitForReadyRead(3000))
            QSKIP("dbus-daemon not available");
        const auto address = QString::fromUtf8(daemon.readLine()).trimmed();
        qputenv("DBUS_SYSTEM_BUS_ADDRESS", address.toUtf8());

        auto env = QProcessEnvironment::systemEnvironment();
        env.insert(QStringLiteral("DBUS_SESSION_BUS_ADDRESS"), address);
        fake.setProcessEnvironment(env);
        fake.start(QStringLiteral("python3"),
                   {QStringLiteral("-I"), QStringLiteral(SOURCE_DIR "/scripts/testing/fake-system.py")});
        QVERIFY(fake.waitForReadyRead(5000));
        QVERIFY(fakeLog().contains(u"ready"));

        network = Network::create(nullptr, nullptr);
        bluetooth = Bluetooth::create(nullptr, nullptr);
        batteries = Batteries::create(nullptr, nullptr);
        QTRY_VERIFY_WITH_TIMEOUT(network->connected(), 3000);
        QTRY_VERIFY_WITH_TIMEOUT(bluetooth->available(), 3000);
    }

    void cleanupTestCase() {
        fake.kill();
        daemon.kill();
        fake.waitForFinished();
        daemon.waitForFinished();
    }

    void wifiStatus() {
        QCOMPARE(network->primaryType(), QStringLiteral("wifi"));
        QTRY_COMPARE(network->ssid(), QStringLiteral("CasaWiFi"));
        QVERIFY(network->hasWifi());
    }

    void networkList() {
        network->setWatching(true);
        QTRY_COMPARE_WITH_TIMEOUT(network->networks().size(), 4, 3000);
        const auto first = network->networks().first().toMap();
        QCOMPARE(first.value(QStringLiteral("ssid")).toString(), QStringLiteral("CasaWiFi")); // active first
        QVERIFY(first.value(QStringLiteral("known")).toBool());
        QVERIFY(!networkNamed(QStringLiteral("Cafe")).value(QStringLiteral("secured")).toBool());
        QVERIFY(networkNamed(QStringLiteral("Vecino")).value(QStringLiteral("secured")).toBool());
    }

    void connectOpenNetwork() {
        network->connectTo(QStringLiteral("Cafe"));
        QTRY_COMPARE_WITH_TIMEOUT(network->ssid(), QStringLiteral("Cafe"), 3000);
        QVERIFY(fakeLog().contains(u"AddAndActivateConnection Cafe psk=none hidden=False"));
    }

    void wrongPasswordIsReported() {
        network->connectTo(QStringLiteral("Vecino"), QStringLiteral("nope"));
        QTRY_VERIFY_WITH_TIMEOUT(!network->lastError().isEmpty(), 3000);
        QCOMPARE(network->ssid(), QStringLiteral("Cafe"));
    }

    void rightPasswordConnects() {
        network->connectTo(QStringLiteral("Vecino"), QStringLiteral("secreto"));
        QTRY_COMPARE_WITH_TIMEOUT(network->ssid(), QStringLiteral("Vecino"), 3000);
        QVERIFY(network->lastError().isEmpty());
        // Saved now: reconnecting uses the profile, not a new one.
        QTRY_VERIFY_WITH_TIMEOUT(networkNamed(QStringLiteral("Vecino")).value(QStringLiteral("known")).toBool(), 3000);
    }

    void knownNetworkUsesSavedProfile() {
        network->connectTo(QStringLiteral("CasaWiFi"));
        QTRY_COMPARE_WITH_TIMEOUT(network->ssid(), QStringLiteral("CasaWiFi"), 3000);
        QVERIFY(fakeLog().contains(u"ActivateConnection CasaWiFi"));
    }

    void disconnect() {
        network->disconnectWifi();
        QTRY_VERIFY_WITH_TIMEOUT(!network->connected(), 3000);
    }

    void devicesAndProfiles() {
        QTRY_COMPARE_WITH_TIMEOUT(network->devices().size(), 2, 3000);
        // Ethernet first.
        const auto eth = network->devices().first().toMap();
        QCOMPARE(eth.value(QStringLiteral("interface")).toString(), QStringLiteral("eth0"));
        QCOMPARE(eth.value(QStringLiteral("type")).toString(), QStringLiteral("ethernet"));
        QCOMPARE(eth.value(QStringLiteral("state")).toString(), QStringLiteral("disconnected"));
        QCOMPARE(eth.value(QStringLiteral("speed")).toInt(), 1000);
        QCOMPARE(netDevice(QStringLiteral("wlan0")).value(QStringLiteral("type")).toString(), QStringLiteral("wifi"));

        QTRY_VERIFY_WITH_TIMEOUT(!profileNamed(QStringLiteral("Cable")).isEmpty(), 3000);
        QCOMPARE(profileNamed(QStringLiteral("Cable")).value(QStringLiteral("type")).toString(), QStringLiteral("ethernet"));
        QCOMPARE(profileNamed(QStringLiteral("Oficina VPN")).value(QStringLiteral("type")).toString(), QStringLiteral("vpn"));
        QVERIFY(!profileNamed(QStringLiteral("CasaWiFi")).isEmpty());
        QVERIFY(profileNamed(QStringLiteral("docker0")).isEmpty()); // external
    }

    void connectEthernet() {
        network->connectDevice(netDevice(QStringLiteral("eth0")).value(QStringLiteral("path")).toString());
        QTRY_COMPARE_WITH_TIMEOUT(netDevice(QStringLiteral("eth0")).value(QStringLiteral("state")).toString(),
                                  QStringLiteral("connected"), 3000);
        const auto eth = netDevice(QStringLiteral("eth0"));
        QCOMPARE(eth.value(QStringLiteral("connection")).toString(), QStringLiteral("Cable"));
        QCOMPARE(eth.value(QStringLiteral("ip4")).toString(), QStringLiteral("10.0.0.7/8"));
        QCOMPARE(eth.value(QStringLiteral("gateway")).toString(), QStringLiteral("10.0.0.1"));
        QCOMPARE(eth.value(QStringLiteral("dns")).toString(), QStringLiteral("1.1.1.1"));
        QCOMPARE(network->primaryType(), QStringLiteral("ethernet"));
        QTRY_VERIFY_WITH_TIMEOUT(profileNamed(QStringLiteral("Cable")).value(QStringLiteral("active")).toBool(), 3000);
        QVERIFY(fakeLog().contains(u"ActivateConnection auto /org/freedesktop/NetworkManager/Devices/2"));
    }

    void editProfile() {
        const auto path = profileNamed(QStringLiteral("Cable")).value(QStringLiteral("path")).toString();
        auto fields = network->connectionSettings(path);
        QCOMPARE(fields.value(QStringLiteral("ipv4Method")).toString(), QStringLiteral("auto"));
        QCOMPARE(fields.value(QStringLiteral("ipv4Dns")).toString(), QStringLiteral("8.8.8.8")); // legacy "dns"
        QVERIFY(fields.value(QStringLiteral("autoconnect")).toBool());

        fields[QStringLiteral("ipv4Method")] = QStringLiteral("manual");
        fields[QStringLiteral("ipv4Address")] = QStringLiteral("nope");
        QVERIFY(!network->saveConnection(path, fields).isEmpty());

        QSignalSpy saved(network, &Network::saveFinished);
        fields[QStringLiteral("id")] = QStringLiteral("Cable casa");
        fields[QStringLiteral("autoconnect")] = false;
        fields[QStringLiteral("ipv4Address")] = QStringLiteral("10.0.0.50/8");
        fields[QStringLiteral("ipv4Gateway")] = QStringLiteral("10.0.0.1");
        fields[QStringLiteral("ipv4Dns")] = QStringLiteral("9.9.9.9, 1.1.1.1");
        QCOMPARE(network->saveConnection(path, fields), QString());
        QTRY_COMPARE_WITH_TIMEOUT(saved.size(), 1, 3000);
        QVERIFY(saved.first().at(0).toBool());
        QVERIFY(fakeLog().contains(u"Update Cable -> Cable casa autoconnect=False ipv4=manual addr=10.0.0.50/8 "
                                   u"gw=10.0.0.1 dns=9.9.9.9,1.1.1.1 legacy=False ipv6=auto psk=none"));

        const auto back = network->connectionSettings(path);
        QCOMPARE(back.value(QStringLiteral("id")).toString(), QStringLiteral("Cable casa"));
        QCOMPARE(back.value(QStringLiteral("ipv4Method")).toString(), QStringLiteral("manual"));
        QCOMPARE(back.value(QStringLiteral("ipv4Address")).toString(), QStringLiteral("10.0.0.50/8"));
        QCOMPARE(back.value(QStringLiteral("ipv4Dns")).toString(), QStringLiteral("9.9.9.9, 1.1.1.1"));
        QVERIFY(!back.value(QStringLiteral("autoconnect")).toBool());
        QTRY_VERIFY_WITH_TIMEOUT(!profileNamed(QStringLiteral("Cable casa")).isEmpty(), 3000);
    }

    void changeWifiPassword() {
        const auto path = profileNamed(QStringLiteral("CasaWiFi")).value(QStringLiteral("path")).toString();
        auto fields = network->connectionSettings(path);
        QVERIFY(fields.value(QStringLiteral("secured")).toBool());
        fields[QStringLiteral("password")] = QStringLiteral("short");
        QVERIFY(!network->saveConnection(path, fields).isEmpty());
        fields[QStringLiteral("password")] = QStringLiteral("una-clave-larga");
        QCOMPARE(network->saveConnection(path, fields), QString());
        QTRY_VERIFY_WITH_TIMEOUT(fakeLog().contains(u"Update CasaWiFi -> CasaWiFi") , 3000);
    }

    void deactivateEthernet() {
        network->deactivate(netDevice(QStringLiteral("eth0")).value(QStringLiteral("activePath")).toString());
        QTRY_COMPARE_WITH_TIMEOUT(netDevice(QStringLiteral("eth0")).value(QStringLiteral("state")).toString(),
                                  QStringLiteral("disconnected"), 3000);
    }

    void forgetProfile() {
        network->forget(profileNamed(QStringLiteral("Oficina VPN")).value(QStringLiteral("path")).toString());
        QTRY_VERIFY_WITH_TIMEOUT(profileNamed(QStringLiteral("Oficina VPN")).isEmpty(), 3000);
        QVERIFY(fakeLog().contains(u"Delete Oficina VPN"));
    }

    void hiddenNetwork() {
        network->connectHidden(QStringLiteral("Escondida"), QStringLiteral("secreto123"));
        QTRY_VERIFY_WITH_TIMEOUT(fakeLog().contains(u"AddAndActivateConnection Escondida psk=set hidden=True"), 3000);
    }

    void hostname() {
        QTRY_COMPARE_WITH_TIMEOUT(network->hostname(), QStringLiteral("fakehost"), 3000);
        network->setHostname(QStringLiteral(" portatil "));
        QTRY_COMPARE_WITH_TIMEOUT(network->hostname(), QStringLiteral("portatil"), 3000);
    }

    void bluetoothDevices() {
        QVERIFY(bluetooth->powered());
        QTRY_VERIFY_WITH_TIMEOUT(!deviceNamed(QStringLiteral("WH-1000XM4")).isEmpty(), 3000);
        const auto phones = deviceNamed(QStringLiteral("WH-1000XM4"));
        QVERIFY(phones.value(QStringLiteral("connected")).toBool());
        QTRY_COMPARE_WITH_TIMEOUT(deviceNamed(QStringLiteral("WH-1000XM4")).value(QStringLiteral("battery")).toInt(), 10, 3000);
        QCOMPARE(bluetooth->connectedDevices(), QStringList{QStringLiteral("WH-1000XM4")});
    }

    void discoveryFindsAndPairs() {
        bluetooth->setDiscovering(true);
        QTRY_VERIFY_WITH_TIMEOUT(!deviceNamed(QStringLiteral("Xbox Controller")).isEmpty(), 3000);
        const auto pad = deviceNamed(QStringLiteral("Xbox Controller"));
        QVERIFY(!pad.value(QStringLiteral("paired")).toBool());
        bluetooth->connectDevice(pad.value(QStringLiteral("path")).toString());
        QTRY_VERIFY_WITH_TIMEOUT(deviceNamed(QStringLiteral("Xbox Controller")).value(QStringLiteral("connected")).toBool(), 3000);
        const auto log = fakeLog();
        QVERIFY(log.contains(u"Bluetooth Pair Xbox Controller"));
        QVERIFY(log.indexOf(u"Bluetooth Pair") < log.indexOf(u"Bluetooth Connect Xbox"));
        bluetooth->setDiscovering(false);
    }

    void batteries_() {
        QTRY_VERIFY_WITH_TIMEOUT(batteries->hasLaptopBattery(), 3000);
        QCOMPARE(batteries->laptopPercentage(), 12);
        QVERIFY(!batteries->charging());
        QTRY_COMPARE_WITH_TIMEOUT(batteries->peripherals().size(), 2, 3000);
        // Laptop battery low and discharging wins the alert.
        QCOMPARE(batteries->low().value(QStringLiteral("percentage")).toInt(), 12);
    }
};

QTEST_MAIN(TestFakeHardware)
#include "tst_fakehardware.moc"
