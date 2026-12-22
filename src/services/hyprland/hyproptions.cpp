#include "hyproptions.h"

#include "hyprland.h"
#include "hyprlandparse.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QStandardPaths>
#include <QTimer>

Q_LOGGING_CATEGORY(lcHyprOptions, "island.hyproptions")

namespace island {

HyprOptions* HyprOptions::instance() {
    static auto* o = new HyprOptions(QCoreApplication::instance());
    return o;
}

HyprOptions::HyprOptions(QObject* parent) : QObject(parent) {
    auto* h = Hyprland::instance();
    if (!h->available())
        return;
    connect(h, &Hyprland::event, this, [this](const QString& name, const QString&) {
        if (name == u"configreloaded")
            onConfigReloaded();
    });
    connect(qApp, &QCoreApplication::aboutToQuit, this, &HyprOptions::restoreAll);
    // First in the queue: what a crashed island left changed.
    restoreSaved();
    findSyntax();
}

void HyprOptions::findSyntax() {
    Hyprland::instance()->configIsLua([this](bool lua) {
        if (!Hyprland::instance()->knownLua()) {
            // No answer (Hyprland busy or restarting): ask again.
            QTimer::singleShot(2000, this, &HyprOptions::findSyntax);
            return;
        }
        m_lua = lua;
        const auto queue = std::exchange(m_queue, {});
        for (const auto& fn : queue)
            fn();
    });
}

void HyprOptions::whenReady(std::function<void()> fn) {
    if (m_lua)
        fn();
    else
        m_queue.append(std::move(fn));
}

void HyprOptions::set(Owner owner, const QString& option, const QVariant& value) {
    if (!Hyprland::instance()->available())
        return;
    auto& e = m_entries[option];
    if (e.wants.isEmpty() && !e.original && !e.reading)
        e.type = value.typeId() == QMetaType::Bool ? QMetaType::Bool : QMetaType::Double;
    e.wants.insert(static_cast<int>(owner), value);
    update(option);
}

void HyprOptions::clear(Owner owner, const QString& option) {
    const auto it = m_entries.find(option);
    if (it == m_entries.end() || !it->wants.remove(static_cast<int>(owner)))
        return;
    update(option);
}

void HyprOptions::update(const QString& option) {
    const auto it = m_entries.find(option);
    if (it == m_entries.end())
        return;
    auto& e = *it;
    if (e.wants.isEmpty()) {
        if (e.reading)
            return; // the read's reply comes back here
        if (e.original && e.current != *e.original)
            send(option, *e.original);
        m_entries.erase(it);
        save();
        return;
    }
    if (!e.original) {
        if (!e.reading)
            read(option);
        return;
    }
    const auto want = e.wants.last();
    if (e.current != want)
        send(option, want);
}

void HyprOptions::read(const QString& option) {
    m_entries[option].reading = true;
    whenReady([this, option] {
        Hyprland::instance()->request("j/getoption " + option.toUtf8(), [this, option](const QByteArray& reply) {
            const auto it = m_entries.find(option);
            if (it == m_entries.end())
                return;
            it->reading = false;
            const auto value = hypr::parseOptionValue(reply, it->type);
            if (!value) {
                // Not in this Hyprland version: leave it alone.
                qCWarning(lcHyprOptions).noquote() << "cannot read" << option << "->" << reply.trimmed();
                m_entries.erase(it);
                return;
            }
            it->original = *value;
            it->current = *value;
            save();
            update(option);
        });
    });
}

void HyprOptions::send(const QString& option, const QVariant& value) {
    m_entries[option].current = value;
    whenReady([this, option, value] {
        const auto command = *m_lua ? hypr::luaSetOption(option, value) : hypr::confSetOption(option, value);
        Hyprland::instance()->request(command, [command](const QByteArray& reply) {
            if (reply.trimmed() != "ok")
                qCWarning(lcHyprOptions).noquote() << command << "->" << reply.trimmed();
        });
    });
}

void HyprOptions::onConfigReloaded() {
    // The reload put every option back to the config: those are the values
    // to restore now, and the owners' changes are gone.
    for (auto it = m_entries.begin(); it != m_entries.end();) {
        if (it->wants.isEmpty() && !it->reading) {
            it = m_entries.erase(it);
            continue;
        }
        it->original.reset();
        it->current = QVariant();
        if (!it->reading)
            read(it.key());
        ++it;
    }
    save();
}

void HyprOptions::restoreAll() {
    // The event loop is stopping: blocking requests, or nothing would be sent.
    if (m_lua) {
        for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
            if (!it->original || it->current == *it->original)
                continue;
            Hyprland::instance()->requestNow(*m_lua ? hypr::luaSetOption(it.key(), *it->original)
                                                    : hypr::confSetOption(it.key(), *it->original));
        }
    }
    m_entries.clear();
    save();
}

QString HyprOptions::statePath() const {
    return QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) +
           QLatin1String("/island-shell/hypr-options.json");
}

void HyprOptions::save() const {
    QJsonObject options;
    for (auto it = m_entries.cbegin(); it != m_entries.cend(); ++it) {
        if (it->original)
            options.insert(it.key(), QJsonValue::fromVariant(*it->original));
    }
    const auto path = statePath();
    if (options.isEmpty()) {
        QFile::remove(path);
        return;
    }
    QDir().mkpath(QFileInfo(path).path());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    const QJsonObject root{
        {QStringLiteral("instance"), qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE")},
        {QStringLiteral("options"), options},
    };
    f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
}

void HyprOptions::restoreSaved() {
    QFile f(statePath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const auto root = QJsonDocument::fromJson(f.readAll()).object();
    f.close();
    QFile::remove(statePath());
    // Another Hyprland (a new session) started from its config.
    if (root.value(u"instance").toString() != qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE"))
        return;
    const auto options = root.value(u"options").toObject();
    for (auto it = options.begin(); it != options.end(); ++it) {
        const auto option = it.key();
        const auto value = it->isBool() ? QVariant(it->toBool()) : QVariant(it->toDouble());
        qCInfo(lcHyprOptions).noquote() << "restoring" << option << "left changed by the last run";
        whenReady([option, value, this] {
            Hyprland::instance()->request(*m_lua ? hypr::luaSetOption(option, value)
                                                 : hypr::confSetOption(option, value));
        });
    }
}

} // namespace island
