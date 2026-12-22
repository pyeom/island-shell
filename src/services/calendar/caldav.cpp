#include "caldav.h"

#include <QSet>
#include <QUrl>
#include <QXmlStreamReader>

using namespace Qt::StringLiterals;

namespace island {

namespace {

constexpr auto kDav = "DAV:"_L1;
constexpr auto kCalDav = "urn:ietf:params:xml:ns:caldav"_L1;

int statusCode(const QString& line) {
    // "HTTP/1.1 404 Not Found"
    const auto parts = line.split(u' ', Qt::SkipEmptyParts);
    return parts.size() >= 2 ? parts[1].toInt() : 0;
}

QString escapeXml(const QString& s) {
    return s.toHtmlEscaped();
}

} // namespace

QList<DavResponse> parseMultistatus(const QByteArray& xml) {
    QList<DavResponse> out;
    QXmlStreamReader r(xml);
    DavResponse current;
    bool inResponse = false;
    // Properties of one propstat, kept until it ends (its status may come
    // before or after them).
    QString etag;
    QByteArray data;
    bool inPropstat = false;
    int propstatStatus = 0;
    int responseStatus = 0;
    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            const auto ns = r.namespaceUri();
            const auto name = r.name();
            if (ns == kDav && name == "response"_L1) {
                current = {};
                current.status = 0;
                inResponse = true;
                responseStatus = 0;
            } else if (!inResponse) {
                continue;
            } else if (ns == kDav && name == "href"_L1 && !inPropstat) {
                current.href = r.readElementText().trimmed();
            } else if (ns == kDav && name == "propstat"_L1) {
                inPropstat = true;
                propstatStatus = 0;
                etag.clear();
                data.clear();
            } else if (ns == kDav && name == "getetag"_L1) {
                etag = r.readElementText().trimmed();
            } else if (ns == kCalDav && name == "calendar-data"_L1) {
                data = r.readElementText().toUtf8();
            } else if (ns == kDav && name == "status"_L1) {
                const int code = statusCode(r.readElementText());
                (inPropstat ? propstatStatus : responseStatus) = code;
            }
        } else if (r.isEndElement() && r.namespaceUri() == kDav) {
            if (r.name() == "propstat"_L1 && inPropstat) {
                inPropstat = false;
                if (propstatStatus >= 200 && propstatStatus < 300) {
                    current.status = propstatStatus;
                    if (!etag.isEmpty())
                        current.etag = etag;
                    if (!data.isEmpty())
                        current.calendarData = data;
                } else if (current.status == 0) {
                    current.status = propstatStatus;
                }
            } else if (r.name() == "response"_L1 && inResponse) {
                if (responseStatus)
                    current.status = responseStatus;
                if (current.status == 0)
                    current.status = 200;
                if (!current.href.isEmpty())
                    out.append(current);
                inResponse = false;
            }
        }
    }
    return out;
}

QByteArray calendarQueryBody(const QDateTime& from) {
    const auto start = from.toUTC().toString(u"yyyyMMdd'T'HHmmss'Z'"_s);
    return QStringLiteral(
               "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
               "<C:calendar-query xmlns:D=\"DAV:\" xmlns:C=\"urn:ietf:params:xml:ns:caldav\">"
               "<D:prop><D:getetag/></D:prop>"
               "<C:filter><C:comp-filter name=\"VCALENDAR\"><C:comp-filter name=\"VEVENT\">"
               "<C:time-range start=\"%1\"/>"
               "</C:comp-filter></C:comp-filter></C:filter>"
               "</C:calendar-query>")
        .arg(start)
        .toUtf8();
}

QByteArray calendarMultigetBody(const QStringList& hrefs) {
    QString body = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
        "<C:calendar-multiget xmlns:D=\"DAV:\" xmlns:C=\"urn:ietf:params:xml:ns:caldav\">"
        "<D:prop><D:getetag/><C:calendar-data/></D:prop>");
    for (const auto& href : hrefs)
        body += "<D:href>"_L1 + escapeXml(href) + "</D:href>"_L1;
    body += "</C:calendar-multiget>"_L1;
    return body.toUtf8();
}

QString hrefName(const QString& href) {
    QString path = href;
    while (path.endsWith(u'/'))
        path.chop(1);
    return QUrl::fromPercentEncoding(path.section(u'/', -1).toUtf8());
}

SyncPlan planSync(const QHash<QString, QString>& remote, const QHash<QString, QByteArray>& local,
                  const QHash<QString, SyncStatusItem>& status, bool readOnly) {
    QSet<QString> names;
    for (auto it = remote.begin(); it != remote.end(); ++it)
        names.insert(it.key());
    for (auto it = local.begin(); it != local.end(); ++it)
        names.insert(it.key());
    for (auto it = status.begin(); it != status.end(); ++it)
        names.insert(it.key());
    QStringList sorted(names.begin(), names.end());
    sorted.sort();

    SyncPlan plan;
    for (const auto& name : std::as_const(sorted)) {
        const bool r = remote.contains(name);
        const bool l = local.contains(name);
        const auto s = status.constFind(name);
        const bool known = s != status.constEnd();
        // An unknown etag (a server that didn't send one) counts as changed.
        const bool remoteChanged = !known || s->etag.isEmpty() || remote.value(name) != s->etag;
        const bool localChanged = !known || local.value(name) != s->hash;
        if (r && l) {
            if (remoteChanged)
                plan.download.append(name);
            else if (localChanged)
                (readOnly ? plan.download : plan.upload).append(name);
        } else if (r) {
            if (!known || remoteChanged || readOnly)
                plan.download.append(name);
            else
                plan.removeRemote.append(name);
        } else if (l) {
            if (known || readOnly)
                plan.removeLocal.append(name);
            else
                plan.create.append(name);
        } else {
            plan.forget.append(name);
        }
    }
    // Local files missing en masse is a wiped or moved folder, not the
    // user deleting events one by one: bring them back rather than delete
    // them on the server.
    const auto gone = plan.removeRemote.size();
    const bool wiped = (local.isEmpty() && gone >= 2) || (gone >= 10 && gone * 2 > status.size());
    if (wiped) {
        plan.download += plan.removeRemote;
        plan.download.sort();
        plan.removeRemote.clear();
    }
    return plan;
}

} // namespace island
