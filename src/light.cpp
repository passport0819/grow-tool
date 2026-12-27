#include "light.h"
#include "settingsfile.h"

#include "acinfinity.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLockFile>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

namespace Light {
double dli(double ppfd, double hours) { return ppfd * hours * 3600 / 1e6; }
double ppfdFor(double dli, double hours) { return hours > 0 ? dli * 1e6 / (hours * 3600) : 0; }

// Lamp maker's support table for cannabis (not published), µmol/m²/s.
double targetLow(int stage) {
    switch (stage) {
    case Seedling: return 100;
    case Cuttings: return 50;
    case Vegetative: return 300;
    default: return 550;
    }
}

double targetHigh(int stage) {
    switch (stage) {
    case Seedling: return 300;
    case Cuttings: return 200;
    case Vegetative: return 600;
    default: return 1000;   // "over 1000 can harm" without extra CO₂ (lamp maker's PAR test page)
    }
}
}

LightCalc::LightCalc(const QString &settingsPath, QObject *parent)
    : QObject(parent),
      m_path(settingsPath.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/calmag/light.json"
                 : settingsPath) {
    m_measured.fill(qQNaN());
    m_saveTimer.setSingleShot(true);
    m_saveTimer.setInterval(400);
    connect(&m_saveTimer, &QTimer::timeout, this, [this] { save(); });
    // The folder has to be there to be watched, also before the first save.
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    read(true);
    // A second window or an editor may write the file while this one is open.
    m_watchDebounce.setSingleShot(true);
    m_watchDebounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_watchDebounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_watchDebounce.start(); });
    connect(&m_watchDebounce, &QTimer::timeout, this, &LightCalc::reload);
    watch();
}

LightCalc::~LightCalc() {
    // The last chance: wait longer for another window that is just saving.
    // Also what an earlier try could not write.
    if (m_saveTimer.isActive() || m_dirty)
        save(3000);
}

void LightCalc::flush() {
    if (m_saveTimer.isActive() || m_dirty)
        save();
}

void LightCalc::touched(quint32 dirty) {
    m_dirty |= dirty;
    emit changed();
    m_saveTimer.start();
}

// The folder tells of a new or replaced file, the file of a write in place;
// a replaced file has to be watched anew.
void LightCalc::watch() {
    const QString dir = QFileInfo(m_path).absolutePath();
    if (!m_watcher.directories().contains(dir) && QFileInfo(dir).isDir())
        m_watcher.addPath(dir);
    if (!m_watcher.files().contains(m_path) && QFileInfo::exists(m_path))
        m_watcher.addPath(m_path);
}

void LightCalc::reload() {
    watch();
    if (read(false))
        emit changed();
}

int LightCalc::stageIndex() const {
    for (int i = 0; i < Light::StageCount; ++i)
        if (Light::StageOrder[i] == m_stage)
            return i;
    return 0;
}

QVariantList LightCalc::levelPercents() const {
    QVariantList out;
    for (int level = 0; level <= 10; ++level)
        out << levelPercent(level);
    return out;
}

QVariantList LightCalc::measuredLevels() const {
    QVariantList out;
    for (int level = 0; level <= 10; ++level)
        out << !std::isnan(m_measured[level]);
    return out;
}

void LightCalc::setLevel(int value) {
    value = std::clamp(value, 0, 10);
    if (value == m_level)
        return;
    m_level = value;
    touched(DirtyLevel);
}

void LightCalc::setHours(double value) {
    if (!std::isfinite(value))
        return;
    value = std::clamp(value, 0.0, 24.0);
    if (value == m_hours)
        return;
    m_hours = value;
    touched(DirtyHours);
}

void LightCalc::setStage(int value) {
    value = std::clamp(value, 0, Light::StageCount - 1);
    if (value == m_stage)
        return;
    m_stage = value;
    touched(DirtyStage);
}

void LightCalc::setStageIndex(int index) {
    setStage(Light::StageOrder[std::clamp(index, 0, Light::StageCount - 1)]);
}

double LightCalc::levelPercent(int level) const {
    if (level <= 0)
        return 0;   // off: the controller switches the lamp off at level 0
    level = std::min(level, 10);
    return std::isnan(m_measured[level]) ? level * 10.0 : m_measured[level];
}

void LightCalc::setMeasuredPercent(int level, double percent) {
    if (level < 1 || level > 10)
        return;
    if (std::isfinite(percent))
        percent = std::clamp(percent, 0.0, 100.0);
    else
        percent = qQNaN();
    const double old = m_measured[level];
    if ((std::isnan(old) && std::isnan(percent)) || old == percent)
        return;
    m_measured[level] = percent;
    touched(1u << level);
}

double LightCalc::ppfdAtLevel(int level) const {
    return Light::FullPpfd * levelPercent(level) / 100;
}

double LightCalc::ppfdAtLevels(const QList<int> &levels) const {
    if (levels.isEmpty())
        return 0;
    double sum = 0;
    for (int level : levels)
        sum += levelPercent(level);
    return Light::FullPpfd * sum / 100 / levels.size();
}

double LightCalc::levelFor(double ppfd) const {
    if (ppfd <= 0)
        return 0;
    double before = 0;
    for (int level = 1; level <= 10; ++level) {
        const double here = ppfdAtLevel(level);
        if (here >= ppfd)
            return here > before ? level - 1 + (ppfd - before) / (here - before) : level;
        before = std::max(before, here);
    }
    return 10;
}

// Whether a lamp port (as in AcInfinity::controllers) runs below the level of
// an automation that has just begun or is about to end.
static bool dimming(const QVariantMap &port, const QDateTime &at) {
    if (!port.value("automation").toBool())
        return false;
    const auto since = [](int from, int to) { return (to - from + 1440) % 1440; };
    const int minute = at.time().hour() * 60 + at.time().minute();
    const QVariantList automations = port.value("automations").toList();
    return std::any_of(automations.cbegin(), automations.cend(), [&](const QVariant &a) {
        const QVariantMap m = a.toMap();
        const int begin = m.value("begin").toInt(), length = since(begin, m.value("end").toInt());
        if (m.value("mode").toInt() != AcInfinityApi::AutomationOn || m.value("allDay").toBool() || length == 0
            || port.value("speed").toInt() >= m.value("onSpeed").toInt())
            return false;
        // The controller goes by the weekday of the moment (see nextSpeedDrop).
        const auto runsOn = [&m](const QDateTime &moment) {
            return m.value("everyDay").toBool() || (m.value("days").toInt() & (1 << (moment.date().dayOfWeek() - 1)));
        };
        const int elapsed = since(begin, minute);
        if (elapsed < length)
            return (elapsed <= Light::RampMinutes || length - elapsed <= Light::RampMinutes) && runsOn(at);
        const int over = elapsed - length;
        return over <= Light::RampAfterEnd && runsOn(at.addSecs(-60 * (over + 1)));
    });
}

QVariantMap LightCalc::live(const QVariantList &controllers, const QDateTime &at) const {
    QVariantMap out{{"known", false}, {"on", false}, {"levels", QVariantList()}, {"ppfd", 0.0},
                    {"low", targetLow()}, {"high", targetHigh()}, {"tooLow", false}, {"tooHigh", false}};
    if (controllers.isEmpty())
        return out;
    const QVariantMap controller = controllers.value(AcInfinityApi::tentController(controllers)).toMap();
    if (!controller.value("online").toBool())
        return out;
    QList<int> levels;
    QVariantList levelList;
    const QDateTime moment = at.isValid() ? at : QDateTime::currentDateTime();
    bool fine = false;   // little light is meant, or it is not known yet
    for (int port : Light::LampPorts) {
        bool found = false;
        for (const QVariant &p : controller.value("ports").toList()) {
            const QVariantMap m = p.toMap();
            if (m.value("port").toInt() != port)
                continue;
            if (!m.value("online").toBool())
                return out;
            levels << std::clamp(m.value("speed").toInt(), 0, 10);
            levelList << levels.last();
            fine = fine || (m.value("automation").toBool() && !controller.value("automationsKnown").toBool())
                || dimming(m, moment);
            found = true;
        }
        if (!found)
            return out;
    }
    const bool on = std::any_of(levels.begin(), levels.end(), [](int l) { return l > 0; });
    const double ppfd = ppfdAtLevels(levels);
    out["known"] = true;
    out["on"] = on;
    out["levels"] = levelList;
    out["ppfd"] = ppfd;
    out["tooLow"] = on && !fine && ppfd < targetLow();
    out["tooHigh"] = on && ppfd > targetHigh();
    return out;
}

double LightCalc::ppfdOf(const History::Sample &sample) const {
    QList<int> levels;
    for (int port : Light::LampPorts)
        if (sample.fans.contains(port))
            levels << std::clamp(sample.fans.value(port), 0, 10);
    return levels.size() == Light::LampCount ? ppfdAtLevels(levels) : qQNaN();
}

Light::DayLight LightCalc::daylight(const QList<History::Sample> &samples, qint64 from, qint64 to) const {
    Light::DayLight out;
    double micromol = 0;   // µmol/m²
    qint64 covered = 0, lit = 0;
    for (int i = 0; i + 1 < samples.size(); ++i) {
        const History::Sample &a = samples[i];
        const qint64 next = samples[i + 1].time;
        if (next - a.time > Light::MaxGapMs || next <= a.time)
            continue;
        const qint64 start = std::max(a.time, from), end = std::min(next, to);
        if (end <= start)
            continue;
        QList<int> levels;
        for (int port : Light::LampPorts)
            if (a.fans.contains(port))
                levels << std::clamp(a.fans.value(port), 0, 10);
        if (levels.size() != Light::LampCount)
            continue;
        const double ppfd = ppfdAtLevels(levels);
        micromol += ppfd * (end - start) / 1000.0;
        covered += end - start;
        if (std::any_of(levels.begin(), levels.end(), [](int l) { return l > 0; }))
            lit += end - start;
    }
    out.dli = micromol / 1e6;
    out.coveredHours = covered / 3.6e6;
    out.litHours = lit / 3.6e6;
    return out;
}

QVariantMap LightCalc::measuredDli(History *history, int daysAgo, double now) const {
    const QDateTime current = now > 0 ? QDateTime::fromMSecsSinceEpoch(qint64(now)) : QDateTime::currentDateTime();
    const QDate day = current.date().addDays(-std::max(0, daysAgo));
    const qint64 from = QDateTime(day, QTime(0, 0)).toMSecsSinceEpoch();
    const qint64 dayEnd = QDateTime(day.addDays(1), QTime(0, 0)).toMSecsSinceEpoch();
    const qint64 to = std::min(dayEnd, current.toMSecsSinceEpoch());
    const Light::DayLight d = history ? daylight(history->samples(), from, to) : Light::DayLight{};
    return {{"dli", d.dli}, {"coveredHours", d.coveredHours}, {"litHours", d.litHours},
            {"dayHours", std::max<qint64>(0, to - from) / 3.6e6}};
}

QVariantList LightCalc::ppfdSeries(History *history, double hours, double now) const {
    if (!history)
        return {};
    return history->series([this](const History::Sample &s) { return ppfdOf(s); }, hours, qint64(now));
}

QVariantMap LightCalc::ppfdStats(History *history, double hours, double now) const {
    if (!history)
        return {{"count", 0}};
    return history->stats([this](const History::Sample &s) { return ppfdOf(s); }, hours, qint64(now));
}

double LightCalc::dliOf(const Days::Day &day) const {
    double micromol = 0;
    for (int port : Light::LampPorts) {
        const QVector<double> hours = day.levelHours.value(port);
        double known = 0;
        for (int level = 0; level < hours.size(); ++level) {
            known += hours[level];
            micromol += Light::FullPpfd * levelPercent(level) / 100 / Light::LampCount * hours[level] * 3600;
        }
        if (known < History::MinDayHours)
            return qQNaN();
    }
    return micromol / 1e6;
}

QVariantList LightCalc::dliSeries(History *history, double from, double now) const {
    QVariantList out;
    if (!history)
        return out;
    const QDate today = now > 0 ? QDateTime::fromMSecsSinceEpoch(qint64(now)).date() : QDate::currentDate();
    QDate last;
    for (const Days::Day &day : history->daysSince(qint64(from), qint64(now))) {
        const double dli = dliOf(day);
        if (day.date >= today || !std::isfinite(dli))
            continue;
        out << QVariant(QVariantList{double(Days::startOf(day.date) + History::DayMs / 2), dli,
                                     last.isValid() && last.daysTo(day.date) > 1, dli, dli});
        last = day.date;
    }
    return out;
}

QVariantMap LightCalc::dliStats(History *history, double from, double now) const {
    Days::Span all;
    for (const QVariant &point : dliSeries(history, from, now))
        all.add(point.toList().at(1).toDouble());
    if (all.count == 0)
        return {{"count", 0}};
    return {{"min", all.low}, {"max", all.high}, {"mean", all.mean}, {"count", all.count}};
}

bool LightCalc::read(bool first) {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray bytes = file.readAll();
    if (!first && bytes == m_seen)
        return false;
    m_seen = bytes;
    // A half-written or broken file gives an empty object: nothing changes.
    const QJsonObject o = QJsonDocument::fromJson(bytes).object();
    const int level = m_level, stage = m_stage;
    const double hours = m_hours;
    const std::array<double, 11> measured = m_measured;

    if (!(m_dirty & DirtyHours) && o.value("hours").isDouble() && std::isfinite(o.value("hours").toDouble()))
        m_hours = std::clamp(o.value("hours").toDouble(), 0.0, 24.0);
    // 0 cuttings, 1 vegetative, 2 flowering as before; 3 seedling.
    if (!(m_dirty & DirtyStage) && o.value("stage").isDouble())
        m_stage = std::clamp(o.value("stage").toInt(), 0, Light::StageCount - 1);
    // The list stands for every level: one it leaves out or sets to null is
    // back at the assumption.
    if (o.value("measuredPercent").isArray()) {
        const QJsonArray list = o.value("measuredPercent").toArray();
        for (int l = 1; l <= 10; ++l) {
            if (m_dirty & (1u << l))
                continue;
            const QJsonValue v = l < list.size() ? list[l] : QJsonValue();
            m_measured[l] = v.isDouble() && std::isfinite(v.toDouble()) ? std::clamp(v.toDouble(), 0.0, 100.0) : qQNaN();
        }
    }
    if (!(m_dirty & DirtyLevel)) {
        if (o.value("level").isDouble())
            m_level = std::clamp(o.value("level").toInt(), 0, 10);
        else if (first && o.value("ppfd").isDouble() && std::isfinite(o.value("ppfd").toDouble()))
            // Versions before 0.5.0 kept a PPFD: the nearest level to it.
            m_level = std::clamp(int(std::lround(levelFor(o.value("ppfd").toDouble()))), 0, 10);
    }
    if (level != m_level || stage != m_stage || hours != m_hours)
        return true;
    for (int l = 0; l <= 10; ++l)
        if (std::isnan(measured[l]) != std::isnan(m_measured[l])
            || (!std::isnan(measured[l]) && measured[l] != m_measured[l]))
            return true;
    return false;
}

bool LightCalc::save(int waitMs) {
    m_saveTimer.stop();
    const auto report = [this](const QString &error) {
        if (error == m_saveError)
            return;
        m_saveError = error;
        emit changed();
    };
    const QString dir = QFileInfo(m_path).absolutePath();
    if (!QDir().mkpath(dir)) {
        report(tr("Could not create %1").arg(dir));
        return false;
    }
    // Reading, merging and writing in one go, so two windows saving at the
    // same moment cannot both start from the old file. While the other one
    // holds the lock the change stays here and is tried again.
    QLockFile lock(m_path + ".lock");
    if (!lock.tryLock(waitMs) && lock.error() == QLockFile::LockFailedError) {
        m_saveTimer.start();
        return false;
    }
    if (const QString why = SettingsFile::spare(m_path); !why.isEmpty()) {
        report(tr("Could not save settings to %1: %2").arg(m_path, why));
        return false;
    }
    // First what someone else wrote meanwhile, so it is not lost.
    const bool merged = read(false);
    QJsonArray measured;
    for (int level = 0; level <= 10; ++level)
        measured << (std::isnan(m_measured[level]) ? QJsonValue() : QJsonValue(m_measured[level]));
    const QByteArray bytes = QJsonDocument(QJsonObject{{"level", m_level}, {"hours", m_hours}, {"stage", m_stage},
                                                       {"measuredPercent", measured}}).toJson();
    QSaveFile file(m_path);
    const bool ok = file.open(QIODevice::WriteOnly) && file.write(bytes) >= 0 && file.commit();
    if (ok) {
        m_seen = bytes;
        m_dirty = 0;
    }
    watch();
    if (merged)
        emit changed();
    report(ok ? QString() : tr("Could not save settings to %1: %2").arg(m_path, file.errorString()));
    return ok;
}
