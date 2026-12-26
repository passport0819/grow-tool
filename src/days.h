#pragma once

#include <QDate>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QString>
#include <QVector>
#include <QtNumeric>

// The grow day by day. The history itself keeps 30 days of readings; before
// they go, each calendar day leaves one small line behind (days.jsonl), which
// is kept for good. History::summarize makes them.
namespace Days {

// Lowest, mean and highest of a value over `count` readings.
struct Span {
    double low = 0, mean = 0, high = 0;
    int count = 0;
    void add(double value);
    void add(const Span &other);
};

// The readings with the lamps on, off, or all of them.
struct Group {
    QMap<QString, Span> spans;   // by metric key, see History::series
    // Readings whose leaf VPD is good or ideal, and whose temperature is in
    // the range, for the stage; and how many could be judged.
    int vpdGood = 0, vpdJudged = 0;
    int temperatureGood = 0, temperatureJudged = 0;
    void add(const Group &other);
};

struct Day {
    QDate date;
    double hours = 0;      // time covered by readings
    double airHours = 0;   // of it, with the tent's air
    int stage = -1;        // Vpd::Stage the judging used; -1: not judged
    // The day lay ahead of the clock at some time. Either the clock was ahead
    // when the line was written, or it was behind later; that cannot be told
    // apart, so the line stays until the day's own readings cover it.
    bool ahead = false;
    Group all, on, off;
    // Per controller port the hours at each level 0..10. Levels rather than
    // light, so a share measured later still counts for the days before.
    QMap<int, QVector<double>> levelHours;

    bool isEmpty() const { return hours <= 0 && all.spans.isEmpty(); }
    // Whether this knows clearly more of the day than the other.
    bool knowsMoreThan(const Day &other) const;
    // Takes over what only the older line has (soil and room, where the
    // cloud's readings replace it).
    void keepFrom(const Day &older);
};

qint64 startOf(const QDate &date);

// The hours the lamps (Light::LampPorts) ran, the longer one where they
// differ; -1 when neither was read.
double litHours(const Day &day);

// The level the lamps ran at for the longest time, off not counted; 0 when
// they stayed off or were not read.
int mainLevel(const Day &day);

// The day the lamps (Light::LampPorts) went from long days (15 hours or
// more) to short ones (8 to 13), which starts the flowering, as long as the
// days are still short; invalid when that is not clear. The day of the
// change may lie in between, with a long morning before the first long night.
// days: ascending; those known for less than MinShortDayHours are left out.
constexpr double MinShortDayHours = 20;
QDate shortDaysSince(const QList<Day> &days);

QJsonObject toJson(const Day &day);
bool fromJson(const QJsonObject &object, Day &day);

}
