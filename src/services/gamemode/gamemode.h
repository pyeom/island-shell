#pragma once

#include <QByteArray>
#include <QObject>
#include <QStringList>
#include <QtQml/qqmlregistration.h>

class QQmlEngine;
class QJSEngine;

namespace island {

// Game mode: Hyprland's blur, shadows, glow and animations off and inactive
// windows opaque (through HyprOptions, put back afterwards), the island's
// animations off, and the island out of the way of fullscreen windows: its
// surface is unmapped there so Hyprland can scan the game out directly.
//
// On when asked (quick settings, `islandctl gamemode on`), or by itself while
// a game ([game_mode] classes) is fullscreen. Turning it off while a game is
// fullscreen keeps it off until that game leaves fullscreen. Asking for the
// state it is already in does nothing, so launchers can call it before and
// after every game.
class GameMode : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    Q_PROPERTY(bool active READ active NOTIFY changed)
    // On only because a game is fullscreen.
    Q_PROPERTY(bool automatic READ automatic NOTIFY changed)
    // Classes of the fullscreen games, when [game_mode] auto is on.
    Q_PROPERTY(QStringList games READ games NOTIFY changed)

public:
    static GameMode* instance();
    static GameMode* create(QQmlEngine*, QJSEngine*);

    bool active() const { return m_manual || detected(); }
    bool automatic() const { return active() && !m_manual; }
    QStringList games() const { return m_games; }

    Q_INVOKABLE void setActive(bool on);
    Q_INVOKABLE void toggle() { setActive(!active()); }

signals:
    void changed();

private:
    explicit GameMode(QObject* parent = nullptr);
    bool detected() const { return !m_games.isEmpty() && !m_suppressed; }
    void onClients(const QByteArray& json);
    void apply();
    void save() const;
    QString statePath() const;

    // Turned on by hand (kept across island restarts in one session).
    bool m_manual = false;
    // Turned off by hand while a game was fullscreen.
    bool m_suppressed = false;
    QStringList m_games;
    QByteArray m_clients;
    bool m_applied = false;
};

} // namespace island
