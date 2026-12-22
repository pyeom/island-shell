#pragma once

#include "caldav.h"

#include <QDateTime>
#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QTimer>
#include <QVariantList>
#include <QtQml/qqmlregistration.h>

#include <functional>
#include <memory>

class QQmlEngine;
class QJSEngine;
class QNetworkReply;
class QTcpServer;

namespace island {

// Two-way sync of a Google account's calendars with local vdir collections
// under Calendar::googleRoot(), which Calendar reads like any other.
//
// Connecting takes the user's own OAuth client (a "Desktop app" client from
// the Google Cloud console, with the CalDAV and Calendar APIs enabled): the
// browser signs in and comes back to a loopback address. The client and the
// refresh token go to the keyring (Secret Service), never to config.toml.
//
// Events travel as iCalendar over Google's CalDAV endpoint, so recurrences,
// exceptions and time zones arrive whole. Island edits the local files;
// each sync compares both sides with what they had after the previous one
// and copies the changes across. When both sides changed an event, Google's
// version wins.
class GoogleCalendar : public QObject {
    Q_OBJECT
    QML_ELEMENT
    QML_SINGLETON

    // "loading" (reading the keyring), "disconnected", "authorizing"
    // (waiting for the browser) or "connected".
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString account READ account NOTIFY changed)
    // The OAuth client of the last connection, to fill the form again.
    Q_PROPERTY(QString clientId READ clientId NOTIFY changed)
    // While authorizing: the page to open if the browser didn't.
    Q_PROPERTY(QString authUrl READ authUrl NOTIFY changed)
    Q_PROPERTY(bool syncing READ syncing NOTIFY changed)
    Q_PROPERTY(QDateTime lastSync READ lastSync NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // [{ id, name, color, readOnly, enabled }]
    Q_PROPERTY(QVariantList calendars READ calendars NOTIFY changed)

public:
    static GoogleCalendar* instance();
    static GoogleCalendar* create(QQmlEngine*, QJSEngine*);

    QString state() const { return m_state; }
    QString account() const { return m_account; }
    QString clientId() const { return m_clientId; }
    QString authUrl() const { return m_authUrl; }
    bool syncing() const { return m_syncing; }
    QDateTime lastSync() const { return m_lastSync; }
    QString error() const { return m_error; }
    QVariantList calendars() const;

    Q_INVOKABLE void connectAccount(const QString& clientId, const QString& clientSecret);
    Q_INVOKABLE void cancelConnect();
    // Signs out: revokes the token, forgets the keyring entry and removes
    // the local copies (Google keeps everything).
    Q_INVOKABLE void disconnectAccount();
    Q_INVOKABLE void sync();
    // Adds or removes a calendar from the ones synced ([calendar] google_hidden).
    Q_INVOKABLE void setCalendarEnabled(const QString& id, bool enabled);

signals:
    void changed();

private:
    explicit GoogleCalendar(QObject* parent = nullptr);

    struct RemoteCalendar {
        QString id;
        QString name;
        QString color;
        bool readOnly = false;
    };
    using Next = std::function<void()>;
    using Step = std::function<void(Next)>;
    using Done = std::function<void(int status, const QByteArray& body, QNetworkReply* reply)>;

    void setState(const QString& state);
    void setError(const QString& error);
    // An error of the sync in progress; dropped once it is stale.
    void syncError(const QString& error);
    bool stale() const { return m_syncEpoch != m_epoch || m_state != QLatin1String("connected"); }
    void loadSecrets();
    void saveSecrets();
    void scheduleFromConfig();
    bool enabled(const QString& id) const;
    QString dirFor(const QString& id) const;

    void onRedirect();
    void exchangeCode(const QString& code);
    void finishAuth();

    // Runs `then` with a fresh access token (refreshing it if needed).
    void withToken(std::function<void(bool ok)> then);
    void request(const QByteArray& verb, const QUrl& url, const QByteArray& body,
                 const QList<std::pair<QByteArray, QByteArray>>& headers, Done done,
                 bool retried = false);
    void runSteps(std::shared_ptr<QList<Step>> steps, Next done);

    void fetchCalendars(Next next);
    void syncCalendar(const RemoteCalendar& cal, Next next);
    void finishSync();
    void pruneCalendars();
    void loadStatus();
    void saveStatus() const;

    QNetworkAccessManager m_net;
    QString m_state = QStringLiteral("loading");
    QString m_account;
    QString m_clientId;
    QString m_clientSecret;
    QString m_refreshToken;
    QString m_accessToken;
    QDateTime m_accessExpiry;
    QString m_error;
    QDateTime m_lastSync;
    bool m_syncing = false;
    bool m_syncAgain = false;
    bool m_touchedFiles = false;
    // Bumped when the account goes (disconnect, another account): a sync
    // started before stops, and replies still on their way change nothing.
    // Otherwise a stale status could read the wiped copies as deletions.
    int m_epoch = 0;
    int m_syncEpoch = 0;
    std::vector<std::string> m_hidden; // [calendar] google_hidden, last seen

    // Authorization in progress.
    QPointer<QTcpServer> m_server;
    QString m_authUrl;
    QString m_verifier;
    QString m_authState;
    QString m_redirectUri;
    QString m_pendingClientId;
    QString m_pendingClientSecret;
    QTimer m_authTimeout;

    QList<RemoteCalendar> m_calendars;
    // Calendar id → item name → what both sides had after the last sync.
    QHash<QString, QHash<QString, SyncStatusItem>> m_status;
    QTimer m_interval;
    QTimer m_afterEdit;
};

} // namespace island
