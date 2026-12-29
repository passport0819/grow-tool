// The functions that came with 0.7.0: the grow day by day, notices, one
// stage for every page, tables, the 24-hour trail and day against night.

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPointer>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QTemporaryDir>
#include <QUrlQuery>
#include <functional>
#include <limits>

#include <QtTest>
#include <cmath>

#include "alerts.h"
#include "climate.h"
#include "days.h"
#include "exporter.h"
#include "fakecloud.h"
#include "history.h"
#include "light.h"
#include "mixer.h"
#include "plan.h"
#include "recording.h"
#include "secretstore.h"
#include "theme.h"
#include "translator.h"
#include "vpd.h"

namespace {

constexpr qint64 Hour = 3600LL * 1000, Day = 24 * Hour, Step = History::SpacingMs;

// A tent by the clock: lamps 1 and 2 on `level` from 6 to 24 o'clock at 25 °C
// and 60 %, off at night at 19 °C and 55 %.
History::Sample tentAt(qint64 time, int level = 4) {
    const bool on = QDateTime::fromMSecsSinceEpoch(time).time().hour() >= 6;
    History::Sample s;
    s.time = time;
    s.temperature = on ? 25 : 19;
    s.humidity = on ? 60 : 55;
    s.fans = {{1, on ? level : 0}, {2, on ? level : 0}, {3, 5}};
    s.soil = {{1, 40.0}};
    return s;
}

QByteArray lineOf(const History::Sample &s) {
    QJsonObject fans, soil;
    for (auto it = s.fans.cbegin(); it != s.fans.cend(); ++it)
        fans.insert(QString::number(it.key()), it.value());
    for (auto it = s.soil.cbegin(); it != s.soil.cend(); ++it)
        soil.insert(QString::number(it.key()), it.value());
    return QJsonDocument(QJsonObject{{"t", s.time}, {"temp", s.temperature}, {"rh", s.humidity}, {"fan", fans},
                                     {"soil", soil}}).toJson(QJsonDocument::Compact) + '\n';
}

// Writes readings every five minutes over [from, to) as an older version left them.
// From shortFrom on the lamps also stay off from noon to 18:00: 12 hours of light.
void writeHistory(const QString &dir, qint64 from, qint64 to, qint64 shortFrom = std::numeric_limits<qint64>::max()) {
    QFile file(dir + "/history.jsonl");
    QVERIFY(file.open(QIODevice::WriteOnly));
    for (qint64 t = from; t < to; t += Step) {
        History::Sample s = tentAt(t);
        const int hour = QDateTime::fromMSecsSinceEpoch(t).time().hour();
        if (t >= shortFrom && hour >= 12 && hour < 18)
            s.fans[1] = s.fans[2] = 0;
        file.write(lineOf(s));
    }
}

QByteArray contents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

qint64 startOfDay(int daysAgo) { return Days::startOf(QDate::currentDate().addDays(-daysAgo)); }

QQuickItem *itemNamed(QQuickItem *root, const QString &name) {
    if (!root || root->objectName() == name)
        return root;
    for (QQuickItem *child : root->childItems())
        if (QQuickItem *found = itemNamed(child, name))
            return found;
    return nullptr;
}

// Collects notices instead of showing them.
struct Notices {
    QStringList titles, bodies, keys;
    bool works = true;
    Alerts::Sender sender() {
        return [this](const QString &title, const QString &body, bool, const QString &key) {
            if (works) {
                keys << key;
                titles << title;
                bodies << body;
            }
            return works;
        };
    }
};

Alerts::Reading reading(double temperature, double humidity = 60) {
    Alerts::Reading r;
    r.expected = true;
    r.temperature = temperature;
    r.humidity = humidity;
    return r;
}

}

class GrowTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English)); }

    // D1
    void everyDayLeavesALineBeforeItsReadingsGo() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        writeHistory(dir.path(), startOfDay(35), now);
        {
            History h(dir.path(), {-2, Vpd::Veg});
            QCOMPARE(h.dayCount(), 35);
            QVERIFY(h.samples().first().time >= now - History::KeepMs - 1000);
        }
        History h(dir.path());   // again from the file
        QCOMPARE(h.dayCount(), 35);
        const Days::Day oldest = h.days().first();
        QCOMPARE(oldest.date, QDate::currentDate().addDays(-35));
        QVERIFY(oldest.hours > 23.8);
        const Days::Span t = oldest.all.spans.value("temperature");
        QCOMPARE(t.low, 19.0);
        QCOMPARE(t.high, 25.0);
        QVERIFY(qAbs(t.mean - 23.5) < 0.1);   // 18 h at 25, 6 h at 19
        QCOMPARE(oldest.on.spans.value("temperature").low, 25.0);
        QCOMPARE(oldest.off.spans.value("temperature").high, 19.0);
        QVERIFY(qAbs(oldest.levelHours.value(1).value(4) - 18) < 0.2);
        QVERIFY(qAbs(oldest.on.spans.value("vpd").mean - Vpd::leafVpd(25, 60, -2)) < 0.001);
        // The stage of a day long past is not known; yesterday's is.
        QCOMPARE(oldest.stage, -1);
        QCOMPARE(h.days().last().stage, int(Vpd::Veg));
        QVERIFY(h.days().last().all.vpdJudged > 280);
    }

    void daySeriesCoversTheWholeGrow() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        writeHistory(dir.path(), startOfDay(35), now);
        History h(dir.path());
        const QVariantList all = h.daySeries("temperature");
        QCOMPARE(all.size(), 35);   // without today, which is not over
        const QVariantList first = all.first().toList();
        QCOMPARE(first[0].toDouble(), double(startOfDay(35) + Day / 2));
        QCOMPARE(first[3].toDouble(), 19.0);
        QCOMPARE(first[4].toDouble(), 25.0);
        const QVariantList later = h.daySeries("temperature", double(startOfDay(10)));
        QCOMPARE(later.first().toList()[0].toDouble(), double(startOfDay(10) + Day / 2));
        QCOMPARE(h.dayStats("temperature", double(startOfDay(10))).value("max").toDouble(), 25.0);
        QCOMPARE(h.dayStats("soil:7").value("count").toInt(), 0);
        QVERIFY(h.daySeries("soil:1").size() >= 35);

        // The day's light, also when the level's share is measured later.
        LightCalc light(dir.path() + "/l.json");
        const QVariantList dli = light.dliSeries(&h);
        QCOMPARE(dli.size(), 35);
        QVERIFY(qAbs(dli.first().toList()[1].toDouble() - Light::dli(light.ppfdAtLevel(4), 18)) < 0.3);
        light.setMeasuredPercent(4, 51);
        QVERIFY(qAbs(light.dliSeries(&h).first().toList()[1].toDouble() - Light::dli(1120 * 0.51, 18)) < 0.4);
    }

    void daySeriesMarksAMissingDay() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QFile file(dir.path() + "/history.jsonl");
        QVERIFY(file.open(QIODevice::WriteOnly));
        for (qint64 t = startOfDay(6); t < now; t += Step)
            if (t < startOfDay(4) || t >= startOfDay(3))
                file.write(lineOf(tentAt(t)));
        file.close();
        History h(dir.path());
        const QVariantList points = h.daySeries("temperature");
        QCOMPARE(points[1].toList()[2].toBool(), false);
        QCOMPARE(points[2].toList()[2].toBool(), true);
    }

    void readingsStayWhenTheDayLineCannotBeWritten() {
        QTemporaryDir dir;
        writeHistory(dir.path(), startOfDay(33), QDateTime::currentMSecsSinceEpoch());
        // A folder in the place of the file: it cannot be written.
        QVERIFY(QDir(dir.path()).mkpath("days.jsonl/full"));
        History h(dir.path());
        QVERIFY(!h.error().isEmpty());
        QCOMPARE(h.samples().first().time, startOfDay(33));
        QVERIFY(QDir(dir.path() + "/days.jsonl").removeRecursively());
        h.reload();
        QVERIFY(h.error().isEmpty());
        QVERIFY(h.samples().first().time > startOfDay(33));
        QCOMPARE(h.dayCount(), 33);
    }

    // V2: a clock that is far ahead for a while must not take the history.
    void aClockFarAheadKeepsTheHistory() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        writeHistory(dir.path(), startOfDay(20), now - Step);
        History h(dir.path());
        const int before = h.count();
        const int days = h.dayCount();
        for (int i = 0; i < 5; ++i)
            h.record(tentAt(now), now + 60 * Day + i * Step);
        QVERIFY(h.count() >= before);
        // The clock is right again: the odd readings go, the others stay.
        QVERIFY(h.record(tentAt(now), now));
        QCOMPARE(h.count(), before + 1);
        const auto past = [&h] {
            return std::count_if(h.days().cbegin(), h.days().cend(), [](const Days::Day &d) { return d.date < QDate::currentDate(); });
        };
        QCOMPARE(int(past()), days);
        QCOMPARE(h.daySeries("temperature").size(), days);
        QCOMPARE(History(dir.path() + "/none").dayCount(), 0);
        // What was written for a day that had not come yet gives way to the day's own readings.
        const qint64 tomorrow = Days::startOf(QDate::currentDate().addDays(1));
        for (qint64 t = std::max(now + Step, tomorrow - 23 * Hour); t < tomorrow + Hour; t += Step)
            h.record(tentAt(t, 7), t);
        const Days::Day today = h.days().value(QDate::currentDate());
        QVERIFY(!today.isEmpty() && !today.ahead);
    }

    // A clock that is behind for a moment must not take the days it has not reached.
    void aClockBehindKeepsTheDayLines() {
        QTemporaryDir dir;
        const QDate last = QDate::currentDate().addDays(-1);
        {
            QFile file(dir.path() + "/days.jsonl");
            QVERIFY(file.open(QIODevice::WriteOnly));
            for (int i = 0; i < 10; ++i) {
                Days::Day day;
                day.date = last.addDays(-i);
                day.hours = day.airHours = 24;
                day.stage = Vpd::Flower;
                day.all.spans.insert("soil:1", {30, 35, 40, 288});
                file.write(QJsonDocument(Days::toJson(day)).toJson(QJsonDocument::Compact) + '\n');
            }
        }
        // Earlier than the oldest date the app takes for real, the clock counts as unset.
        const qint64 behind = QDateTime::currentMSecsSinceEpoch() - 5 * Day;
        {
            History h(dir.path());
            QCOMPARE(h.dayCount(), 10);
            QVERIFY(h.record(tentAt(behind), behind));
            QCOMPARE(h.dayCount(), 10);
        }
        History h(dir.path());
        QCOMPARE(h.dayCount(), 10);
        QCOMPARE(h.days().value(last).all.spans.value("soil:1").mean, 35.0);
        QCOMPARE(h.days().value(last).stage, int(Vpd::Flower));
        QCOMPARE(h.daySeries("soil:1").size(), 10);
        // The cloud fills the days again, without the soil: that stays.
        QList<History::Sample> air;
        for (qint64 t = startOfDay(2); t < startOfDay(1); t += Step) {
            History::Sample s = tentAt(t);
            s.soil.clear();
            air << s;
        }
        h.import(air);
        h.record(tentAt(0));
        const Days::Day filled = History(dir.path()).days().value(last.addDays(-1));
        QVERIFY(!filled.ahead);
        QCOMPARE(filled.all.spans.value("soil:1").mean, 35.0);
    }

    // After a long pause the old readings do go, once a day has been recorded.
    void aLongPauseStillLetsOldReadingsGo() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        History h(dir.path());
        for (qint64 t = now - 45 * Day; t < now - 40 * Day; t += Step)
            QVERIFY(h.record(tentAt(t), t));
        const int old = h.count();
        for (qint64 t = now - 25 * Hour; t <= now; t += Step)
            QVERIFY(h.record(tentAt(t), t));
        QVERIFY2(h.count() < old, qPrintable(QString::number(h.count())));
        QVERIFY(h.samples().first().time > now - 26 * Hour);
        QVERIFY(h.dayCount() >= 5);
    }

    // C2: a full history is appended to, not written anew with every reading.
    void aFullHistoryIsAppendedTo() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        writeHistory(dir.path(), now - History::KeepMs - Hour, now - 10 * Step);
        History h(dir.path());
        const QByteArray before = contents(h.path());
        for (int i = 8; i >= 0; --i)
            QVERIFY(h.record(tentAt(now - i * Step), now - i * Step));
        QVERIFY(contents(h.path()).startsWith(before));
        QCOMPARE(contents(h.path()).count('\n'), before.count('\n') + 9);
    }

    // Days before the kept readings come from the cloud, each asked for once.
    void daysBeforeTheHistoryComeFromTheCloud() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        writeHistory(dir.path(), startOfDay(30), now);
        FakeServer server;
        QList<qint64> asked;
        server.handler = [&](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return R"({"code":200,"data":[{"devId":"1","devName":"Tent","devType":11,"online":1,"temperature":2500,
                    "humidity":6000,"deviceInfo":{"ports":[{"port":1,"speak":4,"online":1},{"port":2,"speak":4,"online":1}]}}]})";
            if (r.path == "/api/log/dataPage") {
                const QUrlQuery q(QString::fromUtf8(r.query));
                const qint64 newest = q.queryItemValue("time").toLongLong(), oldest = q.queryItemValue("endTime").toLongLong();
                asked << oldest;
                QJsonArray rows;
                // Nothing is known of the day 33 days ago.
                if (oldest * 1000 != startOfDay(33))
                    for (qint64 t = newest; t >= oldest && rows.size() < 1000; t -= 60)
                        rows << QJsonObject{{"createTime", double(t)}, {"temperature", 2200}, {"humidity", 5000}, {"portSpead", 0x33}};
                return QJsonDocument(QJsonObject{{"code", 200}, {"data", QJsonObject{{"rows", rows}}}}).toJson();
            }
            return R"({"code":200,"data":[]})";
        };
        MemoryStore store;
        store.write("acinfinity-token", "tok");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        History h(dir.path());
        CloudFill fill(h, ac, CloudFill::RetryMs, 0);
        fill.setGrowStart(QDate::currentDate().addDays(-34));
        fill.run();
        QTRY_VERIFY_WITH_TIMEOUT(h.days().contains(QDate::currentDate().addDays(-31)), 10000);
        QTRY_VERIFY(!ac.busy());
        const Days::Day day = h.days().value(QDate::currentDate().addDays(-34));
        QVERIFY(day.airHours > 23.5);
        QCOMPARE(day.all.spans.value("temperature").mean, 22.0);
        QVERIFY(day.levelHours.value(2).value(3) > 23.5);
        QVERIFY(!h.days().contains(QDate::currentDate().addDays(-33)));
        const int before = int(asked.size());
        fill.run();
        QTest::qWait(100);
        QCOMPARE(int(asked.size()), before);
        // Not after a restart either, but once the start is changed.
        {
            QTemporaryDir copy;
            for (const char *name : {"/history.jsonl", "/days.jsonl", "/days-asked.json"})
                QVERIFY(QFile::copy(dir.path() + name, copy.path() + name));
            History again(copy.path());
            CloudFill second(again, ac, CloudFill::RetryMs, 0);
            second.setGrowStart(QDate::currentDate().addDays(-34));
            second.run();
            QTest::qWait(100);
            QCOMPARE(int(asked.size()), before);
            second.setGrowStart(QDate::currentDate().addDays(-33));
            second.run();
            QTRY_VERIFY(int(asked.size()) > before);
            QTRY_VERIFY(!again.missingDays(QDate::currentDate().addDays(-33)).contains(QDate::currentDate().addDays(-33)));
        }
        // No start, no questions.
        QVERIFY(h.missingDays({}).isEmpty());
    }

    // A day the cloud always fails for does not hold up the ones after it.
    void aFailingDayDoesNotBlockTheOthers() {
        QTemporaryDir dir;
        writeHistory(dir.path(), startOfDay(30), QDateTime::currentMSecsSinceEpoch());
        FakeServer server;
        int failed = 0;
        server.handler = [&](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return R"({"code":200,"data":[{"devId":"1","devName":"Tent","devType":11,"online":1,"temperature":2500,
                    "humidity":6000,"deviceInfo":{"ports":[{"port":1,"speak":4,"online":1}]}}]})";
            if (r.path == "/api/log/dataPage") {
                const QUrlQuery q(QString::fromUtf8(r.query));
                const qint64 newest = q.queryItemValue("time").toLongLong(), oldest = q.queryItemValue("endTime").toLongLong();
                if (oldest * 1000 == startOfDay(34)) {
                    ++failed;
                    return R"({"code":500,"msg":"too old"})";
                }
                QJsonArray rows;
                for (qint64 t = newest; t >= oldest && rows.size() < 1000; t -= 60)
                    rows << QJsonObject{{"createTime", double(t)}, {"temperature", 2200}, {"humidity", 5000}, {"portSpead", 0x33}};
                return QJsonDocument(QJsonObject{{"code", 200}, {"data", QJsonObject{{"rows", rows}}}}).toJson();
            }
            return R"({"code":200,"data":[]})";
        };
        MemoryStore store;
        store.write("acinfinity-token", "tok");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        History h(dir.path());
        CloudFill fill(h, ac, 1, 0);
        fill.setGrowStart(QDate::currentDate().addDays(-34));
        const QDate next = QDate::currentDate().addDays(-33);
        QTRY_VERIFY_WITH_TIMEOUT((fill.run(), h.days().contains(next)), 10000);
        QCOMPARE(failed, CloudFill::DayTries);
        QVERIFY(h.missingDays(QDate::currentDate().addDays(-34)).contains(QDate::currentDate().addDays(-34)));
    }

    // What was judged stays judged when the cloud fills the rest of the day.
    void aFullerDayKeepsItsStage() {
        QTemporaryDir dir;
        const QDate date = QDate::currentDate().addDays(-40);
        Days::Day line;
        line.date = date;
        line.hours = line.airHours = 5;
        line.stage = Vpd::Flower;
        {
            QFile file(dir.path() + "/days.jsonl");
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(QJsonDocument(Days::toJson(line)).toJson(QJsonDocument::Compact) + '\n');
        }
        History h(dir.path());
        QList<History::Sample> whole;
        for (qint64 t = Days::startOf(date); t < Days::startOf(date) + Day; t += Step)
            whole << tentAt(t);
        QVERIFY(h.importDay(date, whole));
        QCOMPARE(h.days().value(date).stage, int(Vpd::Flower));
        QVERIFY(h.days().value(date).all.vpdJudged > 280);
    }

    void aFullerDayReplacesTheLineAndKeepsTheSoil() {
        QTemporaryDir dir;
        const QDate date = QDate::currentDate().addDays(-40);
        const qint64 from = Days::startOf(date);
        History h(dir.path());
        QList<History::Sample> half, whole;
        for (qint64 t = from; t < from + Day; t += Step) {
            History::Sample s = tentAt(t);
            if (t < from + Day / 2)
                half << s;
            s.soil.clear();
            whole << s;
        }
        QVERIFY(h.importDay(date, half));
        QVERIFY(!h.importDay(date, half));   // knows no more
        QVERIFY(h.importDay(date, whole));
        QVERIFY(h.days().value(date).airHours > 23.5);
        QCOMPARE(h.days().value(date).all.spans.value("soil:1").mean, 40.0);
        QVERIFY(!h.importDay(date, half));
    }

    // D7 and the share of the time in range (D5)
    void dayAndNightAreToldApart() {
        QTemporaryDir dir;
        const qint64 now = startOfDay(0) - 1;
        writeHistory(dir.path(), startOfDay(3), now);
        History h(dir.path());
        Climate climate(dir.path() + "/v.json");
        climate.setStage(Vpd::Veg);
        climate.setLeafOffset(0);
        const QVariantMap split = climate.dayNight(&h, 48, 0, double(now));
        const auto value = [&](const char *group, const char *metric, const char *kind) {
            return split.value(group).toMap().value(metric).toMap().value(kind).toDouble();
        };
        QCOMPARE(value("on", "temperature", "mean"), 25.0);
        QCOMPARE(value("off", "temperature", "mean"), 19.0);
        QCOMPARE(value("on", "humidity", "min"), 60.0);
        QCOMPARE(value("off", "humidity", "max"), 55.0);
        QCOMPARE(value("all", "temperature", "min"), 19.0);
        // 25 °C and 60 % are 1.27 kPa: good for growth. 19 °C is within 18–24 at night.
        QCOMPARE(split.value("on").toMap().value("vpdIn").toDouble(), 1.0);
        QCOMPARE(split.value("off").toMap().value("temperatureIn").toDouble(), 1.0);
        climate.setStage(Vpd::Clone);   // 1.27 kPa is too much for cuttings
        QCOMPARE(climate.dayNight(&h, 48, 0, double(now)).value("on").toMap().value("vpdIn").toDouble(), 0.0);
        // Without lamp levels the readings count only altogether.
        History::Sample bare = tentAt(now);
        bare.fans = {{3, 5}};
        QCOMPARE(History::lit(bare), -1);
        // The whole grow, from the day lines.
        const QVariantMap whole = climate.dayNight(&h, 0);
        QCOMPARE(whole.value("on").toMap().value("temperature").toMap().value("mean").toDouble(), 25.0);
        QVERIFY(climate.dayNight(nullptr, 24).isEmpty());
    }

    // D6
    void theTrailFollowsTheTent() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QFile file(dir.path() + "/history.jsonl");
        QVERIFY(file.open(QIODevice::WriteOnly));
        for (qint64 t = now - 30 * Hour; t <= now; t += Step)
            if (t < now - 10 * Hour || t > now - 8 * Hour)
                file.write(lineOf(tentAt(t)));
        file.close();
        History h(dir.path());
        const QVariantList trail = h.trail(24, double(now));
        QVERIFY(trail.size() > 80 && trail.size() < 100);
        int holes = 0;
        for (const QVariant &p : trail) {
            const QVariantList point = p.toList();
            // No point mixes day and night.
            QCOMPARE(point[0].toDouble(), point[2].toInt() == 1 ? 25.0 : 19.0);
            holes += point[3].toBool();
        }
        QCOMPARE(holes, 1);
        QVERIFY(History(dir.path() + "/none").trail(24).isEmpty());
    }

    // D2
    void aNoticeComesOnceAndAgainADayLater() {
        QTemporaryDir dir;
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Notices got;
        alerts.setSender(got.sender());
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto check = [&](const Alerts::Reading &r) { alerts.check(r, now += Step); };
        check(reading(31));
        check(reading(31));
        check(reading(25));   // two odd readings are no notice
        check(reading(31));
        check(reading(31));
        QVERIFY(got.titles.isEmpty());
        check(reading(31));
        QCOMPARE(got.titles, QStringList{"Too warm in the tent"});
        {
            // Two checks, a pause of hours, and one more are not three in a row.
            Alerts paused(dir.path() + "/b.json", dir.path() + "/sent-b.json");
            Notices none;
            paused.setSender(none.sender());
            paused.check(reading(31), now);
            paused.check(reading(31), now + Step);
            paused.check(reading(31), now + 5 * Hour);
            QVERIFY(none.titles.isEmpty());
            paused.check(reading(31), now + 5 * Hour + Step);
            paused.check(reading(31), now + 5 * Hour + 2 * Step);
            QCOMPARE(none.titles.size(), 1);
        }
        QVERIFY2(got.bodies[0].contains("31.0") && got.bodies[0].contains("30.0"), qPrintable(got.bodies[0]));
        for (int i = 0; i < 50; ++i)
            check(reading(i % 2 ? 31 : 29.8));   // around the limit
        QCOMPARE(got.titles.size(), 1);
        now += Alerts::AgainMs;
        check(reading(31));
        QCOMPARE(got.titles.size(), 2);
        check(reading(29));   // over
        for (int i = 0; i < 3; ++i)
            check(reading(31));
        QCOMPARE(got.titles.size(), 3);
    }

    void coldHumidAndSwitchedOff() {
        QTemporaryDir dir;
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Notices got;
        alerts.setSender(got.sender());
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (int i = 0; i < 3; ++i)
            alerts.check(reading(14, 85), now += Step);
        got.titles.sort();
        QCOMPARE(got.titles, (QStringList{"Too cold in the tent", "Too humid in the tent"}));
        got.titles.clear();
        alerts.setEnabled(false);
        for (int i = 0; i < 10; ++i)
            alerts.check(reading(40, 95), now += Step);
        QVERIFY(got.titles.isEmpty());
        QVERIFY(alerts.current().isEmpty());
        alerts.setEnabled(true);
        alerts.setTooHumid(50);
        for (int i = 0; i < 3; ++i)
            alerts.check(reading(25, 55), now += Step);
        QCOMPARE(got.titles, QStringList{"Too humid in the tent"});
    }

    void missingReadingsAreNoticed() {
        QTemporaryDir dir;
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Notices got;
        alerts.setSender(got.sender());
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        Alerts::Reading none;   // no controller set up
        for (int i = 0; i < 20; ++i)
            alerts.check(none, now += Step);
        QVERIFY(got.titles.isEmpty());
        none.expected = true;
        none.offline = true;
        for (int i = 0; i < Alerts::ChecksMissing - 1; ++i)
            alerts.check(none, now += Step);
        QVERIFY(got.titles.isEmpty());
        alerts.check(none, now += Step);
        QCOMPARE(got.titles, QStringList{"Tent controller offline"});
        alerts.check(reading(25), now += Step);
        none.offline = false;
        for (int i = 0; i < Alerts::ChecksMissing; ++i)
            alerts.check(none, now += Step);
        QCOMPARE(got.titles.last(), QString("No readings from the tent"));
    }

    void aRestartDoesNotRepeatANotice() {
        QTemporaryDir dir;
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        Notices got;
        const auto run = [&](double temperature, int times) {
            Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
            alerts.setSender(got.sender());
            for (int i = 0; i < times; ++i)
                alerts.check(reading(temperature), now += Step);
        };
        got.works = false;   // cannot be shown: tried again
        run(31, 5);
        QVERIFY(got.titles.isEmpty());
        got.works = true;
        run(31, 3);
        QCOMPARE(got.titles.size(), 1);
        run(31, 10);
        QCOMPARE(got.titles.size(), 1);
        run(25, 1);          // fine again, also after a restart
        run(31, 3);
        QCOMPARE(got.titles.size(), 2);
    }

    // D3
    // The window that takes over from the background recorder knows what that has sent.
    void takingOverTheRecordingKnowsTheNoticesSent() {
        QTemporaryDir dir;
        const QString settings = dir.path() + "/a.json", sent = dir.path() + "/sent.json";
        Alerts window(settings, sent), recorder(settings, sent);
        Notices fromWindow, fromRecorder;
        window.setSender(fromWindow.sender());
        recorder.setSender(fromRecorder.sender());
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (int i = 0; i < 3; ++i)
            recorder.check(reading(31), now += Step);
        QCOMPARE(fromRecorder.keys, QStringList{"warm"});
        for (int i = 0; i < 5; ++i)
            window.check(reading(31), now += Step);
        QVERIFY(fromWindow.keys.isEmpty());
        // Over for the recorder: too warm again is a new notice for the window.
        recorder.check(reading(25), now += Step);
        for (int i = 0; i < 3; ++i)
            window.check(reading(31), now += Step);
        QCOMPARE(fromWindow.keys, QStringList{"warm"});
        // A file that cannot be written does not bring a notice with every check.
        QTemporaryDir other;
        QVERIFY(QDir(other.path()).mkpath("sent.json/full"));
        Alerts blocked(other.path() + "/a.json", other.path() + "/sent.json");
        Notices once;
        blocked.setSender(once.sender());
        for (int i = 0; i < 10; ++i)
            blocked.check(reading(31), now += Step);
        QCOMPARE(once.keys.size(), 1);
    }

    // Two dry pots are two notices, not one that replaces the other.
    void everyPotHasItsOwnNotice() {
        QTemporaryDir dir;
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Notices got;
        alerts.setSender(got.sender());
        alerts.setSoilBelow(1, 30);
        alerts.setSoilBelow(2, 30);
        Alerts::Reading r = reading(25);
        r.soil = {{1, 20.0}, {2, 25.0}};
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (int i = 0; i < 3; ++i)
            alerts.check(r, now += Step);
        got.keys.sort();
        QCOMPARE(got.keys, (QStringList{"soil:1", "soil:2"}));
    }

    void drySoilAsksForWater() {
        QTemporaryDir dir;
        Notices got;
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        Alerts::Reading r = reading(25);
        r.soilNames = {{1, "Left"}};
        {
            Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
            alerts.setSender(got.sender());
            r.soil = {{1, 20.0}, {2, 5.0}};
            for (int i = 0; i < 5; ++i)
                alerts.check(r, now += Step);
            QVERIFY(got.titles.isEmpty());   // no value set
            alerts.setSoilBelow(1, 25);
            alerts.setEnabled(false);        // watering is a matter of its own
            for (int i = 0; i < 3; ++i)
                alerts.check(r, now += Step);
            QCOMPARE(got.titles, QStringList{"Time to water"});
            QVERIFY2(got.bodies[0].contains("Left") && got.bodies[0].contains("20") && got.bodies[0].contains("25"),
                     qPrintable(got.bodies[0]));
            r.soil[1] = 40;
            alerts.check(r, now += Step);
            QVERIFY(alerts.save());
        }
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        QCOMPARE(alerts.soilBelow().value("1").toDouble(), 25.0);
        QCOMPARE(alerts.enabled(), false);
        alerts.setSender(got.sender());
        r.soil.remove(1);   // the sensor falls silent
        for (int i = 0; i < Alerts::ChecksMissing; ++i)
            alerts.check(r, now += Step);
        QCOMPARE(got.titles.last(), QString("No soil readings"));
        alerts.setSoilBelow(1, 0);
        QVERIFY(alerts.soilBelow().isEmpty());
        alerts.check(r, now += Step);
        QVERIFY(alerts.current().isEmpty());
    }

    // The leaves lie closer to the air in the dark: a second offset, which is
    // the first one until it is entered.
    void theDarkHasItsOwnLeafOffset() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/v.json";
        {
            Climate c(path);
            c.setLeafOffset(-2);
            QVERIFY(!c.leafOffsetDarkSet());
            QCOMPARE(c.leafOffsetDark(), -2.0);
            c.setLampsOn(false);
            QCOMPARE(c.leafVpdAt(20, 50), Vpd::leafVpd(20, 50, -2));
            QVERIFY(c.save());
        }
        {
            Climate c(path);
            QVERIFY(!c.leafOffsetDarkSet());   // still follows, also from the file
            c.setLeafOffset(-1);
            QCOMPARE(c.leafOffsetDark(), -1.0);
            c.setLeafOffsetDark(-1);           // the same value, but entered
            QVERIFY(c.leafOffsetDarkSet());
            c.setLeafOffsetDark(qQNaN());      // emptied: follows again
            QVERIFY(!c.leafOffsetDarkSet());
            c.setLeafOffsetDark(-0.5);
            c.setLeafOffset(-1.5);
            QCOMPARE(c.leafOffsets(), Vpd::LeafOffsets(-1.5, -0.5));
            QVERIFY(c.save());
        }
        Climate c(path);
        QVERIFY(c.leafOffsetDarkSet() && c.lampsOn());
        QCOMPARE(c.leafOffsets(), Vpd::LeafOffsets(-1.5, -0.5));
        c.setAirTemperature(20);
        c.setHumidity(50);
        c.setStage(Vpd::Flower);
        QCOMPARE(c.leafVpd(), Vpd::leafVpd(20, 50, -1.5));
        QCOMPARE(c.zone(), int(Vpd::Acceptable));
        const double wetter = c.idealHumidity()[1].toDouble();
        c.setLampsOn(false);
        QCOMPARE(c.leafVpd(), Vpd::leafVpd(20, 50, -0.5));
        QCOMPARE(c.zone(), int(Vpd::Good));
        QVERIFY(c.idealHumidity()[1].toDouble() > wetter);
        // Asked for the tent, the lamps there count and not the page's.
        QCOMPARE(c.leafVpdAt(20, 50, 1), Vpd::leafVpd(20, 50, -1.5));
        QCOMPARE(c.leafVpdAt(20, 50, -1), Vpd::leafVpd(20, 50, -1.5));   // not known
        c.setLampsOn(true);
        QCOMPARE(c.leafVpdAt(20, 50, 0), Vpd::leafVpd(20, 50, -0.5));
        QCOMPARE(c.zoneAt(20, 50, 0), int(Vpd::Good));
        c.setLeafOffsetDark(-99);
        QCOMPARE(c.leafOffsetDark(), -Climate::MaxOffset);
    }

    // Every reading counts with the lamps of its time: in the lines, their
    // figures, the days, the timeline and the tables.
    void theHistoryTakesTheOffsetOfTheLamps() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        writeHistory(dir.path(), startOfDay(3), now);
        const Vpd::LeafOffsets both(-2, -0.5);
        const double lit = Vpd::leafVpd(25, 60, -2), dark = Vpd::leafVpd(19, 55, -0.5);
        Climate climate(dir.path() + "/v.json");
        climate.setLeafOffset(-2);
        climate.setLeafOffsetDark(-0.5);
        History h(dir.path(), {climate.leafOffsets(), Vpd::Veg});
        const Days::Day day = h.days().first();
        QVERIFY(qAbs(day.on.spans.value("vpd").mean - lit) < 0.001);
        QVERIFY(qAbs(day.off.spans.value("vpd").mean - dark) < 0.001);
        for (const History::Sample &s : h.samples())
            QCOMPARE(History::value(s, "vpd", both), History::lit(s) == 0 ? dark : lit);
        const QVariantMap stats = h.stats("vpd", 48, both, now);
        QCOMPARE(stats.value("min").toDouble(), std::min(lit, dark));
        QCOMPARE(stats.value("max").toDouble(), std::max(lit, dark));
        const QVariantMap off = climate.dayNight(&h, 48, 0, now).value("off").toMap();
        QVERIFY(qAbs(off.value("vpd").toMap().value("mean").toDouble() - dark) < 0.001);
        // A reading that does not know the lamps counts as with them on.
        History::Sample unknown;
        unknown.temperature = 19;
        unknown.humidity = 60;
        QCOMPARE(History::value(unknown, "vpd", both), Vpd::leafVpd(19, 60, -2));
        LightCalc light(dir.path() + "/l.json");
        Exporter tables(&h, &climate, &light);
        QVERIFY(tables.readings('.').contains(QString::number(dark, 'f', 3)));
        // Another value for the dark alone is news for the charts, too.
        QSignalSpy changed(&h, &History::changed);
        h.setDayContext({Vpd::LeafOffsets(-2, -1), Vpd::Veg});
        QCOMPARE(changed.count(), 1);
    }

    // Some gateways send 0 for normal and 1 for low, others one to five bars.
    // The pages hand both offsets to the history as one value.
    void bothLeafOffsetsReachTheHistoryFromThePages() {
        QTemporaryDir dir;
        Climate climate(dir.path() + "/vpd.json");
        climate.setLeafOffset(-2);
        climate.setLeafOffsetDark(1);
        History h(dir.path(), {climate.leafOffsets(), Vpd::Veg});
        QTRY_VERIFY(h.writer());
        History::Sample s;
        s.time = QDateTime::currentMSecsSinceEpoch() - 60000;
        s.temperature = 25;
        s.humidity = 60;
        s.fans = {{1, 0}};
        h.record(s);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("climate", &climate);
        engine.rootContext()->setContextProperty("history", &h);
        QQmlExpression shown(engine.rootContext(), nullptr, "history.series('vpd', 24, climate.leafOffsets)[0][1]");
        QVERIFY2(!shown.hasError(), qPrintable(shown.error().toString()));
        const QVariant value = shown.evaluate();
        QVERIFY2(!shown.hasError(), qPrintable(shown.error().toString()));
        QCOMPARE(value.toDouble(), Vpd::leafVpd(25, 60, 1));
    }

    void theBatteryIsReadInBothWays() {
        using namespace EcowittApi;
        QCOMPARE(batteryState("0"), BatteryGood);   // the flag, not an empty one
        QCOMPARE(batteryState("1"), BatteryLow);
        QCOMPARE(batteryState("2"), BatteryFair);
        QCOMPARE(batteryState(" 3 "), BatteryGood);
        QCOMPARE(batteryState("5"), BatteryGood);
        for (const char *odd : {"", "--", "6", "9", "-1", "1.2"})
            QCOMPARE(batteryState(odd), BatteryUnknown);
        // Where bars are counted, none left is empty.
        QCOMPARE(batteryState("0", true), BatteryLow);
        QCOMPARE(batteryState("5", true), BatteryGood);
    }

    void aLowSensorBatteryIsToldOnceAWeek() {
        QTemporaryDir dir;
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Notices got;
        alerts.setSender(got.sender());
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        Alerts::Reading r = reading(25);
        r.soilNames = {{1, "Left"}};
        const auto check = [&](int battery, int times) {
            r.soilBattery = {{1, battery}};
            for (int i = 0; i < times; ++i)
                alerts.check(r, now += Step);
        };
        check(EcowittApi::BatteryLow, Alerts::ChecksMissing - 1);
        QVERIFY(got.titles.isEmpty());
        check(EcowittApi::BatteryLow, 1);
        QCOMPARE(got.titles, QStringList{"Soil sensor: battery low"});
        QCOMPARE(got.keys, QStringList{"battery:1"});
        QVERIFY2(got.bodies[0].contains("Left"), qPrintable(got.bodies[0]));
        // Back and forth between one and two bars is the same low battery.
        check(EcowittApi::BatteryFair, 3);
        check(EcowittApi::BatteryLow, 10);
        // Without an answer from the gateway nothing is known.
        r.soilBattery.clear();
        alerts.check(r, now += Step);
        QCOMPARE(got.titles.size(), 1);
        now += Alerts::AgainMs * 2;
        check(EcowittApi::BatteryLow, 10);
        QCOMPARE(got.titles.size(), 1);   // not every day
        now += Alerts::BatteryAgainMs;
        check(EcowittApi::BatteryLow, Alerts::ChecksMissing);
        QCOMPARE(got.titles.size(), 2);
        // A new one ends it, and the next low one is told again.
        check(EcowittApi::BatteryGood, 1);
        QVERIFY(alerts.current().isEmpty());
        check(EcowittApi::BatteryLow, Alerts::ChecksMissing);
        QCOMPARE(got.titles.size(), 3);
    }

    // A sensor that goes back and forth before the first notice gets one, too.
    void aWaveringBatteryIsToldAsWell() {
        QTemporaryDir dir;
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Notices got;
        alerts.setSender(got.sender());
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        Alerts::Reading r = reading(25);
        for (int i = 0; i < 2 * Alerts::ChecksMissing; ++i) {
            r.soilBattery = {{1, i % 2 ? EcowittApi::BatteryFair : EcowittApi::BatteryLow}};
            alerts.check(r, now += Step);
        }
        QCOMPARE(got.keys, QStringList{"battery:1"});
    }

    // Another gateway has other sensors on the same channels, whichever window
    // or service it was entered in.
    void anotherGatewayForgetsWhatWasToldOfTheSoil() {
        QTemporaryDir dir;
        MemoryStore store;
        AcInfinity ac(&store);
        Ecowitt recorder(dir.path() + "/sensors.json"), window(dir.path() + "/sensors.json");
        recorder.setPollInterval(0);
        window.setPollInterval(0);
        window.setHost("127.0.0.1:1");
        recorder.refresh();
        History history(dir.path() + "/data");
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Notices got;
        alerts.setSender(got.sender());
        alerts.setSoilBelow(1, 30);
        QTimer watch;
        watchTent(alerts, history, ac, recorder, watch);
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        Alerts::Reading r = reading(40);
        r.soil = {{1, 20.0}};
        r.soilBattery = {{1, EcowittApi::BatteryLow}};
        const auto check = [&] {
            for (int i = 0; i < Alerts::ChecksMissing; ++i)
                alerts.check(r, now += Step);
        };
        check();
        QCOMPARE(alerts.current(), (QStringList{"battery:1", "soil:1", "warm"}));
        window.setHost("127.0.0.1:22");   // longer: the file's time alone may be the same this soon after
        recorder.refresh();
        QCOMPARE(alerts.current(), QStringList{"warm"});
        // At once: whoever starts before the next check does not bring them back.
        QCOMPARE(Alerts(dir.path() + "/a.json", dir.path() + "/sent.json").current(), QStringList{"warm"});
        got.keys.clear();
        check();
        got.keys.sort();
        QCOMPARE(got.keys, (QStringList{"battery:1", "soil:1"}));
    }

    // The switch for the notices ends it, except for a pot that is watched.
    void theBatteryNoticeFollowsTheSwitch() {
        QTemporaryDir dir;
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Notices got;
        alerts.setSender(got.sender());
        alerts.setEnabled(false);
        alerts.setSoilBelow(2, 10);
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        Alerts::Reading r = reading(25);
        r.soil = {{1, 40.0}, {2, 40.0}};
        r.soilBattery = {{1, EcowittApi::BatteryLow}, {2, EcowittApi::BatteryLow}};
        for (int i = 0; i < Alerts::ChecksMissing; ++i)
            alerts.check(r, now += Step);
        QCOMPARE(got.keys, QStringList{"battery:2"});
        alerts.setSoilBelow(2, 0);
        alerts.check(r, now += Step);
        QVERIFY(alerts.current().isEmpty());
    }

    void theCheckLooksAtFreshReadingsOnly() {
        FakeServer server;
        bool online = true;
        server.handler = [&](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return QByteArray(R"({"code":200,"data":[{"devId":"1","devName":"Tent","devType":11,"online":)")
                       + (online ? "1" : "0") + R"(,"temperature":2500,"humidity":6000,"deviceInfo":{"ports":[]}}]})";
            return R"({"code":200,"data":[]})";
        };
        QTemporaryDir dir;
        MemoryStore store;
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        Ecowitt eco(dir.path() + "/e.json");
        const QDateTime now = QDateTime::currentDateTime();
        QVERIFY(!tentReading(ac, eco, now).expected);
        store.write("acinfinity-token", "tok");
        ac.start();
        QTRY_VERIFY(ac.updated().isValid() && !ac.busy());
        Alerts::Reading r = tentReading(ac, eco, QDateTime::currentDateTime());
        QVERIFY(r.expected && !r.offline);
        QCOMPARE(r.temperature, 25.0);
        QVERIFY(std::isnan(tentReading(ac, eco, QDateTime::currentDateTime().addSecs(700)).temperature));
        online = false;
        ac.refresh();
        QTRY_VERIFY(tentReading(ac, eco, QDateTime::currentDateTime()).offline);
        QVERIFY(std::isnan(tentReading(ac, eco, QDateTime::currentDateTime()).temperature));
    }

    // D4
    void oneStageForEveryPage() {
        QTemporaryDir dir;
        const QString v = dir.path() + "/v.json", l = dir.path() + "/l.json";
        Climate climate(v);
        LightCalc light(l);
        linkStages(climate, light);
        light.setStage(Light::Flowering);
        QCOMPARE(climate.stage(), int(Vpd::Flower));
        climate.setStage(Vpd::Veg);
        QCOMPARE(light.stage(), int(Light::Vegetative));
        light.setStage(Light::Seedling);
        QCOMPARE(climate.stage(), int(Vpd::Clone));
        QCOMPARE(light.stage(), int(Light::Seedling));
        climate.setHumidity(70);   // another change leaves the seedlings alone
        QCOMPARE(light.stage(), int(Light::Seedling));

        // A second window follows, on both pages.
        QVERIFY(climate.save() && light.save());
        Climate climate2(v);
        LightCalc light2(l);
        linkStages(climate2, light2);
        QCOMPARE(light2.stage(), int(Light::Seedling));
        light.setStage(Light::Flowering);
        QTRY_COMPARE(climate2.stage(), int(Vpd::Flower));
        QTRY_COMPARE(light2.stage(), int(Light::Flowering));
    }

    void theLaterStageCountsWhereTheFilesDiffer() {
        QTemporaryDir dir;
        for (const auto &[vpd, lamp, shown] : {std::tuple{2, 1, 2}, {1, 2, 2}, {1, 3, 3}, {1, 0, 0}, {0, 3, 3}, {0, 1, 0}, {0, 2, 2}}) {
            QFile v(dir.path() + "/v.json"), l(dir.path() + "/l.json");
            QVERIFY(v.open(QIODevice::WriteOnly) && l.open(QIODevice::WriteOnly));
            v.write(QJsonDocument(QJsonObject{{"stage", vpd}}).toJson());
            l.write(QJsonDocument(QJsonObject{{"stage", lamp}, {"level", 5}}).toJson());
            v.close();
            l.close();
            Climate climate(v.fileName());
            LightCalc light(l.fileName());
            linkStages(climate, light);
            QCOMPARE(light.stage(), shown);
            QCOMPARE(climate.stage(), shown == 3 ? 0 : shown);
        }
    }

    void theHarvestWindowFollowsTheFlowering() {
        QTemporaryDir dir;
        const auto strain = [](const Climate &climate, int index, const char *key) {
            return climate.strains().value(index).toMap().value(QLatin1String(key)).toString();
        };
        const auto at = [](int year, int month, int day) { return double(Days::startOf(QDate(year, month, day))); };
        {
            Climate climate(dir.path() + "/v.json");
            QSignalSpy changed(&climate, &Climate::bloomChanged);
            QCOMPARE(climate.bloomDay(), 0);
            climate.setBloomStart("2.3.2026");
            QCOMPARE(climate.bloomStart(), QString("2026-03-02"));
            climate.addStrain(" First ");
            QCOMPARE(strain(climate, 0, "name"), QString("First"));
            QCOMPARE(strain(climate, 0, "from"), QString());   // no length yet
            climate.setStrainDays(0, 56, 0);
            QCOMPARE(strain(climate, 0, "from"), QString("2026-04-27"));
            QCOMPARE(strain(climate, 0, "to"), QString("2026-04-27"));   // one length: one day
            climate.setStrainDays(0, 56, 70);
            QCOMPARE(strain(climate, 0, "from"), QString("2026-04-27"));
            QCOMPARE(strain(climate, 0, "to"), QString("2026-05-11"));
            // Ten days more, as breeders often give too short a time.
            QCOMPARE(strain(climate, 0, "late"), QString("2026-05-21"));
            // Typed the wrong way round.
            climate.setStrainDays(0, 80, 70);
            QCOMPARE(strain(climate, 0, "from"), QString("2026-05-11"));
            QCOMPARE(strain(climate, 0, "to"), QString("2026-05-21"));
            climate.setStrainDays(0, 56, 70);
            climate.setBloomInWeeks(false);
            QCOMPARE(changed.count(), 7);
            QCOMPARE(climate.bloomDay(at(2026, 3, 1)), 0);
            QCOMPARE(climate.bloomDay(at(2026, 3, 2)), 1);
            QCOMPARE(climate.bloomDay(at(2026, 3, 9)), 8);
            // A second strain has its own window; the longest one counts for the plan.
            climate.addStrain("Second", 49, 100000);
            QCOMPARE(climate.strains().value(1).toMap().value("maxDays").toInt(), Climate::MaxBloomDays);
            climate.setStrainDays(1, 49, 55);
            QCOMPARE(strain(climate, 1, "to"), QString("2026-04-26"));
            QCOMPARE(climate.longestBloom(), 80);
            climate.addStrain("Third");
            climate.removeStrain(2);
            climate.renameStrain(5, "nobody");
            climate.setStrainDays(-1, 1, 2);
            QCOMPARE(climate.strains().size(), 2);
        }
        {
            Climate climate(dir.path() + "/v.json");
            QCOMPARE(climate.bloomStart(), QString("2026-03-02"));
            QCOMPARE(climate.strains().size(), 2);
            QCOMPARE(strain(climate, 1, "name"), QString("Second"));
            QCOMPARE(strain(climate, 0, "to"), QString("2026-05-11"));
            QVERIFY(!climate.bloomInWeeks());
            climate.setBloomStart("");
            QCOMPARE(strain(climate, 0, "from"), QString());
            QCOMPARE(climate.longestBloom(), 80);
            climate.removeStrain(0);
            climate.removeStrain(0);
            QCOMPARE(climate.longestBloom(), 0);
        }
        // An empty list stays empty.
        QCOMPARE(Climate(dir.path() + "/v.json").strains().size(), 0);
        // Up to 0.9.1 there was one length without a name.
        QFile old(dir.path() + "/old.json");
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write(R"({"bloomStart":"2026-03-02","bloomMinDays":56,"bloomMaxDays":70})");
        old.close();
        {
            Climate climate(old.fileName());
            QCOMPARE(climate.strains().size(), 1);
            QCOMPARE(strain(climate, 0, "to"), QString("2026-05-11"));
            climate.removeStrain(0);
        }
        QCOMPARE(Climate(old.fileName()).strains().size(), 0);
    }

    void theFloweringStartShowsInTheLampHours() {
        // Hours the lamps ran per calendar day, both ports alike, from 1.3.2026.
        const auto days = [](const QList<double> &hours, double covered = 24) {
            QList<Days::Day> out;
            for (int i = 0; i < hours.size(); ++i) {
                Days::Day day;
                day.date = QDate(2026, 3, 1).addDays(i);
                day.hours = covered;
                for (int port : {1, 2, 3}) {
                    QVector<double> level(11, 0);
                    level[port == 3 ? 2 : 5] = port == 3 ? 24 : hours[i];   // port 3 is a fan
                    level[0] = 24 - level[port == 3 ? 2 : 5];
                    day.levelHours.insert(port, level);
                }
                out << day;
            }
            return out;
        };
        // 18 hours over midnight, then lights on from 20:00 on the 4th: that
        // day still has the old morning (10 + 4 hours).
        QCOMPARE(Days::shortDaysSince(days({18, 18, 18, 14, 12, 12, 12})), QDate(2026, 3, 4));
        // A change without a mixed day.
        QCOMPARE(Days::shortDaysSince(days({18, 18, 12, 12})), QDate(2026, 3, 3));
        // Still growing, always short, or changed back.
        QVERIFY(!Days::shortDaysSince(days({18, 18, 18})).isValid());
        QVERIFY(!Days::shortDaysSince(days({12, 12, 12})).isValid());
        QVERIFY(!Days::shortDaysSince(days({18, 12, 12, 18})).isValid());
        // Lamps off altogether is no flowering.
        QVERIFY(!Days::shortDaysSince(days({18, 18, 0, 0})).isValid());
        // Days known only in part say nothing.
        QVERIFY(!Days::shortDaysSince(days({18, 18, 12, 12}, 9)).isValid());
        QVERIFY(!Days::shortDaysSince({}).isValid());
        // A day missing at the change: no guess.
        QList<Days::Day> gap = days({18, 18, 18, 12, 12});
        gap.removeAt(2);
        QVERIFY(!Days::shortDaysSince(gap).isValid());
    }

    // The day that is still going on says nothing, whatever the time: once it
    // counted from 20 hours of readings on, and with just 8 of them lit the
    // suggestion was gone until the next reading, at 20:00.
    void theChangeToShortDaysShowsAtEveryReading() {
        const QString since = QDate::currentDate().addDays(-6).toString(Qt::ISODate);
        QStringList gone;
        for (int minute = 18 * 60; minute < 1440; minute += 5) {   // yesterday, the last reading then
            QTemporaryDir dir;
            const qint64 now = startOfDay(1) + minute * 60000LL;
            writeHistory(dir.path(), startOfDay(9), now + 1, startOfDay(6));
            History history(dir.path(), {-2, Vpd::Flower});
            if (Climate::shortDaysSince(&history, double(now + 60000)) != since)
                gone << QTime(minute / 60, minute % 60).toString("HH:mm");
        }
        QCOMPARE(gone.join(' '), QString());
    }

    // The plan by weeks, 0.9.0.
    void theSuggestedPlanStaysInTheBands() {
        QTemporaryDir dir;
        LightCalc light(dir.path() + "/l.json");
        const auto check = [&light] {
            const GrowPlan::Curve c = GrowPlan::suggestion("level", light);
            QCOMPARE(c.growth.first().day, 0);
            QCOMPARE(c.bloom.first().day, 0);
            QVERIFY(light.ppfdAtLevel(int(c.growth.first().value)) <= Light::targetHigh(Light::Seedling));
            for (int i = 1; i < c.growth.size(); ++i) {
                QCOMPARE(c.growth[i].value, c.growth[i - 1].value + 1);
                const double ppfd = light.ppfdAtLevel(int(c.growth[i].value));
                QVERIFY(ppfd >= Light::targetLow(Light::Vegetative) && ppfd <= Light::targetHigh(Light::Vegetative));
            }
            QVERIFY(light.ppfdAtLevel(int(c.bloom.first().value)) >= Light::targetLow(Light::Flowering));
            for (int i = 1; i < c.bloom.size(); ++i) {
                // Not faster than 50 µmol/m²/s a day.
                const double more = light.ppfdAtLevel(int(c.bloom[i].value)) - light.ppfdAtLevel(int(c.bloom[i - 1].value));
                QVERIFY(more <= 50.0 * (c.bloom[i].day - c.bloom[i - 1].day));
            }
            QVERIFY(light.ppfdAtLevel(int(c.bloom.last().value)) <= 0.9 * Light::targetHigh(Light::Flowering));
        };
        check();
        // Measured levels: 246, 336, 448, 560, 672, 773 and 885 µmol/m²/s.
        const QList<double> measured{22, 30, 40, 50, 60, 69, 79, 89, 97};
        for (int i = 0; i < measured.size(); ++i)
            light.setMeasuredPercent(i + 1, measured[i]);
        check();
        const GrowPlan::Curve c = GrowPlan::suggestion("level", light);
        QCOMPARE(c.growth, (GrowPlan::Points{{0, 1}, {14, 2}, {21, 3}, {28, 4}}));
        QCOMPARE(c.bloom, (GrowPlan::Points{{0, 5}, {3, 6}, {6, 7}}));
        for (const QString &key : GrowPlan::keys()) {
            const GrowPlan::Curve curve = GrowPlan::suggestion(key, light);
            const GrowPlan::Range r = GrowPlan::range(key);
            for (const GrowPlan::Points &points : {curve.growth, curve.bloom}) {
                QVERIFY2(!points.isEmpty() && points.first().day == 0, qPrintable(key));
                for (const GrowPlan::Point &p : points)
                    QVERIFY2(p.value >= r.low && p.value <= r.high, qPrintable(key));
            }
        }
        QCOMPARE(GrowPlan::valueAt({{0, 18}, {5, 12}}, 4), 18.0);
        QCOMPARE(GrowPlan::valueAt({{0, 18}, {5, 12}}, 5), 12.0);
    }

    void floweringCountsFromTheClick() {
        QTemporaryDir dir;
        const QDate now = QDate::currentDate();
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        linkStages(climate, light);
        climate.setStage(Vpd::Veg);
        climate.setGrowStart(now.addDays(-40).toString(Qt::ISODate));
        Plan plan(&climate, &light, dir.path() + "/p.json", now);
        // No window entered: six weeks of growth are assumed, then ten days.
        QVERIFY(!plan.flipFromSet() && !plan.flipped());
        QCOMPARE(plan.flipDays(), 10);
        QCOMPARE(plan.flipFrom(), now.addDays(2).toString(Qt::ISODate));
        QCOMPARE(plan.flipTo(), now.addDays(11).toString(Qt::ISODate));
        plan.setFlipFrom(plan.flipFrom());   // the field was only visited
        QVERIFY(!plan.flipFromSet());
        QCOMPARE(plan.todayAt(), 40);
        QCOMPARE(plan.bloomAt(), 42);
        QCOMPARE(plan.days(), 42 + GrowPlan::BloomDays);
        plan.setFlipFrom(now.addDays(-3).toString(Qt::ISODate));
        // Inside the window the change is still ahead: today at the earliest.
        QCOMPARE(plan.windowAt(), 37);
        QCOMPARE(plan.bloomAt(), 40);
        plan.setFlipFrom(now.addDays(-30).toString(Qt::ISODate));   // window over, still growing
        QCOMPARE(plan.bloomAt(), 40);
        QCOMPARE(plan.valueAt("hours", 39), 18.0);
        QCOMPARE(plan.valueAt("hours", 40), 12.0);

        QSignalSpy changed(&plan, &Plan::changed);
        plan.flipNow();
        QVERIFY(plan.flipped() && plan.canUnflip() && changed.count() > 0);
        QCOMPARE(climate.bloomStart(), now.toString(Qt::ISODate));
        QCOMPARE(climate.bloomDay(), 1);
        QCOMPARE(climate.stage(), int(Vpd::Flower));
        QCOMPARE(light.stage(), int(Light::Flowering));
        QCOMPARE(plan.dayInfo(40).value("bloom").toBool(), true);
        QCOMPARE(plan.dayInfo(40).value("week").toInt(), 1);
        QCOMPARE(plan.dayInfo(47).value("week").toInt(), 2);
        QCOMPARE(plan.dayInfo(39).value("week").toInt(), 6);
        QCOMPARE(plan.dayInfo(47).value("date").toString(), now.addDays(7).toString(Qt::ISODate));
        plan.unflip();
        QCOMPARE(climate.bloomStart(), QString());
        QCOMPARE(climate.stage(), int(Vpd::Veg));

        // An earlier start is not touched by the button, and cannot be taken back.
        climate.setBloomStart(now.addDays(-4).toString(Qt::ISODate));
        QCOMPARE(plan.bloomAt(), 36);
        plan.flipNow();
        plan.unflip();
        QCOMPARE(climate.bloomStart(), now.addDays(-4).toString(Qt::ISODate));
        climate.addStrain("One", 0, 63);
        climate.addStrain("Two", 49, 55);
        QCOMPARE(plan.days(), 36 + 63 + Climate::LateDays + 1);   // the last late day is still drawn
        // Without a grow start the plan still has one.
        climate.setGrowStart("");
        QVERIFY(!plan.growKnown());
        QCOMPARE(plan.bloomAt(), GrowPlan::GrowthDays);
        climate.setBloomStart("");
        QVERIFY(plan.bloomAt() > 0 && plan.todayAt() >= 0);
    }

    void pointsMoveBetweenTheirNeighbours() {
        QTemporaryDir dir;
        const QDate now = QDate::currentDate();
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        climate.setGrowStart(now.addDays(-40).toString(Qt::ISODate));
        climate.setBloomStart(now.toString(Qt::ISODate));
        const QString file = dir.path() + "/p.json";
        {
            Plan plan(&climate, &light, file, now);
            QVERIFY(plan.isSuggestion("hours") && !plan.canUndo());
            QVariantMap at = plan.addPoint("hours", 50, 11.3);
            QCOMPARE(at.value("section").toInt(), int(GrowPlan::Bloom));
            QCOMPARE(at.value("index").toInt(), 1);
            QCOMPARE(plan.curve("hours").bloom, (GrowPlan::Points{{0, 12}, {10, 11.5}}));   // half hours
            QVERIFY(!plan.isSuggestion("hours") && plan.canUndo());
            plan.addPoint("hours", 60, 11);
            plan.remember("hours");
            plan.movePoint("hours", GrowPlan::Bloom, 1, 200, 99);   // not past the next one, nor off the scale
            QCOMPARE(plan.curve("hours").bloom[1], (GrowPlan::Point{19, 24}));
            plan.movePoint("hours", GrowPlan::Bloom, 1, 0, -5);
            QCOMPARE(plan.curve("hours").bloom[1], (GrowPlan::Point{1, 0}));
            plan.movePoint("hours", GrowPlan::Bloom, 0, 55, 13);    // the first one keeps its day
            QCOMPARE(plan.curve("hours").bloom[0], (GrowPlan::Point{0, 13}));
            plan.undo();   // the whole drag at once
            QCOMPARE(plan.curve("hours").bloom, (GrowPlan::Points{{0, 12}, {10, 11.5}, {20, 11}}));
            plan.removePoint("hours", GrowPlan::Bloom, 0);          // stays
            QCOMPARE(plan.curve("hours").bloom.size(), 3);
            plan.removePoint("hours", GrowPlan::Bloom, 2);
            QCOMPARE(plan.curve("hours").bloom.size(), 2);
            // A point of growth cannot get into flowering.
            at = plan.addPoint("level", 35, 4);
            QCOMPARE(at.value("section").toInt(), int(GrowPlan::Growth));
            plan.movePoint("level", GrowPlan::Growth, at.value("index").toInt(), 80, 4.4);
            QCOMPARE(plan.curve("level").growth.last(), (GrowPlan::Point{39, 4}));
            // On a day that has a point already, that one takes the value.
            const int before = plan.curve("level").growth.size();
            plan.addPoint("level", 39, 6);
            QCOMPARE(plan.curve("level").growth.size(), before);
            QCOMPARE(plan.curve("level").growth.last().value, 6.0);
            plan.addPoint("vpdOff", 45, 1.31);
            QCOMPARE(plan.curve("vpdOff").bloom.last().value, 1.3);
            plan.setFlipDays(12);
            plan.setVpdWhenOn(true);
            // What is not there does nothing.
            plan.movePoint("hours", GrowPlan::Bloom, 9, 50, 1);
            plan.movePoint("nonsense", 0, 0, 0, 0);
            QVERIFY(plan.addPoint("nonsense", 0, 0).isEmpty() && plan.points("nonsense").isEmpty());
        }
        Plan plan(&climate, &light, file, now);
        QCOMPARE(plan.curve("hours").bloom, (GrowPlan::Points{{0, 12}, {10, 11.5}}));
        QCOMPARE(plan.curve("level").growth.last(), (GrowPlan::Point{39, 6}));
        QCOMPARE(plan.flipDays(), 12);
        QVERIFY(plan.vpdWhenOn() && plan.vpdWhenOff());
        QCOMPARE(plan.shownKeys(), (QStringList{"level", "hours", "vpdOn", "vpdOff"}));
        plan.setVpdWhenOn(false);
        plan.setVpdWhenOff(false);
        QCOMPARE(plan.shownKeys(), (QStringList{"level", "hours", "temperatureOn", "temperatureOff", "humidityOn", "humidityOff"}));
        // Back to the suggestion, also in the file; and undone again.
        plan.reset("hours");
        QVERIFY(plan.isSuggestion("hours") && plan.save());
        QVERIFY(Plan(&climate, &light, file, now).isSuggestion("hours"));
        plan.undo();
        QCOMPARE(plan.curve("hours").bloom.size(), 2);
        // Points of growth after the change to 12 hours are kept, but not shown.
        climate.setBloomStart(now.addDays(-10).toString(Qt::ISODate));
        for (const QVariant &p : plan.points("level"))
            QVERIFY(p.toMap().value("section").toInt() == GrowPlan::Bloom || p.toMap().value("x").toInt() < 30);
        QCOMPARE(plan.curve("level").growth.last().day, 39);
    }

    void aDamagedPlanFileStillGivesAPlan() {
        QTemporaryDir dir;
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        QFile file(dir.path() + "/p.json");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"flipDays":-4,"flipFrom":"soon","level":{"growth":[[9,3],[2,50],["x",1],[9,4],[-1,2],[1e9,2],[3]],"bloom":[[4,7]]},
                       "hours":{"growth":[[0,18]]},"vpdOff":7,"other":"kept"})");
        file.close();
        Plan plan(&climate, &light, file.fileName(), QDate(2026, 3, 1));
        QCOMPARE(plan.flipDays(), 1);
        QVERIFY(!plan.flipFromSet());
        QCOMPARE(plan.curve("level").growth, (GrowPlan::Points{{0, 10}, {9, 4}}));
        QCOMPARE(plan.curve("level").bloom, (GrowPlan::Points{{0, 7}}));
        QVERIFY(plan.isSuggestion("hours") && plan.isSuggestion("vpdOff"));
        plan.setFlipDays(8);
        QVERIFY(plan.save());
        QVERIFY(contents(file.fileName()).contains("\"other\""));
    }

    void theNextChangesHaveADay() {
        QTemporaryDir dir;
        const QDate now = QDate::currentDate();
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        climate.setGrowStart(now.addDays(-20).toString(Qt::ISODate));
        Plan plan(&climate, &light, dir.path() + "/p.json", now);
        // Growing: only what does not wait for the change to 12 hours.
        QVariantList next = plan.nextChanges(10);
        QVERIFY(!next.isEmpty());
        QCOMPARE(next[0].toMap().value("key").toString(), QString("level"));
        QCOMPARE(next[0].toMap().value("date").toString(), now.addDays(1).toString(Qt::ISODate));
        for (const QVariant &c : next)
            QVERIFY(c.toMap().value("key").toString() != "hours");
        climate.setBloomStart(now.toString(Qt::ISODate));
        next = plan.nextChanges(1);
        QCOMPARE(next.size(), 1);
        QCOMPARE(next[0].toMap().value("date").toString(), now.addDays(3).toString(Qt::ISODate));
        QCOMPARE(next[0].toMap().value("to").toDouble(), next[0].toMap().value("from").toDouble() + 1);
    }

    // Unlike nextChanges, over both stages and also in the past.
    void theCalendarKnowsEveryChange() {
        QTemporaryDir dir;
        const QDate now(2026, 3, 17);
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        climate.setGrowStart("2026-02-01");
        climate.setBloomStart("2026-03-13");
        Plan plan(&climate, &light, dir.path() + "/p.json", now);
        const int bloom = plan.bloomAt();
        QCOMPARE(bloom, 40);
        const QVariantList all = plan.changes(-20, 500);
        QMap<QString, int> onBloom;
        int before = 0;
        for (const QVariant &entry : all) {
            const QVariantMap c = entry.toMap();
            const int x = c.value("x").toInt();
            const QString key = c.value("key").toString();
            QVERIFY(x >= std::max(before, 1) && x < plan.days());
            QCOMPARE(c.value("to").toDouble(), plan.valueAt(key, x));
            QCOMPARE(c.value("from").toDouble(), plan.valueAt(key, x - 1));
            QVERIFY(c.value("to") != c.value("from"));
            if (x == bloom)
                ++onBloom[key];
            before = x;
        }
        QCOMPARE(onBloom.value("hours"), 1);
        // Late flowering: the fan runs fast from 24 instead of 26 °C.
        const QVariantList late = plan.changes(bloom + 42, bloom + 42);
        QCOMPARE(late.size(), 1);
        QCOMPARE(late[0].toMap().value("key").toString(), QString("temperatureOn"));
        QCOMPARE(late[0].toMap().value("to").toDouble(), 24.0);
        QVERIFY(plan.changes(bloom + 1, bloom).isEmpty());
    }

    void theCalendarKnowsWhatWasMeasured() {
        QTemporaryDir dir;
        // Until three o'clock in the afternoon today, short days for five days.
        const qint64 noon = startOfDay(0) + 15 * 3600 * 1000LL;
        writeHistory(dir.path(), startOfDay(12) + 10 * 3600 * 1000LL, noon, startOfDay(5));
        History history(dir.path(), {-2, Vpd::Veg});
        const QDate today = QDate::currentDate();
        const auto iso = [&](int daysAgo) { return today.addDays(-daysAgo).toString(Qt::ISODate); };
        const QVariantMap days = history.calendar(iso(20), iso(-10), double(noon));
        QCOMPARE(days.size(), 13);
        QCOMPARE(days.firstKey(), iso(12));
        QCOMPARE(days.lastKey(), iso(0));
        const QVariantMap longDay = days.value(iso(7)).toMap(), shortDay = days.value(iso(3)).toMap();
        QVERIFY(longDay.value("whole").toBool() && !days.value(iso(12)).toMap().value("whole").toBool());
        QVERIFY(!days.value(iso(0)).toMap().value("whole").toBool());   // not over yet
        QVERIFY(std::abs(longDay.value("lit").toDouble() - shortDay.value("lit").toDouble() - 6) < 0.3);
        QCOMPARE(longDay.value("level").toInt(), 4);
        const auto span = [](const QVariantMap &day, const char *lamps, const char *key) {
            return day.value(QLatin1String(lamps)).toMap().value(QLatin1String(key)).toList();
        };
        for (const char *key : {"temperature", "humidity", "vpd"}) {
            const QVariantList all = span(longDay, "all", key), on = span(longDay, "on", key), off = span(longDay, "off", key);
            QCOMPARE(all.size(), 3);
            QCOMPARE(all[0].toDouble(), std::min(on[0].toDouble(), off[0].toDouble()));
            QCOMPARE(all[2].toDouble(), std::max(on[2].toDouble(), off[2].toDouble()));
            QVERIFY(all[0].toDouble() <= all[1].toDouble() && all[1].toDouble() <= all[2].toDouble());
        }
        // Only the days asked for, and nothing for nonsense.
        QCOMPARE(history.calendar(iso(4), iso(3), double(noon)).keys(), (QStringList{iso(4), iso(3)}));
        QVERIFY(history.calendar(iso(-1), iso(-5), double(noon)).isEmpty());
        QVERIFY(history.calendar("", "x", double(noon)).isEmpty());
        // Without a lamp port the hours are not known, rather than none.
        QCOMPARE(Days::litHours({}), -1.0);
    }

    // The readings of single days for the timeline.
    void theReadingsOfADayKeepTheirPlace() {
        QTemporaryDir dir;
        const QDate day = QDate::currentDate().addDays(-3);
        const qint64 begin = Days::startOf(day);
        {
            // From the evening before to the evening after, with a hole from 9 to 13 o'clock.
            QFile file(dir.path() + "/history.jsonl");
            QVERIFY(file.open(QIODevice::WriteOnly));
            for (qint64 t = begin - 6 * Hour; t < begin + Day + 6 * Hour; t += Step)
                if (t < begin + 9 * Hour || t >= begin + 13 * Hour)
                    file.write(lineOf(tentAt(t)));
        }
        History history(dir.path(), {-2, Vpd::Veg});
        const QString iso = day.toString(Qt::ISODate);
        const QVariantList warm = history.readings("temperature", iso, iso);
        QCOMPARE(warm.size(), 20 * 12);
        int holes = 0;
        for (const QVariant &p : warm) {
            const double at = p.toList()[0].toDouble();
            QVERIFY(at >= 0 && at < 1);
            QCOMPARE(p.toList()[1].toDouble(), at * 24 >= 6 ? 25.0 : 19.0);
            if (p.toList()[2].toBool()) {
                ++holes;
                QVERIFY(std::abs(at * 24 - 13) < 0.1);
            }
        }
        QCOMPARE(holes, 1);
        // The lamps: only where the level changes and beside the hole.
        const QVariantList lamps = history.readings("light", iso, iso);
        QCOMPARE(lamps.size(), 5);
        const QList<QPair<double, double>> steps{{0, 0}, {6, 4}, {9, 4}, {13, 4}, {24, 4}};
        for (int i = 0; i < 5; ++i) {
            QVERIFY(std::abs(lamps[i].toList()[0].toDouble() * 24 - steps[i].first) < 0.1);
            QCOMPARE(lamps[i].toList()[1].toDouble(), steps[i].second);
            QCOMPARE(lamps[i].toList()[2].toBool(), i == 3);
        }
        // Three days count on from the first; the leaf offset is that of the day lines.
        const QVariantList three = history.readings("vpd", day.addDays(-1).toString(Qt::ISODate), day.addDays(1).toString(Qt::ISODate));
        QVERIFY(three.first().toList()[0].toDouble() >= 0.7 && three.last().toList()[0].toDouble() > 2.2);
        QVERIFY(three.size() <= 402);
        QCOMPARE(three.first().toList()[1].toDouble(), Vpd::leafVpd(25, 60, -2));
        QVERIFY(history.readings("temperature", iso, day.addDays(-1).toString(Qt::ISODate)).isEmpty());
        QVERIFY(history.readings("temperature", "x", "").isEmpty());
        QCOMPARE(Days::mainLevel({}), 0);
    }

    // Defoliating and top-dressing around the change to 12 hours.
    void careIsPlannedAroundTheChange() {
        QTemporaryDir dir;
        const QDate now = QDate::currentDate();
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        climate.setGrowStart(now.addDays(-30).toString(Qt::ISODate));
        const auto of = [](const Plan &plan, const QString &key) {
            for (const QVariant &c : plan.care())
                if (c.toMap().value("key") == key)
                    return c.toMap();
            return QVariantMap();
        };
        const QString file = dir.path() + "/p.json";
        {
            Plan plan(&climate, &light, file, now);
            plan.setFlipFrom(now.addDays(9).toString(Qt::ISODate));
            QCOMPARE(plan.care().size(), 3);
            QCOMPARE(of(plan, "stripBefore").value("date").toString(), now.addDays(2).toString(Qt::ISODate));
            QCOMPARE(of(plan, "topdress").value("x").toInt(), 32);
            QCOMPARE(of(plan, "stripBloom").value("x").toInt(), 39 + 20);   // the 21st day
            // A window that has begun does not drag the days before it along.
            plan.setFlipFrom(now.addDays(-3).toString(Qt::ISODate));
            QCOMPARE(of(plan, "topdress").value("x").toInt(), 20);
            QCOMPARE(of(plan, "stripBloom").value("x").toInt(), 30 + 20);
            // Moved, within what makes sense, and undone.
            plan.remember("topdress");
            plan.moveCare("topdress", 13);
            QCOMPARE(of(plan, "topdress").value("day").toInt(), -14);
            plan.moveCare("topdress", 60);
            QCOMPARE(of(plan, "topdress").value("day").toInt(), 0);
            plan.undo();
            QCOMPARE(of(plan, "topdress").value("day").toInt(), -7);
            plan.moveCare("stripBloom", 0);
            QCOMPARE(of(plan, "stripBloom").value("day").toInt(), 0);
            plan.moveCare("stripBloom", 48);
            plan.moveCare("nonsense", 48);
            plan.setCareDone("topdress", true);
            QCOMPARE(of(plan, "topdress").value("done").toString(), now.toString(Qt::ISODate));
        }
        Plan plan(&climate, &light, file, now);
        QCOMPARE(of(plan, "stripBloom").value("day").toInt(), 18);
        QCOMPARE(of(plan, "topdress").value("done").toString(), now.toString(Qt::ISODate));
        QVERIFY(of(plan, "stripBefore").value("done").toString().isEmpty());
        // They count from the real change once it is there.
        climate.setBloomStart(now.addDays(-1).toString(Qt::ISODate));
        QCOMPARE(of(plan, "stripBefore").value("x").toInt(), 29 - 7);
        // What was done in an earlier grow is not done in this one.
        climate.setBloomStart("");
        climate.setGrowStart(now.toString(Qt::ISODate));
        QVERIFY(!of(plan, "topdress").value("done").toString().isEmpty());   // done today
        Climate next(dir.path() + "/next.json");
        next.setGrowStart(now.toString(Qt::ISODate));
        QFile old(dir.path() + "/old.json");
        QVERIFY(old.open(QIODevice::WriteOnly));
        old.write(R"({"careDone":{"topdress":"2020-01-02","stripBloom":"soon"},"careDay":{"stripBloom":9999,"topdress":"x"}})");
        old.close();
        Plan fresh(&next, &light, old.fileName(), now);
        QVERIFY(of(fresh, "topdress").value("done").toString().isEmpty());
        QCOMPARE(of(fresh, "topdress").value("day").toInt(), -7);
        QCOMPARE(of(fresh, "stripBloom").value("day").toInt(), 60);
    }

    void careIsRemindedOf() {
        QTemporaryDir dir;
        const QDate due = QDate::currentDate();
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        climate.setGrowStart(due.addDays(-35).toString(Qt::ISODate));
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Notices got;
        alerts.setSender(got.sender());
        // The change is planned a week after `due`.
        const auto on = [&](int days, int hour, const std::function<void(Plan &)> &change = {}) {
            const QDate day = due.addDays(days);
            Plan plan(&climate, &light, dir.path() + "/p.json", day);
            plan.setFlipFrom(due.addDays(7).toString(Qt::ISODate));
            if (change)
                change(plan);
            const QDateTime at(day, QTime(hour, 0));
            alerts.remind(plan.reminders(at.time()), at.toMSecsSinceEpoch());
        };
        on(-3, 12);
        on(-2, 8);   // not in the night
        QVERIFY(got.titles.isEmpty());
        on(-2, 9);
        QCOMPARE(got.titles.size(), 2);   // both, two days ahead
        on(-2, 15);
        on(-1, 12);
        QCOMPARE(got.titles.size(), 2);
        got.works = false;
        on(0, 9);
        got.works = true;
        QCOMPARE(got.titles.size(), 2);
        on(0, 10, [](Plan &plan) { plan.setCareDone("topdress", true); });
        QCOMPARE(got.titles.size(), 3);   // what is done is not reminded of
        QVERIFY(got.keys.last().contains("stripBefore"));
        {
            Alerts again(dir.path() + "/a.json", dir.path() + "/sent.json");   // after a restart
            again.setSender(got.sender());
            Plan plan(&climate, &light, dir.path() + "/p.json", due);
            again.remind(plan.reminders(QTime(12, 0)), QDateTime(due, QTime(12, 0)).toMSecsSinceEpoch());
            QCOMPARE(got.titles.size(), 3);
        }
        // The notices about the air stay as they are.
        qint64 now = QDateTime(due, QTime(13, 0)).toMSecsSinceEpoch();
        for (int i = 0; i < 3; ++i)
            alerts.check(reading(31), now += Step);
        QCOMPARE(got.titles.size(), 4);
        on(0, 14);
        for (int i = 0; i < 3; ++i)
            alerts.check(reading(31), now += Step);
        QCOMPARE(got.titles.size(), 4);
        // The computer was off on the day: caught up on, but not for long.
        got.titles.clear();
        const auto bloomed = [&](int day, const char *sent) {
            Alerts own(dir.path() + "/a.json", dir.path() + sent);
            own.setSender(got.sender());
            Plan plan(&climate, &light, dir.path() + "/q.json", due.addDays(day));
            own.remind(plan.reminders(QTime(12, 0)), 1);
        };
        climate.setBloomStart(due.toString(Qt::ISODate));
        bloomed(20 + 4, "/s1.json");
        QVERIFY(got.titles.isEmpty());
        bloomed(20 + 3, "/s1.json");
        QCOMPARE(got.titles.size(), 1);
        // In flowering nothing reminds of what belongs before it.
        got.titles.clear();
        bloomed(0, "/s2.json");
        QVERIFY(got.titles.isEmpty());
        // While growing, day 21 has no date yet.
        climate.setBloomStart("");
        QFile::remove(dir.path() + "/q.json");
        Plan open(&climate, &light, dir.path() + "/q.json", due.addDays(60));
        QVERIFY(open.reminders(QTime(12, 0)).isEmpty());
    }

    void theGrowStartIsReadAsTyped() {
        const QString first = QDate(2026, 3, 1).toString(Qt::ISODate);
        QCOMPARE(Climate::dateFrom("1.3.2026"), first);
        QCOMPARE(Climate::dateFrom(" 2026-03-01 "), first);
        QCOMPARE(Climate::dateFrom("31.2.2026"), QString());
        QCOMPARE(Climate::dateFrom("soon"), QString());
        const QString tomorrow = QDate::currentDate().addDays(1).toString(Qt::ISODate);
        QCOMPARE(Climate::dateFrom(tomorrow), QString());
        QCOMPARE(Climate::dateFrom(tomorrow, true), tomorrow);
        QTemporaryDir dir;
        {
            Climate climate(dir.path() + "/v.json");
            QCOMPARE(climate.growDay(), 0);
            climate.setGrowStart("2026-03-01");
            QCOMPARE(climate.growDay(double(Days::startOf(QDate(2026, 3, 1)))), 1);
            QCOMPARE(climate.growDay(double(Days::startOf(QDate(2026, 4, 18)))), 49);
        }
        Climate climate(dir.path() + "/v.json");
        QCOMPARE(climate.growStart(), first);
        climate.setGrowStart("");
        QCOMPARE(climate.growStartMs(), 0.0);
    }

    // D5
    void theTablesHoldTheReadings() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        writeHistory(dir.path(), startOfDay(2), now);
        History h(dir.path());
        Climate climate(dir.path() + "/v.json");
        climate.setGrowStart(QDate::currentDate().addDays(-2).toString(Qt::ISODate));
        LightCalc light(dir.path() + "/l.json");
        Exporter exporter(&h, &climate, &light);
        const QStringList dots = exporter.readings('.').split("\r\n", Qt::SkipEmptyParts);
        QCOMPARE(dots.size(), h.count() + 1);
        QVERIFY(dots[0].startsWith("time,temperature_C,") && dots[0].endsWith(",soil_1_pct,port_1_level,port_2_level,port_3_level"));
        const QStringList cells = dots[1].split(',');
        QCOMPARE(cells.size(), dots[0].split(',').size());
        QCOMPARE(cells[1], QString("19.00"));
        QCOMPARE(cells[5], QString());   // no room sensor: an empty cell
        const QStringList commas = exporter.daily(',').split("\r\n", Qt::SkipEmptyParts);
        QVERIFY(commas.size() == 4 || commas.size() == 3);
        const QStringList day = commas[1].split(';');
        QCOMPARE(day.size(), commas[0].split(';').size());
        QCOMPARE(day[0], QDate::currentDate().addDays(-2).toString(Qt::ISODate));
        QCOMPARE(day[1], QString("1"));
        QCOMPARE(day[3], QString("19,0"));

        const QString out = dir.path() + "/out";
        const QVariantMap first = exporter.save(out);
        QVERIFY2(first.value("ok").toBool(), qPrintable(first.value("error").toString()));
        const QByteArray before = contents(out + '/' + first.value("files").toStringList()[0]);
        QVERIFY(before.size() > 1000);
        const QVariantMap second = exporter.save(out);   // never over the first
        QVERIFY(second.value("ok").toBool());
        QCOMPARE(QDir(out).entryList(QDir::Files).size(), 4);
        const QVariantMap failed = exporter.save(h.path() + "/no");
        QVERIFY(!failed.value("ok").toBool() && !failed.value("error").toString().isEmpty());
    }

    // The window with all of it: no QML warning, and the controls work.
    void theWindowShowsTheNewParts() {
        QQuickStyle::setStyle("Material");
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        // With CALMAG_TEST_HISTORY and CALMAG_TEST_SHOTS set: pictures of real readings.
        if (const QString real = qEnvironmentVariable("CALMAG_TEST_HISTORY"); !real.isEmpty())
            QVERIFY(QFile::copy(real, dir.path() + "/history.jsonl"));
        else
            writeHistory(dir.path(), startOfDay(32), now, startOfDay(6));
        QVERIFY(QDir(dir.path()).mkpath("lang"));
        const QByteArray language = qgetenv("CALMAG_TEST_LANGUAGE");
        QFile languageFile(dir.path() + "/lang/language");
        QVERIFY(languageFile.open(QIODevice::WriteOnly));
        languageFile.write(language.isEmpty() ? "en" : language);
        languageFile.close();
        FakeServer gateway;
        QByteArray moisture = "41";
        gateway.handler = [&moisture](const FakeServer::Request &) -> QByteArray {
            return QByteArray(R"({"ch_soil":[{"channel":"1","name":"Left","battery":"5","humidity":"41%"}]})").replace("41", moisture);
        };
        Translator translator(languageFile.fileName(), ":/i18n");
        QVERIFY(QCoreApplication::installTranslator(&translator));
        const auto back = qScopeGuard([&] {
            QCoreApplication::removeTranslator(&translator);
            QLocale::setDefault(QLocale(QLocale::English));
        });
        Theme theme(dir.path() + "/theme");
        Mixer mixer(dir.path() + "/s.json");
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        linkStages(climate, light);
        MemoryStore store;
        AcInfinity ac(&store, "http://127.0.0.1:1");
        Ecowitt eco(dir.path() + "/e.json");
        eco.setHost(gateway.host());
        History history(dir.path(), {-2, Vpd::Flower});
        Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
        Exporter exporter(&history, &climate, &light);
        QQmlApplicationEngine engine;
        QStringList problems;
        connect(&engine, &QQmlApplicationEngine::warnings, this, [&problems](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        QQmlContext *ctx = engine.rootContext();
        const QList<QPair<const char *, QObject *>> objects{
            {"translator", &translator}, {"theme", &theme}, {"mixer", &mixer}, {"climate", &climate}, {"light", &light},
            {"acinfinity", &ac}, {"ecowitt", &eco}, {"history", &history}, {"alerts", &alerts},
            {"exporter", &exporter}};
        for (const auto &[name, object] : objects)
            ctx->setContextProperty(QLatin1String(name), object);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(problems.join('\n')));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->setHeight(3200);   // everything of a page at once
        const auto shoot = [&](const char *name) {
            const QString folder = qEnvironmentVariable("CALMAG_TEST_SHOTS");
            QTest::qWait(150);
            if (!folder.isEmpty())
                window->grabWindow().save(folder + '/' + QLatin1String(name) + ".png");
        };
        const auto item = [&](const char *name) { return itemNamed(window->contentItem(), QLatin1String(name)); };
        const auto click = [&](QQuickItem *where, double x) {
            QTest::mouseClick(window, Qt::LeftButton, {}, where->mapToScene({where->width() * x, where->height() / 2}).toPoint());
        };
        // The stage set on the VPD page is the light page's too.
        QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, 1));
        QTRY_VERIFY(item("vpdStage") && item("vpdStage")->isVisible() && item("vpdStage")->width() > 0);
        QTest::qWait(50);
        click(item("vpdStage"), 0.9);
        QTRY_COMPARE(light.stage(), int(Light::Flowering));
        QCOMPARE(climate.stage(), int(Vpd::Flower));
        QVERIFY(item("vpdTrail"));
        shoot("vpd");
        const auto page = [&](int index) {
            QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, index));
            QTest::qWait(50);
        };
        page(3);
        QTRY_VERIFY(item("historySpan")->isVisible() && item("historySpan")->width() > 0);
        QVERIFY(!item("dayNight")->isVisible());   // folded away in a narrow window
        click(item("dayNightFoldHeader"), 0.5);
        QTRY_VERIFY(item("dayNight")->isVisible());
        shoot("tent-day");
        page(5);
        QTRY_VERIFY(item("tentStage")->isVisible() && item("tentStage")->width() > 0);
        QTRY_VERIFY(item("soilBelow") != nullptr);
        climate.setGrowStart(QDate::currentDate().addDays(-32).toString(Qt::ISODate));
        QTRY_VERIFY(item("growDay")->property("text").toString().contains("33"));
        const QDate start = QDate::currentDate().addDays(-32);
        QCOMPARE(item("growStart")->property("text").toString(), start.toString("d.M.yyyy"));
        // Typing another date, and one that is none.
        const auto type = [&](const QString &text) {
            click(item("growStart"), 0.5);
            item("growStart")->setProperty("text", text);
            QTest::keyClick(window, Qt::Key_Return);
        };
        type(start.addDays(1).toString("d.M.yyyy"));
        QTRY_COMPARE(climate.growStart(), start.addDays(1).toString(Qt::ISODate));
        type("nonsense");
        QTRY_COMPARE(item("growStart")->property("text").toString(), start.addDays(1).toString("d.M.yyyy"));
        QCOMPARE(climate.growStart(), start.addDays(1).toString(Qt::ISODate));
        // Flowering: the start, the shortest and longest length in weeks.
        QVERIFY(!item("bloomMin:0"));
        QVERIFY(item("bloomGuess")->isVisible());
        const QString guess = climate.shortDaysSince(&history);
        QVERIFY(!guess.isEmpty());
        if (qEnvironmentVariableIsEmpty("CALMAG_TEST_HISTORY"))
            QCOMPARE(guess, QDate::currentDate().addDays(-6).toString(Qt::ISODate));
        click(item("bloomGuessTake"), 0.5);
        QTRY_COMPARE(climate.bloomStart(), guess);
        QTRY_VERIFY(!item("bloomGuess")->isVisible());
        click(item("strainAdd"), 0.5);
        QTRY_VERIFY(item("bloomMin:0") && item("bloomMin:0")->isVisible() && item("strainName:0")->width() > 0);
        QVERIFY(!item("harvestWindow:0")->isVisible());
        QTest::qWait(50);
        click(item("strainName:0"), 0.5);
        QTRY_VERIFY(item("strainName:0")->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_A, Qt::ShiftModifier);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(climate.strains().value(0).toMap().value("name").toString().toUpper(), QString("A"));
        const auto days = [&](int index, const char *key) { return climate.strains().value(index).toMap().value(QLatin1String(key)).toInt(); };
        climate.setBloomStart(start.addDays(20).toString(Qt::ISODate));
        QTRY_VERIFY(item("bloomDay")->property("text").toString().contains("13"));
        const auto number = [&](const char *name, const QString &text) {
            QQuickItem *field = itemNamed(item(name), QLatin1String("input"));
            QTRY_VERIFY(field->isVisible() && field->width() > 0);
            QTest::qWait(50);   // the page lays itself out once more
            click(field, 0.5);
            QTRY_VERIFY(field->hasActiveFocus());
            QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
            for (const QChar c : text)
                QTest::keyClick(window, c.toLatin1());
            if (text.isEmpty())
                QTest::keyClick(window, Qt::Key_Delete);
            QTest::keyClick(window, Qt::Key_Return);
        };
        number("bloomMin:0", "8");
        QTRY_COMPARE(days(0, "minDays"), 56);
        number("bloomMax:0", "10");
        QTRY_COMPARE(days(0, "maxDays"), 70);
        QTRY_VERIFY(item("harvestWindow:0")->isVisible());
        QVERIFY(item("harvestWindow:0")->property("text").toString().contains(start.addDays(76).toString("d.M.yyyy")));
        QVERIFY(item("harvestWindow:0")->property("text").toString().contains(start.addDays(90).toString("d.M.yyyy")));
        QVERIFY(item("harvestLate:0")->property("text").toString().contains(start.addDays(100).toString("d.M.yyyy")));
        shoot("tent-harvest");
        // The same length shown in days; only the unit changes.
        click(item("bloomUnit"), 0.2);
        QTRY_VERIFY(!climate.bloomInWeeks());
        QCOMPARE(itemNamed(item("bloomMax:0"), "input")->property("text").toString(), QString("70"));
        QCOMPARE(days(0, "maxDays"), 70);
        number("bloomMax:0", "");
        QTRY_COMPARE(days(0, "maxDays"), 0);
        climate.setStrainDays(0, 56, 70);
        climate.addStrain("B", 49, 55);
        QTRY_VERIFY(item("strainRemove:1") && item("strainRemove:1")->isVisible());
        shoot("tent-strains");
        page(3);
        click(item("historySpan"), 0.95);
        QTRY_VERIFY(item("historyChart")->property("daily").toBool());
        QVERIFY(!item("historyChart")->property("empty").toBool());
        QVERIFY(item("dayNight")->isVisible());
        shoot("tent-grow");
        page(5);
        click(item("tentStage"), 0.6);
        QTRY_COMPARE(climate.stage(), int(Vpd::Veg));
        click(item("alertsSwitch"), 0.5);
        QTRY_VERIFY(!alerts.enabled());
        // A new reading in the middle of typing does not cut it off.
        click(item("soilBelow"), 0.85);
        QTRY_VERIFY(window->activeFocusItem() && window->activeFocusItem()->property("text").isValid());
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_3);
        QTRY_COMPARE(alerts.soilBelow().value("1").toDouble(), 3.0);
        QPointer<QQuickItem> field = window->activeFocusItem();
        moisture = "42";
        eco.refresh();
        QTRY_COMPARE(eco.channels().first().toMap().value("moisture").toDouble(), 42.0);
        QTest::qWait(30);
        QVERIFY(field && window->activeFocusItem() == field);
        QTest::keyClick(window, Qt::Key_5);
        QTRY_COMPARE(alerts.soilBelow().value("1").toDouble(), 35.0);
        QTest::keyClick(window, Qt::Key_Return);
        // A limit whose sensor is gone can still be taken away.
        page(3);
        QTRY_VERIFY(item("soilCard")->isVisible());
        eco.setHost("");
        QTRY_VERIFY(eco.channels().isEmpty());
        QTRY_VERIFY(item("soilCard")->isVisible() && item("soilBelow"));
        shoot("tent-soil-gone");
        alerts.setSoilBelow(1, 0);
        QTRY_VERIFY(!item("soilCard")->isVisible());
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    // The plan page: points are dragged, set and taken away with the mouse
    // and the keyboard, and the button begins flowering.
    // Step 3: the page begins, shows and ends the setting of the controller.
    void thePlanPageSetsTheController() {
        QTemporaryDir dir;
        FakeCloud::Cloud cloud;
        cloud.furnish();
        QFile language(dir.path() + "/language");
        QVERIFY(language.open(QIODevice::WriteOnly));
        language.write(qgetenv("CALMAG_TEST_LANGUAGE"));
        language.close();
        Translator translator(language.fileName(), ":/i18n");
        qApp->installTranslator(&translator);
        const auto back = qScopeGuard([&] { qApp->removeTranslator(&translator); });
        Theme theme(dir.path());
        Mixer mixer(dir.path() + "/s.json");
        Climate climate(dir.path() + "/v.json");
        climate.setGrowStart(QDate::currentDate().addDays(-50).toString(Qt::ISODate));
        climate.setBloomStart(QDate::currentDate().addDays(-4).toString(Qt::ISODate));
        climate.setStage(Vpd::Flower);
        LightCalc light(dir.path() + "/l.json");
        Plan plan(&climate, &light, dir.path() + "/p.json");
        MemoryStore store;
        store.write("acinfinity-token", "tok");
        AcInfinity ac(&store, cloud.server.url());
        ac.setPollInterval(0);
        Driver driver(&ac, &plan, dir.path() + "/d.json", dir.path() + "/backup");
        driver.setDelays(50, 0, 60);
        Ecowitt eco(dir.path() + "/e.json");
        History history(dir.path(), {-2, Vpd::Flower});
        QQmlApplicationEngine engine;
        QStringList problems;
        connect(&engine, &QQmlApplicationEngine::warnings, this, [&problems](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        const QList<QPair<const char *, QObject *>> objects{
            {"translator", &translator}, {"theme", &theme}, {"mixer", &mixer}, {"climate", &climate}, {"light", &light},
            {"plan", &plan}, {"driver", &driver}, {"acinfinity", &ac}, {"ecowitt", &eco}, {"history", &history}};
        for (const auto &[name, object] : objects)
            engine.rootContext()->setContextProperty(QLatin1String(name), object);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(problems.join('\n')));
        auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(win);
        win->setHeight(3200);
        const auto item = [&](const char *name) { return itemNamed(win->contentItem(), QLatin1String(name)); };
        const auto click = [&](const char *name) {
            QTest::qWait(50);   // the page lays itself out
            QTest::mouseClick(win, Qt::LeftButton, {}, item(name)->mapToScene({item(name)->width() / 2, item(name)->height() / 2}).toPoint());
        };
        const auto shoot = [&](const char *name) {
            const QString folder = qEnvironmentVariable("CALMAG_TEST_SHOTS");
            if (folder.isEmpty())
                return;
            QTest::qWait(150);
            win->grabWindow().save(folder + '/' + QLatin1String(name) + ".png");
        };
        QTest::keyClick(win, Qt::Key_2);
        QTRY_VERIFY(item("driveAsk") && item("driveAsk")->isVisible() && item("driveAsk")->width() > 0);
        QVERIFY(!item("driveBack")->isVisible());
        // Asking shows what will happen; without a connection it cannot begin.
        click("driveAsk");
        QTRY_VERIFY(item("driveStart")->isVisible());
        QVERIFY(!item("driveStart")->isEnabled());
        ac.start();
        QTRY_VERIFY(item("driveStart")->isEnabled());
        QVERIFY(item("driveOff")->property("text").toString().contains("my light"));
        QVERIFY(cloud.writes.isEmpty());
        shoot("drive-ask");
        click("driveStart");
        QTRY_VERIFY(driver.on() && !driver.waiting());
        QVERIFY(cloud.on("Grow Tool light") || cloud.on("Grow Tool Licht"));
        QTRY_VERIFY(item("driveBack")->isVisible() && !item("driveAsk")->isVisible());
        shoot("drive-on");
        // No stray key and no double click ends it (it went off unasked
        // once; Tab and Space did that).
        for (int key : {Qt::Key_Space, Qt::Key_Return, Qt::Key_Tab, Qt::Key_Space, Qt::Key_Return, Qt::Key_Space}) {
            QTest::keyClick(win, Qt::Key(key));
            QTest::qWait(30);
            QVERIFY(driver.on() && !driver.waiting());
        }
        if (item("driveCancel")->isVisible())
            click("driveCancel");
        QTRY_VERIFY(item("driveBack")->isVisible());
        QTest::qWait(50);
        const QPoint at = item("driveBack")->mapToScene({item("driveBack")->width() / 2, item("driveBack")->height() / 2}).toPoint();
        QTest::mouseClick(win, Qt::LeftButton, {}, at);
        QTest::qWait(50);
        QVERIFY(item("driveLeave")->isVisible());
        shoot("drive-leave");
        QTest::mouseClick(win, Qt::LeftButton, {}, at);
        QTest::qWait(100);
        QVERIFY(driver.on() && !driver.waiting());
        if (item("driveCancel")->isVisible())
            click("driveCancel");
        // The time the lamps go on and the fan's speed are typed, beside the curves.
        QTest::qWait(50);
        const auto part = [&](double x) {
            QQuickItem *chips = item("planPart");
            QTest::mouseClick(win, Qt::LeftButton, {}, chips->mapToScene({chips->width() * x, chips->height() / 2}).toPoint());
            QTest::qWait(60);
        };
        part(0.75);
        QTRY_VERIFY(item("lampsOnBloom")->isVisible() && !item("driveBack")->isVisible());
        const auto type = [&](QQuickItem *field, const QString &text) {
            QTest::qWait(50);
            QTest::mouseClick(win, Qt::LeftButton, {}, field->mapToScene({field->width() / 2, field->height() / 2}).toPoint());
            QTRY_VERIFY(field->hasActiveFocus());
            QTest::keyClick(win, Qt::Key_A, Qt::ControlModifier);
            for (const QChar c : text)
                QTest::keyClick(win, c.toLatin1());
            QTest::keyClick(win, Qt::Key_Return);
        };
        type(item("lampsOnBloom"), "19:30");
        QTRY_COMPARE(plan.setting("lampsOnBloom"), 1170);
        type(item("lampsOnBloom"), "25");   // no time
        QCOMPARE(plan.setting("lampsOnBloom"), 1170);
        QCOMPARE(item("lampsOnBloom")->property("text").toString(), QString("19:30"));
        type(itemNamed(item("fanHighOff"), "input"), "7");
        QTRY_COMPARE(plan.setting("fanHighOff"), 7);
        // They go out by themselves.
        const auto begins = [&] {
            for (const QJsonValue &e : std::as_const(cloud.entries))
                if (Drive::isOwn(e.toObject()) && FakeCloud::num(e, "currentMode") == AcInfinityApi::AutomationOn)
                    return FakeCloud::num(e, "beginTime");
            return -1;
        };
        QTRY_COMPARE(begins(), 1170);
        part(0.25);
        click("driveBack");
        QTRY_VERIFY(item("driveLeave")->isVisible());
        QVERIFY(driver.on() && !driver.waiting());
        click("driveLeave");
        QTRY_VERIFY(!driver.on() && !driver.waiting());
        QTRY_VERIFY(item("driveOffSince")->isVisible());
        QVERIFY(cloud.on("my light") && cloud.on("my air"));
        QTRY_VERIFY(item("driveAsk")->isVisible() && !item("driveBack")->isVisible());
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void thePlanIsChangedOnItsCurves() {
        QQuickStyle::setStyle("Material");
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("lang"));
        QFile languageFile(dir.path() + "/lang/language");
        QVERIFY(languageFile.open(QIODevice::WriteOnly));
        const QByteArray language = qgetenv("CALMAG_TEST_LANGUAGE");
        languageFile.write(language.isEmpty() ? "en" : language);
        languageFile.close();
        Translator translator(languageFile.fileName(), ":/i18n");
        QVERIFY(QCoreApplication::installTranslator(&translator));
        const auto back = qScopeGuard([&] {
            QCoreApplication::removeTranslator(&translator);
            QLocale::setDefault(QLocale(QLocale::English));
        });
        const QDate now = QDate::currentDate();
        writeHistory(dir.path(), startOfDay(12), QDateTime::currentMSecsSinceEpoch(), startOfDay(5));
        if (const QString colors = qEnvironmentVariable("CALMAG_TEST_COLORS"); !colors.isEmpty()) {
            QVERIFY(QDir(dir.path()).mkpath("theme/theme"));
            QVERIFY(QFile::copy(colors, dir.path() + "/theme/theme/colors.toml"));
        }
        Theme theme(dir.path() + "/theme");
        Mixer mixer(dir.path() + "/s.json");
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        linkStages(climate, light);
        climate.setStage(Vpd::Veg);
        climate.setGrowStart(now.addDays(-38).toString(Qt::ISODate));
        Plan plan(&climate, &light, dir.path() + "/p.json", now);
        MemoryStore store;
        AcInfinity ac(&store, "http://127.0.0.1:1");
        Ecowitt eco(dir.path() + "/e.json");
        History history(dir.path(), {-2, Vpd::Veg});
        QQmlApplicationEngine engine;
        QStringList problems;
        connect(&engine, &QQmlApplicationEngine::warnings, this, [&problems](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        const QList<QPair<const char *, QObject *>> objects{
            {"translator", &translator}, {"theme", &theme}, {"mixer", &mixer}, {"climate", &climate}, {"light", &light},
            {"plan", &plan}, {"acinfinity", &ac}, {"ecowitt", &eco}, {"history", &history}};
        for (const auto &[name, object] : objects)
            engine.rootContext()->setContextProperty(QLatin1String(name), object);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(problems.join('\n')));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->setHeight(3400);
        if (const int width = qEnvironmentVariableIntValue("CALMAG_TEST_WIDTH"); width > 0)
            window->setWidth(width);
        const auto item = [&](const char *name) { return itemNamed(window->contentItem(), QLatin1String(name)); };
        const auto click = [&](QQuickItem *where, double x = 0.5) {
            QTest::mouseClick(window, Qt::LeftButton, {}, where->mapToScene({where->width() * x, where->height() / 2}).toPoint());
        };
        const auto shoot = [&](const char *name) {
            const QString folder = qEnvironmentVariable("CALMAG_TEST_SHOTS");
            if (folder.isEmpty())
                return;
            QTest::qWait(150);
            window->grabWindow().save(folder + '/' + QLatin1String(name) + ".png");
        };
        QTest::keyClick(window, Qt::Key_2);
        const auto part = [&](int which) {
            QTRY_VERIFY(item("planPart") && item("planPart")->isVisible() && item("planPart")->width() > 0);
            QTest::qWait(50);
            click(item("planPart"), which == 0 ? 0.25 : 0.75);
            QTest::qWait(60);
        };
        part(1);
        QTRY_VERIFY(item("planView") && item("planView")->isVisible() && item("planView")->width() > 0);
        QTest::qWait(50);
        const auto chartOf = [&](const QString &key) {
            QQuickItem *found = nullptr;
            const std::function<void(QQuickItem *)> look = [&](QQuickItem *at) {
                if (at->objectName() == "planChart" && at->isVisible() && at->property("keys").toStringList().contains(key))
                    found = at;
                for (QQuickItem *child : at->childItems())
                    look(child);
            };
            look(window->contentItem());
            return found;
        };
        const auto place = [&](const QString &key, double day, double value) {
            QQuickItem *chart = chartOf(key);
            QVariant x, y;
            QMetaObject::invokeMethod(chart, "xFor", Q_RETURN_ARG(QVariant, x), Q_ARG(QVariant, day));
            QMetaObject::invokeMethod(chart, "yFor", Q_RETURN_ARG(QVariant, y), Q_ARG(QVariant, value));
            return itemNamed(chart, "planPlot")->mapToScene({x.toDouble(), y.toDouble()}).toPoint();
        };
        const auto drag = [&](const QPoint &from, const QPoint &to) {
            QTest::mousePress(window, Qt::LeftButton, {}, from);
            QTest::mouseMove(window, (from + to) / 2);
            QTest::mouseMove(window, to);
            QTest::mouseRelease(window, Qt::LeftButton, {}, to);
        };
        QVERIFY(chartOf("level") && chartOf("hours") && chartOf("temperatureOn") && chartOf("humidityOn") && chartOf("vpdOff"));
        QVERIFY(!chartOf("temperatureOff") && !chartOf("vpdOn"));
        shoot("plan-growth");

        // A held point follows the pointer in both directions, as one change.
        const int bloom = plan.bloomAt();
        QCOMPARE(bloom, 42);
        const GrowPlan::Curve before = plan.curve("level");
        const GrowPlan::Point last = before.bloom.last();
        drag(place("level", bloom + last.day, last.value), place("level", bloom + 30, 9));
        QCOMPARE(plan.curve("level").bloom.last().value, 9.0);
        QVERIFY(std::abs(plan.curve("level").bloom.last().day - 30) <= 1);
        QCOMPARE(plan.curve("level").growth, before.growth);
        QVERIFY(!chartOf("level")->property("chosen").isNull());
        shoot("plan-chosen");
        QTest::mouseMove(window, place("level", bloom + 50, 2));   // the box goes with the pointer
        QVERIFY(chartOf("level")->property("told").isNull() && !chartOf("level")->property("chosen").isNull());
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(plan.curve("level"), before);
        QVERIFY(plan.isSuggestion("level") && !plan.canUndo());

        // A click on a point only chooses it; the keys move it then.
        QTest::mouseClick(window, Qt::LeftButton, {}, place("level", bloom + last.day, last.value));
        QVERIFY(plan.isSuggestion("level"));
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Right);
        QCOMPARE(plan.curve("level").bloom.last(), (GrowPlan::Point{last.day + 1, last.value - 1}));
        QTest::keyClick(window, Qt::Key_Delete);
        QCOMPARE(plan.curve("level").bloom.size(), before.bloom.size() - 1);
        click(itemNamed(chartOf("level"), "planReset"));
        QVERIFY(plan.isSuggestion("level"));

        // A click on the line puts a point there, a right click takes it away.
        QTest::mouseClick(window, Qt::LeftButton, {}, place("hours", bloom + 40, 12));
        QCOMPARE(plan.curve("hours").bloom.size(), 2);
        QCOMPARE(plan.curve("hours").bloom.last().value, 12.0);
        const int added = plan.curve("hours").bloom.last().day;
        QTest::mouseClick(window, Qt::RightButton, {}, place("hours", bloom + added, 12));
        QCOMPARE(plan.curve("hours").bloom.size(), 1);
        // Pressed on the line and dragged at once.
        drag(place("hours", bloom + 40, 12), place("hours", bloom + 45, 10));
        QCOMPARE(plan.curve("hours").bloom.size(), 2);
        QCOMPARE(plan.curve("hours").bloom.last().value, 10.0);
        // The first point keeps its day, and a right click leaves it.
        QTest::mouseClick(window, Qt::RightButton, {}, place("hours", bloom, 12));
        QCOMPARE(plan.curve("hours").bloom.size(), 2);
        // A click beside everything changes nothing.
        const GrowPlan::Curve hours = plan.curve("hours");
        QTest::mouseClick(window, Qt::LeftButton, {}, place("hours", bloom + 20, 22));
        QCOMPARE(plan.curve("hours"), hours);
        QVERIFY(chartOf("hours")->property("chosen").isNull());

        // Each strain has a bar for the breeder's window and one for the days after it.
        QVERIFY(!item("harvestLane")->isVisible());
        climate.addStrain("First", 56, 63);
        climate.addStrain("No length yet");
        climate.addStrain("Second", 55, 49);   // the wrong way round
        QTRY_VERIFY(item("harvest:1") && item("harvestLane")->isVisible());
        QTest::qWait(50);
        QVERIFY(!item("harvest:2"));
        const double dayWidth = item("harvestLane")->property("perDay").toDouble();
        const auto near = [](double a, double b) { return std::abs(a - b) < 0.6; };
        QQuickItem *ripe = itemNamed(item("harvest:1"), "ripe"), *late = itemNamed(item("harvest:1"), "late");
        QVERIFY(near(ripe->x(), 40 + (bloom + 49) * dayWidth) && near(ripe->width(), 7 * dayWidth));
        QVERIFY(near(late->x(), ripe->x() + ripe->width()) && near(late->width(), Climate::LateDays * dayWidth));
        QQuickItem *lastLate = itemNamed(item("harvest:0"), "late");
        QVERIFY(lastLate->x() + lastLate->width() <= item("harvestLane")->width());
        shoot("plan-harvest");
        while (!climate.strains().isEmpty())
            climate.removeStrain(0);
        QTRY_VERIFY(!item("harvestLane")->isVisible());
        QTest::qWait(50);

        // The work around the change is dragged to other days, and ticked.
        QCOMPARE(plan.care()[2].toMap().value("day").toInt(), 20);
        const auto middle = [&](const char *name) {
            return item(name)->mapToScene({item(name)->width() / 2, item(name)->height() / 2}).toPoint();
        };
        const QPoint bar = middle("care:stripBloom");
        const double perDay = item("careLane")->property("perDay").toDouble();
        drag(bar, bar + QPoint(qRound(perDay * 10), 0));
        QCOMPARE(plan.care()[2].toMap().value("day").toInt(), 30);
        QTest::keyClick(window, Qt::Key_Left);
        QCOMPARE(plan.care()[2].toMap().value("day").toInt(), 29);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(plan.care()[2].toMap().value("day").toInt(), 20);
        part(0);
        for (const bool done : {true, false, true}) {
            click(item("careDone:topdress"));
            QTRY_COMPARE(!plan.care()[1].toMap().value("done").toString().isEmpty(), done);
            QCOMPARE(item("careDone:topdress")->property("checked").toBool(), done);
        }
        shoot("plan-care");

        // The timeline: the grow as curves, a day up to a year at a time.
        {
            QQuickItem *timeline = item("planTimeline"), *chart = item("timelineChart");
            const auto text = [&](const char *name) { return item(name)->property("text").toString(); };
            const auto dateText = [](const QDate &d) { return d.toString("d.M.yyyy"); };
            const auto from = [&] { return timeline->property("from").toInt(); };
            const auto to = [&] { return timeline->property("to").toInt(); };
            const int today = plan.todayAt();
            const auto dateAt = [&](int x) { return now.addDays(x - today); };
            const auto show = [&](int view) {
                click(item("timelineView"), (view + 0.5) / 5);
                QTest::qWait(50);
                return timeline->property("view").toInt() == view;
            };
            // On the chart: a time, at the height of an item (or of the lowest curve).
            const auto at = [&](double day, const char *beside = "timelineLane:light") {
                QVariant x;
                QMetaObject::invokeMethod(timeline, "xFor", Q_RETURN_ARG(QVariant, x), Q_ARG(QVariant, day));
                QQuickItem *level = itemNamed(chart, QLatin1String(beside));
                return QPoint(qRound(chart->mapToScene({x.toDouble(), 0}).x()), qRound(level->mapToScene({0, level->height() * 0.7}).y()));
            };
            const auto choose = [&](double day) { QTest::mouseClick(window, Qt::LeftButton, {}, at(day)); QTest::qWait(30); };

            // It opens with this week and no card.
            QCOMPARE(timeline->property("view").toInt(), 1);
            QCOMPARE(to() - from(), 7);
            QVERIFY(from() <= today && today < to());
            QCOMPARE(dateAt(from()).dayOfWeek(), int(QLocale().firstDayOfWeek()));
            QVERIFY(!item("timelineCard")->isVisible() && !item("timelineToday")->isEnabled());
            for (const char *lane : {"timelineLane:temperature", "timelineLane:humidity", "timelineLane:vpd", "timelineLane:light"})
                QVERIFY(itemNamed(chart, QLatin1String(lane)));
            QVERIFY(!item("timelineLane:temperature")->property("points").toList().isEmpty()
                    || dateAt(from()) == now);
            shoot("timeline-week");

            // The pages before and after join without a gap; the button leads back.
            const int week = from();
            click(item("timelineBack"));
            QCOMPARE(to(), week);
            QVERIFY(!item("timelineLane:temperature")->property("points").toList().isEmpty());
            QVERIFY(!timeline->property("nights").toList().isEmpty());
            shoot("timeline-week-before");
            click(item("timelineOn"));
            click(item("timelineOn"));
            QCOMPARE(from(), week + 7);
            // The days to come have the plan alone.
            QVERIFY(item("timelineLane:temperature")->property("points").toList().isEmpty());
            QVERIFY(item("timelineLane:temperature")->property("days").toList().isEmpty());
            QVERIFY(!item("timelineLane:temperature")->property("lines").toList()[0].toMap().value("parts").toList().isEmpty());
            click(item("timelineToday"));
            QCOMPARE(from(), week);

            QVERIFY(show(2));
            QCOMPARE(dateAt(from()).day(), 1);
            QCOMPARE(to() - from(), now.daysInMonth());
            QVERIFY(item("timelineLane:light")->property("points").toList().isEmpty());
            QVERIFY(!item("timelineLane:light")->property("days").toList().isEmpty());
            shoot("timeline-month");
            QVERIFY(show(3));
            QCOMPARE(from(), 0);
            QCOMPARE(to(), plan.days());
            QVERIFY(!item("timelineBack")->isVisible());
            shoot("timeline-grow");
            QVERIFY(show(4));
            QCOMPARE(dateAt(from()), QDate(now.year(), 1, 1));
            QCOMPARE(dateAt(to()), QDate(now.year() + 1, 1, 1));
            QCOMPARE(text("timelineTitle"), QString::number(now.year()));
            shoot("timeline-year");

            // A day that has been: its card beside it, against the plan.
            QVERIFY(show(3));
            choose(today - 3 + 0.5);
            const QDate past = now.addDays(-3);
            QVERIFY(item("timelineCard")->isVisible());
            QVERIFY(text("timelineCardTitle").contains(dateText(past)));
            QVERIFY(text("timelineCardMeasured:temperature").contains("19") && text("timelineCardMeasured:temperature").contains("25"));
            QVERIFY(text("timelineCardMeasured:light").startsWith("4, 12"));
            QVERIFY(text("timelineCardPlan:temperature").contains(QString::number(int(plan.valueAt("temperatureOn", today - 3)))));
            QVERIFY(!item("timelineCardNote")->isVisible());
            const QRectF cardAt = item("timelineCard")->mapRectToScene({0, 0, item("timelineCard")->width(), 1});
            QVERIFY(cardAt.left() >= chart->mapToScene({0, 0}).x() - 1 && cardAt.right() <= chart->mapToScene({chart->width(), 0}).x() + 1);
            shoot("timeline-card");
            // Another view keeps the day in sight, the day itself has the hours.
            QVERIFY(show(1));
            QVERIFY(from() <= today - 3 && today - 3 < to());
            QVERIFY(item("timelineCard")->isVisible());
            click(item("timelineOpenDay"));
            QCOMPARE(timeline->property("view").toInt(), 0);
            QCOMPARE(from(), today - 3);
            QVERIFY(!item("timelineCard")->isVisible());
            QVERIFY(text("timelineTitle").contains(dateText(past)));
            choose(today - 3 + 0.4);
            QVERIFY(text("timelineCardWhen").startsWith("9:"));
            QCOMPARE(text("timelineCardMeasured:temperature"), QLocale().toString(25.0, 'f', 1) + " °C");
            shoot("timeline-day");
            // Escape closes the card, not the program.
            QSignalSpy quits(&engine, &QQmlEngine::quit);
            QTest::keyClick(window, Qt::Key_Escape);
            QVERIFY(!item("timelineCard")->isVisible());
            QCOMPARE(quits.size(), 0);
            // The lamps were off from noon on: shown as such.
            choose(today - 3 + 0.6);
            QVERIFY(text("timelineCardMeasured:light") != "4" && !text("timelineCardMeasured:light").contains("–"));
            click(item("timelineCardClose"));
            QVERIFY(!item("timelineCard")->isVisible());

            // One curve large, and all of them again.
            QVERIFY(show(1));
            const double small = item("timelineLane:vpd")->height();
            click(item("timelineName:vpd"));
            QTRY_VERIFY(!itemNamed(chart, "timelineLane:temperature"));
            QVERIFY(item("timelineLane:vpd")->height() > 2 * small);
            shoot("timeline-large");
            click(item("timelineName:vpd"));
            QTRY_VERIFY(itemNamed(chart, "timelineLane:temperature") && itemNamed(chart, "timelineLane:light"));

            // The work is dragged without a curve changing.
            const auto careDate = [&] { return QDate::fromString(plan.care()[2].toMap().value("date").toString(), Qt::ISODate); };
            QMap<QString, GrowPlan::Curve> curves;
            for (const QString &key : GrowPlan::keys())
                curves.insert(key, plan.curve(key));
            const QDate planned = careDate();
            const int work = today + int(now.daysTo(planned));
            QVERIFY(show(3));
            const auto held = [&](double day) { return at(day, "timelineBar:care:stripBloom"); };
            QVERIFY(itemNamed(chart, "timelineBar:care:stripBloom"));
            drag(held(work + 0.5), held(work + 4.5));
            QCOMPARE(careDate(), planned.addDays(4));
            QVERIFY(text("timelineCardTitle").contains(dateText(careDate())));
            QVERIFY(item("timeline:careDone:stripBloom")->isVisible());
            shoot("timeline-care");
            QTest::keyClick(window, Qt::Key_Right, Qt::ShiftModifier);
            QCOMPARE(careDate(), planned.addDays(5));
            for (const QString &key : GrowPlan::keys())
                QVERIFY(plan.curve(key) == curves.value(key));
            QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
            QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
            QCOMPARE(careDate(), planned);
            // A click on the work only chooses its day.
            QTest::mouseClick(window, Qt::LeftButton, {}, held(work + 0.5));
            QCOMPARE(careDate(), planned);
            QVERIFY(text("timelineCardTitle").contains(dateText(planned)));

            // The keys choose days, turn the page and open a day.
            QTest::keyClick(window, Qt::Key_Home);
            QVERIFY(show(2));
            chart->forceActiveFocus();
            QTest::keyClick(window, Qt::Key_Right);
            QVERIFY(text("timelineCardTitle").contains(dateText(now)));
            QTest::keyClick(window, Qt::Key_Right);
            QVERIFY(text("timelineCardTitle").contains(dateText(now.addDays(1))));
            QVERIFY(text("timelineCardMeasured:vpd") == "–" && text("timelineCardPlan:vpd") != "–");
            QTest::keyClick(window, Qt::Key_Return);
            QCOMPARE(from(), today + 1);
            QCOMPARE(to(), today + 2);
            QTest::keyClick(window, Qt::Key_PageUp);
            QCOMPARE(from(), today);
            QTest::keyClick(window, Qt::Key_PageUp);
            QTest::keyClick(window, Qt::Key_Home);
            QCOMPARE(from(), today);

            // The harvest is there, and in the card of its days.
            climate.addStrain("First", 56, 63);
            QVERIFY(show(3));
            QVERIFY(itemNamed(chart, "timelineBar:harvest:0"));
            choose(plan.bloomAt() + 63 + 0.5);
            QVERIFY(text("timelineCardEvents").contains("First"));
            shoot("timeline-harvest");
            climate.removeStrain(0);
            click(item("timelineCardClose"));
            QVERIFY(show(1));
        }

        // The other rule shows the other curves.
        part(1);
        click(item("ruleOff"), 0.25);
        QTRY_VERIFY(!plan.vpdWhenOff());
        QTRY_VERIFY(chartOf("temperatureOff") && !chartOf("vpdOff"));
        QTest::qWait(50);
        const GrowPlan::Curve off = plan.curve("temperatureOff");
        drag(place("temperatureOff", bloom, off.bloom.first().value), place("temperatureOff", bloom, 19));
        QCOMPARE(plan.curve("temperatureOff").bloom.first().value, 19.0);
        QVERIFY(plan.isSuggestion("temperatureOn"));
        shoot("plan-both");
        click(item("ruleOff"), 0.75);
        QTRY_VERIFY(plan.vpdWhenOff());

        // The window lies ahead, which the grow's own dates may not.
        part(0);
        QTest::qWait(50);
        const QDate from = now.addDays(9);
        click(item("flipFrom"));
        item("flipFrom")->setProperty("text", from.toString("d.M.yyyy"));
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_COMPARE(plan.flipFrom(), from.toString(Qt::ISODate));
        QCOMPARE(plan.bloomAt(), 47);
        QVERIFY(item("flipWindow")->property("text").toString().contains(from.addDays(9).toString("d.M.yyyy")));
        QTest::qWait(50);
        // Only growth, then only flowering.
        part(1);
        click(item("planView"), 0.5);
        QTRY_COMPARE(chartOf("level")->property("viewTo").toInt(), 47);
        click(item("planView"), 0.9);
        QTRY_COMPARE(chartOf("level")->property("viewFrom").toInt(), 47);
        shoot("plan-flowering");
        click(item("planView"), 0.1);
        part(0);

        // The lamps have run 12 hours for five days: that day is offered.
        QVERIFY(item("planGuess")->isVisible());
        const auto colors = [&](const char *name) {
            const auto of = [&](const char *part) {
                return item(name)->property(part).value<QQuickItem *>()->property("color").value<QColor>();
            };
            return qMakePair(of("background"), of("contentItem"));
        };
        QCOMPARE(colors("planGuessTake"), qMakePair(QColor(theme.accent()), QColor(theme.accentForeground())));
        QVERIFY(colors("flipNow").first != QColor(theme.accent()));
        QTest::qWait(50);
        click(item("flipNow"));
        QTRY_COMPARE(climate.bloomStart(), now.toString(Qt::ISODate));
        QCOMPARE(light.stage(), int(Light::Flowering));
        QTRY_VERIFY(!item("flipNow")->isVisible() && item("unflip")->isVisible());
        QTest::qWait(50);
        click(item("unflip"));
        QTRY_COMPARE(climate.bloomStart(), QString());
        QCOMPARE(light.stage(), int(Light::Vegetative));
        QTRY_VERIFY(item("planGuessTake")->isVisible());
        QTest::qWait(50);
        click(item("planGuessTake"));
        QTRY_COMPARE(climate.bloomStart(), now.addDays(-5).toString(Qt::ISODate));
        QTRY_VERIFY(!item("unflip")->isVisible() && !item("flipWindow")->isVisible());
        QVERIFY(item("planState")->property("text").toString().contains("6"));
        shoot("plan-bloom");
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }
};

QTEST_MAIN(GrowTests)
#include "grow_tests.moc"
