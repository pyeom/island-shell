#pragma once

#include <QDateTime>
#include <QList>
#include <QString>

namespace island {

struct CalendarEvent {
    QString uid;
    QString summary;
    QString location;
    QString description;
    QDateTime start; // local time
    QDateTime end;
    bool allDay = false;
    QString calendar; // collection display name
    QString color;    // collection color, may be empty
    QString path;     // the .ics file
    // Where this occurrence sits in its series: the start it would have had
    // unmodified (RECURRENCE-ID); equals `start` for plain events.
    QDateTime recurrenceId;
    bool recurring = false; // part of a series (RRULE/RDATE, or an override)
    bool readOnly = false;  // in a collection island can't write to
};

// Every occurrence of every VEVENT in `ics` that overlaps [from, to), with
// recurrences (RRULE, RDATE, EXDATE) expanded and overridden instances
// (RECURRENCE-ID) replacing the ones they modify. Sorted by start.
QList<CalendarEvent> expandEvents(const QByteArray& ics, const QDateTime& from, const QDateTime& to);

} // namespace island
