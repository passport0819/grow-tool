// What a review of the photos and of the rearranged pages found (0.14.0,
// 26.12.2026), one test each. The one on the tent's leaf VPD is in layout_tests.

#include <QCryptographicHash>
#include <QImage>
#include <QJsonArray>
#include <QProcess>
#include <QScopeGuard>
#include <QTimeZone>
#include <csignal>
#include <sys/resource.h>

#include "alerts.h"
#include "exporter.h"
#include "fakeserver.h"
#include "photos.h"
#include "platform.h"
#include "planwindow.h"

namespace {

// Photos as they lie on the disk, without a phone.
struct PhotoStore {
    struct Entry { int number; QDateTime time; QString state = "plant"; bool byUser = false; };
    QTemporaryDir dir;
    QString path() const { return dir.path() + "/photos"; }
    static QString idOf(int number) {
        return QString::fromLatin1(QCryptographicHash::hash(QByteArray::number(number), QCryptographicHash::Sha256).toHex());
    }
    bool has(int number) const { return QFile::exists(path() + '/' + idOf(number) + ".jpg") && QFile::exists(path() + '/' + idOf(number) + "-small.jpg"); }
    void write(const QList<Entry> &entries) const {
        QDir().mkpath(path());
        QJsonArray list;
        for (const Entry &e : entries) {
            list << QJsonObject{{"key", QString("PHONE~%1~1-1").arg(e.number)}, {"hash", idOf(e.number)},
                                {"time", e.time.toMSecsSinceEpoch()}, {"state", e.state}, {"byUser", e.byUser}};
            QImage image(320, 240, QImage::Format_RGB32);
            image.fill(QColor(0, 40 + e.number * 20, 0));
            for (const char *end : {".jpg", "-small.jpg"})
                image.save(path() + '/' + idOf(e.number) + end, "JPG");
        }
        QSaveFile file(path() + "/photos.json");
        if (file.open(QIODevice::WriteOnly)) {
            file.write(QJsonDocument(QJsonObject{{"version", 1}, {"photos", list}}).toJson());
            file.commit();
        }
    }
    // Without a phone behind it: a look only takes over the list.
    std::unique_ptr<Photos> open() const { return std::make_unique<Photos>(path(), "/bin/false"); }
};

QDateTime noon(int ago) { return QDateTime(QDate::currentDate().addDays(-ago), QTime(12, 0)); }
QString idAt(const QVariantList &list, int at) { return list.value(at).toMap().value("id").toString(); }

QStringList textsIn(QQuickItem *root) {
    QStringList out;
    if (!root || !root->isVisible())
        return out;
    if (const QVariant text = root->property("text"); text.isValid())
        out << text.toString();
    for (QQuickItem *child : root->childItems())
        out << textsIn(child);
    return out;
}

void show(PlanWindow &w, int mode, const QString &id = {}) {
    QMetaObject::invokeMethod(w.window, "showPhotos", Q_ARG(QVariant, mode), Q_ARG(QVariant, id));
    QTest::qWait(60);
}

}

class ReviewTests : public QObject {
    Q_OBJECT

public:
    // As a private slot it would never be called.
    static void initMain() { qputenv("TZ", "Europe/Paris"); }

private slots:
    void initTestCase() {
        QLocale::setDefault(QLocale(QLocale::English));
        QCOMPARE(QTimeZone::systemTimeZoneId(), QByteArray("Europe/Paris"));
    }

    // ---- What cubic found in the pull request for 0.16.0 (27.12.2026) ----

    // A file that is there but cannot be read is not written over.
    void settingsThatCannotBeReadAreKept() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        const QByteArray old = R"({"targetEc":310,"unknown":"stays"})";
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write(old) == old.size());
        file.close();
        QVERIFY(file.setPermissions(QFile::WriteOwner));
        if (file.open(QIODevice::ReadOnly))
            QSKIP("This user reads every file");
        {
            Mixer mixer(path);
            mixer.set_ratio(5);
            QVERIFY(!mixer.save());
            QVERIFY(!mixer.saveError().isEmpty());
        }
        QVERIFY(file.setPermissions(QFile::ReadOwner | QFile::WriteOwner));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll(), old);
    }
    // A damaged one is written anew, but what it held can still be looked at.
    void damagedSettingsArePutAside() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("{\"targetEc\": 310, ") > 0);
        file.close();
        Mixer mixer(path);
        mixer.set_ratio(5);
        QVERIFY(mixer.save());
        const QStringList aside = QDir(dir.path()).entryList({"s.json.damaged-*"}, QDir::Files);
        QCOMPARE(aside.size(), 1);
        QFile kept(dir.path() + '/' + aside[0]);
        QVERIFY(kept.open(QIODevice::ReadOnly));
        QCOMPARE(kept.readAll(), QByteArray("{\"targetEc\": 310, "));
        QCOMPARE(Mixer(path).ratio(), 5.0);
        // The light page keeps its own file, the same way.
        const QString lightPath = dir.path() + "/l.json";
        QFile lightFile(lightPath);
        QVERIFY(lightFile.open(QIODevice::WriteOnly) && lightFile.write("{\"level\": 3, ") > 0);
        lightFile.close();
        LightCalc light(lightPath);
        light.setLevel(6);
        QVERIFY(light.save());
        QCOMPARE(QDir(dir.path()).entryList({"l.json.damaged-*"}, QDir::Files).size(), 1);
        QVERIFY(lightFile.setPermissions(QFile::WriteOwner));
        if (lightFile.open(QIODevice::ReadOnly))
            QSKIP("This user reads every file");
        light.setLevel(7);
        QVERIFY(!light.save() && !light.saveError().isEmpty());
        QVERIFY(lightFile.setPermissions(QFile::ReadOwner | QFile::WriteOwner));
    }

    // A file that opens but cannot be read is not damaged, and stays.
    void whatCannotBeReadIsNotPutAside() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        QVERIFY(QFile::link("/proc/self/mem", path));   // reading from its start fails
        QVERIFY(!SettingsFile::spare(path).isEmpty());
        QCOMPARE(QDir(dir.path()).entryList(QDir::Files | QDir::System), QStringList("s.json"));
    }

    // The notices sent cannot be read for a moment: they are not sent again.
    void noticesAreNotRepeatedWhenTheirListIsDamaged() {
        QTemporaryDir dir;
        const QString state = dir.path() + "/sent.json";
        Alerts alerts(dir.path() + "/a.json", state);
        int sent = 0;
        alerts.setSender([&](const QString &, const QString &, bool, const QString &) { return ++sent > 0; });
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        Alerts::Reading warm;
        warm.expected = true;
        warm.temperature = 31;
        warm.humidity = 50;
        for (int i = 0; i < Alerts::ChecksOff; ++i)
            alerts.check(warm, now += History::SpacingMs);
        QCOMPARE(sent, 1);
        QFile file(state);
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("{\"warm\": ") > 0);
        file.close();
        alerts.check(warm, now += History::SpacingMs);
        QCOMPARE(sent, 1);
        // The same when what stands there is no time.
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("{\"warm\": \"x\"}") > 0);
        file.close();
        for (int i = 0; i < Alerts::ChecksOff; ++i)
            alerts.check(warm, now += History::SpacingMs);
        QCOMPARE(sent, 1);
        // Over, says another process: counting begins anew.
        QVERIFY(file.open(QIODevice::WriteOnly) && file.write("{}") > 0);
        file.close();
        alerts.check(warm, now += History::SpacingMs);
        QCOMPARE(sent, 1);
    }

    // A list of notices that could not be written is written later, so that
    // they are not sent again after a restart.
    void noticesSentAreWrittenLater() {
        QTemporaryDir dir;
        const QString state = dir.path() + "/sent.json";
        QVERIFY(QDir().mkpath(state + "/full"));
        qint64 now = QDateTime::currentMSecsSinceEpoch();
        Alerts::Reading warm;
        warm.expected = true;
        warm.temperature = 31;
        warm.humidity = 50;
        int sent = 0;
        const auto count = [&](const QString &, const QString &, bool, const QString &) { return ++sent > 0; };
        {
            Alerts alerts(dir.path() + "/a.json", state);
            alerts.setSender(count);
            for (int i = 0; i < Alerts::ChecksOff; ++i)
                alerts.check(warm, now += History::SpacingMs);
            QCOMPARE(sent, 1);
            QVERIFY(QDir(state).removeRecursively());
            alerts.check(warm, now += History::SpacingMs);
        }
        Alerts again(dir.path() + "/a.json", state);
        again.setSender(count);
        for (int i = 0; i < Alerts::ChecksOff; ++i)
            again.check(warm, now += History::SpacingMs);
        QCOMPARE(sent, 1);
    }

    // Signed in twice in a row: the first answer does not count any more.
    void onlyTheLastSignInCounts() {
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path.endsWith("appUserLogin"))
                return r.body.contains("one%40") || r.body.contains("one@") ? R"({"code":200,"data":{"appId":"111"}})"
                                                                            : R"({"code":200,"data":{"appId":"222"}})";
            return R"({"code":200,"data":[]})";
        };
        MemoryStore store;
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        QStringList accounts;
        connect(&ac, &AcInfinity::statusChanged, this, [&] { accounts << ac.account(); });
        ac.signIn("one@example.org", "a");
        ac.signIn("two@example.org", "b");
        QTRY_VERIFY(ac.status() == AcInfinity::Connected && !ac.busy());
        QCOMPARE(ac.account(), QString("two@example.org"));
        QVERIFY(!accounts.contains("one@example.org"));
        QCOMPARE(store.read("acinfinity-token"), QString("222"));
    }

    // Another account signs in: nothing of the first one's stays or comes late.
    void anotherAccountBeginsEmpty() {
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path.endsWith("appUserLogin"))
                return r.body.contains("one") ? R"({"code":200,"data":{"appId":"111"}})" : R"({"code":200,"data":{"appId":"222"}})";
            if (r.path.endsWith("devInfoListAll"))
                return r.headers.value("token") == "111"
                    ? QByteArray(R"({"code":200,"data":[{"devId":"1","devName":"first","online":1,"temperature":2400}]})") : FakeServer::Drop;
            return R"({"code":200,"data":[]})";
        };
        MemoryStore store;
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.signIn("one@example.org", "a");
        QTRY_VERIFY(!ac.controllers().isEmpty() && !ac.busy());
        bool mixed = false;
        const auto look = [&] { mixed = mixed || (ac.account() == "two@example.org" && !ac.controllers().isEmpty()); };
        connect(&ac, &AcInfinity::statusChanged, this, look);
        connect(&ac, &AcInfinity::controllersChanged, this, look);
        ac.signIn("two@example.org", "b");
        ac.refresh();   // still with the first one's login
        QTRY_VERIFY(ac.account() == "two@example.org" && !ac.busy());
        QCOMPARE(ac.status(), AcInfinity::Failed);
        QVERIFY(ac.controllers().isEmpty() && !mixed);
    }

    // A table that could only be written in part is not left lying there.
    void aFailedExportLeavesNothing() {
        QTemporaryDir dir;
        PlanWindow w;
        const Exporter exporter(w.history.get(), w.climate.get(), w.light.get());
        const QString out = dir.path() + "/out";
        rlimit before{};
        QCOMPARE(getrlimit(RLIMIT_FSIZE, &before), 0);
        const auto old = signal(SIGXFSZ, SIG_IGN);
        rlimit small = before;
        small.rlim_cur = 20000;
        QCOMPARE(setrlimit(RLIMIT_FSIZE, &small), 0);
        const QVariantMap saved = exporter.save(out);
        setrlimit(RLIMIT_FSIZE, &before);
        signal(SIGXFSZ, old);
        QVERIFY(!saved.value("ok").toBool() && !saved.value("error").toString().isEmpty());
        QCOMPARE(QDir(out).entryList(QDir::Files), QStringList());
    }

    // A pot that is gone for longer than the readings are kept: its day lines
    // stay, and the whole grow still offers and shows them.
    void theWholeGrowKnowsWhatIsGone() {
        QTemporaryDir dir;
        const QDate today = QDate::currentDate();
        QFile file(dir.path() + "/days.jsonl");
        QVERIFY(file.open(QIODevice::WriteOnly));
        for (int ago = 50; ago > 45; --ago)
            file.write(QJsonDocument(QJsonObject{{"day", today.addDays(-ago).toString(Qt::ISODate)}, {"hours", 24}, {"airHours", 24}, {"stage", 1},
                // Cut off, or with holes: not to be taken for darkness.
                {"levelHours", QJsonObject{{"1", ago % 2 ? QJsonArray{1, 2} : QJsonArray{1, 2, 3, 4, 5, 6, 7, 8, 9, QJsonValue(), 11}}}},
                {"all", QJsonObject{{"soil:7", QJsonArray{30, 35, 40, 200}}}}}).toJson(QJsonDocument::Compact) + '\n');
        file.close();
        const History history(dir.path());
        QCOMPARE(history.dayCount(), 5);
        QVERIFY(history.soilChannels().isEmpty());
        QCOMPARE(history.dayKeys(), QStringList{"soil:7"});
        // Of an earlier grow: not among the lines of this one.
        QCOMPARE(history.dayKeys(double(Days::startOf(today.addDays(-40)))), QStringList());
        QCOMPARE(history.firstDay(), double(Days::startOf(today.addDays(-50))));
        QCOMPARE(history.daySeries("soil:7").size(), 5);
        for (const Days::Day &day : history.daysSince(0))
            QVERIFY(day.levelHours.isEmpty());
    }

    // Which days the cloud was asked for could not be written: tried again.
    void theDaysAskedForAreWrittenLater() {
        QTemporaryDir dir;
        History history(dir.path());
        QVERIFY(history.writer());
        const QString path = dir.path() + "/days-asked.json";
        QVERIFY(QDir().mkpath(path + "/full"));
        const QDate day = QDate::currentDate().addDays(-60);
        history.setDayAsked(day);
        QVERIFY(QDir(path).removeRecursively());
        history.reload();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(file.readAll().contains(day.toString(Qt::ISODate).toUtf8()));
    }

    // Another account or first day: the days are asked for anew, also when the
    // lines of the days cannot be written just now.
    void theDaysAskedForAreForgottenAtOnce() {
        QTemporaryDir dir;
        const QDate day = QDate::currentDate().addDays(-60);
        History history(dir.path());
        history.setDayAsked(day);
        QVERIFY(QDir().mkpath(dir.path() + "/days.jsonl/full"));
        QList<History::Sample> samples;
        for (int i = 0; i < 24 * 12; ++i) {
            History::Sample s;
            s.time = Days::startOf(day) + i * History::SpacingMs;
            s.temperature = 24;
            s.humidity = 55;
            samples << s;
        }
        history.importDay(day, samples);
        QVERIFY(!history.error().isEmpty());
        history.forgetAskedDays();
        QFile file(dir.path() + "/days-asked.json");
        QVERIFY(file.open(QIODevice::ReadOnly));
        QVERIFY(!file.readAll().contains(day.toString(Qt::ISODate).toUtf8()));
    }

    // What the day before the change is taken from sets the stage as well.
    void theSuggestedDayMakesItFlowering() {
        PlanWindow w;
        w.page(4);
        QVERIFY(w.climate->stage() != Vpd::Flower);
        QQuickItem *guess = w.item("planGuess");
        QVERIFY(guess);
        // Without short days there is none; the button is pressed all the same.
        QMetaObject::invokeMethod(w.item("planGuessTake"), "clicked");
        QCOMPARE(w.climate->stage(), int(Vpd::Flower));
    }

    // Fresh, but without a value: said, and not drawn as an empty bar.
    void aPotWithoutAValueSaysSo() {
        FakeServer gateway;
        gateway.handler = [](const FakeServer::Request &) {
            return QByteArray(R"({"common_list":[],"ch_soil":[{"channel":"1","name":"Pot","battery":"5","humidity":"--%"}]})");
        };
        PlanWindow w;
        w.eco->setHost(gateway.host());
        QTRY_COMPARE(w.eco->status(), Ecowitt::Connected);
        w.page(3);
        QTRY_VERIFY(w.item("soilDry:1"));
        QTRY_VERIFY(w.shown("soilDry:1"));
        QCOMPARE(w.text("soilDry:1"), QString("no reading"));
        QVERIFY(!w.shown("soilBar:1"));
    }

    // ---- The review of 0.14.0 ----

    // F-001, F-008: the keys belong to the photos while they cover the page.
    void thePhotosKeepTheKeysToThemselves() {
        PhotoStore store;
        store.write({{1, noon(4)}, {2, noon(2)}});
        const auto photos = store.open();
        PlanWindow w(38, 6, {{"photos", photos.get()}});
        const QDate before = w.careDate("topdress");
        w.plan->remember("topdress");
        w.plan->moveCare("topdress", int(w.plan->todayAt() + w.now.daysTo(before) + 3));
        const QDate moved = w.careDate("topdress");
        QVERIFY(moved != before);
        show(w, 0);
        w.key(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(w.careDate("topdress"), moved);
        w.key(Qt::Key_Question);
        QVERIFY(textsIn(w.window->contentItem()).contains("Play or pause the film"));
        w.key(Qt::Key_Question);
        w.key(Qt::Key_Escape);
        QCOMPARE(w.window->property("photoMode").toInt(), -1);
        w.key(Qt::Key_Question);
        const QStringList help = textsIn(w.window->contentItem());
        QVERIFY(!help.contains("Play or pause the film") && help.contains("On the timeline: open the chosen day"));
        w.key(Qt::Key_Question);
        w.key(Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(w.careDate("topdress"), before);
        QCOMPARE(w.problems, QStringList());
    }

    // F-002
    void theFilmHearsTheKeysAfterItsSpeedWasChosen() {
        PhotoStore store;
        store.write({{1, noon(6)}, {2, noon(4)}, {3, noon(2)}});
        const auto photos = store.open();
        PlanWindow w(38, 6, {{"photos", photos.get()}}, 860);
        show(w, 2);
        QQuickItem *view = w.item("photoView");
        QVERIFY(view->property("playing").toBool());
        w.key(Qt::Key_Space);
        QVERIFY(!view->property("playing").toBool());
        w.click("photoSpeed", 1.0 / 6);
        QCOMPARE(view->property("speed").toInt(), 0);
        w.key(Qt::Key_Space);
        QVERIFY(view->property("playing").toBool());
        w.key(Qt::Key_Left);
        QVERIFY(!view->property("playing").toBool());
    }

    // F-003: a second window takes nothing away that the first can take back.
    void aSecondWindowLeavesWhatCanBeTakenBack() {
        PhotoStore store;
        store.write({{1, noon(4)}, {2, noon(2)}});
        auto one = store.open();
        one->decide(PhotoStore::idOf(1), false);
        QCOMPARE(one->plants().size(), 1);
        store.open().reset();   // opened and closed
        QVERIFY(store.has(1));
        auto two = store.open();   // knows of the refusal
        QCOMPARE(two->plants().size(), 1);
        one->undo();
        QCOMPARE(one->plants().size(), 2);
        two.reset();
        QVERIFY(store.has(1));
        // Refused for good: it goes with the last window.
        one->decide(PhotoStore::idOf(1), false);
        two = store.open();
        one.reset();
        QVERIFY(store.has(1));
        two.reset();
        QVERIFY(!store.has(1) && store.has(2));
    }
    void aSecondWindowShowsWhatTheFirstDid() {
        PhotoStore store;
        store.write({{1, noon(4), "unsure"}, {2, noon(2), "unsure"}});
        const auto one = store.open(), two = store.open();
        one->decide(PhotoStore::idOf(1), true);
        QTRY_COMPARE(two->plants().size(), 1);
        two->decide(PhotoStore::idOf(2), true);
        QTRY_COMPARE(one->plants().size(), 2);
        one->undo();
        QTRY_COMPARE(two->plants().size(), 1);
    }

    // F-007: a service that does not stop keeps its switch on.
    void theSwitchShowsWhatTheServiceDoes() {
        QTemporaryDir tools;
        QFile systemctl(tools.path() + "/systemctl");
        QVERIFY(systemctl.open(QIODevice::WriteOnly));
        systemctl.write("#!/bin/sh\n[ \"$2\" = is-active ] && { echo active; exit; }\n[ \"$2\" = enable ]\n");
        systemctl.close();
        QVERIFY(systemctl.setPermissions(QFile::ReadOwner | QFile::ExeOwner));
        const QByteArray path = qgetenv("PATH");
        const auto back = qScopeGuard([&] { qputenv("PATH", path); });
        qputenv("PATH", tools.path().toUtf8() + ':' + path);
        PlanWindow w;
        w.page(5);
        QTest::qWait(60);
        QQuickItem *toggle = w.item("backgroundSwitch");
        w.history->setBackgroundRecording(true);
        QTRY_VERIFY(toggle->property("checked").toBool());
        for (int i = 0; i < 2; ++i) {
            QSignalSpy told(w.history.get(), &History::backgroundRecordingChanged);
            w.click("backgroundSwitch");
            QTRY_VERIFY(!w.history->error().isEmpty());
            QTRY_VERIFY(toggle->property("checked").toBool());
            QTRY_COMPARE(told.size(), 1);
        }
    }

    // F-009: the first day of the grow was entered too early, and put right.
    void photosFromBeforeTheGrowAreOutOfSight() {
        PhotoStore store;
        store.write({{1, noon(20)}, {2, noon(10), "unsure"}, {3, noon(4)}, {4, noon(2), "unsure"}});
        const auto photos = store.open();
        const QDate now = QDate::currentDate();
        photos->setSince(now.addDays(-30));
        QCOMPARE(photos->plants().size(), 2);
        QCOMPARE(photos->unsure().size(), 2);
        QSignalSpy told(photos.get(), &Photos::changed);
        photos->setSince(now.addDays(-5));
        QCOMPARE(told.size(), 1);
        QCOMPARE(photos->plants().size(), 1);
        QCOMPARE(idAt(photos->plants(), 0), PhotoStore::idOf(3));
        // Only what is asked about is answered.
        photos->decideAll(true);
        QCOMPARE(photos->plants().size(), 2);
        // Back again: nothing was lost, nothing decided unseen.
        photos->setSince(now.addDays(-30));
        QCOMPARE(photos->plants().size(), 3);
        QCOMPARE(photos->unsure().size(), 1);
    }

    // F-010: more photos arrive while one is looked at.
    void theOpenPhotoStaysWhenOthersArrive() {
        PhotoStore store;
        store.write({{1, noon(10)}, {2, noon(6)}, {3, noon(2)}});
        const auto photos = store.open();
        photos->setSince(QDate::currentDate().addDays(-30));
        PlanWindow w(38, 6, {{"photos", photos.get()}}, 860);
        const auto dateOf = [&](int ago) { return PlanWindow::dateText(w.now.addDays(-ago)); };
        const auto arrive = [&](const QList<PhotoStore::Entry> &all) {
            const auto count = photos->plants().size();
            store.write(all);
            photos->look();
            QTRY_VERIFY(photos->plants().size() != count);
        };
        show(w, 0, PhotoStore::idOf(2));
        QVERIFY(w.text("photoOneDay").contains(dateOf(6)));
        arrive({{1, noon(10)}, {2, noon(6)}, {3, noon(2)}, {4, noon(15)}, {5, noon(8)}});
        QVERIFY(w.text("photoOneDay").contains(dateOf(6)));
        // The button means the photo that is seen, not one still being read.
        QTRY_VERIFY(w.item("photoNotMine")->isEnabled());
        w.click("photoNotMine");
        QVERIFY(w.text("photoOneDay").contains(dateOf(2)));   // the next takes its place
        QCOMPARE(idAt(photos->plants(), 3), PhotoStore::idOf(3));
        // Two side by side, and the film
        w.window->setProperty("photoMode", -1);
        QTRY_VERIFY(!w.item("photoView"));
        show(w, 1, PhotoStore::idOf(5));
        QVERIFY(w.text("photoLeftDay").contains(dateOf(8)) && w.text("photoRightDay").contains(dateOf(2)));
        arrive({{1, noon(10)}, {3, noon(2)}, {4, noon(15)}, {5, noon(8)}, {6, noon(9)}, {7, noon(1)}});
        QVERIFY(w.text("photoLeftDay").contains(dateOf(8)) && w.text("photoRightDay").contains(dateOf(2)));
        QMetaObject::invokeMethod(w.item("photoView"), "go", Q_ARG(QVariant, 2));
        QTRY_VERIFY(w.text("photoFilmDay").contains(dateOf(8)));
        arrive({{1, noon(10)}, {3, noon(2)}, {4, noon(15)}, {5, noon(8)}, {6, noon(9)}, {7, noon(1)}, {8, noon(16)}});
        QVERIFY(w.text("photoFilmDay").contains(dateOf(8)));
        QCOMPARE(w.problems, QStringList());
    }

    // F-011: on the days the clocks change a photo stands above its readings.
    void aPhotoStandsAtItsReadings() {
        for (const QDate &day : {QDate(2026, 10, 25), QDate(2027, 3, 28), QDate(2026, 12, 1)}) {
            for (int hour : {0, 1, 5, 12, 23}) {
                const QDateTime time(day, QTime(hour, 30));
                const double place = History::dayPlace(time.toMSecsSinceEpoch(), day);
                QCOMPARE(History::placeOfClock(day.toString(Qt::ISODate), hour * 60 + 30), place);
                QCOMPARE(History::clockAt(day.toString(Qt::ISODate), place), hour * 60 + 30);
            }
            QCOMPARE(History::placeOfClock(day.toString(Qt::ISODate), 0), 0.0);
            QCOMPARE(History::placeOfClock(day.toString(Qt::ISODate), 1440), 1.0);
        }
        // The last such day before today, in the window
        QDate day = QDate::currentDate().addDays(-1);
        while (Days::startOf(day.addDays(1)) - Days::startOf(day) == 24LL * 3600 * 1000)
            day = day.addDays(-1);
        const QDateTime time(day, QTime(12, 0));
        PhotoStore store;
        store.write({{1, time}});
        const auto photos = store.open();
        PlanWindow w(int(day.daysTo(QDate::currentDate())) + 5, 6, {{"photos", photos.get()}});
        QQuickItem *timeline = w.item("planTimeline");
        QVERIFY(timeline->setProperty("shown", day.toString(Qt::ISODate)));
        w.view(0);
        QTest::qWait(60);
        const double place = w.from() + History::dayPlace(time.toMSecsSinceEpoch(), day);
        QVariant x, text;
        QMetaObject::invokeMethod(timeline, "xFor", Q_RETURN_ARG(QVariant, x), Q_ARG(QVariant, place));
        const QByteArray name = "timelinePhoto:" + day.toString(Qt::ISODate).toUtf8();
        QVERIFY(w.item(name));
        QVERIFY(std::abs(w.item(name)->x() + 20 - x.toDouble()) < 1);
        QMetaObject::invokeMethod(timeline, "timeText", Q_RETURN_ARG(QVariant, text), Q_ARG(QVariant, place));
        QCOMPARE(text.toString(), "12:00");
    }

    // A question mark in a password goes into the field, not to the help.
    void aQuestionMarkCanBeTyped() {
        PlanWindow w;
        QVERIFY(w.window);
        w.page(5);
        QTest::qWait(60);
        QQuickItem *field = w.item("password");
        QVERIFY(field);
        field->forceActiveFocus();
        QTest::keyClick(w.window, 'a');
        QTest::keyClick(w.window, Qt::Key_Question, Qt::ShiftModifier);
        QTRY_COMPARE(field->property("text").toString(), QString("a?"));
        QVERIFY(!w.window->property("helpVisible").toBool());
    }

    // The gateway's address typed by hand, then found by the search: the field
    // shows the one that counts, and visiting it does not bring the old one back.
    void theFieldFollowsTheGatewayThatWasFound() {
        PlanWindow w;
        QVERIFY(w.window);
        w.page(5);
        QTest::qWait(60);
        QQuickItem *field = w.item("gateway");
        QVERIFY(field);
        field->forceActiveFocus();
        for (const char c : QByteArray("127.0.0.9"))
            QTest::keyClick(w.window, c);
        QTest::keyClick(w.window, Qt::Key_Return);
        QCOMPARE(w.eco->host(), QString("127.0.0.9"));
        w.eco->useFound("127.0.0.1:9");
        QTRY_COMPARE(field->property("text").toString(), QString("127.0.0.1:9"));
        field->forceActiveFocus();
        QTest::keyClick(w.window, Qt::Key_Return);
        QCOMPARE(w.eco->host(), QString("127.0.0.1:9"));
    }

    // "10" typed over the high level passes "1", which must not pull the low one down.
    void aHighLevelIsTypedWithoutTheLowOne() {
        PlanWindow w;
        QVERIFY(w.window);
        w.plan->setSetting("fanHighOn", 6);
        w.plan->setSetting("fanLowOn", 5);
        w.part(1);
        QQuickItem *field = PlanWindow::named(w.item("fanHighOn"), "input");
        QVERIFY(field);
        field->forceActiveFocus();
        QMetaObject::invokeMethod(field, "selectAll");
        for (const char c : QByteArray("10"))
            QTest::keyClick(w.window, c);
        QTest::keyClick(w.window, Qt::Key_Return);
        QTRY_COMPARE(w.plan->setting("fanHighOn"), 10);
        QCOMPARE(w.plan->setting("fanLowOn"), 5);
    }

    // The lines of the history can be chosen with the keys.
    void linesAreChosenWithTheKeys() {
        PlanWindow w;
        QVERIFY(w.window);
        w.page(3);
        QTest::qWait(60);
        QQuickItem *chip = w.item("metric:vpd");
        QVERIFY(chip && chip->activeFocusOnTab());
        chip->forceActiveFocus();
        const auto chosen = [&] { return chip->property("selected").toBool(); };
        QVERIFY(!chosen());
        w.key(Qt::Key_Space);
        QVERIFY(chosen());
        w.key(Qt::Key_Return);
        QVERIFY(!chosen());
    }

    // The diagnosis leaves out the answer to the sign-in.
    void theSignInIsNotInTheDiagnosis() {
        QTemporaryDir dir;
        const QByteArray path = (dir.path() + "/dump").toUtf8();
        qputenv("CALMAG_ACI_DUMP", path);
        const auto clean = qScopeGuard([] { qunsetenv("CALMAG_ACI_DUMP"); });
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) {
            return r.path == "/api/user/appUserLogin" ? QByteArray(R"({"code":200,"data":{"appId":"tok","nickName":"somebody"}})")
                                                      : QByteArray(R"({"code":200,"data":[]})");
        };
        MemoryStore store;
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.signIn("a@example.org", "x");
        QTRY_VERIFY(server.requests.size() > 1 && !ac.busy());
        QFile file(QString::fromUtf8(path));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray dump = file.readAll();
        QVERIFY(dump.contains("devInfoListAll"));
        QVERIFY(!dump.contains("somebody") && !dump.contains("appUserLogin"));
    }

    // ---- What the review before the publication found (0.16.0) ----

    // Names and messages from outside are text, never HTML.
    void namesFromOutsideAreNotRead() {
        FakeServer server;
        const QString name = "<img src='" + server.url() + "/spy.png'>";
        server.handler = [name](const FakeServer::Request &) {
            return QJsonDocument(QJsonObject{{"ch_soil", QJsonArray{QJsonObject{{"channel", "1"}, {"name", name}, {"battery", "5"}, {"humidity", "41%"}}}}}).toJson();
        };
        PlanWindow w(38, 0);
        w.eco->setHost(server.host());
        QTRY_COMPARE(w.eco->channels().size(), 1);
        w.page(3);
        QTest::qWait(150);
        QVERIFY(textsIn(w.window->contentItem()).join('|').contains("/spy.png"));
        for (const FakeServer::Request &r : std::as_const(server.requests))
            QVERIFY2(!r.path.contains("spy"), r.path.constData());
    }

    void everyTextIsPlain() {
        const QDir src(QStringLiteral(SRC_DIR));
        const QStringList files = src.entryList({"*.qml"});
        QVERIFY(files.size() > 20);
        for (const QString &name : files) {
            if (name == "Sources.qml" || name == "PlainLabel.qml")   // our own links; the plain one itself
                continue;
            QFile file(src.filePath(name));
            QVERIFY(file.open(QIODevice::ReadOnly));
            QVERIFY2(!QString::fromUtf8(file.readAll()).contains(QRegularExpression("(?<!\\w)(Label|Text)\\s*\\{")), qPrintable(name));
        }
    }

    void aNoticeIsNotReadAsMarkup() {
        QTemporaryDir dir;
        QFile fake(dir.path() + "/notify-send");
        QVERIFY(fake.open(QIODevice::WriteOnly));
        fake.write("#!/bin/sh\nfor last; do :; done\nprintf %s \"$last\" >\"" + dir.path().toUtf8() + "/new\"\nmv \"" + dir.path().toUtf8() + "/new\" \"" + dir.path().toUtf8() + "/body\"\n");
        fake.setPermissions(QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        fake.close();
        const QByteArray path = qgetenv("PATH");
        qputenv("PATH", dir.path().toUtf8() + ':' + path);
        const auto back = qScopeGuard([path] { qputenv("PATH", path); });
        QVERIFY(Platform::notify("title", "<b>a</b> & b", false));
        QFile body(dir.path() + "/body");
        QTRY_VERIFY(body.exists());
        QVERIFY(body.open(QIODevice::ReadOnly));
        QCOMPARE(body.readAll(), QByteArray("&lt;b&gt;a&lt;/b&gt; &amp; b"));
    }

    // The login goes to the server it is meant for, not where that points.
    void theLoginFollowsNoRedirect() {
        FakeServer server, other;
        server.status = "307 Temporary Redirect\r\nLocation: " + other.url().toUtf8() + "/api/user/appUserLogin";
        MemoryStore store;
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.signIn("a@example.org", "x");
        QTRY_COMPARE(ac.status(), int(AcInfinity::Failed));
        QVERIFY2(ac.message().contains("HTTP 307"), qPrintable(ac.message()));
        QTest::qWait(50);
        QVERIFY(other.requests.isEmpty());
    }

    // What went wrong is said without the address, which holds the token.
    void anErrorDoesNotTellTheToken() {
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) {
            return r.path == "/api/user/devInfoListAll"
                ? QByteArray(R"({"code":200,"data":[{"devId":"77","devName":"Tent","devType":11,"online":1,"temperature":2400,"humidity":6000,"deviceInfo":{"ports":[]}}]})")
                : QByteArray(R"({"code":200,"data":[]})");
        };
        MemoryStore store;
        store.write("acinfinity-token", "secret-token");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_VERIFY(!ac.controllers().isEmpty() && !ac.busy());
        server.status = "500 Internal Server Error";   // Qt names the address then
        QString error;
        ac.loadHistory(0, QDateTime::currentMSecsSinceEpoch(), [&](const QList<AcInfinityApi::HistoryRow> &, const QString &e) { error = e; });
        QTRY_VERIFY(!error.isEmpty());
        QVERIFY(error.contains("HTTP 500"));
        QVERIFY2(!error.contains("secret-token") && !error.contains("127.0.0.1") && !error.contains("77"), qPrintable(error));
    }

    // Renewing the login by itself does not bring back one that was deleted
    // meanwhile, by another window say.
    void aDeletedLoginStaysDeleted() {
        FakeServer server;
        MemoryStore store;
        store.write("acinfinity-token", "old");
        store.write("acinfinity-email", "a@example.org");
        store.write("acinfinity-password", "x");
        server.handler = [&store](const FakeServer::Request &r) {
            if (r.path != "/api/user/appUserLogin")
                return QByteArray(R"({"code":10001,"msg":"expired"})");
            for (const char *key : {"acinfinity-token", "acinfinity-email", "acinfinity-password"})
                store.remove(key);
            return QByteArray(R"({"code":200,"data":{"appId":"new"}})");
        };
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::SignedOut));
        QVERIFY(store.read("acinfinity-token").isEmpty());
    }

    // A gateway that never ends its answer does not fill the memory.
    void anEndlessAnswerIsCutOff() {
        FakeServer server;
        server.handler = [](const FakeServer::Request &) { return QByteArray(24 * 1024 * 1024, ' '); };
        QTemporaryDir dir;
        Ecowitt eco(dir.path() + "/e.json");
        eco.setHost(server.host());
        QTRY_COMPARE(eco.status(), int(Ecowitt::Failed));
        QVERIFY2(eco.message().contains("OperationCanceled"), qPrintable(eco.message()));
    }

    void onlyAnAddressIsAGateway() {
        FakeServer server;
        QTemporaryDir dir;
        Ecowitt eco(dir.path() + "/e.json");
        eco.setHost("http://" + server.host() + "/");
        QCOMPARE(eco.host(), server.host());
        QTRY_COMPARE(server.requests.size(), 1);
        for (const char *host : {"user@example.org", "example.org/x", "example.org?x=1", "a b", "#"}) {
            eco.setHost(host);
            QCOMPARE(eco.status(), int(Ecowitt::Failed));
        }
        QTest::qWait(50);
        QCOMPARE(server.requests.size(), 1);
    }

    // A damaged time in the recording does not hold up the start.
    void aLineFromLongAgoIsLeftOut() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QFile file(dir.path() + "/history.jsonl");
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("{\"t\":-10000000000000,\"temp\":20,\"rh\":50}\n{\"t\":0,\"temp\":20,\"rh\":50}\n{\"t\":" + QByteArray::number(now - 600000)
                   + ",\"temp\":24,\"rh\":55}\n");
        file.close();
        QElapsedTimer time;
        time.start();
        History history(dir.path());
        QCOMPARE(history.count(), 1);
        QVERIFY(time.elapsed() < 5000);   // it took more than half a minute
    }

    void theDiagnosisNamesNoOne() {
        const QByteArray raw = R"({"data":[{"devId":"77","devMacAddr":"AA","devName":"Mine","appId":"t","temperature":1}]})";
        const QByteArray dump = AcInfinityApi::redactedDump(raw, true);
        for (const char *word : {"77", "AA", "Mine", "\"t\""})
            QVERIFY2(!dump.contains(word), word);
        QVERIFY(dump.contains("temperature"));
        // The backups of the automations need the ids.
        QVERIFY(AcInfinityApi::redactedDump(raw).contains("77"));
    }
};

QTEST_MAIN(ReviewTests)
#include "review_tests.moc"
