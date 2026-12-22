#include "services/calendar/calendarparse.h"
#include "services/calendar/icsedit.h"

#include <QTest>
#include <QTimeZone>

using namespace island;
using namespace Qt::StringLiterals;

namespace {

QByteArray calendar(const QByteArray& body) {
    return "BEGIN:VCALENDAR\r\nVERSION:2.0\r\nPRODID:-//test//EN\r\n" + body + "END:VCALENDAR\r\n";
}

QDateTime utc(int y, int m, int d, int h = 0, int min = 0) {
    return QDateTime(QDate(y, m, d), QTime(h, min), QTimeZone::UTC);
}

QList<CalendarEvent> expand(const QByteArray& ics) {
    return expandEvents(ics, utc(2026, 1, 1), utc(2027, 1, 1));
}

const QDateTime kStamp = utc(2026, 10, 1, 12);

// Every Monday 10:00 in Madrid, four times, from 2026-10-19 (CEST, +2) to
// 2026-11-09 (CET, +1): DST ends on 25 October.
const QByteArray kWeekly = calendar(
    "BEGIN:VEVENT\r\nUID:w\r\nSUMMARY:Standup\r\n"
    "DTSTART;TZID=Europe/Madrid:20261019T100000\r\n"
    "DTEND;TZID=Europe/Madrid:20261019T103000\r\n"
    "RRULE:FREQ=WEEKLY;COUNT=4;BYDAY=MO\r\n"
    "END:VEVENT\r\n");

EventFields fieldsOf(const CalendarEvent& e) {
    return {e.summary, e.location, e.description, e.start, e.end, e.allDay};
}

} // namespace

class TestIcsEdit : public QObject {
    Q_OBJECT

private slots:
    void newEvent() {
        EventFields f{u"Cine"_s, u"Centro"_s, u"Con Ana\nY Luis"_s, utc(2026, 10, 20, 18),
                      utc(2026, 10, 20, 20), false};
        const auto events = expand(newEventIcs(f, u"n1"_s, kStamp));
        QCOMPARE(events.size(), 1);
        QCOMPARE(events[0].uid, u"n1"_s);
        QCOMPARE(events[0].summary, u"Cine"_s);
        QCOMPARE(events[0].location, u"Centro"_s);
        QCOMPARE(events[0].description, u"Con Ana\nY Luis"_s);
        QCOMPARE(events[0].start.toUTC(), utc(2026, 10, 20, 18));
        QCOMPARE(events[0].end.toUTC(), utc(2026, 10, 20, 20));
        QVERIFY(!events[0].recurring);
    }

    void newAllDay() {
        EventFields f{u"Viaje"_s, {}, {}, QDate(2026, 10, 20).startOfDay(),
                      QDate(2026, 10, 23).startOfDay(), true};
        const auto ics = newEventIcs(f, u"n2"_s, kStamp);
        QVERIFY(ics.contains("DTSTART;VALUE=DATE:20261020"));
        const auto events = expand(ics);
        QCOMPARE(events.size(), 1);
        QVERIFY(events[0].allDay);
        QCOMPARE(events[0].end.date(), QDate(2026, 10, 23));
    }

    void editPlainEvent() {
        const auto ics = calendar("BEGIN:VEVENT\r\nUID:a\r\nSUMMARY:Dentista\r\n"
                                  "DTSTART:20261020T130000Z\r\nDURATION:PT1H\r\nSEQUENCE:2\r\n"
                                  "END:VEVENT\r\n");
        auto f = fieldsOf(expand(ics)[0]);
        f.summary = u"Dentista (revisión)"_s;
        f.location = u"Clínica"_s;
        f.start = utc(2026, 10, 21, 9);
        f.end = utc(2026, 10, 21, 9, 45);
        const auto edited = editEventIcs(ics, u"a"_s, f.start, EditScope::Series, f, kStamp);
        QVERIFY(edited);
        QVERIFY(!edited->contains("DURATION"));
        QVERIFY(edited->contains("SEQUENCE:3"));
        const auto events = expand(*edited);
        QCOMPARE(events.size(), 1);
        QCOMPARE(events[0].summary, f.summary);
        QCOMPARE(events[0].location, f.location);
        QCOMPARE(events[0].start.toUTC(), utc(2026, 10, 21, 9));
        QCOMPARE(events[0].end.toUTC(), utc(2026, 10, 21, 9, 45));
    }

    void editToAllDay() {
        const auto ics = calendar("BEGIN:VEVENT\r\nUID:a\r\nSUMMARY:x\r\n"
                                  "DTSTART:20261020T130000Z\r\nDTEND:20261020T140000Z\r\n"
                                  "END:VEVENT\r\n");
        EventFields f{u"x"_s, {}, {}, QDate(2026, 10, 20).startOfDay(), QDate(2026, 10, 21).startOfDay(), true};
        const auto edited = editEventIcs(ics, u"a"_s, utc(2026, 10, 20, 13), EditScope::Occurrence, f, kStamp);
        QVERIFY(edited);
        const auto events = expand(*edited);
        QCOMPARE(events.size(), 1);
        QVERIFY(events[0].allDay);
        QCOMPARE(events[0].start.date(), QDate(2026, 10, 20));
    }

    void builtinZoneResolves() {
        const auto events = expand(kWeekly);
        QCOMPARE(events.size(), 4);
        QVERIFY(events[0].recurring);
        QCOMPARE(events[0].start.toUTC(), utc(2026, 10, 19, 8));
        QCOMPARE(events[3].start.toUTC(), utc(2026, 11, 9, 9)); // after DST
        QCOMPARE(events[3].recurrenceId, events[3].start);
    }

    void editOneOccurrence() {
        const auto before = expand(kWeekly);
        auto f = fieldsOf(before[1]);
        f.summary = u"Standup largo"_s;
        f.end = f.end.addSecs(30 * 60);
        const auto edited = editEventIcs(kWeekly, u"w"_s, before[1].recurrenceId,
                                         EditScope::Occurrence, f, kStamp);
        QVERIFY(edited);
        QVERIFY(edited->contains("RECURRENCE-ID;TZID=Europe/Madrid:20261026T100000"));
        const auto events = expand(*edited);
        QCOMPARE(events.size(), 4);
        QCOMPARE(events[0].summary, u"Standup"_s);
        QCOMPARE(events[1].summary, u"Standup largo"_s);
        QCOMPARE(events[1].recurrenceId, before[1].recurrenceId);
        QCOMPARE(events[1].start.secsTo(events[1].end), 3600);

        // Editing the same occurrence again changes the override, not a new one.
        f.summary = u"Otra vez"_s;
        const auto again = editEventIcs(*edited, u"w"_s, events[1].recurrenceId,
                                        EditScope::Occurrence, f, kStamp);
        QVERIFY(again);
        QCOMPARE(again->count("RECURRENCE-ID"), 1);
        QCOMPARE(expand(*again)[1].summary, u"Otra vez"_s);
    }

    void moveOneOccurrence() {
        const auto before = expand(kWeekly);
        auto f = fieldsOf(before[2]);
        f.start = f.start.addDays(1);
        f.end = f.end.addDays(1);
        const auto edited = editEventIcs(kWeekly, u"w"_s, before[2].recurrenceId,
                                         EditScope::Occurrence, f, kStamp);
        QVERIFY(edited);
        const auto events = expand(*edited);
        QCOMPARE(events.size(), 4);
        QCOMPARE(events[2].start, before[2].start.addDays(1));
        QCOMPARE(events[2].recurrenceId, before[2].recurrenceId);
    }

    void moveSeries() {
        const auto before = expand(kWeekly);
        // Moving the third Monday to Tuesday 11:00 moves them all, keeping
        // the wall time across DST.
        auto f = fieldsOf(before[2]);
        f.summary = u"Daily"_s;
        f.start = f.start.addDays(1).addSecs(3600);
        f.end = f.end.addDays(1).addSecs(3600);
        const auto edited = editEventIcs(kWeekly, u"w"_s, before[2].recurrenceId,
                                         EditScope::Series, f, kStamp);
        QVERIFY(edited);
        QVERIFY(edited->contains("BYDAY=TU"));
        const auto events = expand(*edited);
        QCOMPARE(events.size(), 4);
        for (const auto& e : events) {
            QCOMPARE(e.summary, u"Daily"_s);
            QCOMPARE(e.start.date().dayOfWeek(), 2);
        }
        QCOMPARE(events[0].start.toUTC(), utc(2026, 10, 20, 9));
        QCOMPARE(events[3].start.toUTC(), utc(2026, 11, 10, 10));
    }

    void moveSeriesKeepsExceptions() {
        const auto before = expand(kWeekly);
        const auto deleted = deleteEventIcs(kWeekly, u"w"_s, before[1].recurrenceId,
                                            EditScope::Occurrence, kStamp);
        QVERIFY(deleted);
        auto f = fieldsOf(before[0]);
        f.start = f.start.addSecs(3600);
        f.end = f.end.addSecs(3600);
        const auto edited = editEventIcs(*deleted, u"w"_s, before[0].recurrenceId,
                                         EditScope::Series, f, kStamp);
        QVERIFY(edited);
        const auto events = expand(*edited);
        QCOMPARE(events.size(), 3); // the deleted one stays deleted
        QCOMPARE(events[1].start, before[2].start.addSecs(3600));
    }

    void seriesCantSwitchToAllDay() {
        const auto before = expand(kWeekly);
        auto f = fieldsOf(before[0]);
        f.allDay = true;
        QVERIFY(!editEventIcs(kWeekly, u"w"_s, before[0].recurrenceId, EditScope::Series, f, kStamp));
    }

    void deleteOccurrence() {
        const auto before = expand(kWeekly);
        const auto out = deleteEventIcs(kWeekly, u"w"_s, before[1].recurrenceId,
                                        EditScope::Occurrence, kStamp);
        QVERIFY(out);
        QVERIFY(out->contains("EXDATE;TZID=Europe/Madrid:20261026T100000"));
        const auto events = expand(*out);
        QCOMPARE(events.size(), 3);
        QCOMPARE(events[1].start, before[2].start);
    }

    void deleteEditedOccurrence() {
        const auto before = expand(kWeekly);
        auto f = fieldsOf(before[1]);
        f.summary = u"moved"_s;
        const auto edited = editEventIcs(kWeekly, u"w"_s, before[1].recurrenceId,
                                         EditScope::Occurrence, f, kStamp);
        const auto out = deleteEventIcs(*edited, u"w"_s, before[1].recurrenceId,
                                        EditScope::Occurrence, kStamp);
        QVERIFY(out);
        QVERIFY(!out->contains("RECURRENCE-ID"));
        QCOMPARE(expand(*out).size(), 3);
    }

    void deleteAllDayOccurrence() {
        const auto ics = calendar("BEGIN:VEVENT\r\nUID:d\r\nSUMMARY:x\r\n"
                                  "DTSTART;VALUE=DATE:20261020\r\nDTEND;VALUE=DATE:20261021\r\n"
                                  "RRULE:FREQ=DAILY;COUNT=3\r\nEND:VEVENT\r\n");
        const auto before = expand(ics);
        QCOMPARE(before.size(), 3);
        const auto out = deleteEventIcs(ics, u"d"_s, before[1].recurrenceId, EditScope::Occurrence, kStamp);
        QVERIFY(out);
        QVERIFY(out->contains("EXDATE;VALUE=DATE:20261021"));
        QCOMPARE(expand(*out).size(), 2);
    }

    void deleteSeriesEmptiesFile() {
        const auto out = deleteEventIcs(kWeekly, u"w"_s, utc(2026, 10, 19, 8), EditScope::Series, kStamp);
        QVERIFY(out);
        QVERIFY(out->isEmpty());
    }

    void deleteKeepsOtherEvents() {
        const auto ics = calendar("BEGIN:VEVENT\r\nUID:a\r\nSUMMARY:a\r\nDTSTART:20261020T130000Z\r\nEND:VEVENT\r\n"
                                  "BEGIN:VEVENT\r\nUID:b\r\nSUMMARY:b\r\nDTSTART:20261021T130000Z\r\nEND:VEVENT\r\n");
        const auto out = deleteEventIcs(ics, u"a"_s, utc(2026, 10, 20, 13), EditScope::Occurrence, kStamp);
        QVERIFY(out);
        const auto events = expand(*out);
        QCOMPARE(events.size(), 1);
        QCOMPARE(events[0].uid, u"b"_s);
    }

    void unknownUid() {
        EventFields f{u"x"_s, {}, {}, utc(2026, 10, 20, 13), utc(2026, 10, 20, 14), false};
        QVERIFY(!editEventIcs(kWeekly, u"nope"_s, f.start, EditScope::Series, f, kStamp));
        QVERIFY(!deleteEventIcs(kWeekly, u"nope"_s, f.start, EditScope::Series, kStamp));
    }

    void bareVevent() {
        const QByteArray ics = "BEGIN:VEVENT\r\nUID:a\r\nSUMMARY:x\r\nDTSTART:20261020T130000Z\r\nEND:VEVENT\r\n";
        EventFields f{u"y"_s, {}, {}, utc(2026, 10, 20, 13), utc(2026, 10, 20, 14), false};
        const auto out = editEventIcs(ics, u"a"_s, f.start, EditScope::Series, f, kStamp);
        QVERIFY(out);
        QVERIFY(out->startsWith("BEGIN:VCALENDAR"));
        QCOMPARE(expand(*out)[0].summary, u"y"_s);
    }
};

QTEST_GUILESS_MAIN(TestIcsEdit)
#include "tst_icsedit.moc"
