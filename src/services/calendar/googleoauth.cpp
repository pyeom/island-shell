#include "googleoauth.h"

#include <QCryptographicHash>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QUrlQuery>

using namespace Qt::StringLiterals;

namespace island::google {

namespace {

QByteArray formEncode(std::initializer_list<std::pair<const char*, QString>> fields) {
    QByteArray out;
    for (const auto& [key, value] : fields) {
        if (!out.isEmpty())
            out += '&';
        out += key;
        out += '=';
        out += QUrl::toPercentEncoding(value);
    }
    return out;
}

} // namespace

QString randomVerifier() {
    static constexpr char alphabet[] =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-._~";
    QString out;
    out.reserve(64);
    auto* rng = QRandomGenerator::system();
    for (int i = 0; i < 64; ++i)
        out += QLatin1Char(alphabet[rng->bounded(int(sizeof(alphabet) - 1))]);
    return out;
}

QString pkceChallenge(const QString& verifier) {
    const auto digest = QCryptographicHash::hash(verifier.toLatin1(), QCryptographicHash::Sha256);
    return QString::fromLatin1(
        digest.toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals));
}

QUrl authUrl(const QString& clientId, const QString& redirectUri, const QString& challenge,
             const QString& state) {
    QUrl url(QString::fromLatin1(kAuthEndpoint));
    QUrlQuery q;
    q.addQueryItem(u"client_id"_s, clientId);
    q.addQueryItem(u"redirect_uri"_s, redirectUri);
    q.addQueryItem(u"response_type"_s, u"code"_s);
    q.addQueryItem(u"scope"_s, QString::fromLatin1(kScopes));
    q.addQueryItem(u"code_challenge"_s, challenge);
    q.addQueryItem(u"code_challenge_method"_s, u"S256"_s);
    q.addQueryItem(u"state"_s, state);
    // A refresh token every time, so connecting again after removing works.
    q.addQueryItem(u"access_type"_s, u"offline"_s);
    q.addQueryItem(u"prompt"_s, u"consent"_s);
    url.setQuery(q.toString(QUrl::FullyEncoded), QUrl::StrictMode);
    return url;
}

QByteArray codeExchangeBody(const QString& clientId, const QString& clientSecret,
                            const QString& code, const QString& verifier,
                            const QString& redirectUri) {
    return formEncode({{"client_id", clientId},
                       {"client_secret", clientSecret},
                       {"code", code},
                       {"code_verifier", verifier},
                       {"redirect_uri", redirectUri},
                       {"grant_type", u"authorization_code"_s}});
}

QByteArray refreshBody(const QString& clientId, const QString& clientSecret,
                       const QString& refreshToken) {
    return formEncode({{"client_id", clientId},
                       {"client_secret", clientSecret},
                       {"refresh_token", refreshToken},
                       {"grant_type", u"refresh_token"_s}});
}

std::optional<Redirect> parseRedirect(const QByteArray& requestHead) {
    const auto line = requestHead.left(requestHead.indexOf("\r\n"));
    const auto parts = line.split(' ');
    if (parts.size() < 3 || parts[0] != "GET")
        return std::nullopt;
    const QUrl url(QString::fromLatin1(parts[1]));
    const QUrlQuery q(url);
    Redirect r;
    r.code = q.queryItemValue(u"code"_s, QUrl::FullyDecoded);
    r.state = q.queryItemValue(u"state"_s, QUrl::FullyDecoded);
    r.error = q.queryItemValue(u"error"_s, QUrl::FullyDecoded);
    // Anything else (a favicon request) isn't the redirect.
    if (r.code.isEmpty() && r.error.isEmpty())
        return std::nullopt;
    return r;
}

Tokens parseTokenResponse(const QByteArray& json) {
    Tokens t;
    const auto o = QJsonDocument::fromJson(json).object();
    if (o.isEmpty()) {
        t.error = u"invalid response"_s;
        return t;
    }
    t.error = o.value("error"_L1).toString();
    t.accessToken = o.value("access_token"_L1).toString();
    t.refreshToken = o.value("refresh_token"_L1).toString();
    t.expiresIn = o.value("expires_in"_L1).toInt();
    t.scope = o.value("scope"_L1).toString();
    t.email = emailFromIdToken(o.value("id_token"_L1).toString());
    if (t.error.isEmpty() && t.accessToken.isEmpty())
        t.error = u"no access token"_s;
    return t;
}

bool grantsCalendar(const QString& scope) {
    return scope.split(u' ', Qt::SkipEmptyParts).contains(u"https://www.googleapis.com/auth/calendar"_s);
}

QString emailFromIdToken(const QString& idToken) {
    const auto parts = idToken.split(u'.');
    if (parts.size() < 2)
        return {};
    const auto payload = QByteArray::fromBase64(parts[1].toLatin1(), QByteArray::Base64UrlEncoding);
    return QJsonDocument::fromJson(payload).object().value("email"_L1).toString();
}

QUrl caldavEventsUrl(const QString& calendarId) {
    return QUrl(u"https://apidata.googleusercontent.com/caldav/v2/"_s +
                    QString::fromLatin1(QUrl::toPercentEncoding(calendarId)) + u"/events/"_s,
                QUrl::StrictMode);
}

QUrl calendarListUrl() {
    return QUrl(u"https://www.googleapis.com/calendar/v3/users/me/calendarList?minAccessRole=reader&maxResults=250"_s);
}

QString calendarDirName(const QString& calendarId) {
    QString readable;
    for (const QChar c : calendarId.section(u'@', 0, 0).left(40))
        readable += (c.isLetterOrNumber() && c.unicode() < 128) || c == u'.' || c == u'-' ? c : u'_';
    const auto hash = QCryptographicHash::hash(calendarId.toUtf8(), QCryptographicHash::Sha1).toHex().left(8);
    return readable + u'-' + QString::fromLatin1(hash);
}

} // namespace island::google
