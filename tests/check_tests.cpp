// The short looks at the tent that the phone takes in the background
// (tentcheck.h): each one is a process of its own, so each one here is made
// anew from the files the one before left.

#include <QDirIterator>
#include <QtTest>

#include "fakecloud.h"
#include "history.h"
#include "secretstore.h"
#include "tentcheck.h"

namespace {

constexpr qint64 Minute = 60000;

struct Notice { QString key, title, body; };

// The tent as the cloud and the gateway tell it, and a phone's files.
struct Tent {
    FakeCloud::Cloud cloud;
    FakeServer gateway;
    QTemporaryDir dir;
    MemoryStore store;
    // Now, and how it was so many minutes ago; NaN: the cloud has nothing.
    double temperature = 25, humidity = 55;
    std::function<QPair<double, double>(int minutesAgo)> before = [this](int) { return qMakePair(temperature, humidity); };
    bool history = true, reachable = true, atHome = true, controller = true;
    QMap<int, int> soil{{1, 50}, {2, 50}};
    QMap<int, int> battery;   // bars; 5 without an entry
    QList<Notice> notices;
    bool shows = true;   // Android lets notices out

    Tent() {
        cloud.furnish();
        store.write("acinfinity-token", "tok");
        const auto answer = cloud.server.handler;
        cloud.server.handler = [this, answer](const FakeServer::Request &r) -> QByteArray {
            if (!reachable)
                return FakeServer::Drop;
            if (r.path == "/api/user/devInfoListAll" && !controller)
                return R"({"code":200,"data":[]})";
            if (r.path == "/api/user/devInfoListAll")
                return QJsonDocument(QJsonObject{{"code", 200}, {"data", QJsonArray{QJsonObject{
                    {"devId", "77"}, {"devName", "Tent"}, {"devType", 11}, {"online", cloud.online ? 1 : 0}, {"temperature", qRound(temperature * 100)},
                    {"humidity", qRound(humidity * 100)}, {"deviceInfo", QJsonObject{{"ports", QJsonArray{}}}}}}}}).toJson();
            if (r.path == "/api/log/dataPage")
                return history ? rows(r) : FakeServer::Drop;
            return answer(r);
        };
        gateway.handler = [this](const FakeServer::Request &) -> QByteArray {
            if (!atHome)
                return FakeServer::Drop;
            QJsonArray list;
            for (auto it = soil.cbegin(); it != soil.cend(); ++it)
                list.append(QJsonObject{{"channel", QString::number(it.key())}, {"name", it.key() == 1 ? "Left" : "Right"},
                                        {"battery", QString::number(battery.value(it.key(), 5))}, {"humidity", QString::number(it.value()) + '%'}});
            return QJsonDocument(QJsonObject{{"ch_soil", list}}).toJson();
        };
        // Written, not set: an Ecowitt would ask the gateway at once, and that
        // request could still come in while a test counts them.
        write("e.json", {{"ecowittHost", gateway.host()}});
    }

    // A reading a minute, newest first, as the real one answers.
    QByteArray rows(const FakeServer::Request &r) const {
        const QUrlQuery query(QString::fromLatin1(r.query));
        const qint64 newest = query.queryItemValue("time").toLongLong(), oldest = query.queryItemValue("endTime").toLongLong();
        QJsonArray list;
        for (int ago = 0; ago < 24 * 60; ++ago) {
            const qint64 time = QDateTime::currentSecsSinceEpoch() - ago * 60;
            const auto [t, h] = before(ago);
            if (time <= newest && time >= oldest && std::isfinite(t))
                list.append(QJsonObject{{"createTime", time}, {"temperature", qRound(t * 100)}, {"humidity", qRound(h * 100)}});
        }
        return QJsonDocument(QJsonObject{{"code", 200}, {"data", QJsonObject{{"rows", list}}}}).toJson();
    }
    QString file(const char *name) const { return dir.path() + '/' + QLatin1String(name); }
    QJsonObject json(const char *name) const {
        QFile f(file(name));
        return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object() : QJsonObject();
    }
    void write(const char *name, const QJsonObject &object) const {
        QFile f(file(name));
        QVERIFY(f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(object).toJson()) > 0);
    }
    void set(const std::function<void(Alerts &)> &how) const {
        Alerts alerts(file("a.json"), file("sent.json"));
        how(alerts);
        QVERIFY(alerts.save());
    }
    // As if the looks so far had been longer ago: moves every time in the files.
    void later(int minutes) const {
        const auto older = [&](const QJsonValue &time) { return time.toDouble() - minutes * double(Minute); };
        QJsonObject sent = json("sent.json"), check = json("check.json");
        for (auto it = sent.begin(); it != sent.end(); ++it)
            it.value() = older(it.value());
        if (check.value("missingSince").toDouble() > 0)
            check.insert("missingSince", older(check.value("missingSince")));
        const auto pair = [&](const QJsonValue &v) { return QJsonArray{older(v.toArray().at(0)), v.toArray().at(1)}; };
        for (const char *key : {"temperature", "humidity"})
            if (check.contains(QLatin1String(key)))
                check.insert(QLatin1String(key), pair(check.value(QLatin1String(key))));
        QJsonObject cells = check.value("battery").toObject();
        for (auto it = cells.begin(); it != cells.end(); ++it)
            it.value() = pair(it.value());
        if (!cells.isEmpty())
            check.insert("battery", cells);
        QJsonObject pots = check.value("soil").toObject();
        for (auto it = pots.begin(); it != pots.end(); ++it)
            it.value() = pair(it.value());
        if (!pots.isEmpty())
            check.insert("soil", pots);
        QJsonArray looks;
        for (const QJsonValue &look : check.value("looks").toArray())
            looks << QJsonArray{older(look.toArray().at(0)), look.toArray().at(1), look.toArray().at(2)};
        check.insert("looks", looks);
        if (!sent.isEmpty())
            write("sent.json", sent);
        write("check.json", check);
    }
    // One look, in a process that begins and ends with it. Returns the
    // notices it brought: their keys.
    QStringList look() {
        const int had = int(notices.size());
        AcInfinity ac(&store, cloud.server.url());
        Ecowitt eco(file("e.json"));
        Alerts alerts(file("a.json"), file("sent.json"));
        alerts.setSender([this](const QString &title, const QString &body, bool, const QString &key) {
            if (shows)
                notices << Notice{key, title, body};
            return shows;
        });
        TentCheck check(ac, eco, alerts, file("check.json"));
        int done = 0;
        check.start([&] { ++done; });
        if (done != 0)
            qFatal("done before start() returned");
        if (!QTest::qWaitFor([&] { return done > 0; }, 20000))
            qFatal("the look does not end");
        QTest::qWait(20);
        if (done != 1)
            qFatal("done more than once");
        QStringList keys;
        for (int i = had; i < notices.size(); ++i)
            keys << notices[i].key;
        keys.sort();
        return keys;
    }
    bool askedForHistory() const {
        return std::any_of(cloud.server.requests.cbegin(), cloud.server.requests.cend(),
                           [](const FakeServer::Request &r) { return r.path == "/api/log/dataPage"; });
    }
};

}

class CheckTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English)); }

    // M1: one look of a new process is enough for what has lasted.
    void whatLastsIsToldInOneLook() {
        Tent tent;
        tent.temperature = 31;
        QCOMPARE(tent.look(), QStringList{"warm"});
        QCOMPARE(tent.notices[0].title, QString("Too warm in the tent"));
        QVERIFY2(tent.notices[0].body.contains("31.0") && tent.notices[0].body.contains("30.0"), qPrintable(tent.notices[0].body));
    }

    void coldAndHumid() {
        Tent tent;
        tent.temperature = 14;
        tent.humidity = 85;
        QCOMPARE(tent.look(), (QStringList{"cold", "humid"}));
    }

    // M1: a door left open is none, in however many looks.
    void aShortOneIsNotTold() {
        Tent tent;
        tent.temperature = 31;
        tent.before = [](int ago) { return qMakePair(ago < 4 ? 31.0 : 25.0, 55.0); };
        QVERIFY(tent.look().isEmpty());
        QVERIFY(tent.askedForHistory());
        tent.later(15);
        tent.before = [](int ago) { return qMakePair(ago < 4 || (ago > 14 && ago < 19) ? 31.0 : 25.0, 55.0); };
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        tent.before = [](int ago) { return qMakePair(ago < 16 ? 31.0 : 25.0, 55.0); };
        QCOMPARE(tent.look(), QStringList{"warm"});
    }

    // Nothing off: one question to the cloud, not two.
    void theHistoryIsAskedOnlyWhenItMatters() {
        Tent tent;
        QVERIFY(tent.look().isEmpty());
        QVERIFY(!tent.askedForHistory());
        QCOMPARE(tent.cloud.server.requests.size(), 1);
        // What is not wanted is not off.
        tent.set([](Alerts &a) { a.setWatched("warm", false); });
        tent.temperature = 31;
        QVERIFY(tent.look().isEmpty());
        QVERIFY(!tent.askedForHistory());
    }

    // M1: without the cloud's history two looks a quarter of an hour apart must agree.
    void withoutHistoryTwoLooksDecide() {
        Tent tent;
        tent.history = false;
        tent.temperature = 31;
        QVERIFY(tent.look().isEmpty());
        tent.later(3);   // too soon to say that it lasts
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QCOMPARE(tent.look(), QStringList{"warm"});

        Tent other;
        other.history = false;
        other.temperature = 31;
        QVERIFY(other.look().isEmpty());
        other.later(90);   // so long ago that it says nothing about since when
        QVERIFY(other.look().isEmpty());
        other.later(15);
        other.temperature = 25;
        QVERIFY(other.look().isEmpty());
        other.later(15);
        other.temperature = 31;
        QVERIFY(other.look().isEmpty());
    }

    // The cloud answers, but its minutes end a while ago: as good as none, for the time after.
    void aLateHistoryIsMadeUpByTheLookBefore() {
        for (const int lag : {35, 24 * 60}) {
            Tent tent;
            tent.temperature = 31;
            tent.before = [lag](int ago) { return qMakePair(ago < lag ? qQNaN() : 25.0, 55.0); };
            QVERIFY(tent.look().isEmpty());
            tent.later(15);
            QCOMPARE(tent.look(), QStringList{"warm"});
        }
        // A minute long past is no sign of life for those after it.
        Tent gone;
        gone.cloud.online = false;
        gone.before = [](int ago) { return qMakePair(ago < 22 ? qQNaN() : 25.0, 55.0); };
        QVERIFY(gone.look().isEmpty());
        gone.later(25);
        gone.before = [](int ago) { return qMakePair(ago < 37 ? qQNaN() : 25.0, 55.0); };
        QCOMPARE(gone.look(), QStringList{"missing"});
    }

    // M2
    void aControllerThatIsGoneIsTold() {
        Tent tent;
        tent.cloud.online = false;
        tent.before = [](int ago) { return qMakePair(ago < 20 ? qQNaN() : 25.0, 55.0); };
        QVERIFY(tent.look().isEmpty());   // not for long enough yet
        tent.later(30);
        tent.before = [](int ago) { return qMakePair(ago < 50 ? qQNaN() : 25.0, 55.0); };
        QCOMPARE(tent.look(), QStringList{"missing"});
        QCOMPARE(tent.notices[0].title, QString("Tent controller offline"));
        tent.later(15);
        QVERIFY(tent.look().isEmpty());
    }

    // It has only just gone, and the cloud's minutes are late or none: that is no half hour.
    void aControllerThatHasJustGoneIsNotTold() {
        for (const int lag : {40, 24 * 60}) {
            Tent tent;
            QVERIFY(tent.look().isEmpty());
            tent.later(15);
            tent.cloud.online = false;
            tent.before = [lag](int ago) { return qMakePair(ago < lag ? qQNaN() : 25.0, 55.0); };
            QVERIFY(tent.look().isEmpty());
            tent.later(15);
            QVERIFY(tent.look().isEmpty());   // a quarter of an hour is not half of one
            tent.later(15);
            QCOMPARE(tent.look(), QStringList{"missing"});
        }
    }

    // M2: nothing is known of the time before, so half an hour of looks must agree.
    void aControllerThatIsGoneWithoutHistory() {
        for (const bool listed : {true, false}) {
            Tent tent;
            tent.history = false;
            tent.cloud.online = false;
            tent.controller = listed;   // or the account does not have it any more
            QVERIFY(tent.look().isEmpty());
            tent.later(15);
            QVERIFY(tent.look().isEmpty());
            tent.later(15);
            QCOMPARE(tent.look(), QStringList{"missing"});
        }
        // What it said before it went is no sign of life since.
        Tent tent;
        tent.history = false;
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        tent.cloud.online = false;
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QCOMPARE(tent.look(), QStringList{"missing"});
    }

    // M2: a phone without a connection knows nothing about the controller.
    void aPhoneWithoutConnectionIsQuiet() {
        Tent tent;
        tent.reachable = tent.atHome = false;
        tent.set([](Alerts &a) { a.setSoilBelow(1, 60); });
        for (int i = 0; i < 6; ++i) {
            QVERIFY(tent.look().isEmpty());
            tent.later(15);
        }
        // Nor does it take back what was so before: it had been warm, was told, and still is.
        Tent warm;
        warm.temperature = 31;
        QCOMPARE(warm.look(), QStringList{"warm"});
        warm.later(15);
        warm.reachable = false;
        QVERIFY(warm.look().isEmpty());
        warm.later(15);
        warm.reachable = true;
        QVERIFY(warm.look().isEmpty());
        // Offline looks in between do not make up half an hour either.
        Tent gone;
        gone.history = false;
        gone.reachable = false;
        QVERIFY(gone.look().isEmpty());
        gone.later(60);
        gone.reachable = true;
        gone.cloud.online = false;
        QVERIFY(gone.look().isEmpty());
    }

    void signedOutIsQuiet() {
        Tent tent;
        tent.store.m_values.clear();
        tent.temperature = 40;
        QVERIFY(tent.look().isEmpty());
        tent.later(60);
        QVERIFY(tent.look().isEmpty());
        QVERIFY(tent.cloud.server.requests.isEmpty());
    }

    // M3
    void waterIsAskedForAfterTwoLooksAtHome() {
        Tent tent;
        tent.soil = {{1, 20}, {2, 20}};
        QVERIFY(tent.look().isEmpty());
        QVERIFY(tent.gateway.requests.isEmpty());   // no limit: the gateway is left alone
        tent.set([](Alerts &a) { a.setSoilBelow(1, 30); });
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QCOMPARE(tent.look(), QStringList{"soil:1"});
        QVERIFY2(tent.notices[0].body.contains("Left") && tent.notices[0].body.contains("20"), qPrintable(tent.notices[0].body));
        tent.later(15);
        QVERIFY(tent.look().isEmpty());
        // Watered, and dry again.
        tent.later(15);
        tent.soil[1] = 60;
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        tent.soil[1] = 20;
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QCOMPARE(tent.look(), QStringList{"soil:1"});
    }

    // The battery has no history either: low in two looks, then once a week.
    void aLowBatteryIsToldAfterTwoLooks() {
        Tent tent;
        tent.battery = {{1, 1}};
        tent.set([](Alerts &a) { a.setSoilBelow(1, 30); });
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QCOMPARE(tent.look(), QStringList{"battery:1"});
        QVERIFY2(tent.notices[0].body.contains("Left"), qPrintable(tent.notices[0].body));
        tent.later(2 * 24 * 60);
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QVERIFY(tent.look().isEmpty());
        tent.later(6 * 24 * 60);
        tent.look();
        tent.later(15);
        tent.look();
        QCOMPARE(tent.notices.size(), 2);
    }

    // A single low reading says nothing yet.
    void aBatteryLowOnceIsNotTold() {
        Tent tent;
        tent.set([](Alerts &a) { a.setSoilBelow(1, 30); });
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        tent.battery = {{1, 1}};
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        tent.battery = {{1, 5}};
        QVERIFY(tent.look().isEmpty());
    }

    // Each look is a process of its own: that the gateway counts bars, and 0 is
    // empty, was learned from the other pot and still counts without it.
    void anEmptyBatteryStaysALowOne() {
        Tent tent;
        tent.battery = {{1, 1}};
        tent.set([](Alerts &a) { a.setSoilBelow(1, 30); });
        tent.look();
        tent.later(15);
        QCOMPARE(tent.look(), QStringList{"battery:1"});
        tent.soil = {{1, 50}};
        tent.battery = {{1, 0}};
        tent.later(15);
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QVERIFY(tent.look().isEmpty());
        QVERIFY(tent.json("sent.json").contains("battery:1"));
        tent.later(8 * 24 * 60);
        tent.look();
        tent.later(15);
        tent.look();
        QCOMPARE(tent.notices.size(), 2);
    }

    // Another gateway has other sensors on the same channels: what was seen and
    // told of the ones before says nothing of them.
    void anotherGatewayBeginsAnew() {
        Tent tent;
        tent.soil[1] = 20;
        tent.battery = {{1, 1}};
        tent.set([](Alerts &a) { a.setSoilBelow(1, 30); });
        tent.look();
        tent.later(15);
        QCOMPARE(tent.look(), (QStringList{"battery:1", "soil:1"}));
        FakeServer other;
        other.handler = tent.gateway.handler;
        tent.write("e.json", {{"ecowittHost", other.host()}});
        tent.later(15);
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QCOMPARE(tent.look(), (QStringList{"battery:1", "soil:1"}));
        tent.later(15);
        QVERIFY(tent.look().isEmpty());
    }

    // As the card says: only a pot with a limit.
    void aPotWithoutALimitKeepsItsBatteryToItself() {
        Tent tent;
        tent.battery = {{2, 1}};
        tent.set([](Alerts &a) { a.setSoilBelow(1, 30); });
        tent.look();
        tent.later(15);
        QVERIFY(tent.look().isEmpty());
        tent.set([](Alerts &a) { a.setSoilBelow(2, 30); });
        tent.later(15);
        tent.look();
        tent.later(15);
        tent.look();
        QCOMPARE(tent.notices.size(), 1);
    }

    // For the pots alone the cloud is not asked, whether it would answer or not.
    void thePotsNeedNoCloud() {
        Tent tent;
        tent.soil[1] = 20;
        tent.set([](Alerts &a) { a.setEnabled(false); a.setSoilBelow(1, 30); });
        QVERIFY(tent.look().isEmpty());
        tent.later(15);
        QCOMPARE(tent.look(), QStringList{"soil:1"});
        QVERIFY(tent.cloud.server.requests.isEmpty());
        QVERIFY(!tent.gateway.requests.isEmpty());
        // Not asked is not unanswered.
        QCOMPARE(TentCheck::lately(tent.file("check.json")).value("reached").toBool(), true);
    }

    void awayFromHomeThePotsAreQuiet() {
        Tent tent;
        tent.set([](Alerts &a) { a.setSoilBelow(1, 30); });
        tent.soil[1] = 20;
        QVERIFY(tent.look().isEmpty());
        tent.atHome = false;
        for (int i = 0; i < 5; ++i) {   // also no word of a silent sensor
            tent.later(15);
            QVERIFY(tent.look().isEmpty());
        }
        tent.atHome = true;
        tent.later(50 * 60);   // the look at home was too long ago
        QVERIFY(tent.look().isEmpty());
        tent.later(26 * 60);   // Android may leave a day in between
        QCOMPARE(tent.look(), QStringList{"soil:1"});
    }

    // M4
    void onceADayAndAnewWhenItWasOver() {
        Tent tent;
        tent.temperature = 31;
        QCOMPARE(tent.look(), QStringList{"warm"});
        for (int i = 0; i < 4; ++i) {
            tent.later(15);
            QVERIFY(tent.look().isEmpty());
        }
        tent.later(23 * 60 - 1);
        QVERIFY(tent.look().isEmpty());
        tent.later(2);
        QCOMPARE(tent.look(), QStringList{"warm"});
        // Over at a look, and then again.
        tent.later(60);
        tent.temperature = 25;
        QVERIFY(tent.look().isEmpty());
        tent.later(60);
        tent.temperature = 31;
        QCOMPARE(tent.look(), QStringList{"warm"});
        // Over between two looks: the history knows.
        tent.later(60);
        tent.before = [](int ago) { return qMakePair(ago < 14 ? 31.0 : 25.0, 55.0); };
        QCOMPARE(tent.look(), QStringList{"warm"});
        // That it was fine before the notice does not take it back.
        tent.later(5);
        tent.before = [](int ago) { return qMakePair(ago < 19 ? 31.0 : 25.0, 55.0); };
        QVERIFY(tent.look().isEmpty());
    }

    void whatAndroidHoldsBackIsTriedAgain() {
        Tent tent;
        tent.temperature = 31;
        tent.shows = false;
        QVERIFY(tent.look().isEmpty());
        tent.shows = true;
        tent.later(15);
        QCOMPARE(tent.look(), QStringList{"warm"});
    }

    // M5
    void eachKindHasItsOwnSwitch() {
        Tent tent;
        tent.temperature = 14;
        tent.humidity = 85;
        tent.soil[1] = 20;
        tent.set([](Alerts &a) { a.setSoilBelow(1, 30); a.setWatched("humid", false); a.setWatched("soil", false); });
        QCOMPARE(tent.look(), QStringList{"cold"});
        QVERIFY(tent.gateway.requests.isEmpty());
        tent.set([](Alerts &a) { a.setWatched("humid", true); a.setWatched("cold", false); a.setWatched("missing", false); });
        tent.later(15);
        QCOMPARE(tent.look(), QStringList{"humid"});
        tent.cloud.online = false;
        tent.before = [](int) { return qMakePair(qQNaN(), qQNaN()); };
        tent.later(60);
        QVERIFY(tent.look().isEmpty());
        // On the desktop one switch is for all four; one of them alone can be on after it.
        tent.set([](Alerts &a) { a.setEnabled(false); });
        const auto watched = [&] { return Alerts(tent.file("a.json"), tent.file("sent.json")).watched(); };
        for (const char *kind : {"warm", "cold", "humid", "missing", "soil"})
            QCOMPARE(watched().value(QLatin1String(kind)).toBool(), false);
        tent.set([](Alerts &a) { a.setWatched("missing", true); a.setWatched("nonsense", true); });
        QCOMPARE(watched(), (QVariantMap{{"warm", false}, {"cold", false}, {"humid", false}, {"missing", true}, {"soil", false}}));
        tent.later(60);
        QCOMPARE(tent.look(), QStringList{"missing"});
    }

    // M6: it only reads, and the history is not its business.
    void aLookChangesNothingButItsOwnFiles() {
        Tent tent;
        tent.temperature = 31;
        tent.set([](Alerts &a) { a.setSoilBelow(1, 60); });
        QTemporaryDir data;
        History open(data.path());   // the app is open and writes
        QTRY_VERIFY(open.writer());
        const auto read = [&](const char *name) { QFile f(tent.file(name)); return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray(); };
        const QByteArray settings = read("a.json"), sensors = read("e.json");
        QVERIFY(!settings.isEmpty() && !sensors.isEmpty());
        QCOMPARE(tent.look(), QStringList{"warm"});
        QVERIFY(open.writer());
        QVERIFY(tent.cloud.writes.isEmpty());
        QVERIFY(!tent.cloud.server.requests.isEmpty());
        for (const FakeServer::Request &r : std::as_const(tent.cloud.server.requests))
            QVERIFY2(r.path == "/api/user/devInfoListAll" || r.path == "/api/log/dataPage", r.path);
        QStringList files;
        for (QDirIterator it(tent.dir.path(), QDir::Files); it.hasNext();)
            files << QFileInfo(it.next()).fileName();
        files.removeAll("a.json.lock");
        files.sort();
        QCOMPARE(files, (QStringList{"a.json", "check.json", "e.json", "sent.json"}));
        QCOMPARE(read("a.json"), settings);
        QCOMPARE(read("e.json"), sensors);
    }

    void anExpiredTokenIsRenewed() {
        Tent tent;
        tent.temperature = 31;
        tent.store.write("acinfinity-email", "a@b.c");
        tent.store.write("acinfinity-password", "x");
        const auto answer = tent.cloud.server.handler;
        tent.cloud.server.handler = [answer](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/appUserLogin")
                return R"({"code":200,"data":{"appId":"new"}})";
            return r.headers.value("token") == "new" ? answer(r) : QByteArray(R"({"code":10001,"msg":"expired"})");
        };
        QCOMPARE(tent.look(), QStringList{"warm"});
        QCOMPARE(tent.store.read("acinfinity-token"), QString("new"));
    }

    // For the setup page: how often there was a look lately.
    void theLooksAreCounted() {
        Tent tent;
        QVERIFY(TentCheck::lately(tent.file("check.json")).isEmpty());
        for (const int pause : {15, 40, 15}) {
            tent.look();
            tent.later(pause);
        }
        QVariantMap lately = TentCheck::lately(tent.file("check.json"));
        QCOMPARE(lately.value("count").toInt(), 3);
        QCOMPARE(lately.value("longest").toInt(), 40);
        QCOMPARE(lately.value("reached").toBool(), true);
        QVERIFY(qAbs(QDateTime::currentMSecsSinceEpoch() - 15 * Minute - lately.value("last").toDouble()) < 60000);
        tent.reachable = false;
        tent.look();
        lately = TentCheck::lately(tent.file("check.json"));
        QCOMPARE(lately.value("count").toInt(), 4);
        QCOMPARE(lately.value("reached").toBool(), false);
        // Switched off for days: that is no pause between two looks.
        tent.later(3 * 24 * 60);
        tent.look();
        tent.later(10);
        tent.look();
        lately = TentCheck::lately(tent.file("check.json"));
        QCOMPARE(lately.value("count").toInt(), 2);
        QCOMPARE(lately.value("longest").toInt(), 10);
        tent.later(8 * 24 * 60);
        tent.look();
        QCOMPARE(tent.json("check.json").value("looks").toArray().size(), 1);   // the old ones are gone
    }

    // A damaged file of the looks is as good as none.
    void aDamagedFileDoesNotStopTheLooks() {
        for (const QByteArray &junk : {QByteArray("{\"looks\": 5, \"temperature\": [\"x\"], \"soil\": [], \"missingSince\": \"y\"}"), QByteArray("\x01\x02"), QByteArray()}) {
            Tent tent;
            QFile f(tent.file("check.json"));
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(junk) == junk.size());
            f.close();
            tent.temperature = 31;
            QCOMPARE(tent.look(), QStringList{"warm"});
            QCOMPARE(TentCheck::lately(tent.file("check.json")).value("count").toInt(), 1);
        }
    }
};

QTEST_GUILESS_MAIN(CheckTests)
#include "check_tests.moc"
