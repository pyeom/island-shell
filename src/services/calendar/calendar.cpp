#include "calendar.h"

#include "config.h"
#include "icsedit.h"
#include "quickevent.h"
#include "richtext.h"

#include <QCoreApplication>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJSEngine>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>

Q_LOGGING_CATEGORY(lcCalendar, "island.calendar")

namespace island {

namespace {

QString expandHome(const std::string& path) {
    auto p = QString::fromStdString(path);
    if (p.startsWith(QLatin1String("~/")))
        p = QDir::homePath() + p.mid(1);
    return QDir::cleanPath(p);
}

QString readMeta(const QString& dir, const char* name) {
    QFile f(dir + u'/' + QLatin1String(name));
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
}

bool writeFile(const QString& path, const QByteArray& data) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(data);
    return f.commit();
}

} // namespace

QString Calendar::googleRoot() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) +
           QLatin1String("/island-shell/google");
}

QStringList Calendar::roots() const {
    QStringList out;
    for (const auto& configured : Config::instance()->data().calendar.paths)
        out.append(expandHome(configured));
    if (QFileInfo(googleRoot()).isDir())
        out.append(googleRoot());
    out.removeDuplicates();
    return out;
}

bool Calendar::writable(const QString& path) const {
    // Only files under the calendars island reads, outside read-only ones.
    const auto file = QFileInfo(path).absoluteFilePath();
    const auto dir = QFileInfo(file).path();
    if (QFile::exists(dir + QLatin1String("/readonly")))
        return false;
    return std::ranges::any_of(roots(), [&](const QString& root) {
        return file.startsWith(root + u'/');
    });
}

Calendar* Calendar::create(QQmlEngine*, QJSEngine*) {
    static auto* cal = new Calendar(QCoreApplication::instance());
    QJSEngine::setObjectOwnership(cal, QJSEngine::CppOwnership);
    return cal;
}

Calendar::Calendar(QObject* parent) : QObject(parent) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(1000);
    connect(&m_debounce, &QTimer::timeout, this, &Calendar::reload);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_debounce,
            qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_debounce,
            qOverload<>(&QTimer::start));
    connect(Config::instance(), &Config::changed, &m_debounce, qOverload<>(&QTimer::start));

    m_midnight.setSingleShot(true);
    connect(&m_midnight, &QTimer::timeout, this, &Calendar::reload);
    m_soonTimer.setInterval(30 * 1000);
    connect(&m_soonTimer, &QTimer::timeout, this, &Calendar::checkSoon);
    m_soonTimer.start();
    reload();
}

void Calendar::reload() {
    const auto& cfg = Config::instance()->data().calendar;
    const QDateTime from = QDate::currentDate().addDays(-40).startOfDay();
    const QDateTime to = QDate::currentDate().addDays(cfg.days + 1).startOfDay();

    QList<CalendarEvent> events;
    QList<Source> sources;
    QStringList files;
    QStringList dirs;
    const auto searched = roots();
    for (const auto& root : searched) {
        if (!QFileInfo(root).isDir())
            continue;
        dirs.append(root);
        QDirIterator it(root, {QStringLiteral("*.ics")}, QDir::Files, QDirIterator::Subdirectories);
        while (it.hasNext()) {
            const auto path = it.next();
            QFile f(path);
            if (!f.open(QIODevice::ReadOnly))
                continue;
            files.append(path);
            // vdirsyncer: one collection per directory, with metadata files.
            const auto collection = QFileInfo(path).path();
            auto name = readMeta(collection, "displayname");
            if (name.isEmpty())
                name = QFileInfo(collection).fileName();
            const auto color = readMeta(collection, "color");
            const bool readOnly = QFile::exists(collection + QLatin1String("/readonly"));
            Source source{path, f.readAll(), name, color, readOnly};
            for (auto& ev : expandEvents(source.ics, from, to)) {
                ev.calendar = name;
                ev.color = color;
                ev.path = path;
                ev.readOnly = readOnly;
                events.append(std::move(ev));
            }
            sources.append(std::move(source));
            if (!dirs.contains(collection))
                dirs.append(collection);
        }
    }
    std::ranges::stable_sort(events, {}, &CalendarEvent::start);
    m_events = std::move(events);
    m_sources = std::move(sources);
    m_from = from;
    m_to = to;

    // Collections: folders with a displayname or .ics files (vdir layout),
    // including empty ones vdirsyncer just created. Read-only ones (Google
    // calendars shared with you, holidays) take no new events.
    QVariantList collections;
    for (const auto& root : searched) {
        QStringList candidates{root};
        for (const auto& sub : QDir(root).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name))
            candidates.append(root + u'/' + sub);
        for (const auto& dir : candidates) {
            const QDir d(dir);
            if (!d.exists() || (!QFile::exists(dir + QLatin1String("/displayname")) &&
                                d.entryList({QStringLiteral("*.ics")}, QDir::Files).isEmpty()) ||
                QFile::exists(dir + QLatin1String("/readonly")))
                continue;
            auto name = readMeta(dir, "displayname");
            if (name.isEmpty())
                name = d.dirName();
            collections.append(QVariantMap{{QStringLiteral("name"), name},
                                           {QStringLiteral("path"), dir},
                                           {QStringLiteral("color"), readMeta(dir, "color")},
                                           {QStringLiteral("google"), root == googleRoot()}});
        }
    }
    const auto wanted = QString::fromStdString(cfg.defaultCalendar);
    std::ranges::stable_partition(collections, [&](const QVariant& c) {
        const auto m = c.toMap();
        return !wanted.isEmpty() && (m.value(QStringLiteral("name")) == wanted ||
                                     QFileInfo(m.value(QStringLiteral("path")).toString()).fileName() == wanted);
    });
    m_collections = collections;
    m_files = files;

    if (!m_watcher.directories().isEmpty())
        m_watcher.removePaths(m_watcher.directories());
    if (!dirs.isEmpty())
        m_watcher.addPaths(dirs);

    qCInfo(lcCalendar) << "loaded" << m_events.size() << "events from" << m_files.size()
                       << "files";
    ++m_revision;
    scheduleMidnight();
    emit changed();
    checkSoon();
}

void Calendar::scheduleMidnight() {
    const auto now = QDateTime::currentDateTime();
    const auto next = QDate::currentDate().addDays(1).startOfDay().addSecs(5);
    m_midnight.start(static_cast<int>(std::min<qint64>(now.msecsTo(next), 24LL * 3600 * 1000)));
}

QVariantMap Calendar::toMap(const CalendarEvent& e) {
    return {
        {QStringLiteral("uid"), e.uid},
        {QStringLiteral("path"), e.path},
        {QStringLiteral("summary"), e.summary},
        {QStringLiteral("location"), e.location},
        {QStringLiteral("description"), e.description},
        {QStringLiteral("start"), e.start},
        {QStringLiteral("end"), e.end},
        {QStringLiteral("allDay"), e.allDay},
        {QStringLiteral("calendar"), e.calendar},
        {QStringLiteral("color"), e.color},
        {QStringLiteral("recurrenceId"), e.recurrenceId},
        {QStringLiteral("recurring"), e.recurring},
        {QStringLiteral("readOnly"), e.readOnly},
    };
}

QVariantList Calendar::eventsOn(const QDate& day) const {
    const auto start = day.startOfDay();
    const auto end = day.addDays(1).startOfDay();
    QVariantList out;
    for (const auto& e : m_events)
        if (e.start < end && e.end > start)
            out.append(toMap(e));
    return out;
}

QVariantList Calendar::eventsBetween(const QDateTime& from, const QDateTime& to) const {
    QVariantList out;
    if (from >= m_from && to <= m_to) {
        for (const auto& e : m_events)
            if (e.start < to && e.end > from)
                out.append(toMap(e));
        return out;
    }
    // Outside the range kept in memory: expand the files again.
    QList<CalendarEvent> events;
    for (const auto& source : m_sources) {
        for (auto& ev : expandEvents(source.ics, from, to)) {
            ev.calendar = source.calendar;
            ev.color = source.color;
            ev.path = source.path;
            ev.readOnly = source.readOnly;
            events.append(std::move(ev));
        }
    }
    std::ranges::stable_sort(events, {}, &CalendarEvent::start);
    for (const auto& e : events)
        out.append(toMap(e));
    return out;
}

QVariantMap Calendar::findEvent(const QString& uid, const QDateTime& start) const {
    // One occurrence of a recurring event: same UID, same start.
    const auto from = start.addDays(-1);
    const auto to = start.addDays(1);
    for (const auto& v : eventsBetween(from, to)) {
        const auto m = v.toMap();
        if (m.value(QStringLiteral("uid")).toString() == uid && m.value(QStringLiteral("start")).toDateTime() == start)
            return m;
    }
    return {};
}

QVariantList Calendar::upcoming(int limit) const {
    const auto now = QDateTime::currentDateTime();
    QVariantList out;
    for (const auto& e : m_events) {
        if (out.size() >= limit)
            break;
        if (e.end > now)
            out.append(toMap(e));
    }
    return out;
}

QList<int> Calendar::busyDays(int year, int month) const {
    const QDate first(year, month, 1);
    QList<int> days;
    for (const auto& e : m_events) {
        // Multi-day events mark every day they cover.
        for (QDate d = e.start.date(); d < e.end.date() || d == e.start.date(); d = d.addDays(1)) {
            if (d.year() == year && d.month() == month && !days.contains(d.day()))
                days.append(d.day());
            if (d > first.addMonths(1))
                break;
        }
    }
    std::ranges::sort(days);
    return days;
}

QString Calendar::defaultCollection() const {
    if (!m_collections.isEmpty())
        return m_collections.first().toMap().value(QStringLiteral("path")).toString();
    // No calendars yet: a local one, created with the first event.
    const auto& paths = Config::instance()->data().calendar.paths;
    return paths.empty() ? QString() : expandHome(paths.back()) + QLatin1String("/local");
}

QString Calendar::descriptionHtml(const QString& description) const {
    return descriptionToHtml(description);
}

QVariantMap Calendar::previewQuick(const QString& text) const {
    QString error;
    const auto e = parseQuickEvent(text, QDateTime::currentDateTime(), &error);
    if (!e)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), error}};
    if (defaultCollection().isEmpty())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("no calendar folders in [calendar] paths")}};
    return {
        {QStringLiteral("ok"), true},
        {QStringLiteral("summary"), e->summary},
        {QStringLiteral("start"), e->start},
        {QStringLiteral("end"), e->end},
        {QStringLiteral("allDay"), e->allDay},
        {QStringLiteral("calendar"), m_collections.isEmpty()
                                         ? QVariant(QStringLiteral("Local"))
                                         : m_collections.first().toMap().value(QStringLiteral("name"))},
    };
}

bool Calendar::addQuick(const QString& text) {
    const auto e = parseQuickEvent(text, QDateTime::currentDateTime());
    return e && addEvent(e->summary, e->start, e->end, e->allDay);
}

bool Calendar::addEvent(const QString& summary, const QDateTime& start, const QDateTime& end,
                        bool allDay, const QString& collectionPath, const QString& location,
                        const QString& description) {
    const auto dir = collectionPath.isEmpty() ? defaultCollection() : collectionPath;
    if (dir.isEmpty() || summary.trimmed().isEmpty() || !start.isValid() || end < start)
        return false;
    // vdir: one event per file, named after its UID (Google's CalDAV wants
    // the two to match).
    const auto uid = QUuid::createUuid().toString(QUuid::WithoutBraces);
    EventFields e{summary.trimmed(), location, description, start,
                  end.isValid() ? end : start.addSecs(3600), allDay};
    if (allDay) {
        e.start = start.date().startOfDay();
        e.end = std::max(end.date(), start.date().addDays(1)).startOfDay();
    }
    if (!QFileInfo::exists(dir)) {
        if (!QDir().mkpath(dir))
            return false;
        QFile name(dir + QLatin1String("/displayname"));
        if (name.open(QIODevice::WriteOnly))
            name.write("Local\n");
    }
    const auto path = dir + u'/' + uid + QLatin1String(".ics");
    if (!writable(path))
        return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::NewOnly))
        return false;
    f.write(newEventIcs(e, uid, QDateTime::currentDateTimeUtc()));
    f.close();
    qCInfo(lcCalendar).noquote() << "added" << e.summary << "to" << dir;
    reload();
    emit edited(path);
    return true;
}

bool Calendar::updateEvent(const QString& path, const QString& uid, const QDateTime& recurrenceId,
                           bool series, const QString& summary, const QDateTime& start,
                           const QDateTime& end, bool allDay, const QString& location,
                           const QString& description) {
    if (!writable(path))
        return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    EventFields e{summary, location, description, start, end, allDay};
    if (allDay) {
        e.start = start.date().startOfDay();
        e.end = std::max(end.date(), start.date().addDays(1)).startOfDay();
    }
    const auto ics = editEventIcs(f.readAll(), uid, recurrenceId,
                                  series ? EditScope::Series : EditScope::Occurrence, e,
                                  QDateTime::currentDateTimeUtc());
    f.close();
    if (!ics || !writeFile(path, *ics))
        return false;
    qCInfo(lcCalendar).noquote() << "changed" << summary << "in" << path;
    reload();
    emit edited(path);
    return true;
}

bool Calendar::deleteEvent(const QString& path, const QString& uid, const QDateTime& recurrenceId,
                           bool series) {
    if (!writable(path))
        return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return false;
    const auto ics = deleteEventIcs(f.readAll(), uid, recurrenceId,
                                    series ? EditScope::Series : EditScope::Occurrence,
                                    QDateTime::currentDateTimeUtc());
    f.close();
    if (!ics)
        return false;
    if (ics->isEmpty() ? !QFile::remove(path) : !writeFile(path, *ics))
        return false;
    qCInfo(lcCalendar).noquote() << "deleted" << uid << "from" << path;
    reload();
    emit edited(path);
    return true;
}

void Calendar::checkSoon() {
    const int minutes = Config::instance()->data().calendar.reminderMinutes;
    const auto now = QDateTime::currentDateTime();
    QVariantMap soon;
    if (minutes > 0) {
        for (const auto& e : m_events) {
            if (e.allDay)
                continue;
            // From `minutes` before start until it has been running for 5 minutes.
            if (e.start > now.addSecs(minutes * 60LL))
                break;
            if (e.start.addSecs(5 * 60) > now) {
                soon = toMap(e);
                break;
            }
        }
    }
    if (soon != m_soon) {
        m_soon = soon;
        emit soonChanged();
    }
}

} // namespace island
