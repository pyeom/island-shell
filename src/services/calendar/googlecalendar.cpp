#include "googlecalendar.h"

#include "calendar.h"
#include "config.h"
#include "googleoauth.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDesktopServices>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QJSEngine>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QNetworkReply>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTcpServer>
#include <QTcpSocket>

#include <qt6keychain/keychain.h>

Q_LOGGING_CATEGORY(lcGoogle, "island.google")

using namespace Qt::StringLiterals;

namespace island {

namespace {

constexpr auto kKeychainService = "island-shell"_L1;
constexpr auto kKeychainKey = "google-calendar"_L1;
// Events this far back are synced; older ones stay on Google only.
constexpr int kPastDays = 365;
constexpr int kMultigetBatch = 50;

QString statusPath() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericStateLocation) +
           "/island-shell/google-calendar.json"_L1;
}

QByteArray hashOf(const QByteArray& data) {
    return QCryptographicHash::hash(data, QCryptographicHash::Sha1).toHex();
}

bool writeFile(const QString& path, const QByteArray& data) {
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    f.write(data);
    return f.commit();
}

// Writes a vdir metadata file only when it changes (each write wakes the
// calendar's file watcher).
void writeMeta(const QString& dir, const QString& name, const QString& value) {
    const auto path = dir + u'/' + name;
    QFile f(path);
    if (f.open(QIODevice::ReadOnly) && QString::fromUtf8(f.readAll()).trimmed() == value)
        return;
    f.close();
    writeFile(path, value.toUtf8() + '\n');
}

bool ok(int status) {
    return status >= 200 && status < 300;
}

// "Not Found" for a reply's HTTP status, or the network error.
QString describe(int status, QNetworkReply* reply) {
    if (status)
        return u"HTTP %1"_s.arg(status);
    return reply ? reply->errorString() : u"no connection"_s;
}

// Google's JSON error message, when there is one.
QString apiMessage(const QByteArray& body) {
    const auto e = QJsonDocument::fromJson(body).object().value("error"_L1);
    if (e.isObject())
        return e.toObject().value("message"_L1).toString();
    return QJsonDocument::fromJson(body).object().value("error_description"_L1).toString();
}

const char* kDonePage =
    "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n"
    "<!doctype html><meta charset=utf-8><title>Island Shell</title>"
    "<body style=\"font-family:sans-serif;background:#111;color:#eee;display:grid;place-items:center;height:90vh\">"
    "<p>%1</p></body>";

} // namespace

GoogleCalendar* GoogleCalendar::instance() {
    static auto* g = new GoogleCalendar(QCoreApplication::instance());
    return g;
}

GoogleCalendar* GoogleCalendar::create(QQmlEngine*, QJSEngine*) {
    auto* g = instance();
    QJSEngine::setObjectOwnership(g, QJSEngine::CppOwnership);
    return g;
}

GoogleCalendar::GoogleCalendar(QObject* parent) : QObject(parent) {
    m_authTimeout.setSingleShot(true);
    m_authTimeout.setInterval(5 * 60 * 1000);
    connect(&m_authTimeout, &QTimer::timeout, this, [this] {
        cancelConnect();
        setError(tr("Nobody signed in within 5 minutes."));
    });

    connect(&m_interval, &QTimer::timeout, this, &GoogleCalendar::sync);
    m_hidden = Config::instance()->data().calendar.googleHidden;
    connect(Config::instance(), &Config::changed, this, [this] {
        scheduleFromConfig();
        // A calendar turned on or off in the settings.
        const auto& hidden = Config::instance()->data().calendar.googleHidden;
        if (hidden != m_hidden) {
            m_hidden = hidden;
            emit changed();
            sync();
        }
    });

    // Island changed a Google event: send it soon, not at the next interval.
    m_afterEdit.setSingleShot(true);
    m_afterEdit.setInterval(2000);
    connect(&m_afterEdit, &QTimer::timeout, this, &GoogleCalendar::sync);
    connect(Calendar::instance(), &Calendar::edited, this, [this](const QString& path) {
        if (m_state == "connected"_L1 && path.startsWith(Calendar::googleRoot() + u'/'))
            m_afterEdit.start();
    });

    loadStatus();
    loadSecrets();
}

QVariantList GoogleCalendar::calendars() const {
    QVariantList out;
    for (const auto& c : m_calendars)
        out.append(QVariantMap{{u"id"_s, c.id},
                               {u"name"_s, c.name},
                               {u"color"_s, c.color},
                               {u"readOnly"_s, c.readOnly},
                               {u"enabled"_s, enabled(c.id)}});
    return out;
}

void GoogleCalendar::setState(const QString& state) {
    if (m_state == state)
        return;
    m_state = state;
    scheduleFromConfig();
    emit changed();
}

void GoogleCalendar::setError(const QString& error) {
    if (!error.isEmpty())
        qCWarning(lcGoogle).noquote() << error;
    m_error = error;
    emit changed();
}

void GoogleCalendar::syncError(const QString& error) {
    if (!stale())
        setError(error);
}

void GoogleCalendar::scheduleFromConfig() {
    const int minutes = Config::instance()->data().calendar.googleInterval;
    if (m_state == "connected"_L1 && minutes > 0) {
        if (m_interval.interval() != minutes * 60 * 1000 || !m_interval.isActive())
            m_interval.start(minutes * 60 * 1000);
    } else {
        m_interval.stop();
    }
}

bool GoogleCalendar::enabled(const QString& id) const {
    const auto& hidden = Config::instance()->data().calendar.googleHidden;
    return std::ranges::find(hidden, id.toStdString()) == hidden.end();
}

QString GoogleCalendar::dirFor(const QString& id) const {
    return Calendar::googleRoot() + u'/' + google::calendarDirName(id);
}

// --- Keyring -----------------------------------------------------------------

void GoogleCalendar::loadSecrets() {
    auto* job = new QKeychain::ReadPasswordJob(kKeychainService, this);
    job->setKey(kKeychainKey);
    connect(job, &QKeychain::Job::finished, this, [this, job] {
        if (job->error() == QKeychain::NoError) {
            const auto o = QJsonDocument::fromJson(job->textData().toUtf8()).object();
            m_clientId = o.value("client_id"_L1).toString();
            m_clientSecret = o.value("client_secret"_L1).toString();
            m_refreshToken = o.value("refresh_token"_L1).toString();
            m_account = o.value("account"_L1).toString();
        } else if (job->error() != QKeychain::EntryNotFound) {
            setError(tr("Couldn't read the keyring: %1").arg(job->errorString()));
        }
        if (m_refreshToken.isEmpty()) {
            setState(u"disconnected"_s);
            return;
        }
        setState(u"connected"_s);
        sync();
    });
    job->start();
}

void GoogleCalendar::saveSecrets() {
    auto* job = new QKeychain::WritePasswordJob(kKeychainService, this);
    job->setKey(kKeychainKey);
    const QJsonObject o{{"client_id"_L1, m_clientId},
                        {"client_secret"_L1, m_clientSecret},
                        {"refresh_token"_L1, m_refreshToken},
                        {"account"_L1, m_account}};
    job->setTextData(QString::fromUtf8(QJsonDocument(o).toJson(QJsonDocument::Compact)));
    connect(job, &QKeychain::Job::finished, this, [this, job] {
        if (job->error() != QKeychain::NoError)
            setError(tr("Couldn't save to the keyring, so you'll have to connect again next time: %1")
                         .arg(job->errorString()));
    });
    job->start();
}

// --- Authorization -----------------------------------------------------------

void GoogleCalendar::connectAccount(const QString& clientId, const QString& clientSecret) {
    if (clientId.trimmed().isEmpty() || clientSecret.trimmed().isEmpty()) {
        setError(tr("Both the client ID and the client secret are needed."));
        return;
    }
    cancelConnect();
    m_server = new QTcpServer(this);
    if (!m_server->listen(QHostAddress::LocalHost, 0)) {
        setError(tr("Couldn't listen for Google's answer: %1").arg(m_server->errorString()));
        delete m_server;
        return;
    }
    connect(m_server, &QTcpServer::newConnection, this, &GoogleCalendar::onRedirect);
    m_pendingClientId = clientId.trimmed();
    m_pendingClientSecret = clientSecret.trimmed();
    m_redirectUri = u"http://127.0.0.1:%1"_s.arg(m_server->serverPort());
    m_verifier = google::randomVerifier();
    m_authState = google::randomVerifier().left(24);
    const auto url = google::authUrl(m_pendingClientId, m_redirectUri,
                                     google::pkceChallenge(m_verifier), m_authState);
    m_authUrl = url.toString(QUrl::FullyEncoded);
    m_error.clear();
    m_authTimeout.start();
    setState(u"authorizing"_s);
    QDesktopServices::openUrl(url);
}

void GoogleCalendar::cancelConnect() {
    m_authTimeout.stop();
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
    }
    m_authUrl.clear();
    m_verifier.clear();
    if (m_state == "authorizing"_L1)
        setState(m_refreshToken.isEmpty() ? u"disconnected"_s : u"connected"_s);
    else
        emit changed();
}

void GoogleCalendar::onRedirect() {
    while (m_server && m_server->hasPendingConnections()) {
        QTcpSocket* socket = m_server->nextPendingConnection();
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        auto buffer = std::make_shared<QByteArray>();
        connect(socket, &QTcpSocket::readyRead, this, [this, socket, buffer] {
            buffer->append(socket->readAll());
            if (!buffer->contains("\r\n\r\n")) {
                if (buffer->size() > 16 * 1024)
                    socket->abort();
                return;
            }
            const auto redirect = google::parseRedirect(*buffer);
            if (!redirect) {
                socket->write("HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n");
                socket->disconnectFromHost();
                return;
            }
            const bool good = redirect->error.isEmpty() && redirect->state == m_authState;
            const auto message = good ? tr("Island Shell is connected to Google Calendar. You can close this tab.")
                                      : tr("Google Calendar was not connected. You can close this tab.");
            socket->write(QString::fromLatin1(kDonePage).arg(message.toHtmlEscaped()).toUtf8());
            socket->disconnectFromHost();
            if (m_verifier.isEmpty())
                return; // cancelled meanwhile, or a second request
            if (!good) {
                cancelConnect();
                setError(redirect->error == "access_denied"_L1
                             ? tr("Access was denied in the browser.")
                             : tr("Google answered with an error: %1").arg(redirect->error));
                return;
            }
            exchangeCode(redirect->code);
        });
    }
}

void GoogleCalendar::exchangeCode(const QString& code) {
    QNetworkRequest req(QUrl(QString::fromLatin1(google::kTokenEndpoint)));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded"_ba);
    req.setTransferTimeout(30000);
    auto* reply = m_net.post(req, google::codeExchangeBody(m_pendingClientId, m_pendingClientSecret,
                                                           code, m_verifier, m_redirectUri));
    m_verifier.clear();
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        const auto tokens = google::parseTokenResponse(reply->readAll());
        if (!tokens.error.isEmpty() || tokens.refreshToken.isEmpty()) {
            cancelConnect();
            setError(tr("Google didn't accept the sign-in: %1")
                         .arg(tokens.error.isEmpty() ? u"no refresh token"_s : tokens.error));
            return;
        }
        if (!google::grantsCalendar(tokens.scope)) {
            cancelConnect();
            setError(tr("Google didn't give access to your calendars: on the consent screen, tick the "
                        "box for seeing and editing your calendars, then connect again."));
            return;
        }
        // A different account than before: its calendars aren't the old ones.
        if (!m_account.isEmpty() && tokens.email != m_account) {
            ++m_epoch;
            QDir(Calendar::googleRoot()).removeRecursively();
            m_status.clear();
            m_calendars.clear();
            saveStatus();
        }
        m_clientId = m_pendingClientId;
        m_clientSecret = m_pendingClientSecret;
        m_refreshToken = tokens.refreshToken;
        m_accessToken = tokens.accessToken;
        m_accessExpiry = QDateTime::currentDateTimeUtc().addSecs(tokens.expiresIn);
        m_account = tokens.email;
        finishAuth();
    });
}

void GoogleCalendar::finishAuth() {
    m_authTimeout.stop();
    if (m_server) {
        m_server->close();
        m_server->deleteLater();
    }
    m_authUrl.clear();
    m_pendingClientSecret.clear();
    m_error.clear();
    saveSecrets();
    qCInfo(lcGoogle).noquote() << "connected" << m_account;
    setState(u"connected"_s);
    sync();
}

void GoogleCalendar::disconnectAccount() {
    cancelConnect();
    if (!m_refreshToken.isEmpty()) {
        // Revoke, so the grant disappears from the account's third-party access.
        QUrl url(QString::fromLatin1(google::kRevokeEndpoint));
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded"_ba);
        auto* reply = m_net.post(req, "token=" + QUrl::toPercentEncoding(m_refreshToken));
        connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
    }
    auto* job = new QKeychain::DeletePasswordJob(kKeychainService, this);
    job->setKey(kKeychainKey);
    job->start();
    m_refreshToken.clear();
    m_accessToken.clear();
    m_clientSecret.clear();
    m_account.clear();
    m_calendars.clear();
    m_status.clear();
    m_lastSync = {};
    m_error.clear();
    m_syncAgain = false;
    ++m_epoch;
    QDir(Calendar::googleRoot()).removeRecursively();
    QFile::remove(statusPath());
    qCInfo(lcGoogle) << "disconnected";
    setState(u"disconnected"_s);
    Calendar::instance()->reload();
}

void GoogleCalendar::setCalendarEnabled(const QString& id, bool on) {
    QStringList hidden;
    for (const auto& h : Config::instance()->data().calendar.googleHidden)
        hidden.append(QString::fromStdString(h));
    if (on)
        hidden.removeAll(id);
    else if (!hidden.contains(id))
        hidden.append(id);
    Config::instance()->set(u"calendar.google_hidden"_s, hidden);
}

// --- HTTP --------------------------------------------------------------------

void GoogleCalendar::withToken(std::function<void(bool)> then) {
    if (!m_accessToken.isEmpty() && QDateTime::currentDateTimeUtc().addSecs(60) < m_accessExpiry) {
        then(true);
        return;
    }
    if (m_refreshToken.isEmpty()) {
        then(false);
        return;
    }
    QNetworkRequest req(QUrl(QString::fromLatin1(google::kTokenEndpoint)));
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded"_ba);
    req.setTransferTimeout(30000);
    auto* reply = m_net.post(req, google::refreshBody(m_clientId, m_clientSecret, m_refreshToken));
    connect(reply, &QNetworkReply::finished, this, [this, reply, then] {
        reply->deleteLater();
        const auto tokens = google::parseTokenResponse(reply->readAll());
        if (tokens.error == "invalid_grant"_L1 || tokens.error == "invalid_client"_L1 ||
            tokens.error == "unauthorized_client"_L1) {
            // Revoked, expired (unverified apps' tokens last 7 days) or a
            // deleted client: only signing in again helps. Local copies stay,
            // so changes not sent yet go out after that.
            m_refreshToken.clear();
            m_accessToken.clear();
            setState(u"disconnected"_s);
            setError(tr("Google no longer accepts this connection (%1). Connect again.").arg(tokens.error));
            then(false);
            return;
        }
        if (!tokens.error.isEmpty()) {
            setError(tr("Couldn't reach Google: %1")
                         .arg(reply->error() != QNetworkReply::NoError ? reply->errorString() : tokens.error));
            then(false);
            return;
        }
        if (!tokens.scope.isEmpty() && !google::grantsCalendar(tokens.scope)) {
            m_refreshToken.clear();
            m_accessToken.clear();
            setState(u"disconnected"_s);
            setError(tr("Google didn't give access to your calendars: on the consent screen, tick the "
                        "box for seeing and editing your calendars, then connect again."));
            then(false);
            return;
        }
        m_accessToken = tokens.accessToken;
        m_accessExpiry = QDateTime::currentDateTimeUtc().addSecs(tokens.expiresIn);
        then(true);
    });
}

void GoogleCalendar::request(const QByteArray& verb, const QUrl& url, const QByteArray& body,
                             const QList<std::pair<QByteArray, QByteArray>>& headers, Done done,
                             bool retried) {
    const int epoch = m_epoch;
    withToken([=, this](bool haveToken) {
        if (!haveToken || epoch != m_epoch) {
            done(0, {}, nullptr);
            return;
        }
        QNetworkRequest req(url);
        req.setRawHeader("Authorization", "Bearer " + m_accessToken.toLatin1());
        for (const auto& [name, value] : headers)
            req.setRawHeader(name, value);
        req.setTransferTimeout(60000);
        QNetworkReply* reply = body.isNull() && verb == "GET"
                                   ? m_net.get(req)
                                   : m_net.sendCustomRequest(req, verb, body);
        connect(reply, &QNetworkReply::finished, this, [=, this] {
            reply->deleteLater();
            if (epoch != m_epoch) {
                done(0, {}, nullptr); // the account went meanwhile
                return;
            }
            const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            if (status == 401 && !retried) {
                m_accessToken.clear();
                request(verb, url, body, headers, done, true);
                return;
            }
            done(status, reply->readAll(), reply);
        });
    });
}

void GoogleCalendar::runSteps(std::shared_ptr<QList<Step>> steps, Next done) {
    if (steps->isEmpty() || m_syncEpoch != m_epoch) {
        done();
        return;
    }
    const Step step = steps->takeFirst();
    step([this, steps, done] {
        // Queued, so long runs of local-only steps don't nest.
        QMetaObject::invokeMethod(this, [this, steps, done] { runSteps(steps, done); },
                                  Qt::QueuedConnection);
    });
}

// --- Sync --------------------------------------------------------------------

void GoogleCalendar::sync() {
    if (m_state != "connected"_L1)
        return;
    if (m_syncing) {
        m_syncAgain = true;
        return;
    }
    m_syncing = true;
    m_syncAgain = false;
    m_touchedFiles = false;
    m_syncEpoch = m_epoch;
    m_error.clear();
    emit changed();

    auto steps = std::make_shared<QList<Step>>();
    steps->append([this](Next next) { fetchCalendars(next); });
    steps->append([this, steps](Next next) {
        pruneCalendars();
        // One step per calendar, added now that the list is known.
        auto perCalendar = std::make_shared<QList<Step>>();
        for (const auto& cal : std::as_const(m_calendars))
            if (enabled(cal.id))
                perCalendar->append([this, cal](Next n) { syncCalendar(cal, n); });
        runSteps(perCalendar, next);
    });
    runSteps(steps, [this] { finishSync(); });
}

void GoogleCalendar::finishSync() {
    m_syncing = false;
    if (m_syncEpoch != m_epoch) {
        // Disconnected meanwhile: nothing of this sync is kept.
        emit changed();
        if (m_syncAgain && m_state == "connected"_L1)
            QMetaObject::invokeMethod(this, &GoogleCalendar::sync, Qt::QueuedConnection);
        return;
    }
    if (m_state == "connected"_L1 && m_error.isEmpty())
        m_lastSync = QDateTime::currentDateTime();
    saveStatus();
    if (m_touchedFiles)
        Calendar::instance()->reload();
    emit changed();
    if (m_syncAgain)
        QMetaObject::invokeMethod(this, &GoogleCalendar::sync, Qt::QueuedConnection);
}

void GoogleCalendar::fetchCalendars(Next next) {
    request("GET", google::calendarListUrl(), {}, {}, [this, next](int status, const QByteArray& body,
                                                                    QNetworkReply* reply) {
        if (stale()) {
            next();
            return;
        }
        if (!ok(status)) {
            // Without the Calendar API (only CalDAV enabled), the main
            // calendar still works: its id is the address.
            if (m_calendars.isEmpty() && !m_account.isEmpty())
                m_calendars.append({m_account, m_account, {}, false});
            const auto message = apiMessage(body);
            syncError(tr("Couldn't list the calendars (%1)%2")
                         .arg(describe(status, reply), message.isEmpty() ? QString() : ": "_L1 + message));
            next();
            return;
        }
        QList<RemoteCalendar> list;
        const auto items = QJsonDocument::fromJson(body).object().value("items"_L1).toArray();
        for (const auto& v : items) {
            const auto o = v.toObject();
            const auto role = o.value("accessRole"_L1).toString();
            if (role == "freeBusyReader"_L1)
                continue; // no event details to show
            RemoteCalendar c;
            c.id = o.value("id"_L1).toString();
            c.name = o.value("summaryOverride"_L1).toString();
            if (c.name.isEmpty())
                c.name = o.value("summary"_L1).toString();
            c.color = o.value("backgroundColor"_L1).toString();
            c.readOnly = role != "owner"_L1 && role != "writer"_L1;
            const bool primary = o.value("primary"_L1).toBool();
            if (primary)
                list.prepend(c);
            else
                list.append(c);
        }
        m_calendars = list;
        emit changed();
        next();
    });
}

void GoogleCalendar::pruneCalendars() {
    // Folders of calendars no longer synced (turned off, or gone).
    QStringList keep;
    for (const auto& c : std::as_const(m_calendars))
        if (enabled(c.id))
            keep.append(google::calendarDirName(c.id));
    const QDir root(Calendar::googleRoot());
    for (const auto& dir : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        if (keep.contains(dir))
            continue;
        QDir(root.filePath(dir)).removeRecursively();
        m_touchedFiles = true;
    }
    for (auto it = m_status.begin(); it != m_status.end();) {
        if (keep.contains(google::calendarDirName(it.key())))
            ++it;
        else
            it = m_status.erase(it);
    }
}

void GoogleCalendar::syncCalendar(const RemoteCalendar& cal, Next next) {
    const QString dir = dirFor(cal.id);
    // No folder (first sync, or deleted by hand): whatever the status says
    // was here is not a local deletion. Start over from Google's side.
    if (!QFileInfo::exists(dir + "/displayname"_L1))
        m_status.remove(cal.id);
    if (!QDir().mkpath(dir)) {
        syncError(tr("Couldn't create %1").arg(dir));
        next();
        return;
    }
    writeMeta(dir, u"displayname"_s, cal.name);
    writeMeta(dir, u"color"_s, cal.color);
    if (cal.readOnly)
        writeMeta(dir, u"readonly"_s, u"1"_s);
    else
        QFile::remove(dir + "/readonly"_L1);

    const QUrl collection = google::caldavEventsUrl(cal.id);
    const auto from = QDateTime::currentDateTimeUtc().addDays(-kPastDays);
    request("REPORT", collection, calendarQueryBody(from),
            {{"Depth", "1"}, {"Content-Type", "application/xml; charset=utf-8"}},
            [this, cal, dir, collection, next](int status, const QByteArray& body, QNetworkReply* reply) {
        if (stale()) {
            next();
            return;
        }
        if (status != 207) {
            const auto message = apiMessage(body);
            syncError(tr("Couldn't sync %1 (%2)%3")
                          .arg(cal.name, describe(status, reply),
                               status == 403 ? tr(": is the CalDAV API enabled for your client?") : QString()));
            if (!message.isEmpty())
                qCWarning(lcGoogle).noquote() << message;
            next();
            return;
        }
        QHash<QString, QString> remote;
        QHash<QString, QString> hrefs;
        for (const auto& r : parseMultistatus(body)) {
            const auto name = hrefName(r.href);
            if (!ok(r.status) || !name.endsWith(".ics"_L1))
                continue;
            remote.insert(name, r.etag);
            hrefs.insert(name, r.href);
        }
        QHash<QString, QByteArray> local;
        QHash<QString, QByteArray> contents;
        for (const auto& name : QDir(dir).entryList({u"*.ics"_s}, QDir::Files)) {
            QFile f(dir + u'/' + name);
            if (!f.open(QIODevice::ReadOnly))
                continue;
            const auto data = f.readAll();
            local.insert(name, hashOf(data));
            contents.insert(name, data);
        }
        auto& known = m_status[cal.id];
        const auto plan = planSync(remote, local, known, cal.readOnly);
        qCInfo(lcGoogle).noquote() << cal.name << ':' << plan.download.size() << "down,"
                                   << plan.upload.size() + plan.create.size() << "up,"
                                   << plan.removeRemote.size() << "deleted there,"
                                   << plan.removeLocal.size() << "deleted here";

        const auto urlFor = [collection, hrefs](const QString& name) {
            const auto href = hrefs.value(name);
            return href.isEmpty() ? collection.resolved(QUrl(QString::fromLatin1(QUrl::toPercentEncoding(name))))
                                  : collection.resolved(QUrl(href));
        };
        const QString id = cal.id;

        auto steps = std::make_shared<QList<Step>>();
        for (const auto& name : plan.removeLocal) {
            steps->append([this, id, dir, name](Next n) {
                QFile::remove(dir + u'/' + name);
                m_status[id].remove(name);
                m_touchedFiles = true;
                n();
            });
        }
        for (const auto& name : plan.forget)
            known.remove(name);

        for (qsizetype i = 0; i < plan.download.size(); i += kMultigetBatch) {
            const auto batch = plan.download.mid(i, kMultigetBatch);
            QStringList batchHrefs;
            for (const auto& name : batch)
                batchHrefs.append(urlFor(name).path(QUrl::FullyEncoded));
            steps->append([this, id, dir, collection, batchHrefs, remote](Next n) {
                request("REPORT", collection, calendarMultigetBody(batchHrefs),
                        {{"Depth", "1"}, {"Content-Type", "application/xml; charset=utf-8"}},
                        [this, id, dir, remote, n](int status, const QByteArray& body, QNetworkReply* reply) {
                    if (status != 207) {
                        syncError(tr("Couldn't download events (%1)").arg(describe(status, reply)));
                        n();
                        return;
                    }
                    for (const auto& r : parseMultistatus(body)) {
                        const auto name = hrefName(r.href);
                        if (!ok(r.status) || r.calendarData.isEmpty() || name.contains(u'/') ||
                            !name.endsWith(".ics"_L1))
                            continue;
                        if (!writeFile(dir + u'/' + name, r.calendarData))
                            continue;
                        m_status[id].insert(name, {r.etag.isEmpty() ? remote.value(name) : r.etag,
                                                   hashOf(r.calendarData)});
                        m_touchedFiles = true;
                    }
                    n();
                });
            });
        }

        const auto put = [this, id, urlFor, contents, local](const QString& name, const QString& ifMatch) {
            return [=, this](Next n) {
                QList<std::pair<QByteArray, QByteArray>> headers{
                    {"Content-Type", "text/calendar; charset=utf-8"}};
                if (!ifMatch.isEmpty())
                    headers.append({"If-Match", ifMatch.toUtf8()});
                request("PUT", urlFor(name), contents.value(name), headers,
                        [=, this](int status, const QByteArray& body, QNetworkReply* reply) {
                    if (ok(status)) {
                        // Google may rewrite the event; without an etag the
                        // next sync downloads its version.
                        const auto etag = QString::fromUtf8(reply->rawHeader("ETag"));
                        m_status[id].insert(name, {etag, local.value(name)});
                    } else if (status != 412) { // 412: changed there; the next sync downloads it
                        const auto message = apiMessage(body);
                        syncError(tr("Google refused a change to %1 (%2)%3")
                                     .arg(name, describe(status, reply),
                                          message.isEmpty() ? QString() : ": "_L1 + message));
                    }
                    n();
                });
            };
        };
        for (const auto& name : plan.upload)
            steps->append(put(name, known.value(name).etag));
        for (const auto& name : plan.create)
            steps->append(put(name, {}));

        for (const auto& name : plan.removeRemote) {
            const auto etag = known.value(name).etag;
            steps->append([this, id, name, etag, urlFor](Next n) {
                request("DELETE", urlFor(name), QByteArray(""), {{"If-Match", etag.toUtf8()}},
                        [this, id, name, n](int status, const QByteArray&, QNetworkReply* reply) {
                    if (ok(status) || status == 404 || status == 410)
                        m_status[id].remove(name);
                    else if (status != 412)
                        syncError(tr("Couldn't delete %1 on Google (%2)").arg(name, describe(status, reply)));
                    n();
                });
            });
        }
        runSteps(steps, next);
    });
}

// --- Status file -------------------------------------------------------------

void GoogleCalendar::loadStatus() {
    QFile f(statusPath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const auto root = QJsonDocument::fromJson(f.readAll()).object();
    const auto cals = root.value("calendars"_L1).toObject();
    for (auto it = cals.begin(); it != cals.end(); ++it) {
        auto& items = m_status[it.key()];
        const auto o = it.value().toObject().value("items"_L1).toObject();
        for (auto item = o.begin(); item != o.end(); ++item) {
            const auto pair = item.value().toArray();
            items.insert(item.key(), {pair.at(0).toString(), pair.at(1).toString().toLatin1()});
        }
    }
    for (const auto& v : root.value("list"_L1).toArray()) {
        const auto o = v.toObject();
        m_calendars.append({o.value("id"_L1).toString(), o.value("name"_L1).toString(),
                            o.value("color"_L1).toString(), o.value("readOnly"_L1).toBool()});
    }
    m_lastSync = QDateTime::fromString(root.value("lastSync"_L1).toString(), Qt::ISODate);
}

void GoogleCalendar::saveStatus() const {
    if (m_state != "connected"_L1 && m_status.isEmpty())
        return;
    QJsonObject cals;
    for (auto it = m_status.begin(); it != m_status.end(); ++it) {
        QJsonObject items;
        for (auto item = it->begin(); item != it->end(); ++item)
            items.insert(item.key(), QJsonArray{item->etag, QString::fromLatin1(item->hash)});
        cals.insert(it.key(), QJsonObject{{"items"_L1, items}});
    }
    QJsonArray list;
    for (const auto& c : m_calendars)
        list.append(QJsonObject{{"id"_L1, c.id}, {"name"_L1, c.name}, {"color"_L1, c.color},
                                {"readOnly"_L1, c.readOnly}});
    const QJsonObject root{{"calendars"_L1, cals},
                           {"list"_L1, list},
                           {"lastSync"_L1, m_lastSync.toString(Qt::ISODate)}};
    QDir().mkpath(QFileInfo(statusPath()).path());
    writeFile(statusPath(), QJsonDocument(root).toJson(QJsonDocument::Compact));
}

} // namespace island
