#include "icsedit.h"

#include <QList>
#include <QRegularExpression>

#include <libical/ical.h>

#include <algorithm>
#include <memory>

namespace island {

namespace {

struct ComponentDeleter {
    void operator()(icalcomponent* c) const { icalcomponent_free(c); }
};
using ComponentPtr = std::unique_ptr<icalcomponent, ComponentDeleter>;

icaltimezone* utc() { return icaltimezone_get_utc_timezone(); }

// The VCALENDAR of `ics`; a bare VEVENT gets wrapped in one.
ComponentPtr parseCalendar(const QByteArray& ics) {
    ComponentPtr root(icalparser_parse_string(ics.constData()));
    if (!root)
        return {};
    if (icalcomponent_isa(root.get()) == ICAL_VCALENDAR_COMPONENT)
        return root;
    if (icalcomponent_isa(root.get()) != ICAL_VEVENT_COMPONENT)
        return {};
    ComponentPtr cal(icalcomponent_new(ICAL_VCALENDAR_COMPONENT));
    icalcomponent_add_property(cal.get(), icalproperty_new_version("2.0"));
    icalcomponent_add_property(cal.get(), icalproperty_new_prodid("-//island-shell//EN"));
    icalcomponent_add_component(cal.get(), root.release());
    return cal;
}

QByteArray serialize(icalcomponent* cal) {
    char* s = icalcomponent_as_ical_string_r(cal);
    QByteArray out(s);
    icalmemory_free_buffer(s);
    return out;
}

icaltimetype timeOf(icalcomponent* comp, icalproperty_kind kind) {
    icalproperty* p = icalcomponent_get_first_property(comp, kind);
    return p ? icalproperty_get_datetime_with_component(p, comp) : icaltime_null_time();
}

QString uidOf(icalcomponent* e) {
    const char* uid = icalcomponent_get_uid(e);
    return QString::fromUtf8(uid ? uid : "");
}

QList<icalcomponent*> eventsOf(icalcomponent* cal, const QString& uid) {
    QList<icalcomponent*> out;
    for (icalcomponent* e = icalcomponent_get_first_component(cal, ICAL_VEVENT_COMPONENT); e;
         e = icalcomponent_get_next_component(cal, ICAL_VEVENT_COMPONENT))
        if (uidOf(e) == uid)
            out.append(e);
    return out;
}

bool isOverride(icalcomponent* e) {
    return icalcomponent_get_first_property(e, ICAL_RECURRENCEID_PROPERTY) != nullptr;
}

bool repeats(icalcomponent* e) {
    return icalcomponent_get_first_property(e, ICAL_RRULE_PROPERTY) ||
           icalcomponent_get_first_property(e, ICAL_RDATE_PROPERTY);
}

void removeAll(icalcomponent* comp, icalproperty_kind kind) {
    while (icalproperty* p = icalcomponent_get_first_property(comp, kind)) {
        icalcomponent_remove_property(comp, p);
        icalproperty_free(p);
    }
}

// A DATE or DATE-TIME property with its TZID parameter.
icalproperty* timeProperty(icalproperty_kind kind, icaltimetype t) {
    icalproperty* p = nullptr;
    switch (kind) {
    case ICAL_DTSTART_PROPERTY: p = icalproperty_new_dtstart(t); break;
    case ICAL_DTEND_PROPERTY: p = icalproperty_new_dtend(t); break;
    case ICAL_RECURRENCEID_PROPERTY: p = icalproperty_new_recurrenceid(t); break;
    case ICAL_EXDATE_PROPERTY: p = icalproperty_new_exdate(t); break;
    default: return nullptr;
    }
    if (t.is_date) {
        icalproperty_set_parameter(p, icalparameter_new_value(ICAL_VALUE_DATE));
    } else if (t.zone && !icaltime_is_utc(t)) {
        auto* zone = const_cast<icaltimezone*>(t.zone);
        const char* tzid = icaltimezone_get_tzid(zone);
        // Builtin zones have libical's own TZID; the Olson name is what
        // the file said (and what other clients understand).
        if (tzid && tzid[0] == '/' && icaltimezone_get_location(zone))
            tzid = icaltimezone_get_location(zone);
        if (tzid)
            icalproperty_set_parameter(p, icalparameter_new_tzid(tzid));
    }
    return p;
}

void setTime(icalcomponent* comp, icalproperty_kind kind, icaltimetype t) {
    removeAll(comp, kind);
    icalcomponent_add_property(comp, timeProperty(kind, t));
}

icaltimetype dateValue(const QDate& d) {
    icaltimetype t = icaltime_null_time();
    t.year = d.year();
    t.month = d.month();
    t.day = d.day();
    t.is_date = 1;
    return t;
}

// `dt` as a DATE, or as a DATE-TIME in `zone` (UTC when there is none).
icaltimetype toIcal(const QDateTime& dt, bool isDate, const icaltimezone* zone) {
    if (isDate)
        return dateValue(dt.date());
    auto* z = zone ? const_cast<icaltimezone*>(zone) : utc();
    return icaltime_from_timet_with_zone(dt.toSecsSinceEpoch(), 0, z);
}

// Does RECURRENCE-ID / EXDATE `t` name the occurrence at `when`?
bool sameOccurrence(icaltimetype t, const QDateTime& when) {
    if (icaltime_is_null_time(t))
        return false;
    if (t.is_date)
        return QDate(t.year, t.month, t.day) == when.date();
    return icaltime_as_timet_with_zone(t, t.zone) == when.toSecsSinceEpoch();
}

icalcomponent* overrideFor(const QList<icalcomponent*>& events, const QDateTime& recurrenceId) {
    for (icalcomponent* e : events)
        if (isOverride(e) && sameOccurrence(timeOf(e, ICAL_RECURRENCEID_PROPERTY), recurrenceId))
            return e;
    return nullptr;
}

void setText(icalcomponent* comp, icalproperty_kind kind, const QString& value) {
    removeAll(comp, kind);
    if (value.isEmpty())
        return;
    const QByteArray v = value.toUtf8();
    icalproperty* p = nullptr;
    switch (kind) {
    case ICAL_SUMMARY_PROPERTY: p = icalproperty_new_summary(v.constData()); break;
    case ICAL_LOCATION_PROPERTY: p = icalproperty_new_location(v.constData()); break;
    case ICAL_DESCRIPTION_PROPERTY: p = icalproperty_new_description(v.constData()); break;
    default: return;
    }
    icalcomponent_add_property(comp, p);
}

void setTexts(icalcomponent* e, const EventFields& f) {
    setText(e, ICAL_SUMMARY_PROPERTY, f.summary.trimmed());
    setText(e, ICAL_LOCATION_PROPERTY, f.location.trimmed());
    setText(e, ICAL_DESCRIPTION_PROPERTY, f.description);
}

// DTSTART/DTEND from the form; timed events keep the zone they had.
void setTimes(icalcomponent* e, const EventFields& f) {
    const icaltimetype old = timeOf(e, ICAL_DTSTART_PROPERTY);
    const icaltimezone* zone = old.is_date ? nullptr : old.zone;
    removeAll(e, ICAL_DURATION_PROPERTY);
    if (f.allDay) {
        const QDate last = std::max(f.end.date(), f.start.date().addDays(1));
        setTime(e, ICAL_DTSTART_PROPERTY, dateValue(f.start.date()));
        setTime(e, ICAL_DTEND_PROPERTY, dateValue(last));
    } else {
        setTime(e, ICAL_DTSTART_PROPERTY, toIcal(f.start, false, zone));
        setTime(e, ICAL_DTEND_PROPERTY, toIcal(std::max(f.end, f.start), false, zone));
    }
}

// DTSTAMP, LAST-MODIFIED and SEQUENCE, so servers and clients see a change.
void touch(icalcomponent* e, const QDateTime& stamp) {
    const icaltimetype now = toIcal(stamp, false, utc());
    removeAll(e, ICAL_DTSTAMP_PROPERTY);
    icalcomponent_add_property(e, icalproperty_new_dtstamp(now));
    removeAll(e, ICAL_LASTMODIFIED_PROPERTY);
    icalcomponent_add_property(e, icalproperty_new_lastmodified(now));
    const int sequence = icalcomponent_get_first_property(e, ICAL_SEQUENCE_PROPERTY)
                             ? icalcomponent_get_sequence(e) : 0;
    icalcomponent_set_sequence(e, sequence + 1);
}

// Moves every value of `kind` by `days` + `secs` (wall time in its zone).
void shiftAll(icalcomponent* comp, icalproperty_kind kind, int days, int secs) {
    QList<icaltimetype> values;
    for (icalproperty* p = icalcomponent_get_first_property(comp, kind); p;
         p = icalcomponent_get_next_property(comp, kind))
        values.append(icalproperty_get_datetime_with_component(p, comp));
    if (values.isEmpty())
        return;
    removeAll(comp, kind);
    for (icaltimetype t : values) {
        icaltime_adjust(&t, days, 0, 0, t.is_date ? 0 : secs);
        icalcomponent_add_property(comp, timeProperty(kind, t));
    }
}

// A weekly rule on one weekday follows the series to its new day.
void moveWeekday(icalcomponent* e, const QDate& to) {
    icalproperty* rule = icalcomponent_get_first_property(e, ICAL_RRULE_PROPERTY);
    if (!rule)
        return;
    QString text = QString::fromUtf8(icalproperty_get_value_as_string(rule));
    static const QRegularExpression byday(QStringLiteral("(^|;)BYDAY=(MO|TU|WE|TH|FR|SA|SU)(;|$)"));
    if (!text.contains(QLatin1String("FREQ=WEEKLY")) || !byday.match(text).hasMatch())
        return;
    static const char* codes[] = {"MO", "TU", "WE", "TH", "FR", "SA", "SU"};
    text.replace(byday, QStringLiteral("\\1BYDAY=%1\\3").arg(QLatin1String(codes[to.dayOfWeek() - 1])));
    icalproperty_set_value_from_string(rule, text.toUtf8().constData(), "RECUR");
}

} // namespace

QByteArray newEventIcs(const EventFields& fields, const QString& uid, const QDateTime& stamp) {
    ComponentPtr cal(icalcomponent_new(ICAL_VCALENDAR_COMPONENT));
    icalcomponent_add_property(cal.get(), icalproperty_new_version("2.0"));
    icalcomponent_add_property(cal.get(), icalproperty_new_prodid("-//island-shell//EN"));
    icalcomponent* e = icalcomponent_new(ICAL_VEVENT_COMPONENT);
    icalcomponent_set_uid(e, uid.toUtf8().constData());
    icalcomponent_add_property(e, icalproperty_new_dtstamp(toIcal(stamp, false, utc())));
    setTexts(e, fields);
    setTimes(e, fields);
    icalcomponent_add_component(cal.get(), e);
    return serialize(cal.get());
}

std::optional<QByteArray> editEventIcs(const QByteArray& ics, const QString& uid,
                                       const QDateTime& recurrenceId, EditScope scope,
                                       const EventFields& fields, const QDateTime& stamp) {
    if (fields.summary.trimmed().isEmpty() || !fields.start.isValid())
        return std::nullopt;
    ComponentPtr cal = parseCalendar(ics);
    if (!cal)
        return std::nullopt;
    const auto events = eventsOf(cal.get(), uid);
    const auto it = std::ranges::find_if(events, [](icalcomponent* e) { return !isOverride(e); });
    icalcomponent* master = it != events.end() ? *it : nullptr;

    if (master && !repeats(master)) {
        setTexts(master, fields);
        setTimes(master, fields);
        touch(master, stamp);
        return serialize(cal.get());
    }

    if (scope == EditScope::Occurrence || !master) {
        icalcomponent* occurrence = overrideFor(events, recurrenceId);
        if (!occurrence) {
            if (!master)
                return std::nullopt;
            // A new override: the master's properties without its rules.
            occurrence = icalcomponent_clone(master);
            for (auto kind : {ICAL_RRULE_PROPERTY, ICAL_RDATE_PROPERTY, ICAL_EXDATE_PROPERTY,
                              ICAL_EXRULE_PROPERTY})
                removeAll(occurrence, kind);
            const icaltimetype start = timeOf(master, ICAL_DTSTART_PROPERTY);
            setTime(occurrence, ICAL_RECURRENCEID_PROPERTY,
                    toIcal(recurrenceId, start.is_date, start.zone));
            icalcomponent_add_component(cal.get(), occurrence);
        }
        setTexts(occurrence, fields);
        setTimes(occurrence, fields);
        touch(occurrence, stamp);
        return serialize(cal.get());
    }

    // The whole series: move it as far as this occurrence moved.
    const icaltimetype start = timeOf(master, ICAL_DTSTART_PROPERTY);
    if (icaltime_is_null_time(start) || bool(start.is_date) != fields.allDay)
        return std::nullopt;
    const int days = static_cast<int>(recurrenceId.date().daysTo(fields.start.date()));
    int secs = 0;
    icaltimetype newStart = start;
    icaltimetype newEnd = start;
    if (fields.allDay) {
        icaltime_adjust(&newStart, days, 0, 0, 0);
        newEnd = newStart;
        icaltime_adjust(&newEnd, std::max<int>(1, fields.start.date().daysTo(fields.end.date())), 0, 0, 0);
    } else {
        secs = static_cast<int>(recurrenceId.secsTo(fields.start));
        icaltime_adjust(&newStart, 0, 0, 0, secs);
        newEnd = newStart;
        icaltime_adjust(&newEnd, 0, 0, 0, static_cast<int>(std::max<qint64>(0, fields.start.secsTo(fields.end))));
    }
    removeAll(master, ICAL_DURATION_PROPERTY);
    setTime(master, ICAL_DTSTART_PROPERTY, newStart);
    setTime(master, ICAL_DTEND_PROPERTY, newEnd);
    setTexts(master, fields);
    if (days != 0 || secs != 0) {
        // Exceptions and overrides name occurrences by their old start.
        const int wholeDays = fields.allDay ? days : 0;
        shiftAll(master, ICAL_EXDATE_PROPERTY, wholeDays, secs);
        for (icalcomponent* e : events)
            if (e != master)
                shiftAll(e, ICAL_RECURRENCEID_PROPERTY, wholeDays, secs);
        if (days != 0)
            moveWeekday(master, QDate(newStart.year, newStart.month, newStart.day));
    }
    touch(master, stamp);
    return serialize(cal.get());
}

std::optional<QByteArray> deleteEventIcs(const QByteArray& ics, const QString& uid,
                                         const QDateTime& recurrenceId, EditScope scope,
                                         const QDateTime& stamp) {
    ComponentPtr cal = parseCalendar(ics);
    if (!cal)
        return std::nullopt;
    const auto events = eventsOf(cal.get(), uid);
    if (events.isEmpty())
        return std::nullopt;
    const auto it = std::ranges::find_if(events, [](icalcomponent* e) { return !isOverride(e); });
    icalcomponent* master = it != events.end() ? *it : nullptr;

    auto remove = [&](icalcomponent* e) {
        icalcomponent_remove_component(cal.get(), e);
        icalcomponent_free(e);
    };

    if (scope == EditScope::Occurrence && (!master || repeats(master))) {
        icalcomponent* occurrence = overrideFor(events, recurrenceId);
        if (!master && !occurrence)
            return std::nullopt;
        if (occurrence)
            remove(occurrence);
        if (master) {
            const icaltimetype start = timeOf(master, ICAL_DTSTART_PROPERTY);
            icalcomponent_add_property(master, timeProperty(ICAL_EXDATE_PROPERTY,
                                                            toIcal(recurrenceId, start.is_date, start.zone)));
            touch(master, stamp);
        }
    } else {
        for (icalcomponent* e : events)
            remove(e);
    }

    if (!icalcomponent_get_first_component(cal.get(), ICAL_VEVENT_COMPONENT))
        return QByteArray();
    return serialize(cal.get());
}

} // namespace island
