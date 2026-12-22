#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QHash>
#include <QList>
#include <QString>
#include <QStringList>

namespace island {

// One <response> of a WebDAV multistatus.
struct DavResponse {
    QString href;
    QString etag;
    int status = 200; // of the propstat that carried the properties
    QByteArray calendarData;
};

QList<DavResponse> parseMultistatus(const QByteArray& xml);

// REPORT bodies: the etags of events from `from` on (calendar-query), and
// the data of some of them (calendar-multiget).
QByteArray calendarQueryBody(const QDateTime& from);
QByteArray calendarMultigetBody(const QStringList& hrefs);

// The item name (file name) in an href: its last segment, decoded.
QString hrefName(const QString& href);

// Two-way sync of a collection, decided from what each side has now and
// what both had after the last sync (`status`), all keyed by item name.
struct SyncStatusItem {
    QString etag;    // remote, after the last sync
    QByteArray hash; // local, after the last sync
};

struct SyncPlan {
    QStringList download;     // remote → local (new or changed there)
    QStringList upload;       // local → remote, replacing what was there
    QStringList create;       // local → remote, new
    QStringList removeRemote; // deleted here
    QStringList removeLocal;  // deleted there
    QStringList forget;       // gone on both sides
};

// A change on both sides goes to the remote one. `readOnly`: local changes
// are undone by downloading again, and local deletions come back. So do
// mass deletions (an empty folder, or most of it gone at once): those are a
// wiped folder, and deleting them on the server would lose the calendar.
SyncPlan planSync(const QHash<QString, QString>& remote, const QHash<QString, QByteArray>& local,
                  const QHash<QString, SyncStatusItem>& status, bool readOnly = false);

} // namespace island
