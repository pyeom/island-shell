#include "gamemode.h"

#include "config.h"
#include "hyprland.h"
#include "hyprlandparse.h"
#include "hyproptions.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJSEngine>
#include <QLoggingCategory>
#include <QStandardPaths>

Q_LOGGING_CATEGORY(lcGameMode, "island.gamemode")

namespace island {

namespace {

struct GameOption {
    const char* name;
    QVariant value;
};

// The GPU-heavy parts of Hyprland's rendering. Inactive windows fully
// opaque: translucent ones are blended (and blurred) on every frame.
const GameOption kGameOptions[] = {
    {"animations:enabled", false},
    {"decoration:blur:enabled", false},
    {"decoration:shadow:enabled", false},
    {"decoration:glow:enabled", false},
    {"decoration:inactive_opacity", 1.0},
};

QStringList toQStringList(const std::vector<std::string>& v) {
    QStringList out;
    for (const auto& s : v)
        out.append(QString::fromStdString(s));
    return out;
}

} // namespace

GameMode* GameMode::instance() {
    static auto* g = new GameMode(QCoreApplication::instance());
    return g;
}

GameMode* GameMode::create(QQmlEngine*, QJSEngine*) {
    auto* g = instance();
    QJSEngine::setObjectOwnership(g, QJSEngine::CppOwnership);
    return g;
}

GameMode::GameMode(QObject* parent) : QObject(parent) {
    // Turned on by hand before the island restarted (crash, update) in this
    // Hyprland session: still on.
    QFile f(statePath());
    if (f.open(QIODevice::ReadOnly)) {
        const auto instance = QString::fromUtf8(f.readAll()).trimmed();
        m_manual = !instance.isEmpty() && instance == qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE");
        if (!m_manual)
            QFile::remove(statePath());
    }
    connect(Hyprland::instance(), &Hyprland::clientsChanged, this, &GameMode::onClients);
    connect(Config::instance(), &Config::changed, this, [this] { onClients(m_clients); });
    apply();
}

void GameMode::setActive(bool on) {
    const bool was = active();
    if (on) {
        m_manual = true;
        m_suppressed = false;
    } else {
        m_manual = false;
        // Off while a game is fullscreen: stay off until it leaves.
        m_suppressed = !m_games.isEmpty();
    }
    save();
    if (active() != was)
        qCInfo(lcGameMode) << "game mode" << (on ? "on" : "off");
    apply();
    emit changed();
}

void GameMode::onClients(const QByteArray& json) {
    m_clients = json;
    const auto& cfg = Config::instance()->data().gameMode;
    const auto games = cfg.automatic && !json.isEmpty()
                           ? hypr::fullscreenGames(json, toQStringList(cfg.classes))
                           : QStringList();
    if (games == m_games)
        return;
    const bool was = active();
    m_games = games;
    if (m_games.isEmpty())
        m_suppressed = false;
    if (active() != was)
        qCInfo(lcGameMode).noquote() << "game mode" << (active() ? "on:" : "off:")
                                     << (m_games.isEmpty() ? QStringLiteral("no fullscreen game")
                                                           : m_games.join(u", "));
    apply();
    emit changed();
}

void GameMode::apply() {
    const bool on = active();
    if (on == m_applied)
        return;
    m_applied = on;
    auto* options = HyprOptions::instance();
    for (const auto& option : kGameOptions) {
        const QString name = QLatin1String(option.name);
        if (on)
            options->set(HyprOptions::Owner::GameMode, name, option.value);
        else
            options->clear(HyprOptions::Owner::GameMode, name);
    }
    Config::instance()->setGameMode(on);
}

QString GameMode::statePath() const {
    return QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) +
           QLatin1String("/island-shell/game-mode");
}

void GameMode::save() const {
    if (!m_manual) {
        QFile::remove(statePath());
        return;
    }
    QDir().mkpath(QFileInfo(statePath()).path());
    QFile f(statePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        f.write(qgetenv("HYPRLAND_INSTANCE_SIGNATURE"));
}

} // namespace island
