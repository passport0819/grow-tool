// The plan sets the controller: from the values of a day to the entries, the
// way there step by step, and all of it against fakecloud.h.

#include <QJsonArray>
#include <QJsonDocument>
#include <QLockFile>
#include <QTemporaryDir>
#include <QtTest>

#include "acinfinity.h"
#include "climate.h"
#include "drive.h"
#include "fakecloud.h"
#include "light.h"
#include "plan.h"
#include "secretstore.h"
#include "vpd.h"

namespace {

using namespace FakeCloud;

// Whether at every minute of the day some switched-on entry runs the port.
// That can only change where an entry begins or ends, so these are looked at.
bool covered(const QJsonArray &entries, int port) {
    QSet<int> minutes{0};
    for (const QJsonValue &e : entries)
        minutes << num(e, "beginTime") % 1440 << num(e, "endTime") % 1440;
    for (int minute : std::as_const(minutes)) {
        QJsonObject probe = Drive::withWindow({}, window(1 << (port - 1), minute, minute + 1, AutomationOn));
        bool hit = false;
        for (const QJsonValue &e : entries)
            hit = hit || (num(e, "isOn") == 1 && Drive::overlap(e.toObject(), probe));
        if (!hit)
            return false;
    }
    return true;
}

// Ports may be without a rule only until the very next write.
bool gapsAreShort(const QList<QJsonArray> &states) {
    int bare = 0;
    for (const QJsonArray &state : states) {
        bool all = true;
        for (int port = 1; port <= 4; ++port)
            all = all && covered(state, port);
        bare = all ? 0 : bare + 1;
        if (bare > 1)
            return false;
    }
    return bare == 0;
}

// Everything the driver needs, with a tent that flowers since `day` days.
struct Tent {
    QTemporaryDir dir;
    QDate today = QDate::currentDate();
    Cloud cloud;
    MemoryStore store;
    std::unique_ptr<Climate> climate;
    std::unique_ptr<LightCalc> light;
    std::unique_ptr<Plan> plan;
    std::unique_ptr<AcInfinity> ac;
    std::unique_ptr<Driver> driver;
    QStringList notices;
    bool writer = true;

    explicit Tent(int day = 10) {
        climate = std::make_unique<Climate>(dir.path() + "/v.json");
        climate->setGrowStart(today.addDays(-50).toString(Qt::ISODate));
        if (day >= 0) {
            climate->setBloomStart(today.addDays(-day).toString(Qt::ISODate));
            climate->setStage(Vpd::Flower);
        }
        light = std::make_unique<LightCalc>(dir.path() + "/l.json");
        plan = std::make_unique<Plan>(climate.get(), light.get(), dir.path() + "/p.json", today);
        cloud.furnish();
        store.write("acinfinity-token", "secret-token");
        ac = std::make_unique<AcInfinity>(&store, cloud.server.url());
        ac->setPollInterval(0);
        open();
        ac->start();
    }
    void open() {
        driver = std::make_unique<Driver>(ac.get(), plan.get(), dir.path() + "/d.json", dir.path() + "/backup");
        driver->setDelays(50, 0, 60);
        driver->setWriter([this] { return writer; });
        driver->setNotice([this](const QString &title, const QString &body, bool, const QString &) {
            notices << title + '\n' + body;
            return true;
        });
    }
    bool ready() { return QTest::qWaitFor([this] { return !ac->controllers().isEmpty() && !ac->busy(); }); }
    bool take() {
        driver->takeOver();
        return QTest::qWaitFor([this] { return !driver->waiting(); });
    }
    QStringList backups() const { return QDir(dir.path() + "/backup").entryList(QDir::Files); }
};

}

class DriveTests : public QObject {
    Q_OBJECT
private slots:
    void theValuesBecomeWindows() {
        Drive::Values v;
        v.level = 7;
        v.hours = 12;
        v.lampsOn = 1200;
        v.on = {false, 26, 50, 0, 6, 1};
        v.off = {true, 0, 0, 1.2, 5, 1};
        const QList<Drive::Group> groups = Drive::goal(v);
        QCOMPARE(groups.size(), 2);
        const Drive::Window on = groups[0].windows[0], off = groups[0].windows[1];
        QCOMPARE(QList<int>({on.ports, on.begin, on.end, on.mode, on.high}), QList<int>({3, 1200, 480, AutomationOn, 7}));
        QCOMPARE(QList<int>({off.ports, off.begin, off.end, off.mode}), QList<int>({3, 480, 1200, AutomationOff}));
        // The fan changes its rule a little later than the lamps.
        const Drive::Window air = groups[1].windows[0], night = groups[1].windows[1];
        QCOMPARE(QList<int>({air.ports, air.begin, air.end, air.mode, air.high, air.low}), QList<int>({4, 1230, 495, AutomationAuto, 6, 1}));
        QCOMPARE(QList<int>({night.begin, night.end, night.mode, night.high, night.low}), QList<int>({495, 1230, AutomationVpd, 5, 1}));
        // As the phone app wrote such entries.
        const QJsonObject warm = Drive::withWindow({}, air), dry = Drive::withWindow({}, night), lit = Drive::withWindow({}, on);
        QCOMPARE(num(warm, "autoHighTempC"), 26);
        QCOMPARE(num(warm, "autoHighTempF"), 79);
        QCOMPARE(num(warm, "autoHighHumi"), 50);
        QCOMPARE(num(warm, "autoHighTempSwitch") + num(warm, "autoHighHumiSwitch"), 2);
        QCOMPARE(num(warm, "autoLowTempF"), 32);
        QCOMPARE(num(dry, "lowVpd"), 12);
        QCOMPARE(num(dry, "lowVpdSwitch"), 1);
        QCOMPARE(num(dry, "highVpdSwitch"), 0);
        QCOMPARE(num(dry, "highVpd"), 99);
        QCOMPARE(num(lit, "onTime"), 60);
        QCOMPARE(num(lit, "switchTime"), 127);
        QVERIFY(Drive::matches(warm, air) && !Drive::matches(warm, night) && !Drive::matches(lit, off));

        // Any length of light: each group covers the day exactly once.
        for (double hours : {0.0, 0.5, 1.0, 12.0, 18.0, 23.5, 24.0}) {
            for (int start : {0, 960, 1200, 1439}) {
                v.hours = hours;
                v.lampsOn = start;
                for (const Drive::Group &g : Drive::goal(v)) {
                    QJsonArray entries;
                    for (const Drive::Window &w : g.windows) {
                        QJsonObject e = Drive::withWindow({}, w);
                        e.insert("isOn", 1);
                        for (const QJsonValue &other : std::as_const(entries))
                            QVERIFY2(!Drive::overlap(other.toObject(), e), qPrintable(QString("%1 h from %2").arg(hours).arg(start)));
                        entries.append(e);
                    }
                    QVERIFY(covered(entries, g.ports == 3 ? 1 : Drive::FanPort));
                }
            }
        }
        QCOMPARE(Drive::Values::fromJson(v.toJson()).value(), v);
        QVERIFY(!Drive::Values::fromJson({}));
    }

    void overlapsAreFound() {
        const auto entry = [](int ports, int begin, int end, int days = 0x7f) {
            QJsonObject e = Drive::withWindow({}, window(ports, begin, end, AutomationOn));
            e.insert("switchTime", (e.value("switchTime").toInt() & 0x80) | days);
            return e;
        };
        QVERIFY(Drive::overlap(entry(3, 1200, 480), entry(1, 0, 60)));        // past midnight
        QVERIFY(Drive::overlap(entry(3, 1200, 480), entry(2, 1100, 1201)));
        QVERIFY(!Drive::overlap(entry(3, 1200, 480), entry(3, 480, 1200)));   // one ends where the other begins
        QVERIFY(!Drive::overlap(entry(3, 1200, 480), entry(4, 1200, 480)));   // other ports
        QVERIFY(Drive::overlap(entry(4, 60, 61), entry(12, 0, 0)));           // all day
        QVERIFY(!Drive::overlap(entry(1, 60, 120, 0x02), entry(1, 60, 120, 0x7d)));   // other days
    }

    void todayIsGrowthUntilTheButtonIsPressed() {
        Tent tent(-1);
        // The window for the change is open since a week: valueAt already draws flowering.
        QCOMPARE(tent.plan->valueAt("hours", tent.plan->todayAt()), 12.0);
        QCOMPARE(tent.plan->valueToday("hours"), 18.0);
        QCOMPARE(Drive::valuesOf(*tent.plan).lampsOn, 16 * 60);
        QCOMPARE(Drive::valuesOf(*tent.plan).hours, 18.0);
        tent.plan->flipNow();
        QCOMPARE(tent.plan->valueToday("hours"), 12.0);
        QCOMPARE(Drive::valuesOf(*tent.plan).lampsOn, 20 * 60);
        // The speeds stay in order and in range, and are kept.
        tent.plan->setSetting("fanLowOn", 8);
        QCOMPARE(tent.plan->setting("fanHighOn"), 8);
        tent.plan->setSetting("fanHighOn", 3);
        QCOMPARE(tent.plan->setting("fanLowOn"), 3);
        tent.plan->setSetting("fanHighOff", 99);
        QCOMPARE(tent.plan->setting("fanHighOff"), 10);
        tent.plan->setSetting("nonsense", 1);
        QCOMPARE(tent.plan->setting("nonsense"), -1);
        QVERIFY(tent.plan->save());
        Plan again(tent.climate.get(), tent.light.get(), tent.dir.path() + "/p.json", tent.today);
        QCOMPARE(again.setting("fanHighOff"), 10);
        QCOMPARE(again.setting("fanLowOn"), 3);
        QCOMPARE(again.setting("lampsOnBloom"), 1200);
    }

    void takingOverAndGoingBack() {
        Tent tent;
        QVERIFY(tent.ready());
        const QJsonArray start = tent.cloud.entries;
        // Without being asked nothing is written.
        tent.driver->tick();
        QTest::qWait(100);
        QVERIFY(tent.cloud.writes.isEmpty() && !tent.driver->on());
        const QVariantMap preview = tent.driver->preview();
        QVERIFY(preview.value("ready").toBool());
        QCOMPARE(preview.value("switchOff").toStringList(), QStringList({"my light", "my air"}));
        QCOMPARE(preview.value("lines").toStringList().size(), 3);

        QVERIFY(tent.take());
        QVERIFY2(tent.driver->on() && tent.driver->error().isEmpty(), qPrintable(tent.driver->error()));
        QCOMPARE(tent.driver->before(), QStringList({"my light", "my air"}));
        QVERIFY(tent.cloud.on("Grow Tool light") && tent.cloud.on("Grow Tool climate"));
        QVERIFY(!tent.cloud.on("my light") && !tent.cloud.on("my air"));
        // Their rule for the humidifier on port 4 came along.
        QCOMPARE(tent.cloud.of("Grow Tool climate").size(), 3);
        // Theirs goes off right before ours goes on, one kind after the other.
        QCOMPARE(tent.cloud.writes.mid(tent.cloud.writes.size() - 4),
                 QStringList({"off my light", "on Grow Tool light", "off my air", "on Grow Tool climate"}));
        QVERIFY(gapsAreShort(tent.cloud.states));
        // And the controller runs it.
        QTRY_VERIFY(!tent.driver->checking() && tent.driver->on());
        // Nothing of the user's was changed but the switch.
        for (const QJsonValue &was : start) {
            QJsonObject now, before = was.toObject();
            for (const QJsonValue &e : std::as_const(tent.cloud.entries))
                if (num(e, "advId") == num(was, "advId"))
                    now = e.toObject();
            for (const char *key : {"isOn", "runState"}) {
                now.remove(QLatin1String(key));
                before.remove(QLatin1String(key));
            }
            QCOMPARE(now, before);
        }
        QCOMPARE(tent.backups().size(), 1);
        QFile backup(tent.dir.path() + "/backup/" + tent.backups().first());
        QVERIFY(backup.open(QIODevice::ReadOnly));
        const QByteArray kept = backup.readAll();
        QCOMPARE(QJsonDocument::fromJson(kept).array().size(), start.size());
        QVERIFY(!kept.contains("secret-token"));
        QCOMPARE(tent.notices.size(), 1);

        // A second look finds everything as it should be.
        const int writes = tent.cloud.writes.size();
        tent.driver->tick();
        QTest::qWait(150);
        QCOMPARE(tent.cloud.writes.size(), writes);
        QCOMPARE(tent.notices.size(), 1);

        tent.cloud.states.clear();
        tent.driver->giveBack();
        QTRY_VERIFY(!tent.driver->waiting());
        QVERIFY(!tent.driver->on() && tent.driver->error().isEmpty() && tent.driver->before().isEmpty());
        QCOMPARE(tent.notices.size(), 2);
        QVERIFY(tent.notices.last().startsWith("The plan is off"));
        QVERIFY(tent.cloud.on("my light") && tent.cloud.on("my air") && !tent.cloud.on("old"));
        QVERIFY(!tent.cloud.on("Grow Tool light") && !tent.cloud.on("Grow Tool climate"));
        QVERIFY(gapsAreShort(tent.cloud.states));
        QCOMPARE(tent.cloud.live, QSet<QString>({"my light", "my air"}));
        // Again: our groups are still there and are used once more.
        QVERIFY(tent.take());
        QVERIFY(tent.driver->on());
        QCOMPARE(tent.cloud.of("Grow Tool light").size(), 2);
        QCOMPARE(tent.cloud.of("Grow Tool climate").size(), 3);
    }

    void aChangedValueGoesOutByItself() {
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        const int from = qRound(tent.plan->valueToday("level"));
        const int id = num(tent.cloud.of("Grow Tool light").first(), "advId");
        tent.cloud.writes.clear();
        tent.notices.clear();
        // Another level for today, as a new day brings it or a hand on the curve.
        const GrowPlan::Points points = tent.plan->curve("level").bloom;
        tent.plan->movePoint("level", GrowPlan::Bloom, points.size() - 1, 0, from + 1);
        QTRY_COMPARE(tent.cloud.writes, QStringList({"update Grow Tool light"}));
        QTRY_COMPARE(tent.notices.size(), 1);
        QVERIFY2(tent.notices.first().contains(QString("level %1 instead of %2").arg(from + 1).arg(from)), qPrintable(tent.notices.first()));
        QCOMPARE(num(tent.cloud.of("Grow Tool light").first(), "onSpeed"), from + 1);
        QCOMPARE(num(tent.cloud.of("Grow Tool light").first(), "advId"), id);
        QVERIFY(tent.cloud.on("Grow Tool light"));
        QCOMPARE(tent.backups().size(), 2);

        // Other hours change both windows of both groups. They are off for it:
        // windows that are in each other's way for a moment would not run.
        tent.cloud.writes.clear();
        tent.plan->movePoint("hours", GrowPlan::Bloom, 0, 0, 11);
        QTRY_COMPARE(tent.cloud.writes, QStringList({"off Grow Tool light", "update Grow Tool light", "update Grow Tool light", "on Grow Tool light",
                                                     "off Grow Tool climate", "update Grow Tool climate", "update Grow Tool climate", "on Grow Tool climate"}));
        QTRY_COMPARE(tent.notices.size(), 2);
        QCOMPARE(tent.cloud.of("Grow Tool climate").size(), 3);
        // All day: one window of each goes, and comes back.
        tent.plan->movePoint("hours", GrowPlan::Bloom, 0, 0, 24);
        QTRY_COMPARE(tent.cloud.of("Grow Tool light").size(), 1);
        QTRY_COMPARE(tent.cloud.of("Grow Tool climate").size(), 2);
        QTRY_COMPARE(tent.notices.size(), 3);
        tent.plan->movePoint("hours", GrowPlan::Bloom, 0, 0, 12);
        QTRY_COMPARE(tent.notices.size(), 4);
        QCOMPARE(tent.cloud.of("Grow Tool light").size(), 2);
        QVERIFY(tent.cloud.on("Grow Tool light") && tent.cloud.on("Grow Tool climate"));
        QVERIFY(tent.driver->error().isEmpty());
        // Changed by hand in the phone app: as planned again.
        QJsonObject e = tent.cloud.of("Grow Tool light").first();
        for (int i = 0; i < tent.cloud.entries.size(); ++i)
            if (num(tent.cloud.entries[i], "advId") == num(e, "advId")) {
                e.insert("onSpeed", 2);
                tent.cloud.entries[i] = e;
            }
        // A look that is just under way may have read them before; the next one sees it.
        QTRY_VERIFY((tent.driver->tick(), tent.notices.size() == 5));
        QVERIFY(tent.notices.last().contains("as planned again"));
    }

    void theUsersOwnGroupStopsThePlan() {
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        tent.cloud.writes.clear();
        tent.notices.clear();
        for (int i = 0; i < tent.cloud.entries.size(); ++i) {
            QJsonObject e = tent.cloud.entries[i].toObject();
            if (nameOf(e) == "old")
                e.insert("isOn", 1);
            tent.cloud.entries[i] = e;
        }
        QTRY_VERIFY((tent.driver->tick(), tent.driver->inTheWay() == QStringList({"old"})));
        QCOMPARE(tent.notices.size(), 1);
        tent.driver->tick();   // said once
        QTest::qWait(100);
        QCOMPARE(tent.notices.size(), 1);
        QVERIFY(tent.cloud.writes.isEmpty() && tent.driver->on());
        // Switched on again by the user.
        QVERIFY(tent.take());
        QVERIFY(tent.driver->inTheWay().isEmpty() && !tent.cloud.on("old") && tent.cloud.on("Grow Tool light"));
        QTRY_VERIFY(!tent.driver->checking() && tent.driver->on());
        // "old" ran the lamps now, so it is what to go back to, not both.
        QCOMPARE(tent.driver->before(), QStringList({"my air", "old"}));
        tent.driver->giveBack();
        QTRY_VERIFY(!tent.driver->waiting());
        QVERIFY(tent.cloud.on("old") && tent.cloud.on("my air") && !tent.cloud.on("my light"));
    }

    void failuresLeaveTheTentRunning() {
        // Each write in turn fails for good: refused, lost, or taken without effect.
        int most = 0;
        for (int failing = 0; failing < 11; ++failing) {
            const int how = failing % 3;
            Tent tent;
            QVERIFY(tent.ready());
            tent.cloud.onWrite = [&, how](const QString &, QJsonArray &) -> QByteArray {
                if (tent.cloud.writes.size() <= failing)
                    return {};
                return how == 0 ? QByteArray(R"({"code":500,"msg":"no"})") : how == 1 ? FakeServer::Drop : QByteArray(R"({"code":200})");
            };
            QVERIFY(tent.take());
            QTest::qWait(40);   // the way back is tried as well
            if (tent.driver->on()) {   // all writes were through before that
                most = std::max(most, failing);
                continue;
            }
            // Bare ports are known to be so, and are not left at that.
            for (int port = 1; port <= 4; ++port)
                QVERIFY2(covered(tent.cloud.entries, port) || tent.driver->unfinished(),
                         qPrintable(QString("write %1, port %2").arg(failing).arg(port)));
            QVERIFY(!tent.driver->error().isEmpty());
            // Said to be done only when it is.
            if (!tent.driver->unfinished())
                QVERIFY(tent.cloud.on("my light") && tent.cloud.on("my air")
                        && !tent.cloud.on("Grow Tool light") && !tent.cloud.on("Grow Tool climate"));
            // Whatever went off is known, so that it can be switched on again.
            for (const QString &name : {QString("my light"), QString("my air")})
                QVERIFY(tent.cloud.on(name) || tent.driver->before().contains(name));
            tent.cloud.onWrite = nullptr;   // the cloud is back: nobody has to press anything
            QTRY_VERIFY(!tent.driver->unfinished());
            QVERIFY(tent.cloud.on("my light") && tent.cloud.on("my air"));
            QCOMPARE(tent.cloud.live, QSet<QString>({"my light", "my air"}));
            QVERIFY(!tent.cloud.on("Grow Tool light") && !tent.cloud.on("Grow Tool climate"));
        }
        QVERIFY(most > 0);

        // A failure of the daily look is told once and tried again only later.
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        tent.notices.clear();
        tent.cloud.onWrite = [](const QString &, QJsonArray &) { return QByteArray(R"({"code":500,"msg":"no"})"); };
        tent.plan->setSetting("fanHighOn", 9);
        QTRY_COMPARE(tent.notices.size(), 1);
        QVERIFY(!tent.driver->error().isEmpty() && tent.driver->on());
        const int writes = tent.cloud.writes.size();
        tent.driver->tick();
        QTest::qWait(150);
        QCOMPARE(tent.cloud.writes.size(), writes);
    }

    void aLostConnectionIsToldOnlyTheSecondTime() {
        // As after the computer woke up and the network is not there yet.
        bool lost = false;
        Tent tent;
        const auto usual = tent.cloud.server.handler;
        tent.cloud.server.handler = [&](const FakeServer::Request &r) {
            if (!lost || !r.path.endsWith("/getGroups"))
                return usual(r);
            return FakeServer::Drop;
        };
        // One look of those every five minutes: whether it asked the cloud.
        const auto look = [&tent] {
            tent.driver->tick();
            const bool asked = tent.ac->busy();
            return QTest::qWaitFor([&tent] { return !tent.ac->busy(); }) && asked;
        };
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        QTRY_VERIFY(!tent.driver->checking() && !tent.ac->busy());
        tent.notices.clear();
        tent.cloud.writes.clear();

        // Lost once: not a word, and the next look tries again at once.
        lost = true;
        QVERIFY(look());
        QVERIFY2(tent.driver->error().isEmpty() && tent.notices.isEmpty(), qPrintable(tent.driver->error()));
        lost = false;
        QVERIFY(look());
        QVERIFY(tent.driver->error().isEmpty() && tent.notices.isEmpty());

        // Lost twice in a row: told, once, and gone with the first look that works.
        lost = true;
        QVERIFY(look());
        QVERIFY(tent.driver->error().isEmpty() && tent.notices.isEmpty());
        for (int i = 0; i < 2; ++i) {
            QVERIFY(look());
            QVERIFY(tent.driver->error().contains("No connection"));
            QCOMPARE(tent.notices.size(), 1);
        }
        lost = false;
        QVERIFY(look());
        QVERIFY(tent.driver->error().isEmpty() && tent.driver->on());
        QVERIFY(tent.cloud.writes.isEmpty());
        QCOMPARE(tent.notices.size(), 1);

        // A value that changes meanwhile goes out with the next look.
        tent.notices.clear();
        lost = true;
        tent.cloud.server.requests.clear();
        tent.plan->setSetting("fanHighOn", 9);
        QTRY_VERIFY(!tent.cloud.server.requests.isEmpty() && !tent.ac->busy());
        QVERIFY(tent.cloud.writes.isEmpty() && tent.notices.isEmpty());
        lost = false;
        QVERIFY(look());
        QTRY_COMPARE(tent.notices.size(), 1);
        QVERIFY(tent.notices.first().contains("9") && tent.driver->error().isEmpty());
        QTRY_VERIFY(!tent.driver->checking() && !tent.ac->busy());

        // The user's group in the way stays known, and is not told again.
        tent.notices.clear();
        tent.cloud.change("old", "isOn", 1);
        QVERIFY(look());
        QCOMPARE(tent.driver->inTheWay(), QStringList({"old"}));
        QCOMPARE(tent.notices.size(), 1);
        lost = true;
        QVERIFY(look());
        QCOMPARE(tent.driver->inTheWay(), QStringList({"old"}));
        lost = false;
        QVERIFY(look());
        QCOMPARE(tent.notices.size(), 1);
        tent.cloud.change("old", "isOn", 0);
        QVERIFY(look());
        QVERIFY(tent.driver->inTheWay().isEmpty());

        // Lost after something was written: told at once, tried again only later.
        tent.notices.clear();
        tent.cloud.onWrite = [&](const QString &, QJsonArray &) { lost = true; return QByteArray(); };
        tent.plan->setSetting("fanHighOn", 8);
        QTRY_COMPARE(tent.notices.size(), 1);
        QVERIFY(tent.driver->error().contains("No connection") && tent.driver->on());
        lost = false;
        QVERIFY(!look());
    }

    void aRefusedLookIsToldAtOnce() {
        Tent tent;
        const auto usual = tent.cloud.server.handler;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        QTRY_VERIFY(!tent.driver->checking() && !tent.ac->busy());
        tent.notices.clear();
        tent.cloud.server.handler = [&](const FakeServer::Request &r) {
            return r.path.endsWith("/getGroups") ? QByteArray(R"({"code":500,"msg":"no"})") : usual(r);
        };
        tent.driver->tick();
        QTRY_COMPARE(tent.notices.size(), 1);
        QVERIFY(!tent.driver->error().isEmpty() && tent.driver->on());
        tent.driver->tick();
        QVERIFY(!tent.ac->busy());   // tried again only later
    }

    void somebodyElseAtTheSameTime() {
        Tent tent;
        QVERIFY(tent.ready());
        tent.cloud.onWrite = [&](const QString &, QJsonArray &entries) {
            if (tent.cloud.writes.size() == 2) {
                QJsonObject e = entries[1].toObject();
                e.insert("onSpeed", 3);   // the user's own lamp level, in the phone app
                entries[1] = e;
            }
            return QByteArray();
        };
        QVERIFY(tent.take());
        QVERIFY(!tent.driver->on() && tent.driver->error().contains("changed elsewhere"));
        QVERIFY(tent.cloud.on("my light") && tent.cloud.on("my air"));
    }

    void whatMustNotBegin() {
        {   // no backup, no change
            Tent tent;
            QVERIFY(tent.ready());
            QFile file(tent.dir.path() + "/backup");   // in the folder's place
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(tent.take());
            QVERIFY(!tent.driver->on() && tent.driver->error().contains("backed up") && tent.cloud.writes.isEmpty());
        }
        {   // another controller
            Tent tent;
            tent.cloud.type = 18;
            QVERIFY(tent.ready());
            tent.ac->refresh();
            QTRY_COMPARE(tent.ac->controllers().first().toMap().value("type").toInt(), 18);
            QVERIFY(!tent.driver->preview().value("ready").toBool());
            QVERIFY(tent.take());
            QVERIFY(!tent.driver->on() && tent.cloud.writes.isEmpty());
        }
        {   // a grow without a beginning
            Tent tent(-1);
            tent.climate->setGrowStart("");
            QVERIFY(tent.ready() && !tent.driver->preview().value("ready").toBool());
            QVERIFY(tent.take());
            QVERIFY(!tent.driver->on() && tent.cloud.writes.isEmpty());
        }
        {   // no room for a group
            Tent tent;
            for (int i = 4; i < 11; ++i)
                tent.cloud.put(QString("full %1").arg(i), i, 0, false, window(8, 0, 0, AutomationOff));
            QVERIFY(tent.ready() && tent.take());
            QVERIFY(!tent.driver->on() && tent.driver->error().contains("no room") && tent.cloud.writes.isEmpty());
        }
    }

    void aWishDuringARunIsNotLost() {
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        // Pressed while a new value is on its way.
        bool pressed = false;
        tent.cloud.onWrite = [&](const QString &, QJsonArray &) {
            if (!pressed) {
                pressed = true;
                tent.driver->giveBack();
            }
            return QByteArray();
        };
        tent.plan->setSetting("fanHighOn", 9);
        QTRY_VERIFY(pressed);
        QTRY_VERIFY(!tent.driver->waiting());
        QVERIFY(!tent.driver->on() && tent.cloud.on("my light") && tent.cloud.on("my air"));
        QVERIFY(!tent.cloud.on("Grow Tool light"));
        // The same while it is being switched on.
        pressed = false;
        QVERIFY(tent.take());
        QVERIFY(pressed);
        QTRY_VERIFY(!tent.driver->on() && !tent.driver->waiting() && tent.cloud.on("my light") && !tent.cloud.on("Grow Tool light"));
    }

    // Asked for while the way back is still under way: also then only what was
    // shown goes off, whether the way back ends well or halfway.
    void aTakeOverDuringTheWayBackKeepsToWhatWasShown() {
        for (const bool halfway : {false, true}) {
            Tent tent;
            QVERIFY(tent.ready() && tent.take() && tent.driver->on());
            QTRY_VERIFY(!tent.driver->checking());
            tent.cloud.writes.clear();
            bool pressed = false;
            const auto another = [&tent] { tent.cloud.change("old", "isOn", 1); };
            tent.cloud.onWrite = [&](const QString &, QJsonArray &) {
                if (!std::exchange(pressed, true)) {
                    tent.driver->takeOver();
                    if (halfway)
                        another();
                }
                return QByteArray();
            };
            tent.driver->setNotice([&](const QString &title, const QString &, bool, const QString &) {
                if (title == "The plan is off" && !halfway)
                    another();
                return true;
            });
            tent.driver->giveBack();
            QTRY_VERIFY(pressed && !tent.driver->waiting() && !tent.ac->busy());
            QVERIFY2(!tent.cloud.writes.contains("off old"), qPrintable(tent.cloud.writes.join(", ")));
            QVERIFY(!tent.driver->on() && tent.cloud.on("old"));
            QVERIFY2(tent.driver->error().contains("old"), qPrintable(tent.driver->error()));
        }
    }

    void aTakeOverThatFailsGoesBackByItself() {
        Tent tent;
        QVERIFY(tent.ready());
        // The fan's group cannot be switched on; everything else works.
        tent.cloud.onWrite = [](const QString &what, QJsonArray &) {
            return what == "on Grow Tool climate" ? QByteArray(R"({"code":500,"msg":"no"})") : QByteArray();
        };
        QVERIFY(tent.take());
        QTRY_VERIFY(!tent.driver->unfinished());
        QVERIFY(!tent.driver->on() && tent.driver->error().contains("did not take"));
        QVERIFY(tent.cloud.on("my light") && tent.cloud.on("my air"));
        QVERIFY(!tent.cloud.on("Grow Tool light") && !tent.cloud.on("Grow Tool climate"));
    }

    void whatTheControllerDoesNotRunGoesBack() {
        {
            Tent tent;
            QVERIFY(tent.ready() && tent.take());
            QVERIFY(tent.driver->on() && tent.driver->checking());
            QTRY_VERIFY(!tent.driver->checking());
            QVERIFY(tent.driver->on() && tent.driver->error().isEmpty());
        }
        Tent tent;
        tent.cloud.runs = false;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        // Begun, then this process is started anew: it goes on looking.
        QVERIFY(tent.driver->save());
        tent.driver.reset();
        tent.open();
        tent.ac->refresh();
        QTRY_VERIFY(!tent.driver->on() && !tent.driver->unfinished() && !tent.driver->error().isEmpty());
        QVERIFY(tent.driver->error().contains("did not run"));
        QVERIFY(tent.cloud.on("my light") && tent.cloud.on("my air") && !tent.cloud.on("Grow Tool light"));
        QVERIFY(tent.notices.last().contains("did not run"));
    }

    void goingBackWithoutADeletedGroup() {
        // One is gone: ours stays on for its ports, the other goes.
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        tent.cloud.change("my air", "isExist", 0);   // deleted, but still in the answer
        tent.driver->giveBack();
        QTRY_VERIFY(!tent.driver->waiting());
        QVERIFY(!tent.driver->on() && tent.driver->error().contains("Grow Tool climate"));
        QVERIFY(tent.cloud.on("my light") && !tent.cloud.on("Grow Tool light") && tent.cloud.on("Grow Tool climate"));
        tent.cloud.drop("my air");
        for (int port = 1; port <= 4; ++port)
            QVERIFY(covered(tent.cloud.entries, port));
        // Both are gone: nothing is switched off.
        Tent bare;
        QVERIFY(bare.ready() && bare.take() && bare.driver->on());
        bare.cloud.drop("my air");
        bare.cloud.drop("my light");
        bare.driver->giveBack();
        QTRY_VERIFY(!bare.driver->waiting());
        QVERIFY(!bare.driver->on() && bare.cloud.on("Grow Tool light") && bare.cloud.on("Grow Tool climate"));
    }

    void oneGroupForAllPorts() {
        Tent tent;
        tent.cloud.entries = {};
        tent.cloud.put("all", 0, 0, true, window(3, 480, 1200, AutomationOff));
        tent.cloud.put("all", 0, 1, true, window(3, 1200, 480, AutomationOn, 7));
        tent.cloud.put("all", 0, 2, true, window(4 | 8, 0, 0, AutomationAuto, 6));   // the fan and port 4 in one rule
        tent.cloud.live = {"all"};
        QVERIFY(tent.ready() && tent.take());
        QTRY_VERIFY(!tent.driver->checking());
        QVERIFY2(tent.driver->on() && tent.driver->error().isEmpty(), qPrintable(tent.driver->error()));
        const QList<QJsonObject> air = tent.cloud.of("Grow Tool climate");
        QCOMPARE(air.size(), 3);
        QCOMPARE(num(air[2], "grouptDevType"), 8);
        QCOMPARE(tent.cloud.live, QSet<QString>({"Grow Tool light", "Grow Tool climate"}));
        tent.driver->giveBack();
        QTRY_VERIFY(!tent.driver->waiting() && !tent.driver->on());
        QCOMPARE(tent.cloud.live, QSet<QString>({"all"}));
    }

    void groupsOfTheSameNameAreRefused() {
        Tent tent;
        tent.cloud.put("my light", 5, 0, false, window(3, 960, 600, AutomationOn, 4));
        QVERIFY(tent.ready() && tent.take());
        QVERIFY(!tent.driver->on() && tent.driver->error().contains("Two of your groups") && tent.cloud.writes.isEmpty());
    }

    void aHalfDraggedValueWaits() {
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        QTRY_VERIFY(!tent.driver->checking());
        tent.driver->setDelays(400, 0, 30);
        tent.cloud.writes.clear();
        tent.plan->movePoint("hours", GrowPlan::Bloom, 0, 0, 24);
        tent.driver->tick();   // the look every five minutes falls into it
        QTest::qWait(100);
        QVERIFY(tent.cloud.writes.isEmpty());
        tent.plan->movePoint("hours", GrowPlan::Bloom, 0, 0, 12);
        QTest::qWait(600);
        QVERIFY(tent.cloud.writes.isEmpty());
        // An offline controller is left alone, and an asked for one says so.
        tent.cloud.online = false;
        tent.ac->refresh();
        QTRY_VERIFY(!tent.ac->controllers().first().toMap().value("online").toBool());
        tent.plan->setSetting("fanHighOn", 9);
        QTest::qWait(600);
        QVERIFY(tent.cloud.writes.isEmpty() && tent.driver->error().isEmpty());
        tent.driver->giveBack();
        QTRY_VERIFY(!tent.driver->waiting());
        QVERIFY(tent.driver->on() && tent.driver->error().contains("offline"));
    }

    void theRecorderDoesWhatTheWindowAsksFor() {
        Tent tent;
        QVERIFY(tent.ready());
        // The window: does not record, so it only asks.
        AcInfinity ac(&tent.store, tent.cloud.server.url());
        ac.setPollInterval(0);
        ac.start();
        Driver window(&ac, tent.plan.get(), tent.dir.path() + "/d.json", tent.dir.path() + "/backup");
        window.setDelays(50, 0, 60);
        window.setWriter([] { return false; });
        window.takeOver();
        QVERIFY(window.waiting());
        QTRY_VERIFY(tent.driver->on() && !tent.driver->waiting());
        QTRY_VERIFY(window.on() && !window.waiting());
        QCOMPARE(window.before(), QStringList({"my light", "my air"}));

        // The recorder is started anew the next day: it catches up at once.
        tent.notices.clear();
        tent.driver.reset();
        tent.plan->setSetting("fanHighOff", 7);
        tent.open();
        tent.ac->refresh();
        QTRY_COMPARE(tent.notices.size(), 1);
        QVERIFY(tent.notices.first().contains("7"));
    }

    // The rules taken along from the user's groups are those of this time, not
    // of an earlier one: port 4 may have a group of its own now, or none.
    void rulesOfAnEarlierTimeAreNotTakenAlong() {
        for (const bool ownGroup : {true, false}) {
            Tent tent;
            QVERIFY(tent.ready() && tent.take() && tent.driver->on());
            QCOMPARE(tent.cloud.of("Grow Tool climate").size(), 3);
            tent.driver->giveBack();
            QTRY_VERIFY(!tent.driver->waiting() && !tent.driver->on());
            for (int i = tent.cloud.entries.size() - 1; i >= 0; --i)
                if (nameOf(tent.cloud.entries[i]) == "my air" && num(tent.cloud.entries[i], "grouptDevType") == 8)
                    tent.cloud.entries.removeAt(i);
            if (ownGroup) {
                tent.cloud.put("my humidifier", 5, 0, true, window(8, 0, 0, AutomationAuto, 3));
                tent.cloud.live.insert("my humidifier");
            }
            tent.ac->refresh();
            QTRY_VERIFY(!tent.ac->busy());
            QVERIFY(tent.take());
            QTRY_VERIFY(!tent.driver->checking());
            QVERIFY2(tent.driver->on() && tent.driver->error().isEmpty(), qPrintable(tent.driver->error()));
            QCOMPARE(tent.cloud.of("Grow Tool climate").size(), 2);
            QCOMPARE(tent.cloud.on("my humidifier"), ownGroup);
            QVERIFY(tent.cloud.live.contains("Grow Tool climate"));
        }
        // Taken over once more while the plan runs: what it took along from a
        // group that is off, or deleted since, stays.
        for (const bool deleted : {false, true}) {
            Tent tent;
            QVERIFY(tent.ready() && tent.take() && tent.driver->on());
            QTRY_VERIFY(!tent.driver->checking());
            if (deleted)
                tent.cloud.drop("my air");
            tent.cloud.put("new light", 6, 0, true, window(3, 0, 0, AutomationOn, 5));
            tent.ac->refresh();
            QTRY_VERIFY(!tent.ac->busy());
            QVERIFY(tent.take());
            QVERIFY2(tent.driver->on() && tent.driver->error().isEmpty(), qPrintable(tent.driver->error()));
            QCOMPARE(tent.cloud.of("Grow Tool climate").size(), 3);
            QVERIFY(!tent.cloud.on("new light") && covered(tent.cloud.entries, 4));
        }
    }

    // The user runs port 4 for an hour by now, and the rule taken along ran it
    // all day: neither fits, so that is said before anything changes.
    void aRuleIsNotDroppedForAShorterOne() {
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        QTRY_VERIFY(!tent.driver->checking());
        tent.cloud.change("Grow Tool climate", "isOn", 0);
        tent.cloud.live.remove("Grow Tool climate");
        tent.cloud.put("an hour", 5, 0, true, window(8, 720, 780, AutomationOn, 3));
        tent.cloud.writes.clear();
        QVERIFY(tent.take());
        QVERIFY2(tent.driver->error().contains("an hour") && tent.driver->error().contains("my air"), qPrintable(tent.driver->error()));
        QVERIFY2(tent.cloud.writes.isEmpty(), qPrintable(tent.cloud.writes.join(',')));
        QCOMPARE(tent.cloud.of("Grow Tool climate").size(), 3);
    }

    // Window and recorder change places while something is being set: the one
    // that began it ends it, and the other waits.
    void onlyOneProcessSetsAtATime() {
        QStringList alone;
        {
            Tent tent;
            QVERIFY(tent.ready() && tent.take() && tent.driver->on());
            alone = tent.cloud.writes;
        }
        Tent tent;
        QVERIFY(tent.ready());
        AcInfinity ac(&tent.store, tent.cloud.server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_VERIFY(!ac.controllers().isEmpty() && !ac.busy());
        Driver recorder(&ac, tent.plan.get(), tent.dir.path() + "/d.json", tent.dir.path() + "/backup");
        recorder.setDelays(50, 0, 60);
        // Long enough that the other hears of the wish while it is carried out.
        tent.driver->setDelays(50, 60, 60);
        bool handed = false;
        recorder.setWriter([&handed] { return handed; });
        QTimer again;
        connect(&again, &QTimer::timeout, &recorder, &Driver::tick);
        again.start(20);
        tent.cloud.onWrite = [&](const QString &, QJsonArray &) {
            handed = true;
            tent.writer = false;
            return QByteArray();
        };
        tent.driver->takeOver();
        QTRY_VERIFY(!tent.driver->waiting());
        QTRY_VERIFY(recorder.on() && !recorder.waiting());
        QCOMPARE(tent.cloud.writes, alone);
        // And it is the other's turn now.
        recorder.giveBack();
        QTRY_VERIFY(!recorder.waiting() && !recorder.on());
        QVERIFY(tent.cloud.on("my light") && tent.cloud.on("my air"));
    }

    // What is needed for the way back is on the disk before a group goes off.
    void nothingGoesOffThatIsNotWrittenDown() {
        Tent tent;
        QVERIFY(tent.ready());
        QLockFile other(tent.dir.path() + "/d.json.lock");
        tent.cloud.onWrite = [&other](const QString &what, QJsonArray &) {
            if (what.startsWith("add") && !other.isLocked())
                other.tryLock(0);
            return QByteArray();
        };
        QVERIFY(tent.take());
        QVERIFY(other.isLocked());
        QVERIFY(!tent.driver->on() && !tent.driver->error().isEmpty());
        QVERIFY(!tent.cloud.writes.contains("off my light") && tent.cloud.on("my light") && tent.cloud.on("my air"));
        // From the very start: nothing at all is written.
        Tent locked;
        QVERIFY(locked.ready());
        QLockFile first(locked.dir.path() + "/d.json.lock");
        QVERIFY(first.tryLock(0));
        QVERIFY(locked.take());
        QVERIFY(!locked.driver->on() && !locked.driver->unfinished() && !locked.driver->error().isEmpty());
        QVERIFY(locked.cloud.writes.isEmpty());
    }

    // Ended between switching our group off and on again: when the plan cannot
    // go on after the start, the user's groups run.
    void aChangeCutOffByTheEndOfTheProgram() {
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        QTRY_VERIFY(!tent.driver->checking());
        tent.driver.reset();
        tent.cloud.change("Grow Tool light", "isOn", 0);
        tent.cloud.live.remove("Grow Tool light");
        tent.cloud.onWrite = [](const QString &what, QJsonArray &) {
            return what == "on Grow Tool light" ? QByteArray(R"({"code":500,"msg":"no"})") : QByteArray();
        };
        tent.open();
        tent.ac->refresh();
        QTRY_VERIFY(!tent.driver->on() && !tent.driver->unfinished());
        QVERIFY(tent.cloud.on("my light") && tent.cloud.on("my air"));
        QVERIFY(tent.driver->error().contains("did not take"));
    }

    // What was shown is what is done: other groups or another controller than
    // that are not touched.
    void onlyWhatWasShownIsTakenOver() {
        Tent tent;
        QVERIFY(tent.ready());
        tent.cloud.change("my air", "isOn", 0);
        tent.cloud.live.remove("my air");
        tent.cloud.put("surprise", 6, 0, true, window(4, 0, 0, AutomationOn, 5));
        QVERIFY(tent.take());
        QVERIFY(!tent.driver->on() && !tent.driver->unfinished() && tent.cloud.writes.isEmpty());
        QVERIFY2(tent.driver->error().contains("surprise"), qPrintable(tent.driver->error()));
        // Looked at again, it is fine.
        tent.ac->refresh();
        QTRY_VERIFY(!tent.ac->busy() && tent.driver->preview().value("switchOff").toStringList().contains("surprise"));
        QVERIFY(tent.take());
        QVERIFY2(tent.driver->on(), qPrintable(tent.driver->error()));

        // One that is switched on while the plan is being set.
        Tent busy;
        QVERIFY(busy.ready());
        busy.cloud.onWrite = [&busy](const QString &what, QJsonArray &) {
            if (what == "add Grow Tool climate")
                busy.cloud.change("old", "isOn", 1);
            return QByteArray();
        };
        QVERIFY(busy.take());
        QTRY_VERIFY(!busy.driver->unfinished());
        QVERIFY(!busy.driver->on() && busy.driver->error().contains("changed elsewhere"));
        QVERIFY(!busy.cloud.writes.contains("off old") && busy.cloud.on("old"));

        Tent moved;
        moved.driver.reset();
        QFile file(moved.dir.path() + "/d.json");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(R"({"request": "take", "asked": {"controller": "99", "groups": ["my light", "my air"]}})");
        file.close();
        moved.open();
        QVERIFY(moved.ready());
        QTRY_VERIFY(!moved.driver->waiting());
        QVERIFY(!moved.driver->on() && !moved.driver->error().isEmpty() && moved.cloud.writes.isEmpty());
    }

    // Asked to go back, and cut off halfway: that is no place to stay, and the
    // plan must not come back by itself either.
    void goingBackHalfwayGoesOn() {
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        QTRY_VERIFY(!tent.driver->checking());
        tent.cloud.writes.clear();
        tent.cloud.onWrite = [](const QString &what, QJsonArray &) {
            return what == "on my light" ? QByteArray(R"({"code":500,"msg":"no"})") : QByteArray();
        };
        tent.driver->giveBack();
        QTRY_VERIFY(!tent.driver->waiting());
        QVERIFY(!tent.cloud.on("Grow Tool light") && !tent.cloud.on("my light"));
        QVERIFY(!tent.driver->error().isEmpty());
        QVERIFY(tent.driver->unfinished() && !tent.driver->on());
        QVERIFY(tent.driver->before().contains("my light"));
        // Also over a restart, and without anybody pressing anything.
        tent.driver.reset();
        tent.open();
        QVERIFY(tent.driver->unfinished());
        tent.cloud.onWrite = nullptr;
        tent.ac->refresh();
        QTRY_VERIFY(!tent.driver->unfinished());
        QCOMPARE(tent.cloud.live, QSet<QString>({"my light", "my air"}));
        QVERIFY(!tent.driver->on() && !tent.cloud.on("Grow Tool light") && !tent.cloud.on("Grow Tool climate"));
        // Done as asked for: what went wrong on the way is over.
        QCOMPARE(tent.driver->error(), QString());
        QVERIFY2(tent.notices.last().contains("set the controller again"), qPrintable(tent.notices.last()));
    }

    // What the button would refuse is said before it is pressed.
    void anOfflineControllerIsSaidBefore() {
        Tent tent;
        tent.cloud.online = false;
        QVERIFY(tent.ready());
        QTRY_VERIFY(tent.ac->controllers().value(0).toMap().value("automationsKnown").toBool());
        const QVariantMap preview = tent.driver->preview();
        QVERIFY(!preview.value("ready").toBool());
        QCOMPARE(preview.value("why").toString(), QString("The controller is offline."));
    }

    // An answer without the groups that ought to be there is asked for twice.
    void anEmptyAnswerIsNoWayBack() {
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        QTRY_VERIFY(!tent.driver->checking());
        const auto answer = tent.cloud.server.handler;
        int empty = 1;
        tent.cloud.server.handler = [&, answer](const FakeServer::Request &r) {
            return r.path.endsWith("/getGroups") && empty-- > 0 ? QByteArray(R"({"code":200,"data":[]})") : answer(r);
        };
        tent.driver->giveBack();
        QTRY_VERIFY(!tent.driver->waiting());
        QVERIFY(!tent.driver->on() && tent.cloud.on("my light") && tent.cloud.on("my air") && !tent.cloud.on("Grow Tool light"));
        // Empty for good: it does not say that the user's groups run again.
        {
            Tent none;
            QVERIFY(none.ready() && none.take() && none.driver->on());
            none.cloud.entries = {};
            none.driver->giveBack();
            QTRY_VERIFY(!none.driver->waiting());
            QVERIFY(!none.driver->on() && none.driver->error().contains("my light"));
            QVERIFY(!none.notices.last().contains("set the controller again"));
        }
        // The same while the plan runs: ours are not made anew.
        QVERIFY(tent.take() && tent.driver->on());
        QTRY_VERIFY(!tent.driver->checking());
        tent.cloud.writes.clear();
        empty = 1;
        tent.driver->tick();
        QTest::qWait(200);
        QVERIFY2(tent.cloud.writes.isEmpty(), qPrintable(tent.cloud.writes.join(',')));
    }

    // The user's group got another name in the phone app meanwhile.
    void aRenamedGroupComesBack() {
        Tent tent;
        QVERIFY(tent.ready() && tent.take() && tent.driver->on());
        QTRY_VERIFY(!tent.driver->checking());
        tent.driver.reset();   // also over a restart
        tent.open();
        tent.cloud.change("my light", "advName", "summer light");
        tent.cloud.put("my light", 7, 0, false, window(3, 0, 0, AutomationOn, 1));   // the name is used again
        tent.driver->giveBack();
        QTRY_VERIFY(!tent.driver->waiting() && !tent.driver->on());
        QVERIFY2(tent.driver->error().isEmpty(), qPrintable(tent.driver->error()));
        QVERIFY(!tent.cloud.on("my light"));
        QVERIFY(tent.cloud.on("summer light") && tent.cloud.on("my air") && !tent.cloud.on("Grow Tool light"));
    }

    // The cloud took a new entry, but shows it only a little later.
    void aLateAnswerAddsNothingTwice() {
        Tent tent;
        QVERIFY(tent.ready());
        const auto answer = tent.cloud.server.handler;
        QByteArray before;
        int late = 0;
        tent.cloud.server.handler = [&, answer](const FakeServer::Request &r) {
            const QByteArray now = answer(r);
            if (r.path.endsWith("/addGroups") && late == 0)
                late = 1;
            if (!r.path.endsWith("/getGroups"))
                return now;
            if (late == 1 || late == 2) {
                ++late;
                return before;
            }
            return before = now;
        };
        QVERIFY(tent.take());
        QVERIFY2(tent.driver->on(), qPrintable(tent.driver->error()));
        QCOMPARE(tent.cloud.writes.count("add Grow Tool light"), 2);   // its two windows
    }

    // F-025 of the review for 0.16.0: also when nothing had to be written.
    void theControllerIsKnownWhenNothingHadToChange() {
        Tent t;
        QVERIFY(t.ready() && t.take() && t.driver->on());
        qsizetype before = 0;
        // A computer set up anew, twice: the first time the rules taken along
        // from the user's groups still go.
        for (int round = 0; round < 2; ++round) {
            t.driver.reset();
            QVERIFY(QFile::remove(t.dir.path() + "/d.json"));
            t.open();
            before = t.cloud.writes.size();
            QVERIFY(t.take() && t.driver->on());
        }
        QCOMPARE(t.cloud.writes.size(), before);
        QTRY_VERIFY(QFile::exists(t.dir.path() + "/d.json"));
        t.driver.reset();   // writes what is pending
        QFile file(t.dir.path() + "/d.json");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!QJsonDocument::fromJson(file.readAll()).object().value("controller").toString().isEmpty());
    }
};

QTEST_GUILESS_MAIN(DriveTests)
#include "drive_tests.moc"
