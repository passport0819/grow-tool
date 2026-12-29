#include "tentcheck.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <cmath>

#include "history.h"
#include "platform.h"
#include "recording.h"

namespace {

QJsonObject readState(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// What held at a time between the look before and now, going by what that look
// left, [when, value]: nothing if it is too old, or was not there yet.
double kept(const QJsonValue &value, qint64 time, qint64 now, qint64 keptMs) {
    const QJsonArray pair = value.toArray();
    const qint64 seen = qint64(pair.at(0).toDouble());
    return pair.size() == 2 && seen <= time && now - seen <= keptMs ? pair.at(1).toDouble(qQNaN()) : qQNaN();
}

}

TentCheck::TentCheck(AcInfinity &ac, Ecowitt &ecowitt, Alerts &alerts, const QString &statePath, QObject *parent)
    : QObject(parent), m_ac(ac), m_ecowitt(ecowitt), m_alerts(alerts),
      m_statePath(statePath.isEmpty() ? defaultStatePath() : statePath) {
    m_ac.setReadOnly(true);
    m_ac.setAirOnly(true);
    m_ac.setPollInterval(0);
    m_ecowitt.setPollInterval(0);
    m_ecowitt.setReadOnly(true);
    m_ecowitt.setBarsHost(barsHost(m_statePath));
    m_limit.setSingleShot(true);
    connect(&m_limit, &QTimer::timeout, this, &TentCheck::finish);
    // Queued: the signals come in the middle of taking over an answer.
    connect(&m_ac, &AcInfinity::statusChanged, this, &TentCheck::look, Qt::QueuedConnection);
    connect(&m_ac, &AcInfinity::controllersChanged, this, &TentCheck::look, Qt::QueuedConnection);
    connect(&m_ecowitt, &Ecowitt::statusChanged, this, &TentCheck::look, Qt::QueuedConnection);
    connect(&m_ecowitt, &Ecowitt::channelsChanged, this, &TentCheck::look, Qt::QueuedConnection);
}

QString TentCheck::defaultStatePath() { return Platform::dataDirectory() + "/check.json"; }

void TentCheck::start(const std::function<void()> &done) {
    m_done = done;
    m_started = QDateTime::currentMSecsSinceEpoch();
    m_limit.start(LongestMs);
    m_cloud = m_past = m_soil = Waiting;
    if (m_alerts.watchesAir())
        m_ac.start();
    else
        m_cloud = m_past = Lost;   // nobody wants to know
    if (m_alerts.watches("soil") && !m_alerts.soilBelow().isEmpty())
        m_ecowitt.refresh();
    else
        m_soil = Lost;   // likewise
    QMetaObject::invokeMethod(this, &TentCheck::look, Qt::QueuedConnection);
}

void TentCheck::look() {
    if (!m_done)
        return;
    if (m_cloud == Waiting) {
        if (m_ac.status() == AcInfinity::Failed || m_ac.status() == AcInfinity::SignedOut)
            m_cloud = m_past = Lost;
        else if (m_ac.status() == AcInfinity::Connected && m_ac.updated().isValid())
            m_cloud = There;
    }
    if (m_cloud == There && !m_asked) {
        m_asked = true;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (!m_alerts.airIsOff(tentReading(m_ac, m_ecowitt, QDateTime::fromMSecsSinceEpoch(now)))) {
            m_past = Unasked;
        } else {
            m_ac.loadHistory(now - Alerts::ChecksMissing * History::SpacingMs - FreshMs, now,
                             [this](const QList<AcInfinityApi::HistoryRow> &rows, const QString &error) {
                m_rows = rows;
                m_past = error.isEmpty() ? There : Lost;
                QMetaObject::invokeMethod(this, &TentCheck::look, Qt::QueuedConnection);
            });
        }
    }
    if (m_soil == Waiting) {
        if (m_ecowitt.status() == Ecowitt::Connected && m_ecowitt.updated().isValid())
            m_soil = There;
        else if (m_ecowitt.status() == Ecowitt::Failed || m_ecowitt.status() == Ecowitt::NotSet)
            m_soil = Lost;   // away from home
    }
    if (m_cloud != Waiting && m_past != Waiting && m_soil != Waiting)
        finish();
}

void TentCheck::finish() {
    if (!m_done)
        return;
    m_limit.stop();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QJsonObject before = readState(m_statePath);
    if (const QString gateway = before.value("gateway").toString(); !gateway.isEmpty() && gateway != m_ecowitt.host()) {
        before.remove("soil");
        before.remove("battery");
        m_alerts.forgetSoil();
    }

    Alerts::Reading r = tentReading(m_ac, m_ecowitt, QDateTime::fromMSecsSinceEpoch(now));
    r.reached = m_cloud == There;
    r.soilExpected = false;
    // The phone has no switch for the batteries: a pot with a limit tells of its own.
    const QVariantMap pots = m_alerts.soilBelow();
    r.soilBattery.removeIf([&pots](const auto &entry) { return !pots.contains(QString::number(entry.key())); });
    // Since when the looks have found nothing, for when the cloud's history
    // does not come. A look the cloud did not answer changes nothing in it.
    qint64 missingSince = qint64(before.value("missingSince").toDouble());
    if (r.reached)
        missingSince = std::isfinite(r.temperature) ? 0 : missingSince > 0 && missingSince <= now ? missingSince : now;

    // The cloud may give its history late: what that does not tell yet of a
    // controller that is there, the look before has to.
    const bool late = m_past == There && std::isfinite(r.temperature);
    // The same of one that is gone: without its minutes that alone does not
    // say since when, unless the looks before found it gone already.
    const bool goneBefore = missingSince > 0 && now - missingSince >= GoneMs;
    const qint64 told = m_rows.isEmpty() ? 0 : m_rows.last().time + FreshMs;   // up to then

    const QJsonObject soilBefore = before.value("soil").toObject();
    // A battery has no history either. What the look before found the same
    // counts for the whole half hour; a state found only now counts once.
    const QJsonObject batteryBefore = before.value("battery").toObject();
    QMap<int, int> lastingBattery;
    for (auto it = r.soilBattery.cbegin(); it != r.soilBattery.cend(); ++it)
        if (kept(batteryBefore.value(QString::number(it.key())), now, now, SoilKeptMs) == it.value())
            lastingBattery.insert(it.key(), it.value());
    QList<QPair<qint64, Alerts::Reading>> past;
    for (int i = Alerts::ChecksMissing - 1; i > 0; --i) {
        const qint64 time = now - i * History::SpacingMs;
        Alerts::Reading then = r;
        then.temperature = then.humidity = qQNaN();
        if (late && time >= told) {
            then.temperature = kept(before.value("temperature"), time, now, AirKeptMs);
            then.humidity = kept(before.value("humidity"), time, now, AirKeptMs);
        } else if (m_past == There) {
            for (const AcInfinityApi::HistoryRow &row : std::as_const(m_rows)) {   // oldest first
                if (row.time <= time && row.time > time - FreshMs) {
                    then.temperature = row.temperature;
                    then.humidity = row.humidity;
                }
            }
            if (!std::isfinite(then.temperature) && !goneBefore)
                then.reached = false;
        } else if (m_past == Unasked) {
            then.reached = false;
        } else {
            then.temperature = kept(before.value("temperature"), time, now, AirKeptMs);
            then.humidity = kept(before.value("humidity"), time, now, AirKeptMs);
            // Not known to have been missing by then.
            if (!std::isfinite(then.temperature) && (missingSince == 0 || missingSince > time))
                then.reached = false;
            // The value before the controller went is no sign of life since.
            else if (missingSince > 0 && missingSince <= time)
                then.temperature = then.humidity = qQNaN();
        }
        then.soilBattery = lastingBattery;
        then.soil.clear();
        for (auto it = r.soil.cbegin(); it != r.soil.cend(); ++it)
            if (const double moisture = kept(soilBefore.value(QString::number(it.key())), time, now, SoilKeptMs); std::isfinite(moisture))
                then.soil.insert(it.key(), moisture);
        past << qMakePair(time, then);
    }
    m_alerts.catchUp(past, r, now);

    QJsonObject after = before;
    after.insert("missingSince", double(missingSince));
    if (std::isfinite(r.temperature))
        after.insert("temperature", QJsonArray{double(now), r.temperature});
    if (std::isfinite(r.humidity))
        after.insert("humidity", QJsonArray{double(now), r.humidity});
    if (!r.soil.isEmpty()) {
        QJsonObject soil;
        for (auto it = r.soil.cbegin(); it != r.soil.cend(); ++it)
            soil.insert(QString::number(it.key()), QJsonArray{double(now), it.value()});
        after.insert("soil", soil);
    }
    if (!r.soilBattery.isEmpty()) {
        QJsonObject battery;
        for (auto it = r.soilBattery.cbegin(); it != r.soilBattery.cend(); ++it)
            battery.insert(QString::number(it.key()), QJsonArray{double(now), it.value()});
        after.insert("battery", battery);
    }
    after.insert("gateway", m_ecowitt.host());
    if (!m_ecowitt.barsHost().isEmpty())
        after.insert("bars", m_ecowitt.barsHost());
    QJsonArray looks;
    for (const QJsonValue &look : before.value("looks").toArray())
        if (const qint64 time = qint64(look.toArray().at(0).toDouble()); time <= now && now - time < KeepMs)
            looks << look;
    // When, how long it took, and whether the cloud answered; 2: not asked.
    looks << QJsonArray{double(m_started), double(now - m_started), r.reached ? 1 : m_ac.hasLogin() ? 0 : 2};
    after.insert("looks", looks);
    QDir().mkpath(QFileInfo(m_statePath).absolutePath());
    QSaveFile file(m_statePath);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(after).toJson(QJsonDocument::Compact)) < 0 || !file.commit())
        qWarning("calmag: cannot write %s", qPrintable(m_statePath));

    const auto done = std::exchange(m_done, nullptr);
    done();
}

QString TentCheck::barsHost(const QString &statePath) {
    return readState(statePath.isEmpty() ? defaultStatePath() : statePath).value("bars").toString();
}

QVariantMap TentCheck::lately(const QString &statePath, qint64 now) {
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    const QJsonArray looks = readState(statePath.isEmpty() ? defaultStatePath() : statePath).value("looks").toArray();
    int count = 0;
    qint64 last = 0, longest = 0;
    bool reached = false;
    for (const QJsonValue &look : looks) {
        const qint64 time = qint64(look.toArray().at(0).toDouble());
        if (time <= 0 || time > now)
            continue;
        if (now - time < History::DayMs) {
            ++count;
            if (now - last < History::DayMs)   // not since looks of days ago, before they were switched off
                longest = std::max(longest, time - last);
        }
        last = time;
        reached = look.toArray().at(2).toInt() != 0;
    }
    if (last == 0)
        return {};
    if (count > 0)   // also the pause that is still going on
        longest = std::max(longest, now - last);
    return {{"last", double(last)}, {"count", count}, {"longest", int(longest / 60000)}, {"reached", reached}};
}
