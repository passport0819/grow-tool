#include "history.h"
#include "platform.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <cmath>

#include "light.h"
#include "vpd.h"

namespace {

QJsonObject toJson(const History::Sample &s) {
    QJsonObject o{{"t", s.time}};
    if (std::isfinite(s.temperature))
        o.insert("temp", s.temperature);
    if (std::isfinite(s.humidity))
        o.insert("rh", s.humidity);
    if (!s.soil.isEmpty()) {
        QJsonObject soil;
        for (auto it = s.soil.cbegin(); it != s.soil.cend(); ++it)
            soil.insert(QString::number(it.key()), it.value());
        o.insert("soil", soil);
    }
    if (!s.fans.isEmpty()) {
        QJsonObject fans;
        for (auto it = s.fans.cbegin(); it != s.fans.cend(); ++it)
            fans.insert(QString::number(it.key()), it.value());
        o.insert("fan", fans);
    }
    if (std::isfinite(s.roomTemperature))
        o.insert("roomT", s.roomTemperature);
    if (std::isfinite(s.roomHumidity))
        o.insert("roomRh", s.roomHumidity);
    return o;
}

bool fromJson(const QJsonObject &o, History::Sample &s) {
    const QJsonValue t = o.value("t");
    if (!t.isDouble())
        return false;
    // A damaged time would have every day since then looked at (2020).
    if (!(t.toDouble() >= 1577836800000.0))
        return false;
    s.time = qint64(t.toDouble());
    if (o.value("temp").isDouble())
        s.temperature = o.value("temp").toDouble();
    if (o.value("rh").isDouble())
        s.humidity = o.value("rh").toDouble();
    const QJsonObject soil = o.value("soil").toObject();
    for (auto it = soil.begin(); it != soil.end(); ++it) {
        bool ok = false;
        const int channel = it.key().toInt(&ok);
        if (ok && it.value().isDouble())
            s.soil.insert(channel, it.value().toDouble());
    }
    const QJsonObject fans = o.value("fan").toObject();
    for (auto it = fans.begin(); it != fans.end(); ++it) {
        bool ok = false;
        const int port = it.key().toInt(&ok);
        if (ok && it.value().isDouble())
            s.fans.insert(port, it.value().toInt());
    }
    if (o.value("roomT").isDouble())
        s.roomTemperature = o.value("roomT").toDouble();
    if (o.value("roomRh").isDouble())
        s.roomHumidity = o.value("roomRh").toDouble();
    return true;
}
}

History::History(const QString &dir, QObject *parent) : History(dir, DayContext{}, parent) {}

History::History(const QString &dir, const DayContext &context, QObject *parent)
    : QObject(parent),
      m_dir(dir.isEmpty() ? Platform::dataDirectory() : dir),
      m_path(m_dir + "/history.jsonl"),
      m_context(context) {
    QDir().mkpath(m_dir);
    m_followService = dir.isEmpty();
    if (m_followService)
        readServiceState();
    if (!m_background)
        tryLock();
    load();
    // A reader picks up what the recorder wrote, and takes over writing
    // once the recorder has stopped.
    m_reload.setInterval(int(SpacingMs));
    connect(&m_reload, &QTimer::timeout, this, &History::reload);
    m_reload.start();
}

bool History::tryLock() {
    if (writer())
        return true;
    m_lock = std::make_unique<QLockFile>(m_dir + "/history.lock");
    m_lock->setStaleLockTime(0);
    return m_lock->tryLock(0);
}

void History::reload() {
    if (m_followService && !m_recorder)
        readServiceState();
    const bool was = writer();
    if (!was && (!m_background || m_recorder))
        tryLock();
    if (!was) {
        load();
    } else {
        // Old samples go even while no new readings come in; a cleanup or a
        // day's line that could not be written is tried again.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        updateDays(now);
        if (m_askedPending)
            writeAskedDays();
        const bool pruned = prune(now);
        if (pruned || m_rewritePending)
            m_rewritePending = !rewrite();
        setSaveError(m_rewritePending || m_daysPending);
        if (pruned)
            emit changed();
    }
    if (writer() != was)
        emit changed();
}

bool History::prune(qint64 now, bool strict) {
    const auto keep = std::lower_bound(m_samples.cbegin(), m_samples.cend(), now - KeepMs,
                                       [](const Sample &s, qint64 t) { return s.time < t; });
    const qsizetype old = keep - m_samples.cbegin();
    if (old == 0 || (!strict && m_samples.first().time >= now - KeepMs - DayMs))
        return false;
    // A clock that jumped ahead would take the whole history with it. So
    // more than two days' worth goes at once only after a day of readings.
    if (old > 2 * DayMs / SpacingMs && !steady(now))
        return false;
    // Nothing goes before its day has its line.
    m_daysDone = {};
    if (!updateDays(now))
        return false;
    m_samples.remove(0, old);
    return true;
}

bool History::steady(qint64 now) const {
    qint64 since = now;
    for (auto s = m_samples.crbegin(); s != m_samples.crend(); ++s) {
        if (s->time > now)
            continue;
        if (since - s->time > DayMs)
            break;
        since = s->time;
    }
    return now - since >= DayMs - SpacingMs;
}

bool History::updateDays(qint64 now) {
    const QDate today = QDateTime::fromMSecsSinceEpoch(now).date();
    if (!writer() || now < EarliestMs || (m_daysDone == today && !m_daysPending))
        return true;
    bool changed = m_daysPending;
    for (auto line = m_days.lowerBound(today); line != m_days.end(); ++line) {
        if (!line->ahead)
            changed = line->ahead = true;
    }
    for (QDate date = m_samples.isEmpty() ? today : QDateTime::fromMSecsSinceEpoch(m_samples.first().time).date();
         date < today; date = date.addDays(1)) {
        const auto old = m_days.constFind(date);
        const bool known = old != m_days.constEnd(), ahead = known && old->ahead;
        const qint64 end = Days::startOf(date.addDays(1));
        // The stage is known for the day that has just ended, not for one
        // long past (it may have been another one then).
        const bool justEnded = now - end < DayMs + DayMs / 2;
        const int stage = known && old->stage >= 0 && !(ahead && justEnded) ? old->stage
                        : justEnded ? m_context.stage : -1;
        Days::Day day = summarize(m_samples, Days::startOf(date), end, m_context.leafOffsets, stage);
        if (day.isEmpty() || (known && !day.knowsMoreThan(*old) && !(ahead && day.airHours >= MinDayHours)))
            continue;
        if (known)
            day.keepFrom(*old);
        m_days.insert(date, day);
        changed = true;
    }
    m_daysDone = today;
    m_daysPending = changed && !writeDays();
    if (m_daysPending)
        setSaveError(true);
    return !m_daysPending;
}

bool History::writeDays() {
    QSaveFile file(m_dir + "/days.jsonl");
    if (!file.open(QIODevice::WriteOnly))
        return false;
    for (const Days::Day &day : std::as_const(m_days))
        file.write(QJsonDocument(Days::toJson(day)).toJson(QJsonDocument::Compact) + '\n');
    return file.commit();
}

void History::loadDays() {
    QFile file(m_dir + "/days.jsonl");
    m_days.clear();
    m_daysDone = {};
    m_askedDays.clear();
    if (QFile asked(m_dir + "/days-asked.json"); asked.open(QIODevice::ReadOnly))
        for (const QJsonValue &day : QJsonDocument::fromJson(asked.readAll()).array())
            m_askedDays.insert(QDate::fromString(day.toString(), Qt::ISODate));
    if (!file.open(QIODevice::ReadOnly))
        return;
    while (!file.atEnd()) {
        Days::Day day;
        if (Days::fromJson(QJsonDocument::fromJson(file.readLine()).object(), day))
            m_days.insert(day.date, day);
    }
}

QList<Days::Day> History::daysSince(qint64 from, qint64 now) const {
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    const QDate first = QDateTime::fromMSecsSinceEpoch(from).date();
    const QDate today = QDateTime::fromMSecsSinceEpoch(now).date();
    QList<Days::Day> out;
    for (const Days::Day &day : m_days)
        if (day.date < today && (from <= 0 || day.date >= first))
            out << day;
    const Days::Day soFar = summarize(m_samples, Days::startOf(today), now + 1, m_context.leafOffsets, m_context.stage);
    if (!soFar.isEmpty())
        out << soFar;
    return out;
}

QVariantList History::daySeries(const QString &metric, double from, double now) const {
    QVariantList out;
    const QDate today = now > 0 ? QDateTime::fromMSecsSinceEpoch(qint64(now)).date() : QDate::currentDate();
    QDate last;
    for (const Days::Day &day : daysSince(qint64(from), qint64(now))) {
        const Days::Span span = day.all.spans.value(metric);
        if (span.count == 0 || day.date >= today)
            continue;
        out << QVariant(QVariantList{double(Days::startOf(day.date) + DayMs / 2), span.mean,
                                     last.isValid() && last.daysTo(day.date) > 1, span.low, span.high});
        last = day.date;
    }
    return out;
}

QVariantMap History::dayStats(const QString &metric, double from, double now) const {
    const QDate today = now > 0 ? QDateTime::fromMSecsSinceEpoch(qint64(now)).date() : QDate::currentDate();
    Days::Span all;
    for (const Days::Day &day : daysSince(qint64(from), qint64(now)))
        if (day.date < today)
            all.add(day.all.spans.value(metric));
    if (all.count == 0)
        return {{"count", 0}};
    return {{"min", all.low}, {"max", all.high}, {"mean", all.mean}, {"count", all.count}};
}

QVariantMap History::calendar(const QString &from, const QString &to, double now) const {
    const QDate first = QDate::fromString(from, Qt::ISODate), last = QDate::fromString(to, Qt::ISODate);
    const QDate today = now > 0 ? QDateTime::fromMSecsSinceEpoch(qint64(now)).date() : QDate::currentDate();
    QVariantMap out;
    if (!first.isValid() || !last.isValid() || first > today)
        return out;
    const auto group = [](const Days::Group &g) {
        QVariantMap values;
        for (const char *key : {"temperature", "humidity", "vpd"})
            if (const Days::Span span = g.spans.value(QLatin1String(key)); span.count > 0)
                values.insert(QLatin1String(key), QVariantList{span.low, span.mean, span.high});
        return values;
    };
    for (const Days::Day &day : daysSince(Days::startOf(first), qint64(now))) {
        if (day.date > last)
            break;
        QVariantMap entry{{"all", group(day.all)}, {"on", group(day.on)}, {"off", group(day.off)},
                          {"hours", day.hours}, {"whole", day.date < today && day.hours >= MinDayHours}};
        if (const double lit = Days::litHours(day); lit >= 0)
            entry.insert("lit", lit);
        if (const int level = Days::mainLevel(day); level > 0)
            entry.insert("level", level);
        out.insert(day.date.toString(Qt::ISODate), entry);
    }
    return out;
}

void History::setDayContext(const DayContext &context) {
    // The VPD of the readings and of today is worked out with it.
    const bool other = context.leafOffsets != m_context.leafOffsets;
    m_context = context;
    if (other)
        emit changed();
}

double History::dayPlace(qint64 time, const QDate &first) {
    const QDate day = QDateTime::fromMSecsSinceEpoch(time).date();
    const qint64 begin = Days::startOf(day), length = Days::startOf(day.addDays(1)) - begin;
    return double(first.daysTo(day)) + double(time - begin) / double(length);
}

double History::placeOfClock(const QString &date, double minutes) {
    const QDate day = QDate::fromString(date, Qt::ISODate);
    if (minutes >= 24 * 60)
        return 1;
    return dayPlace(QDateTime(day, QTime::fromMSecsSinceStartOfDay(qRound(std::max(0.0, minutes) * 60000))).toMSecsSinceEpoch(), day);
}

int History::clockAt(const QString &date, double place) {
    const QDate day = QDate::fromString(date, Qt::ISODate);
    const qint64 begin = Days::startOf(day), length = Days::startOf(day.addDays(1)) - begin;
    const QTime time = QDateTime::fromMSecsSinceEpoch(begin + std::clamp(qRound64(place * double(length)), 0LL, length - 1)).time();
    return time.hour() * 60 + time.minute();
}

QVariantMap History::at(double time, double now) const {
    const qint64 when = qint64(time), near = 30LL * 60 * 1000;
    QVariantMap out;
    const Sample *best = nullptr;
    for (const Sample &s : m_samples)
        if (std::abs(s.time - when) <= near && (!best || std::abs(s.time - when) < std::abs(best->time - when)) && s.hasAir())
            best = &s;
    if (best) {
        for (const char *key : {"temperature", "humidity", "vpd"})
            if (const double v = value(*best, QLatin1String(key), m_context.leafOffsets); std::isfinite(v))
                out.insert(QLatin1String(key), v);
        if (const double level = lampLevel(*best); std::isfinite(level))
            out.insert("light", level);
        out.insert("mean", false);
        return out;
    }
    const QString date = QDateTime::fromMSecsSinceEpoch(when).date().toString(Qt::ISODate);
    const QVariantMap day = calendar(date, date, now).value(date).toMap();
    const QVariantMap all = day.value("all").toMap();
    for (auto it = all.cbegin(); it != all.cend(); ++it)
        out.insert(it.key(), it.value().toList().value(1));
    if (day.contains("level"))
        out.insert("light", day.value("level"));
    if (!out.isEmpty())
        out.insert("mean", true);
    return out;
}

QVariantList History::trail(double hours, double now) const {
    const qint64 to = now > 0 ? qint64(now) : QDateTime::currentMSecsSinceEpoch();
    const qint64 from = to - qint64(hours * 3600 * 1000), quarter = 15LL * 60 * 1000;
    QVariantList out;
    double t = 0, h = 0;
    int n = 0, light = -1;
    qint64 begin = 0, last = 0;
    bool hole = false;
    const auto close = [&] {
        if (n > 0)
            out << QVariant(QVariantList{t / n, h / n, light, hole});
        t = h = n = 0;
    };
    for (const Sample &s : m_samples) {
        if (s.time < from || s.time > to || !std::isfinite(s.temperature) || !std::isfinite(s.humidity))
            continue;
        const bool gap = last > 0 && s.time - last > GapMs;
        // A change of the lamps ends a point too, so none mixes day and night.
        if (n > 0 && (gap || s.time - begin >= quarter || lit(s) != light))
            close();
        if (n == 0) {
            begin = s.time;
            light = lit(s);
            hole = gap;
        }
        t += s.temperature;
        h += s.humidity;
        ++n;
        last = s.time;
    }
    close();
    return out;
}

QList<QDate> History::missingDays(const QDate &start, qint64 now) const {
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    QList<QDate> out;
    if (!start.isValid())
        return out;
    // A mistyped year must not ask for thousands of days.
    const QDate today = QDateTime::fromMSecsSinceEpoch(now).date();
    for (QDate date = std::max(start, today.addDays(-400)); Days::startOf(date) < now - KeepMs; date = date.addDays(1)) {
        const auto line = m_days.constFind(date);
        if ((line == m_days.constEnd() || line->airHours < MinDayHours) && !m_askedDays.contains(date))
            out << date;
    }
    return out;
}

void History::setDayAsked(const QDate &date) {
    m_askedDays.insert(date);
    writeAskedDays();
}

void History::forgetAskedDays() {
    if (m_askedDays.isEmpty())
        return;
    m_askedDays.clear();
    writeAskedDays();
}

void History::writeAskedDays() {
    if (!writer())
        return;
    // Not before the lines of the days are kept, or a restart would leave a
    // day out; to ask for all of them again needs no line. What cannot be
    // written is tried again by reload().
    m_askedPending = true;
    if (m_daysPending && !m_askedDays.isEmpty())
        return;
    QStringList days;
    for (const QDate &date : m_askedDays)
        days << date.toString(Qt::ISODate);
    days.sort();
    QSaveFile file(m_dir + "/days-asked.json");
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(QJsonArray::fromStringList(days)).toJson()) < 0 || !file.commit())
        qWarning("calmag: cannot write %s", qPrintable(file.fileName()));
    else
        m_askedPending = false;
}

bool History::importDay(const QDate &date, QList<Sample> samples) {
    if (!writer() || !date.isValid())
        return false;
    std::sort(samples.begin(), samples.end(), [](const Sample &a, const Sample &b) { return a.time < b.time; });
    const auto old = m_days.constFind(date);
    Days::Day day = summarize(samples, Days::startOf(date), Days::startOf(date.addDays(1)), m_context.leafOffsets,
                              old != m_days.constEnd() ? old->stage : -1);
    if (day.isEmpty() || (old != m_days.constEnd() && !day.knowsMoreThan(*old)))
        return false;
    if (old != m_days.constEnd())
        day.keepFrom(*old);
    m_days.insert(date, day);
    m_daysPending = !writeDays();
    setSaveError(m_rewritePending || m_daysPending);
    emit changed();
    return true;
}

void History::setSaveError(bool failed) {
    const QString message = failed ? tr("The history could not be saved (disk full or not writable).") : QString();
    if (message == m_saveError)
        return;
    m_saveError = message;
    if (failed)
        qWarning("calmag: cannot write %s", qPrintable(m_path));
    emit changed();
}

void History::load() {
    QList<Sample> samples;
    QFile file(m_path);
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool dropped = false;
    loadDays();
    if (file.open(QIODevice::ReadOnly)) {
        while (!file.atEnd()) {
            const QByteArray line = file.readLine().trimmed();
            if (line.isEmpty())
                continue;
            Sample s;
            if (!fromJson(QJsonDocument::fromJson(line).object(), s)) {
                dropped = true;
                continue;
            }
            if (!writer() && s.time < now - KeepMs)
                continue;
            samples << s;
        }
    }
    std::sort(samples.begin(), samples.end(), [](const Sample &a, const Sample &b) { return a.time < b.time; });
    m_samples = samples;
    if (writer()) {
        updateDays(now);
        if (prune(now, true) || dropped)
            m_rewritePending = !rewrite();
        setSaveError(m_rewritePending || m_daysPending);
    }
    emit changed();
}

bool History::rewrite() {
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly))
        return false;
    for (const Sample &s : std::as_const(m_samples))
        file.write(QJsonDocument(toJson(s)).toJson(QJsonDocument::Compact) + '\n');
    return file.commit();
}

bool History::Sample::hasAir() const { return std::isfinite(temperature) || std::isfinite(humidity); }

bool History::Sample::isEmpty() const {
    return !std::isfinite(temperature) && !std::isfinite(humidity) && soil.isEmpty() && fans.isEmpty()
        && !std::isfinite(roomTemperature) && !std::isfinite(roomHumidity);
}

bool History::record(double temperature, double humidity, const QMap<int, double> &soil, qint64 now) {
    Sample s;
    s.temperature = temperature;
    s.humidity = humidity;
    s.soil = soil;
    return record(s, now);
}

bool History::record(const Sample &sample, qint64 now) {
    // With the background recorder on, the window leaves writing to it.
    if (m_background && !m_recorder)
        return false;
    if (!writer()) {
        if (!tryLock())
            return false;
        // Taken over from another process: its latest samples first.
        load();
    }
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    if (sample.isEmpty())
        return false;
    if (!setAsideFuture(now))
        return false;
    if (!m_samples.isEmpty() && now - m_samples.last().time < SpacingMs - SlackMs)
        return false;
    Sample s = sample;
    s.time = now;
    m_samples << s;

    bool saved = false;
    // After a line that was cut off (disk full), the next one would be glued
    // to it and lost at the next start: the whole file is written anew.
    if (prune(now) || m_rewritePending || !endsClean()) {
        saved = rewrite();
        m_rewritePending = !saved;
    } else {
        const QByteArray line = QJsonDocument(toJson(s)).toJson(QJsonDocument::Compact) + '\n';
        QFile file(m_path);
        saved = file.open(QIODevice::Append) && file.write(line) == line.size() && file.flush();
    }
    // Only what is on disk shows in the chart, so a restart shows the same.
    if (!saved)   // a pending cleanup is tried again at the next reload
        m_samples.removeLast();
    updateDays(now);
    setSaveError(!saved || m_daysPending);
    emit changed();
    return saved;
}

bool History::endsClean() const {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly) || file.size() == 0)
        return true;
    return file.seek(file.size() - 1) && file.read(1) == "\n";
}

bool History::setAsideFuture(qint64 now) {
    // A little ahead is no harm: it only delays the next sample.
    const auto future = std::upper_bound(m_samples.begin(), m_samples.end(), now + SpacingMs,
                                         [](qint64 t, const Sample &s) { return t < s.time; });
    if (future == m_samples.end())
        return true;
    // Not the samples but the clock is wrong now (it lost the time): wait.
    if (now < EarliestMs)
        return false;
    QByteArray lines;
    for (auto it = future; it != m_samples.end(); ++it)
        lines += QJsonDocument(toJson(*it)).toJson(QJsonDocument::Compact) + '\n';
    QFile aside(m_dir + "/history-clock.jsonl");
    if (!aside.open(QIODevice::Append) || aside.write(lines) != lines.size() || !aside.flush()) {
        setSaveError(true);
        return false;
    }
    qWarning("calmag: %d samples from the future moved to %s", int(m_samples.end() - future), qPrintable(aside.fileName()));
    m_samples.erase(future, m_samples.end());
    m_rewritePending = true;
    return true;
}

QStringList History::dayKeys(double from) const {
    QSet<QString> keys;
    const QDate first = QDateTime::fromMSecsSinceEpoch(qint64(from)).date();
    for (auto day = from > 0 ? m_days.lowerBound(first) : m_days.cbegin(); day != m_days.cend() && day.key() < QDate::currentDate(); ++day)
        for (auto it = day->all.spans.cbegin(); it != day->all.spans.cend(); ++it)
            keys.insert(it.key());
    QStringList out(keys.cbegin(), keys.cend());
    out.sort();
    return out;
}

double History::firstDay() const {
    for (auto day = m_days.cbegin(); day != m_days.lowerBound(QDate::currentDate()); ++day)
        if (!day->all.spans.isEmpty())
            return double(Days::startOf(day->date));
    return 0;
}

QVariantList History::soilChannels() const {
    QList<int> channels;
    for (const Sample &s : m_samples)
        for (auto it = s.soil.cbegin(); it != s.soil.cend(); ++it)
            if (!channels.contains(it.key()))
                channels << it.key();
    std::sort(channels.begin(), channels.end());
    QVariantList out;
    for (int c : channels)
        out << c;
    return out;
}

QVariantList History::fanPorts() const {
    QList<int> ports;
    for (const Sample &s : m_samples)
        for (auto it = s.fans.cbegin(); it != s.fans.cend(); ++it)
            if (!ports.contains(it.key()))
                ports << it.key();
    std::sort(ports.begin(), ports.end());
    QVariantList out;
    for (int p : ports)
        out << p;
    return out;
}

bool History::hasRoom() const {
    for (const Sample &s : m_samples)
        if (std::isfinite(s.roomTemperature) || std::isfinite(s.roomHumidity))
            return true;
    return false;
}

double History::lampLevel(const Sample &s) {
    double level = qQNaN();
    for (int port : Light::LampPorts)
        if (const auto at = s.fans.constFind(port); at != s.fans.cend())
            level = std::isfinite(level) ? std::max(level, double(*at)) : double(*at);
    return level;
}

double History::value(const Sample &s, const QString &metric, const Vpd::LeafOffsets &leafOffsets) {
    if (metric == "temperature")
        return s.temperature;
    if (metric == "humidity")
        return s.humidity;
    if (metric == "vpd")
        return std::isfinite(s.temperature) && std::isfinite(s.humidity)
                   ? Vpd::leafVpd(s.temperature, s.humidity, leafOffsets.at(lit(s))) : qQNaN();
    if (metric == "roomTemperature")
        return s.roomTemperature;
    if (metric == "roomHumidity")
        return s.roomHumidity;
    bool ok = false;
    if (metric.startsWith("soil:")) {
        const int channel = metric.mid(5).toInt(&ok);
        return ok ? s.soil.value(channel, qQNaN()) : qQNaN();
    }
    if (metric.startsWith("fan:")) {
        const int port = metric.mid(4).toInt(&ok);
        return ok && s.fans.contains(port) ? double(s.fans.value(port)) : qQNaN();
    }
    return qQNaN();
}

QVariantMap History::stats(const QString &metric, double hours, const Vpd::LeafOffsets &leafOffsets, qint64 now) const {
    return stats([&](const Sample &s) { return value(s, metric, leafOffsets); }, hours, now);
}

QVariantMap History::stats(const ValueOf &valueOf, double hours, qint64 now) const {
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    const qint64 from = now - qint64(hours * 3600 * 1000);
    double low = qInf(), high = -qInf(), sum = 0;
    int n = 0;
    for (const Sample &s : m_samples) {
        if (s.time < from || s.time > now)
            continue;
        const double v = valueOf(s);
        if (!std::isfinite(v))
            continue;
        low = qMin(low, v);
        high = qMax(high, v);
        sum += v;
        ++n;
    }
    if (n == 0)
        return {{"count", 0}};
    return {{"min", low}, {"max", high}, {"mean", sum / n}, {"count", n}};
}

QVariantList History::series(const QString &metric, double hours, const Vpd::LeafOffsets &leafOffsets, qint64 now) const {
    return series([&](const Sample &s) { return value(s, metric, leafOffsets); }, hours, now);
}

QVariantList History::series(const ValueOf &valueOf, double hours, qint64 now) const {
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    const qint64 from = now - qint64(hours * 3600 * 1000);

    QList<QPair<qint64, double>> points;
    for (const Sample &s : m_samples) {
        if (s.time < from || s.time > now)
            continue;
        const double v = valueOf(s);
        if (std::isfinite(v))
            points.append({s.time, v});
    }
    QVariantList out;
    for (const Mean &m : thinned(points)) {
        QVariantList point{m.time, m.value};
        if (m.after)
            point << true;
        out << QVariant(point);
    }
    return out;
}

QList<History::Mean> History::thinned(const QList<QPair<qint64, double>> &points) {
    // Thinned by averaging neighbours, so a month still draws quickly. A
    // hole in the recording ends a group, so no averaged point lies inside it.
    const int maxPoints = 400;
    QList<Mean> out;
    const int step = qMax(1, int(points.size() + maxPoints - 1) / maxPoints);
    for (int i = 0; i < points.size();) {
        const bool afterGap = i > 0 && points[i].first - points[i - 1].first > GapMs;
        double t = 0, v = 0;
        int n = 0;
        for (; i < points.size() && n < step; ++i, ++n) {
            if (n > 0 && points[i].first - points[i - 1].first > GapMs)
                break;
            t += double(points[i].first);
            v += points[i].second;
        }
        out.append({t / n, v / n, afterGap});
    }
    return out;
}

QVariantList History::readings(const QString &metric, const QString &from, const QString &to) const {
    const QDate first = QDate::fromString(from, Qt::ISODate), last = QDate::fromString(to, Qt::ISODate);
    QVariantList out;
    if (!first.isValid() || !last.isValid() || last < first)
        return out;
    const bool light = metric == "light";
    const qint64 begin = Days::startOf(first), end = Days::startOf(last.addDays(1));
    QList<QPair<qint64, double>> points;
    for (const Sample &s : m_samples) {
        if (s.time < begin)
            continue;
        if (s.time >= end)
            break;
        if (const double v = light ? lampLevel(s) : value(s, metric, m_context.leafOffsets); std::isfinite(v))
            points.append({s.time, v});
    }
    const auto add = [&](double time, double v, bool after) {
        out << QVariant(QVariantList{dayPlace(qint64(time), first), v, after});
    };
    if (!light) {
        for (const Mean &m : thinned(points))
            add(m.time, m.value, m.after);
        return out;
    }
    for (int i = 0; i < points.size(); ++i) {
        const bool after = i > 0 && points[i].first - points[i - 1].first > GapMs;
        const bool before = i + 1 == points.size() || points[i + 1].first - points[i].first > GapMs;
        if (i == 0 || after || before || points[i].second != points[i - 1].second)
            add(double(points[i].first), points[i].second, after);
    }
    return out;
}

QList<QPair<qint64, qint64>> History::gaps(qint64 now) const {
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    const qint64 start = now - KeepMs;
    QList<QPair<qint64, qint64>> out;
    qint64 last = -1;   // the latest air reading so far
    for (const Sample &s : m_samples) {
        if (s.time > now)
            break;
        if (s.time < start || !s.hasAir())
            continue;
        if (s.time - (last < 0 ? start : last) >= m_holeToFill)
            out.append({last < 0 ? start : last, s.time});
        last = s.time;
    }
    if (last < 0)
        return {{start, now}};
    if (now - last > 2 * SpacingMs)
        out.append({last, now});
    return out;
}

int History::import(QList<Sample> samples, qint64 now) {
    if (!writer())
        return 0;
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    std::sort(samples.begin(), samples.end(), [](const Sample &a, const Sample &b) { return a.time < b.time; });
    // Samples without air values take those of the closest reading.
    int filled = 0;
    for (Sample &mine : m_samples) {
        if (mine.hasAir() || mine.time > now)
            continue;
        const Sample *best = nullptr;
        auto it = std::lower_bound(samples.cbegin(), samples.cend(), mine.time - SpacingMs / 2,
                                   [](const Sample &s, qint64 t) { return s.time < t; });
        for (; it != samples.cend() && it->time <= mine.time + SpacingMs / 2; ++it)
            if (it->hasAir() && (!best || qAbs(it->time - mine.time) < qAbs(best->time - mine.time)))
                best = &*it;
        if (!best)
            continue;
        mine.temperature = best->temperature;
        mine.humidity = best->humidity;
        if (mine.fans.isEmpty())
            mine.fans = best->fans;
        ++filled;
    }
    QList<qint64> times;   // sorted: the kept samples and the added ones
    for (const Sample &s : std::as_const(m_samples))
        times << s.time;
    QList<Sample> added;
    for (const Sample &s : std::as_const(samples)) {
        if (s.time > now || s.time < now - KeepMs || s.isEmpty())
            continue;
        const auto at = std::lower_bound(times.begin(), times.end(), s.time);
        if ((at != times.end() && *at - s.time < SpacingMs)
            || (at != times.begin() && s.time - *std::prev(at) < SpacingMs))
            continue;
        times.insert(at, s.time);
        added << s;
    }
    if (added.isEmpty() && filled == 0)
        return 0;
    m_samples << added;
    std::sort(m_samples.begin(), m_samples.end(), [](const Sample &a, const Sample &b) { return a.time < b.time; });
    const bool saved = rewrite();
    m_rewritePending = !saved;
    // The days these belong to may already have their lines.
    m_daysDone = {};
    updateDays(now);
    setSaveError(!saved || m_daysPending);
    emit changed();
    return int(added.size()) + filled;
}

bool History::canRecordInBackground() const { return Platform::hasRecorderService(); }

void History::readServiceState() {
    const bool on = Platform::recorderRunning();
    if (on == m_background)
        return;
    m_background = on;
    // A running recorder writes; the window lets go of the lock for it.
    if (on && !m_recorder)
        m_lock.reset();
    emit backgroundRecordingChanged();
    emit changed();
}

void History::setBackgroundRecording(bool on) {
    if (on && !m_background) {
        // The recorder takes over writing.
        m_background = true;
        m_lock.reset();
        emit backgroundRecordingChanged();
        emit changed();
    }
    Platform::setRecorder(this, on, [this, on](bool ok) {
        const QString message = ok ? QString()
                              : on ? tr("The background recorder could not be started.")
                                   : tr("The background recorder could not be stopped.");
        if (message != m_serviceError) {
            m_serviceError = message;
            emit changed();
        }
        const bool was = m_background;
        readServiceState();
        if (was == m_background && was != on)   // refused: the switch goes back
            emit backgroundRecordingChanged();
        // The window writes again at once when the recorder is not running.
        reload();
        QTimer::singleShot(2000, this, &History::reload);
    });
}
