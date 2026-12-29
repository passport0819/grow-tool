#pragma once

#include <QCoreApplication>
#include <QDateTime>
#include <QHash>
#include <QStringList>
#include <memory>
#include <QMap>
#include <QTimer>
#include <QVariantMap>
#include <algorithm>
#include <cmath>

#include "acinfinity.h"
#include "alerts.h"
#include "climate.h"
#include "drive.h"
#include "ecowitt.h"
#include "history.h"
#include "light.h"
#include "plan.h"
#include "vpd.h"

// Air from the tent's controller (AcInfinityApi::tentController), when it is
// online and reports a temperature. An offline controller's cloud entry
// keeps its last values, which are not live.
inline bool liveAir(const QVariantList &controllers, double &temperature, double &humidity) {
    const QVariantMap m = controllers.value(AcInfinityApi::tentController(controllers)).toMap();
    const double t = m.value("temperature", qQNaN()).toDouble();
    if (!m.value("online").toBool() || !std::isfinite(t))
        return false;
    temperature = t;
    humidity = m.value("humidity").toDouble();
    return true;
}

// Fan speeds (port → 0..10) of the same controller, for the ports that
// report a connected device.
inline QMap<int, int> liveFans(const QVariantList &controllers) {
    QMap<int, int> fans;
    const QVariantMap m = controllers.value(AcInfinityApi::tentController(controllers)).toMap();
    if (!m.value("online").toBool() || !std::isfinite(m.value("temperature", qQNaN()).toDouble()))
        return fans;
    for (const QVariant &p : m.value("ports").toList()) {
        const QVariantMap port = p.toMap();
        if (port.value("online").toBool() && port.value("port").toInt() > 0)
            fans.insert(port.value("port").toInt(), port.value("speed").toInt());
    }
    return fans;
}

// The desktop notice for a lamp step-up by weekday that is about to start
// again (AcInfinity::lightDrop): {title, body, urgency, mark}, or empty when
// none is due. mark tells the notices apart: one goes out two days ahead and
// one on the last day; the caller sends each mark once.
inline QVariantMap lightDropNotice(const QVariantMap &drop, const QDateTime &now) {
    const QDateTime at = drop.value("at").toDateTime();
    const int level = AcInfinityApi::dropReminder(at, now);
    if (level == 0)
        return {};
    const QString body = QCoreApplication::translate("Main",
        "Light by weekday: on %1 at %2 the lamp falls back from level %3 to %4. Set the light automation to every day before then.")
        .arg(at.toString("d.M."), at.toString("HH:mm"))
        .arg(drop.value("from").toInt()).arg(drop.value("to").toInt());
    return {{"title", QCoreApplication::translate("Main", "Light step-up starts again")}, {"body", body},
            {"urgency", level == 2 ? "critical" : "normal"},
            {"mark", at.toString(Qt::ISODate) + '/' + QString::number(level)}};
}

inline bool liveAir(const AcInfinity &ac, double &temperature, double &humidity) {
    return liveAir(ac.controllers(), temperature, humidity);
}

// 1 when a lamp of the same controller is on, 0 when all are off, -1 when that
// is not known.
inline int liveLight(const QVariantList &controllers) {
    History::Sample now;
    now.fans = liveFans(controllers);
    return History::lit(now);
}

// The VPD page follows the controller when asked to.
inline void followAir(Climate &climate, AcInfinity &ac) {
    const auto follow = [&climate, &ac] {
        double t = 0, h = 0;
        if (climate.followController() && liveAir(ac, t, h) && std::isfinite(h)) {
            climate.setAirTemperature(std::round(t * 10) / 10);
            climate.setHumidity(std::round(h));
            climate.setLampsOn(liveLight(ac.controllers()) != 0);
        }
    };
    QObject::connect(&ac, &AcInfinity::controllersChanged, &climate, follow);
    QObject::connect(&climate, &Climate::followControllerChanged, &ac, follow);   // not once that is gone
}

// Each controller port's latest run in the history: the highest speed it ran
// at and when it was last seen running (two hours without it start a new
// run, as AcInfinity counts). Looks back a day; older runs do not matter.
inline QMap<int, AcInfinity::LastRun> pastRuns(const History &history, qint64 now = 0) {
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    QMap<int, AcInfinity::LastRun> runs;
    const QList<History::Sample> &samples = history.samples();
    for (auto s = samples.crbegin(); s != samples.crend() && s->time > now - 24LL * 3600 * 1000; ++s) {
        if (s->time > now)
            continue;
        for (auto fan = s->fans.cbegin(); fan != s->fans.cend(); ++fan) {
            if (fan.value() <= 0)
                continue;
            AcInfinity::LastRun &run = runs[fan.key()];
            if (!run.seen.isValid())
                run.seen = run.start = QDateTime::fromMSecsSinceEpoch(s->time);
            else if (run.start.toMSecsSinceEpoch() - s->time >= AcInfinity::NewRunSecs * 1000LL)
                continue;   // an earlier run
            run.start = QDateTime::fromMSecsSinceEpoch(s->time);
            run.speed = std::max(run.speed, fan.value());
        }
    }
    return runs;
}

// Fills the history's gaps from the AC Infinity cloud, which keeps a reading
// a minute (the phone app's charts read it the same way). One gap after the
// other, and only by the process that writes the history. A gap the cloud
// answered for is not asked for again; one that has grown since (the open
// one at the end) only after RetryMs, and after an error everything waits
// that long. When no gap is left, days since the grow began that lie before the
// kept readings get their lines (History::missingDays), a day at a time and
// PauseMs apart; each is asked for once, also over restarts. A day that keeps
// failing is left out until the next start, so the days after it get their turn.
class CloudFill {
public:
    static constexpr qint64 RetryMs = 10LL * 60 * 1000;
    static constexpr int PauseMs = 2000;
    static constexpr int DayTries = 3;

    // retryMs and pauseMs are for tests.
    CloudFill(History &history, AcInfinity &ac, qint64 retryMs = RetryMs, int pauseMs = PauseMs)
        : m_history(history), m_ac(ac), m_retryMs(retryMs) {
        m_pause.setSingleShot(true);
        m_pause.setInterval(pauseMs);
        QObject::connect(&m_pause, &QTimer::timeout, &m_pause, [this] { run(); });
    }

    // The first call says what is set; a later one is the user's change, and
    // then the cloud may be asked for every day again.
    void setGrowStart(const QDate &date) {
        if (m_growStartSet && date != m_growStart) {
            m_history.forgetAskedDays();
            m_dayErrors.clear();
        }
        m_growStartSet = true;
        m_growStart = date;
    }

    void run() {
        if (m_session != m_ac.session()) {
            // Signed out or in again meanwhile: the answer waited for will
            // not come, and another account may know more.
            m_session = m_ac.session();
            m_busy = false;
            m_failedAt = 0;
            m_asked.clear();
            m_dayErrors.clear();
            if (m_connected)   // not at the start, where the session begins
                m_history.forgetAskedDays();
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (m_busy || !m_history.writer() || m_ac.status() != AcInfinity::Connected || recent(m_failedAt, now))
            return;
        m_connected = true;
        for (const QPair<qint64, qint64> &gap : m_history.gaps(now)) {
            const bool skip = std::any_of(m_asked.cbegin(), m_asked.cend(), [&](const Asked &a) {
                return (gap.first >= a.from && gap.second <= a.to)
                    || (gap.first < a.to && gap.second > a.from && recent(a.at, now));
            });
            if (skip)
                continue;
            m_busy = true;
            m_ac.loadHistory(gap.first, gap.second, [this, gap](const QList<AcInfinityApi::HistoryRow> &rows, const QString &error) {
                m_history.import(samplesOf(rows));
                m_busy = false;
                const qint64 answered = QDateTime::currentMSecsSinceEpoch();
                if (!error.isEmpty()) {   // may come before loadHistory returns
                    m_failedAt = answered;
                    return;
                }
                m_asked.removeIf([&](const Asked &a) { return a.from >= gap.first && a.to <= gap.second; });
                m_asked << Asked{gap.first, gap.second, answered};
                run();   // the next gap
            });
            return;
        }
        for (const QDate &date : m_history.missingDays(m_growStart, now)) {
            if (m_dayErrors.value(date) >= DayTries)
                continue;
            m_busy = true;
            m_ac.loadHistory(Days::startOf(date), Days::startOf(date.addDays(1)),
                             [this, date](const QList<AcInfinityApi::HistoryRow> &rows, const QString &error) {
                m_busy = false;
                if (!error.isEmpty()) {   // the rest of the day is missing: later
                    m_failedAt = QDateTime::currentMSecsSinceEpoch();
                    ++m_dayErrors[date];
                    return;
                }
                m_history.importDay(date, samplesOf(rows));
                m_history.setDayAsked(date);
                m_pause.start();   // then the next day
            });
            return;
        }
    }

private:
    static QList<History::Sample> samplesOf(const QList<AcInfinityApi::HistoryRow> &rows) {
        QList<History::Sample> samples;
        for (const AcInfinityApi::HistoryRow &r : rows) {
            History::Sample s;
            s.time = r.time;
            s.temperature = r.temperature;
            s.humidity = r.humidity;
            s.fans = r.fans;
            samples << s;
        }
        return samples;
    }

    struct Asked {
        qint64 from, to;   // the gap
        qint64 at;         // when the cloud answered
    };
    bool recent(qint64 at, qint64 now) const { return at > 0 && qAbs(now - at) < m_retryMs; }

    History &m_history;
    AcInfinity &m_ac;
    qint64 m_retryMs;
    bool m_busy = false;
    int m_session = 0;
    qint64 m_failedAt = 0;
    QList<Asked> m_asked;
    QDate m_growStart;
    bool m_growStartSet = false;
    bool m_connected = false;
    QHash<QDate, int> m_dayErrors;
    QTimer m_pause;
};

// Stores a sample whenever fresh readings come in; History itself keeps the
// samples five minutes apart. Readings older than ten minutes are left out,
// so a dead connection does not repeat its last values.
// climate: the leaf offsets and stage for the day lines, and when the grow began.
// retryMs: see CloudFill.
inline void recordReadings(History &history, AcInfinity &ac, Ecowitt &ecowitt, Climate *climate = nullptr,
                           qint64 retryMs = CloudFill::RetryMs) {
    auto fill = std::make_shared<CloudFill>(history, ac, retryMs);
    if (climate) {
        const auto context = [&history, climate, fill] {
            history.setDayContext({climate->leafOffsets(), climate->stage()});
            fill->setGrowStart(climate->growStartDate());
        };
        context();
        QObject::connect(climate, &Climate::inputChanged, &history, context);
        QObject::connect(climate, &Climate::growStartChanged, &history, [context, fill] {
            context();
            fill->run();
        });
    }
    const auto store = [&history, &ac, &ecowitt, fill] {
        const QDateTime stale = QDateTime::currentDateTime().addSecs(-600);
        History::Sample sample;
        if (ac.updated().isValid() && ac.updated() > stale) {
            liveAir(ac, sample.temperature, sample.humidity);
            sample.fans = liveFans(ac.controllers());
        }
        if (ecowitt.updated().isValid() && ecowitt.updated() > stale) {
            sample.roomTemperature = ecowitt.roomTemperature();
            sample.roomHumidity = ecowitt.roomHumidity();
            for (const QVariant &c : ecowitt.channels()) {
                const QVariantMap m = c.toMap();
                const double v = m.value("moisture").toDouble();
                if (std::isfinite(v))
                    sample.soil.insert(m.value("channel").toInt(), v);
            }
        }
        history.record(sample);
        fill->run();
    };
    // What the lamps ran at before this start, for the step-up warning.
    const auto runs = [&history, &ac] { ac.setPastRuns(pastRuns(history)); };
    runs();
    QObject::connect(&history, &History::changed, &ac, runs);
    QObject::connect(&ac, &AcInfinity::controllersChanged, &history, store);
    QObject::connect(&ecowitt, &Ecowitt::channelsChanged, &history, store);
}

// What Alerts::check looks at now. Readings older than ten minutes do not count.
inline Alerts::Reading tentReading(const AcInfinity &ac, const Ecowitt &ecowitt, const QDateTime &now) {
    const QDateTime stale = now.addSecs(-600);
    Alerts::Reading r;
    r.expected = ac.hasLogin();
    const QVariantMap controller = ac.controllers().value(ac.tentIndex()).toMap();
    if (ac.updated().isValid() && ac.updated() > stale) {
        liveAir(ac, r.temperature, r.humidity);
        r.offline = !controller.isEmpty() && !controller.value("online").toBool();
    }
    const bool fresh = ecowitt.updated().isValid() && ecowitt.updated() > stale;
    for (const QVariant &c : ecowitt.channels()) {
        const QVariantMap m = c.toMap();
        const int channel = m.value("channel").toInt();
        r.soilNames.insert(channel, m.value("name").toString());
        const double moisture = m.value("moisture", qQNaN()).toDouble();
        if (fresh && std::isfinite(moisture))
            r.soil.insert(channel, moisture);
        const int battery = m.value("batteryState").toInt();
        if (fresh && battery != EcowittApi::BatteryUnknown)
            r.soilBattery.insert(channel, battery);
    }
    return r;
}

// Checks the tent every five minutes while this process records. By a timer,
// so missing readings are noticed too; it stands still while the computer
// sleeps, so waking up does not count as half an hour without readings.
inline void watchTent(Alerts &alerts, const History &history, const AcInfinity &ac, const Ecowitt &ecowitt, QTimer &timer,
                      const Plan *plan = nullptr) {
    QObject::connect(&ecowitt, &Ecowitt::hostChanged, &alerts, &Alerts::forgetSoil);
    timer.setInterval(int(History::SpacingMs));
    QObject::connect(&timer, &QTimer::timeout, &alerts, [&alerts, &history, &ac, &ecowitt, plan] {
        if (!history.writer())
            return;
        alerts.check(tentReading(ac, ecowitt, QDateTime::currentDateTime()));
        if (plan)
            alerts.remind(plan->reminders(QTime::currentTime()));
    });
    timer.start();
}

// Lets the plan set the controller, from the process that records, and looks
// every five minutes whether it still stands as planned.
inline void driveController(Driver &driver, const History &history, QTimer &timer) {
    driver.setWriter([&history] { return history.writer(); });
    timer.setInterval(int(History::SpacingMs));
    QObject::connect(&timer, &QTimer::timeout, &driver, &Driver::tick);
    timer.start();
}

// One growth stage for the VPD and the light page: a change on one side goes
// to the other. The light page knows seedlings too, which count as cuttings
// for the VPD. Where the two files differ at the start, the later stage
// counts, as plants only grow on; but vegetative is also what stands there
// when nobody ever chose, so then the other side's choice counts.
inline void linkStages(Climate &climate, LightCalc &light) {
    const auto toClimate = [&climate, &light] {
        climate.setStage(light.stage() == Light::Seedling ? int(Vpd::Clone) : light.stage());
    };
    const auto toLight = [&climate, &light] {
        const int shown = light.stage() == Light::Seedling ? int(Vpd::Clone) : light.stage();
        if (climate.stage() != shown)
            light.setStage(climate.stage());
    };
    if (climate.stage() == Vpd::Flower || light.stage() == Light::Vegetative)
        toLight();
    else
        toClimate();
    QObject::connect(&light, &LightCalc::changed, &climate, toClimate);
    QObject::connect(&climate, &Climate::inputChanged, &light, toLight);
}
