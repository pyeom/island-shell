#pragma once

#include <QByteArray>
#include <QDateTime>
#include <QString>

#include <optional>

namespace island {

// What the event forms edit.
struct EventFields {
    QString summary;
    QString location;
    QString description;
    QDateTime start; // local time; all-day: the first day at 00:00
    QDateTime end;   // exclusive; all-day: the day after the last one
    bool allDay = false;
};

// For an event that repeats: change one occurrence or the whole series.
enum class EditScope { Occurrence, Series };

// A VCALENDAR with one VEVENT: timed events in UTC, all-day ones as DATE.
QByteArray newEventIcs(const EventFields& fields, const QString& uid, const QDateTime& stamp);

// Edits event `uid` in `ics` (a vdir item: one event, with its overrides).
// `recurrenceId` names the occurrence (CalendarEvent::recurrenceId); it
// matters for recurring events only. Occurrence scope writes an override
// (RECURRENCE-ID); Series scope shifts the series by as much as the
// occurrence moved, keeping its time zone, exceptions and overrides in step.
// A series can't switch between all-day and timed. nullopt: not found, or
// the change isn't possible.
std::optional<QByteArray> editEventIcs(const QByteArray& ics, const QString& uid,
                                       const QDateTime& recurrenceId, EditScope scope,
                                       const EventFields& fields, const QDateTime& stamp);

// Deletes event `uid`, or one occurrence of it (an EXDATE). An empty result
// means nothing is left and the file should go. nullopt: not found.
std::optional<QByteArray> deleteEventIcs(const QByteArray& ics, const QString& uid,
                                         const QDateTime& recurrenceId, EditScope scope,
                                         const QDateTime& stamp);

} // namespace island
