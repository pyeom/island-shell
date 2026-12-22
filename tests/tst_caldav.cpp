#include "services/calendar/caldav.h"
#include "services/calendar/googleoauth.h"

#include <QTest>
#include <QTimeZone>
#include <QUrlQuery>

using namespace island;
using namespace Qt::StringLiterals;

class TestCalDav : public QObject {
    Q_OBJECT

private slots:
    void multistatus() {
        const QByteArray xml = R"xml(<?xml version="1.0" encoding="UTF-8"?>
<D:multistatus xmlns:D="DAV:" xmlns:caldav="urn:ietf:params:xml:ns:caldav">
 <D:response>
  <D:href>/caldav/v2/me%40gmail.com/events/abc%40google.com.ics</D:href>
  <D:propstat>
   <D:status>HTTP/1.1 200 OK</D:status>
   <D:prop>
    <D:getetag>"63901"</D:getetag>
    <caldav:calendar-data>BEGIN:VCALENDAR&#13;
END:VCALENDAR&#13;
</caldav:calendar-data>
   </D:prop>
  </D:propstat>
 </D:response>
 <D:response>
  <D:href>/caldav/v2/me%40gmail.com/events/gone.ics</D:href>
  <D:status>HTTP/1.1 404 Not Found</D:status>
 </D:response>
 <D:response>
  <D:href>/caldav/v2/me%40gmail.com/events/x.ics</D:href>
  <D:propstat><D:prop><D:getetag>"1"</D:getetag></D:prop><D:status>HTTP/1.1 200 OK</D:status></D:propstat>
  <D:propstat><D:prop><caldav:calendar-data/></D:prop><D:status>HTTP/1.1 404 Not Found</D:status></D:propstat>
 </D:response>
</D:multistatus>)xml";
        const auto r = parseMultistatus(xml);
        QCOMPARE(r.size(), 3);
        QCOMPARE(r[0].etag, u"\"63901\""_s);
        QCOMPARE(r[0].status, 200);
        QCOMPARE(r[0].calendarData, QByteArray("BEGIN:VCALENDAR\r\nEND:VCALENDAR\r\n"));
        QCOMPARE(hrefName(r[0].href), u"abc@google.com.ics"_s);
        QCOMPARE(r[1].status, 404);
        QCOMPARE(r[2].etag, u"\"1\""_s);
        QCOMPARE(r[2].status, 200);
    }

    void bodies() {
        const auto q = calendarQueryBody(QDateTime(QDate(2026, 1, 2), QTime(3, 4), QTimeZone::UTC));
        QVERIFY(q.contains("time-range start=\"20260102T030400Z\""));
        const auto m = calendarMultigetBody({u"/a/b&c.ics"_s});
        QVERIFY(m.contains("<D:href>/a/b&amp;c.ics</D:href>"));
    }

    void plan() {
        const QHash<QString, SyncStatusItem> status{
            {u"same"_s, {u"e1"_s, "h1"}},
            {u"remoteEdit"_s, {u"e1"_s, "h1"}},
            {u"localEdit"_s, {u"e1"_s, "h1"}},
            {u"bothEdit"_s, {u"e1"_s, "h1"}},
            {u"localDel"_s, {u"e1"_s, "h1"}},
            {u"localDelRemoteEdit"_s, {u"e1"_s, "h1"}},
            {u"remoteDel"_s, {u"e1"_s, "h1"}},
            {u"bothDel"_s, {u"e1"_s, "h1"}},
            {u"noEtag"_s, {QString(), "h1"}},
        };
        const QHash<QString, QString> remote{
            {u"same"_s, u"e1"_s}, {u"remoteEdit"_s, u"e2"_s}, {u"localEdit"_s, u"e1"_s},
            {u"bothEdit"_s, u"e2"_s}, {u"localDel"_s, u"e1"_s}, {u"localDelRemoteEdit"_s, u"e2"_s},
            {u"remoteNew"_s, u"e1"_s}, {u"noEtag"_s, u"e9"_s},
        };
        const QHash<QString, QByteArray> local{
            {u"same"_s, "h1"}, {u"remoteEdit"_s, "h1"}, {u"localEdit"_s, "h2"}, {u"bothEdit"_s, "h2"},
            {u"remoteDel"_s, "h1"}, {u"localNew"_s, "h1"}, {u"noEtag"_s, "h1"},
        };
        const auto p = planSync(remote, local, status);
        QCOMPARE(p.download, (QStringList{u"bothEdit"_s, u"localDelRemoteEdit"_s, u"noEtag"_s,
                                          u"remoteEdit"_s, u"remoteNew"_s}));
        QCOMPARE(p.upload, QStringList{u"localEdit"_s});
        QCOMPARE(p.create, QStringList{u"localNew"_s});
        QCOMPARE(p.removeRemote, QStringList{u"localDel"_s});
        QCOMPARE(p.removeLocal, QStringList{u"remoteDel"_s});
        QCOMPARE(p.forget, QStringList{u"bothDel"_s});

        const auto ro = planSync(remote, local, status, true);
        QVERIFY(ro.upload.isEmpty() && ro.create.isEmpty() && ro.removeRemote.isEmpty());
        QVERIFY(ro.download.contains(u"localEdit"_s));
        QVERIFY(ro.download.contains(u"localDel"_s));
        QVERIFY(ro.removeLocal.contains(u"localNew"_s));
    }

    void wipedFolderDeletesNothing() {
        QHash<QString, SyncStatusItem> status;
        QHash<QString, QString> remote;
        QHash<QString, QByteArray> local;
        for (int i = 0; i < 12; ++i) {
            const auto name = u"e%1.ics"_s.arg(i);
            status.insert(name, {u"x"_s, "h"});
            remote.insert(name, u"x"_s);
        }
        auto p = planSync(remote, local, status);
        QVERIFY(p.removeRemote.isEmpty());
        QCOMPARE(p.download.size(), 12);

        // Most files gone at once: same.
        local.insert(u"e0.ics"_s, "h");
        p = planSync(remote, local, status);
        QVERIFY(p.removeRemote.isEmpty());
        QCOMPARE(p.download.size(), 11);

        // A few deleted by hand go to the server.
        for (int i = 0; i < 10; ++i)
            local.insert(u"e%1.ics"_s.arg(i), "h");
        p = planSync(remote, local, status);
        QCOMPARE(p.removeRemote, (QStringList{u"e10.ics"_s, u"e11.ics"_s}));

        // Deleting the only event of a calendar is a deletion.
        p = planSync({{u"a.ics"_s, u"x"_s}}, {}, {{u"a.ics"_s, {u"x"_s, "h"}}});
        QCOMPARE(p.removeRemote, QStringList{u"a.ics"_s});
    }

    void pkce() {
        // RFC 7636, appendix B.
        QCOMPARE(google::pkceChallenge(u"dBjftJeZ4CVP-mB92K27uhbUJU1p1r_wW1gFWFOEjXk"_s),
                 u"E9Melhoa2OwvFrEMTJguCHaoeK1t8URWbuGJSstw-cM"_s);
        const auto v = google::randomVerifier();
        QCOMPARE(v.size(), 64);
        QVERIFY(v != google::randomVerifier());
    }

    void authUrl() {
        const auto url = google::authUrl(u"id.apps"_s, u"http://127.0.0.1:5000"_s, u"ch"_s, u"st"_s);
        const QUrlQuery q(url);
        QCOMPARE(url.host(), u"accounts.google.com"_s);
        QCOMPARE(q.queryItemValue(u"redirect_uri"_s, QUrl::FullyDecoded), u"http://127.0.0.1:5000"_s);
        QCOMPARE(q.queryItemValue(u"scope"_s, QUrl::FullyDecoded),
                 u"https://www.googleapis.com/auth/calendar openid email"_s);
        QCOMPARE(q.queryItemValue(u"code_challenge_method"_s), u"S256"_s);
        QCOMPARE(q.queryItemValue(u"access_type"_s), u"offline"_s);
    }

    void redirect() {
        auto r = google::parseRedirect("GET /?state=s1&code=4%2F0Ab_x&scope=email HTTP/1.1\r\nHost: 127.0.0.1\r\n\r\n");
        QVERIFY(r);
        QCOMPARE(r->code, u"4/0Ab_x"_s);
        QCOMPARE(r->state, u"s1"_s);
        r = google::parseRedirect("GET /?error=access_denied&state=s1 HTTP/1.1\r\n\r\n");
        QVERIFY(r);
        QCOMPARE(r->error, u"access_denied"_s);
        QVERIFY(!google::parseRedirect("GET /favicon.ico HTTP/1.1\r\n\r\n"));
        QVERIFY(!google::parseRedirect("garbage"));
    }

    void tokens() {
        const auto payload = QByteArray("{\"email\":\"me@gmail.com\",\"sub\":\"1\"}")
                                 .toBase64(QByteArray::Base64UrlEncoding | QByteArray::OmitTrailingEquals);
        const auto json = QByteArray("{\"access_token\":\"at\",\"expires_in\":3599,\"refresh_token\":\"rt\",\"id_token\":\"h.") +
                          payload + ".sig\"}";
        const auto t = google::parseTokenResponse(json);
        QVERIFY(t.error.isEmpty());
        QCOMPARE(t.accessToken, u"at"_s);
        QCOMPARE(t.refreshToken, u"rt"_s);
        QCOMPARE(t.expiresIn, 3599);
        QCOMPARE(t.email, u"me@gmail.com"_s);
        QCOMPARE(google::parseTokenResponse("{\"error\":\"invalid_grant\"}").error, u"invalid_grant"_s);
        QVERIFY(!google::parseTokenResponse("nope").error.isEmpty());
        QVERIFY(google::grantsCalendar(u"openid https://www.googleapis.com/auth/calendar email"_s));
        QVERIFY(!google::grantsCalendar(u"https://www.googleapis.com/auth/userinfo.email openid"_s));
        QVERIFY(!google::grantsCalendar(u"https://www.googleapis.com/auth/calendar.readonly"_s));
    }

    void urls() {
        QCOMPARE(google::caldavEventsUrl(u"me@gmail.com"_s).toString(QUrl::FullyEncoded),
                 u"https://apidata.googleusercontent.com/caldav/v2/me%40gmail.com/events/"_s);
        const auto a = google::calendarDirName(u"es.spain#holiday@group.v.calendar.google.com"_s);
        QVERIFY(a.startsWith(u"es.spain_holiday-"_s));
        QVERIFY(a != google::calendarDirName(u"es.spain#holiday@other"_s));
    }
};

QTEST_GUILESS_MAIN(TestCalDav)
#include "tst_caldav.moc"
