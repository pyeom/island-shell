#pragma once

#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <QUrl>

#include <optional>

namespace island::google {

// Google's OAuth for installed apps: the browser comes back to a loopback
// address with a code, which is exchanged with a PKCE verifier.
inline constexpr auto kAuthEndpoint = "https://accounts.google.com/o/oauth2/v2/auth";
inline constexpr auto kTokenEndpoint = "https://oauth2.googleapis.com/token";
inline constexpr auto kRevokeEndpoint = "https://oauth2.googleapis.com/revoke";
// Calendars (read and write) and the account's address, for the window.
inline constexpr auto kScopes = "https://www.googleapis.com/auth/calendar openid email";

// 64 random characters from the PKCE alphabet.
QString randomVerifier();
// S256: base64url(sha256(verifier)), unpadded.
QString pkceChallenge(const QString& verifier);

QUrl authUrl(const QString& clientId, const QString& redirectUri, const QString& challenge,
             const QString& state);

// Form bodies for the token endpoint.
QByteArray codeExchangeBody(const QString& clientId, const QString& clientSecret,
                            const QString& code, const QString& verifier,
                            const QString& redirectUri);
QByteArray refreshBody(const QString& clientId, const QString& clientSecret,
                       const QString& refreshToken);

// The browser's request to the loopback server: "GET /?code=..&state=.. HTTP/1.1".
struct Redirect {
    QString code;
    QString state;
    QString error; // access_denied when the user says no
};
std::optional<Redirect> parseRedirect(const QByteArray& requestHead);

struct Tokens {
    QString accessToken;
    QString refreshToken; // only on the first exchange
    QString email;        // from the id_token
    QString scope;        // space-separated scopes granted
    int expiresIn = 0;    // seconds
    QString error;        // e.g. invalid_grant: the refresh token is dead
};
Tokens parseTokenResponse(const QByteArray& json);

// Google's consent screen has a checkbox per scope: the calendar one may be
// left unticked, and then every calendar call fails with 403.
bool grantsCalendar(const QString& scope);

// The "email" claim of a JWT (not verified: it came straight from Google over TLS).
QString emailFromIdToken(const QString& idToken);

// CalDAV collection of a calendar, and the API's calendar list.
QUrl caldavEventsUrl(const QString& calendarId);
QUrl calendarListUrl();

// A folder name for a calendar id: readable, and unique per id.
QString calendarDirName(const QString& calendarId);

} // namespace island::google
