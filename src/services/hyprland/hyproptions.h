#pragma once

#include <QHash>
#include <QList>
#include <QMap>
#include <QObject>
#include <QVariant>

#include <functional>
#include <optional>

namespace island {

// Hyprland options the island changes at runtime (power modes, game mode).
//
// Several owners can want the same option; the highest Owner wins. The value
// Hyprland had before the first change is read once and put back when no
// owner wants the option changed any more, and when the island quits. After
// Hyprland reloads its config, the reloaded values become the ones to put
// back and the owners' values are applied again.
//
// The values to put back are also kept in a state file while they differ, so
// an island that crashed restores them on its next start (same Hyprland
// instance only).
class HyprOptions : public QObject {
    Q_OBJECT

public:
    enum class Owner { PowerMode = 0, GameMode = 1 };

    static HyprOptions* instance();

    // `value` has the option's type: bool, or double for numbers.
    void set(Owner owner, const QString& option, const QVariant& value);
    void clear(Owner owner, const QString& option);

private:
    explicit HyprOptions(QObject* parent = nullptr);

    struct Entry {
        QMetaType::Type type = QMetaType::Bool;
        // Owner -> value; the last (highest owner) wins.
        QMap<int, QVariant> wants;
        // Hyprland's value before the island changed it.
        std::optional<QVariant> original;
        // What Hyprland has now, as far as the island knows.
        QVariant current;
        bool reading = false;
    };

    void update(const QString& option);
    void read(const QString& option);
    void send(const QString& option, const QVariant& value);
    // Runs `fn` once the config syntax (Lua or hyprland.conf) is known, in
    // the order of the calls.
    void whenReady(std::function<void()> fn);
    void findSyntax();
    void onConfigReloaded();
    void restoreAll();
    void restoreSaved();
    void save() const;
    QString statePath() const;

    QHash<QString, Entry> m_entries;
    std::optional<bool> m_lua;
    QList<std::function<void()>> m_queue;
};

} // namespace island
