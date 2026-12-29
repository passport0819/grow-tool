#include "days.h"

#include <QDateTime>
#include <QJsonArray>
#include <algorithm>
#include <cmath>

#include "climate.h"
#include "history.h"
#include "light.h"
#include "vpd.h"

namespace Days {

void Span::add(double value) {
    if (!std::isfinite(value))
        return;
    add(Span{value, value, value, 1});
}

void Span::add(const Span &other) {
    if (other.count <= 0)
        return;
    if (count == 0) {
        *this = other;
        return;
    }
    low = std::min(low, other.low);
    high = std::max(high, other.high);
    mean += (other.mean - mean) * other.count / double(count + other.count);
    count += other.count;
}

void Group::add(const Group &other) {
    for (auto it = other.spans.cbegin(); it != other.spans.cend(); ++it)
        spans[it.key()].add(it.value());
    vpdGood += other.vpdGood;
    vpdJudged += other.vpdJudged;
    temperatureGood += other.temperatureGood;
    temperatureJudged += other.temperatureJudged;
}

bool Day::knowsMoreThan(const Day &other) const {
    // Three minutes, so rounding in the file does not count as more.
    return airHours + hours > other.airHours + other.hours + 0.05;
}

void Day::keepFrom(const Day &older) {
    const auto keep = [](Group &mine, const Group &theirs) {
        for (auto it = theirs.spans.cbegin(); it != theirs.spans.cend(); ++it)
            if (!mine.spans.contains(it.key()))
                mine.spans.insert(it.key(), it.value());
    };
    keep(all, older.all);
    keep(on, older.on);
    keep(off, older.off);
    for (auto it = older.levelHours.cbegin(); it != older.levelHours.cend(); ++it)
        if (!levelHours.contains(it.key()))
            levelHours.insert(it.key(), it.value());
}

double litHours(const Day &day) {
    double hours = -1;
    for (int port : Light::LampPorts) {
        const auto levels = day.levelHours.constFind(port);
        if (levels == day.levelHours.cend())
            continue;
        double on = 0;
        for (int level = 1; level < levels->size(); ++level)
            on += (*levels)[level];
        hours = std::max(hours, on);
    }
    return hours;
}

int mainLevel(const Day &day) {
    int best = 0;
    double longest = 0;
    for (int port : Light::LampPorts) {
        const QVector<double> levels = day.levelHours.value(port);
        for (int level = 1; level < levels.size(); ++level)
            if (levels[level] > longest || (level > best && levels[level] == longest && longest > 0)) {
                longest = levels[level];
                best = level;
            }
    }
    return best;
}

QDate shortDaysSince(const QList<Day> &days) {
    QMap<QDate, double> lit;
    for (const Day &day : days) {
        if (day.hours < MinShortDayHours)
            continue;
        lit.insert(day.date, std::max(0.0, litHours(day)));
    }
    if (lit.isEmpty())
        return {};
    const auto isShort = [&lit](const QDate &date) { return lit.contains(date) && lit[date] >= 8 && lit[date] <= 13; };
    const auto isLong = [&lit](const QDate &date) { return lit.contains(date) && lit[date] >= 15; };
    QDate first = lit.lastKey();
    if (!isShort(first))
        return {};
    while (isShort(first.addDays(-1)))
        first = first.addDays(-1);
    const QDate before = first.addDays(-1);
    if (isLong(before))
        return first;
    return lit.contains(before) && lit[before] > 13 && isLong(before.addDays(-1)) ? before : QDate();
}

qint64 startOf(const QDate &date) { return date.startOfDay().toMSecsSinceEpoch(); }

namespace {

double rounded(double value, double steps) { return std::round(value * steps) / steps; }

QJsonObject groupJson(const Group &group) {
    QJsonObject o;
    for (auto it = group.spans.cbegin(); it != group.spans.cend(); ++it)
        o.insert(it.key(), QJsonArray{rounded(it->low, 1000), rounded(it->mean, 1000), rounded(it->high, 1000), it->count});
    if (group.vpdJudged > 0)
        o.insert("inVpd", QJsonArray{group.vpdGood, group.vpdJudged});
    if (group.temperatureJudged > 0)
        o.insert("inTemperature", QJsonArray{group.temperatureGood, group.temperatureJudged});
    return o;
}

Group groupFrom(const QJsonObject &o) {
    Group group;
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        if (it.key() == "inVpd") {
            group.vpdGood = a[0].toInt();
            group.vpdJudged = a[1].toInt();
        } else if (it.key() == "inTemperature") {
            group.temperatureGood = a[0].toInt();
            group.temperatureJudged = a[1].toInt();
        } else if (a.size() == 4 && a[0].isDouble() && a[1].isDouble() && a[2].isDouble() && a[3].toInt() > 0) {
            group.spans.insert(it.key(), {a[0].toDouble(), a[1].toDouble(), a[2].toDouble(), a[3].toInt()});
        }
    }
    return group;
}

}

QJsonObject toJson(const Day &day) {
    QJsonObject levels;
    for (auto it = day.levelHours.cbegin(); it != day.levelHours.cend(); ++it) {
        QJsonArray hours;
        for (double h : it.value())
            hours << rounded(h, 1000);
        levels.insert(QString::number(it.key()), hours);
    }
    QJsonObject o{{"day", day.date.toString(Qt::ISODate)}, {"hours", rounded(day.hours, 1000)},
                  {"airHours", rounded(day.airHours, 1000)}, {"stage", day.stage}, {"levelHours", levels},
                  {"all", groupJson(day.all)}, {"on", groupJson(day.on)}, {"off", groupJson(day.off)}};
    if (day.ahead)
        o.insert("ahead", true);
    return o;
}

bool fromJson(const QJsonObject &o, Day &day) {
    day.date = QDate::fromString(o.value("day").toString(), Qt::ISODate);
    if (!day.date.isValid())
        return false;
    day.hours = o.value("hours").toDouble();
    day.airHours = o.value("airHours").toDouble();
    day.stage = o.value("stage").toInt(-1);
    day.ahead = o.value("ahead").toBool();
    day.all = groupFrom(o.value("all").toObject());
    day.on = groupFrom(o.value("on").toObject());
    day.off = groupFrom(o.value("off").toObject());
    const QJsonObject levels = o.value("levelHours").toObject();
    for (auto it = levels.begin(); it != levels.end(); ++it) {
        QVector<double> hours(11);
        const QJsonArray a = it.value().toArray();
        if (a.size() != hours.size() || !std::all_of(a.begin(), a.end(), [](const QJsonValue &h) { return h.isDouble(); }))
            continue;   // damaged; what is missing is not "no light"
        for (int level = 0; level < 11; ++level)
            hours[level] = a[level].toDouble();
        if (it.key().toInt() > 0)
            day.levelHours.insert(it.key().toInt(), hours);
    }
    return true;
}

}

int History::lit(const History::Sample &sample) {
    int known = -1;
    for (int port : Light::LampPorts) {
        if (!sample.fans.contains(port))
            continue;
        if (sample.fans.value(port) > 0)
            return 1;
        known = 0;
    }
    return known;
}

Days::Day History::summarize(const QList<History::Sample> &samples, qint64 from, qint64 to, const Vpd::LeafOffsets &leafOffsets, int stage) {
    Days::Day day;
    day.date = QDateTime::fromMSecsSinceEpoch(from).date();
    day.stage = stage;
    qint64 covered = 0, air = 0;
    const auto first = std::lower_bound(samples.cbegin(), samples.cend(), from - Light::MaxGapMs,
                                        [](const History::Sample &s, qint64 t) { return s.time < t; });
    for (auto s = first; s != samples.cend() && s->time < to; ++s) {
        // Each reading holds until the next one, unless that is far off.
        const auto next = std::next(s);
        if (next != samples.cend() && next->time - s->time <= Light::MaxGapMs) {
            const qint64 span = std::min(next->time, to) - std::max(s->time, from);
            if (span > 0) {
                covered += span;
                if (s->hasAir())
                    air += span;
                for (auto fan = s->fans.cbegin(); fan != s->fans.cend(); ++fan) {
                    QVector<double> &levels = day.levelHours[fan.key()];
                    levels.resize(11);
                    levels[std::clamp(fan.value(), 0, 10)] += span / 3.6e6;
                }
            }
        }
        if (s->time < from)
            continue;

        Days::Group one;
        const auto put = [&one](const QString &key, double value) {
            if (std::isfinite(value))
                one.spans[key].add(value);
        };
        put("temperature", s->temperature);
        put("humidity", s->humidity);
        const double vpd = History::value(*s, "vpd", leafOffsets);
        put("vpd", vpd);
        put("roomTemperature", s->roomTemperature);
        put("roomHumidity", s->roomHumidity);
        for (auto soil = s->soil.cbegin(); soil != s->soil.cend(); ++soil)
            put("soil:" + QString::number(soil.key()), soil.value());
        for (auto fan = s->fans.cbegin(); fan != s->fans.cend(); ++fan)
            put("fan:" + QString::number(fan.key()), fan.value());
        const int light = lit(*s);
        if (stage >= 0) {
            if (std::isfinite(vpd)) {
                one.vpdJudged = 1;
                one.vpdGood = Vpd::zone(vpd, stage) >= Vpd::Good;
            }
            if (std::isfinite(s->temperature)) {
                const QPair<double, double> range = Climate::temperatureRangeFor(stage, light);
                one.temperatureJudged = 1;
                one.temperatureGood = s->temperature >= range.first && s->temperature <= range.second;
            }
        }
        day.all.add(one);
        if (light >= 0)
            (light ? day.on : day.off).add(one);
    }
    day.hours = covered / 3.6e6;
    day.airHours = air / 3.6e6;
    return day;
}
