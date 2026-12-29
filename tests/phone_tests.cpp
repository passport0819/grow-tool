// The phone's window (Phone.qml) with a made-up tent: the same numbers as on
// the desktop, nothing written to the controller, and used with a finger.

#include <QClipboard>
#include <QDirIterator>
#include <QGuiApplication>
#include <QPointingDevice>
#include <QScopeGuard>

#include "alerts.h"
#include "fakecloud.h"
#include "phone.h"
#include "planwindow.h"

namespace {

constexpr qint64 Minute = 60000;

// Every text that can be seen in an item.
QStringList seenTexts(QQuickItem *item) {
    QStringList out;
    if (!item || !item->isVisible())
        return out;
    if (const QString text = item->property("text").toString(); !text.isEmpty())
        out << text;
    for (QQuickItem *child : item->childItems())
        out << seenTexts(child);
    return out;
}

// The cloud with settings for each port, as setPort needs them to write.
void giveSettings(FakeCloud::Cloud &cloud) {
    const auto answer = cloud.server.handler;
    cloud.server.handler = [answer](const FakeServer::Request &r) {
        return r.path == "/api/dev/getdevModeSettingList" ? QByteArray(R"({"code":200,"data":{"atType":1,"onSpead":3,"offSpead":0}})") : answer(r);
    };
}

// A text that is cut off or reaches past the window's sides.
QString cutOff(QQuickItem *item, double width) {
    if (!item->isVisible() || item->width() <= 0)
        return {};
    if (!item->property("text").toString().isEmpty()) {
        const QRectF r = item->mapRectToScene({0, 0, item->width(), item->height()});
        if (item->property("truncated").toBool() || r.left() < -1 || r.right() > width + 1)
            return item->property("text").toString();
    }
    for (QQuickItem *child : item->childItems())
        if (const QString found = cutOff(child, width); !found.isEmpty())
            return found;
    return {};
}

}

// The tent, and the phone's window on it as phone.cpp sets it up.
struct PhoneWindow {
    FakeCloud::Cloud cloud;
    FakeServer gateway;
    QTemporaryDir dir;
    MemoryStore store;
    std::unique_ptr<Translator> translator;
    std::unique_ptr<Theme> theme;
    std::unique_ptr<Climate> climate;
    std::unique_ptr<LightCalc> light;
    std::unique_ptr<Mixer> mixer;
    std::unique_ptr<Alerts> alerts;
    std::unique_ptr<AcInfinity> ac;
    std::unique_ptr<Ecowitt> eco;
    std::unique_ptr<History> history;
    // What Android would answer, and what it was asked for.
    bool allowed = true, unrestricted = true, refuses = false;
    QStringList asked;
    std::unique_ptr<Notices> notices;
    std::unique_ptr<QQmlApplicationEngine> engine;
    QQuickWindow *window = nullptr;
    QStringList problems;

    explicit PhoneWindow(bool connected = true, int width = 412, const char *language = "en") {
        static const bool once = [] { QQuickStyle::setStyle("Material"); return true; }();
        Q_UNUSED(once);
        cloud.furnish();
        gateway.handler = [](const FakeServer::Request &) {
            return QByteArray(R"({"ch_soil":[{"channel":"1","name":"Left","battery":"5","humidity":"41%"},
                                             {"channel":"2","name":"Right","battery":"4","humidity":"30%"}]})");
        };
        QFile file(dir.path() + "/history.jsonl");
        if (file.open(QIODevice::WriteOnly)) {
            for (qint64 t = QDateTime::currentMSecsSinceEpoch() - 48 * 60 * Minute; t < QDateTime::currentMSecsSinceEpoch(); t += 5 * Minute)
                file.write(QJsonDocument(QJsonObject{{"t", t}, {"temp", 24 + (t / 3600000) % 3}, {"rh", 55}, {"soil", QJsonObject{{"1", 40}, {"2", 31}}},
                    {"fan", QJsonObject{{"1", 7}, {"2", 7}, {"3", 4}}}}).toJson(QJsonDocument::Compact) + '\n');
            file.close();
        }
        QFile lang(dir.path() + "/language");
        if (lang.open(QIODevice::WriteOnly))
            lang.write(language);
        lang.close();
        translator = std::make_unique<Translator>(lang.fileName(), ":/i18n");
        QCoreApplication::installTranslator(translator.get());
        theme = std::make_unique<Theme>(Phone::Look);
        climate = std::make_unique<Climate>(dir.path() + "/v.json");
        light = std::make_unique<LightCalc>(dir.path() + "/l.json");
        mixer = std::make_unique<Mixer>(dir.path() + "/s.json");
        linkStages(*climate, *light);
        light->setStage(Light::Flowering);
        climate->setLeafOffset(-2);
        climate->setGrowStart(QDate::currentDate().addDays(-40).toString(Qt::ISODate));
        climate->setBloomStart(QDate::currentDate().addDays(-8).toString(Qt::ISODate));
        alerts = std::make_unique<Alerts>(dir.path() + "/a.json", dir.path() + "/sent.json");
        alerts->setSoilBelow(2, 35);
        if (connected)
            store.write("acinfinity-token", "tok");
        ac = std::make_unique<AcInfinity>(&store, cloud.server.url());
        ac->setPollInterval(0);
        eco = std::make_unique<Ecowitt>(dir.path() + "/e.json");
        history = std::make_unique<History>(dir.path(), History::DayContext{-2, Vpd::Flower});
        Phone::setUp(*ac, *eco, *history, *climate);
        if (connected) {
            eco->setHost(gateway.host());
            ac->start();
        }
        notices = std::make_unique<Notices>(*alerts, *ac, *eco, Notices::System{
            [this] { return allowed; }, [this] { return unrestricted; }, [this] { asked << "notices"; }, [this] { asked << "settings"; },
            [this] { asked << "unrestricted"; }, [this](bool on) { asked << (on ? "look" : "do not look"); return !refuses; }}, dir.path() + "/check.json");
        engine = std::make_unique<QQmlApplicationEngine>();
        QObject::connect(engine.get(), &QQmlApplicationEngine::warnings, engine.get(), [this](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        const QList<QPair<const char *, QObject *>> objects{{"translator", translator.get()}, {"theme", theme.get()}, {"mixer", mixer.get()},
            {"climate", climate.get()}, {"light", light.get()}, {"alerts", alerts.get()}, {"notices", notices.get()}, {"acinfinity", ac.get()},
            {"ecowitt", eco.get()}, {"history", history.get()}};
        for (const auto &[name, object] : objects)
            engine->rootContext()->setContextProperty(QLatin1String(name), object);
        engine->load(QUrl("qrc:/Phone.qml"));
        if (engine->rootObjects().isEmpty())
            return;
        window = qobject_cast<QQuickWindow *>(engine->rootObjects().first());
        window->setWidth(width);
        window->setHeight(860);
        if (QTest::qWaitForWindowExposed(window))
            QTest::qWait(100);
        if (connected)
            (void)QTest::qWaitFor([this] { return ac->status() == AcInfinity::Connected && eco->status() == Ecowitt::Connected; }, 10000);
        QTest::qWait(80);
    }
    ~PhoneWindow() {
        engine.reset();
        QCoreApplication::removeTranslator(translator.get());
        QLocale::setDefault(QLocale(QLocale::English));
    }
    QQuickItem *item(const char *name) const { return PlanWindow::named(window->contentItem(), QLatin1String(name)); }
    QStringList texts(const char *name) const { return seenTexts(item(name)); }
    int page() const { return window->property("page").toInt(); }
    void show(int page) { window->setProperty("page", page); QTest::qWait(60); }
    QPoint middle(QQuickItem *i, double x = 0.5, double y = 0.5) const { return i->mapToScene({i->width() * x, i->height() * y}).toPoint(); }
};

class PhoneTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English)); }

    // H3: only what reads goes out, whatever is asked for.
    void aReadOnlyConnectionWritesNothing() {
        FakeCloud::Cloud cloud;
        cloud.furnish();
        giveSettings(cloud);
        MemoryStore store;
        store.write("acinfinity-token", "tok");
        AcInfinity ac(&store, cloud.server.url());
        ac.setPollInterval(0);
        ac.setReadOnly(true);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QStringList said;
        connect(&ac, &AcInfinity::portChanged, this, [&](bool ok, const QString &message) { said << (ok ? "ok" : message); });
        ac.setPort("77", 3, AcInfinityApi::On, 9);
        QTRY_COMPARE(said.size(), 1);
        QVERIFY(said.first() != "ok" && !said.first().isEmpty());
        QStringList errors;
        const QJsonObject entry = cloud.entries.first().toObject();
        for (const auto change : {AcInfinity::AddEntry, AcInfinity::UpdateEntry, AcInfinity::DeleteEntry})
            ac.writeEntry("77", change, entry, [&](const QString &error) { errors << error; });
        QTRY_COMPARE(errors.size(), 3);
        QVERIFY(!errors.contains(QString()));
        ac.loadHistory(QDateTime::currentMSecsSinceEpoch() - 60 * Minute, QDateTime::currentMSecsSinceEpoch(), [](const auto &, const QString &) {});
        QTest::qWait(200);
        QVERIFY(cloud.writes.isEmpty());
        const QSet<QByteArray> reading{"/api/user/devInfoListAll", "/api/version=2.0/dev/getGroups", "/api/dev/getdevModeSettingList", "/api/log/dataPage"};
        bool history = false;
        for (const FakeServer::Request &r : std::as_const(cloud.server.requests)) {
            QVERIFY2(reading.contains(r.path), r.path);
            history = history || r.path == "/api/log/dataPage";
        }
        QVERIFY(history);
    }

    void thePhoneIsReadOnly() {
        PhoneWindow w;
        QVERIFY(w.window);
        giveSettings(w.cloud);
        w.ac->setPort("77", 3, AcInfinityApi::On, 9);
        QTest::qWait(300);
        QVERIFY(w.cloud.writes.isEmpty());
        for (const FakeServer::Request &r : std::as_const(w.cloud.server.requests))
            QVERIFY2(AcInfinityApi::onlyReads(r.path), r.path);
    }

    // H4: without a recorder in the background short holes are filled as well.
    void shortHolesAreFilledWhereAsked() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        QFile file(dir.path() + "/history.jsonl");
        QVERIFY(file.open(QIODevice::WriteOnly));
        for (qint64 t = now - History::KeepMs + Minute; t < now; t += 5 * Minute)
            if (t < now - 70 * Minute || t > now - 30 * Minute)
                file.write(QJsonDocument(QJsonObject{{"t", t}, {"temp", 24}, {"rh", 55}}).toJson(QJsonDocument::Compact) + '\n');
        file.close();
        History history(dir.path());
        QVERIFY(history.gaps(now).isEmpty());   // as on the desktop, where the recorder runs
        history.setHoleToFill(Phone::HoleMs);
        QCOMPARE(history.gaps(now).size(), 1);
        const qint64 hole = history.gaps(now).first().second - history.gaps(now).first().first;
        history.setHoleToFill(hole);   // from this long on
        QCOMPARE(history.gaps(now).size(), 1);
        history.setHoleToFill(hole + 1);
        QVERIFY(history.gaps(now).isEmpty());
        history.setHoleToFill(Phone::HoleMs);
        QList<History::Sample> minutes;
        for (qint64 t = now - 75 * Minute; t < now - 25 * Minute; t += Minute) {
            History::Sample s;
            s.time = t;
            s.temperature = 21;
            s.humidity = 50;
            minutes << s;
        }
        QVERIFY(history.import(minutes, now) >= 6);
        QVERIFY(history.gaps(now).isEmpty());   // and is not asked for again
    }

    // H1: the numbers of the desktop's Tent page, from the same readings.
    void theNumbersAreTheDesktops() {
        PhoneWindow w;
        QVERIFY2(w.window, qPrintable(w.problems.join('\n')));
        PlanWindow desktop(40, 0, {{"acinfinity", w.ac.get()}, {"ecowitt", w.eco.get()}, {"alerts", w.alerts.get()},
                                   {"climate", w.climate.get()}, {"light", w.light.get()}, {"history", w.history.get()}});
        QVERIFY(desktop.window);
        desktop.page(3);
        QTest::qWait(100);
        const QString all = seenTexts(desktop.window->contentItem()).join('|');
        const QString now = w.texts("phoneNow").join('|');
        const double vpd = w.climate->leafVpdAt(24, 55);
        for (const QString &text : {QStringLiteral("24.0"), QStringLiteral("55"), QString::number(vpd, 'f', 2), QStringLiteral("41 %"),
                                    QStringLiteral("30 %"), QStringLiteral("water now"), QStringLiteral("Flowering, day 9 (week 2)")}) {
            QVERIFY2(all.contains(text), qPrintable(text + " in " + all));
            QVERIFY2(now.contains(text), qPrintable(text + " in " + now));
        }
        // The curves: the same lines with the same points and figures.
        w.show(1);
        QQuickItem *mine = w.item("historyChart"), *theirs = desktop.item("historyChart");
        QVERIFY(mine && theirs);
        QCOMPARE(mine->property("series").toList().size(), 1);
        const QVariantMap a = mine->property("series").toList().first().toMap(), b = theirs->property("series").toList().first().toMap();
        QVERIFY(a.value("points").toList().size() > 100);
        QCOMPARE(a.value("stats"), b.value("stats"));
        QCOMPARE(a.value("points").toList().size(), b.value("points").toList().size());
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // H1: lamps with their light, the fan with its level.
    void lampsAndFanAreShown() {
        PhoneWindow w;
        QVERIFY(w.window);
        const auto answer = w.cloud.server.handler;
        w.cloud.server.handler = [&](const FakeServer::Request &r) -> QByteArray {
            if (r.path != "/api/user/devInfoListAll")
                return answer(r);
            return R"({"code":200,"data":[{"devId":"77","devName":"Tent","devType":11,"online":1,"temperature":2510,"humidity":5230,"deviceInfo":{"ports":[
                {"port":1,"online":1,"portName":"Lamp A","speak":7,"isOpenAutomation":1},{"port":2,"online":1,"portName":"Lamp B","speak":7,"isOpenAutomation":1},
                {"port":3,"online":1,"portName":"Exhaust","speak":4,"isOpenAutomation":1},{"port":4,"online":0,"portName":"Fog","speak":0}]}}]})";
        };
        w.ac->refresh();
        QTRY_VERIFY(w.texts("phoneNow").contains("25.1"));
        const QString lamps = w.texts("device:lamps").join('|'), fan = w.texts("device:3").join('|');
        QVERIFY2(lamps.contains("7") && lamps.contains(QString::number(qRound(w.light->ppfdAtLevel(7)))), qPrintable(lamps));
        QVERIFY2(fan.contains("Exhaust") && fan.contains("4"), qPrintable(fan));
        QVERIFY(w.texts("device:4").join('|').contains("not connected"));
        // A tap on it shows its line.
        QTest::mouseClick(w.window, Qt::LeftButton, {}, w.middle(w.item("device:3")));
        QTRY_COMPARE(w.page(), 1);
        QVERIFY(!w.item("soilNote")->isVisible());
        QCOMPARE(w.item("historyPanel")->property("source").value<QObject *>()->property("metrics").toStringList(), QStringList{"fan:3"});
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // A device without readings, or a pot that has just turned up, opens an
    // empty chart that says so, and one line always stays.
    void whatHasNoHistoryYetSaysSo() {
        PhoneWindow w;
        QVERIFY(w.window);
        QObject *tent = w.item("historyPanel")->property("source").value<QObject *>();
        const auto metrics = [&] { return tent->property("metrics").toStringList(); };
        const auto toggle = [&](const char *key) { QMetaObject::invokeMethod(tent, "toggleMetric", Q_ARG(QVariant, QVariant(key))); QTest::qWait(60); };
        for (const char *key : {"soil:7", "fan:4"}) {
            QMetaObject::invokeMethod(w.window, "openHistory", Q_ARG(QVariant, QVariant(QStringList{key})));
            QTest::qWait(60);
            QQuickItem *chart = w.item("historyChart");
            QVERIFY2(chart && chart->isVisible(), key);
            QVERIFY2(seenTexts(chart).contains("No readings in this time yet."), qPrintable(seenTexts(chart).join('|')));
            toggle("temperature");
            QCOMPARE(metrics().size(), 2);
            toggle(key);
            QCOMPARE(metrics(), QStringList{"temperature"});
            QVERIFY(!w.item("soilNote")->isVisible());
            toggle("temperature");
            QCOMPARE(metrics(), QStringList{"temperature"});
        }
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // An old reading asks for no water: the pot may have had it since.
    void anOldSoilReadingAsksForNothing() {
        PhoneWindow w;
        QVERIFY(w.window);
        QVERIFY(w.texts("soilCard").contains("water now"));
        QObject *tent = w.item("historyPanel")->property("source").value<QObject *>();
        const auto later = [&](qint64 minutes) {
            tent->setProperty("now", double(QDateTime::currentMSecsSinceEpoch() + minutes * Minute));
            QTest::qWait(50);
            return w.texts("soilCard").join('|');
        };
        QVERIFY(later(9).contains("water now"));
        const QString old = later(11);
        QVERIFY2(!old.contains("water now") && old.contains("old reading") && old.contains("30 %"), qPrintable(old));
        // From another day, the day is said as well.
        const QString day = QLocale(QLocale::English).toString(w.eco->updated(), "d.M. HH:mm");
        QVERIFY2(!old.contains(day) || QDateTime::currentDateTime().addSecs(660).date() != QDate::currentDate(), qPrintable(old));
        const QString next = later(24 * 60);
        QVERIFY2(next.contains(day), qPrintable(next));
    }

    // The box with the readings at the finger stays on a narrow screen.
    void theReadingsAtTheFingerStayInside() {
        PhoneWindow w(true, 360, "de");
        QVERIFY(w.window);
        QObject *tent = w.item("historyPanel")->property("source").value<QObject *>();
        QMetaObject::invokeMethod(w.window, "openHistory", Q_ARG(QVariant, QVariant(QStringList{"soil:1", "soil:2", "humidity"})));
        for (const double hours : {24.0, 720.0}) {
            tent->setProperty("hours", hours);
            QTest::qWait(60);
            QQuickItem *chart = w.item("historyChart"), *tip = w.item("historyTip");
            QVERIFY(chart && tip);
            // As wide as the longest names make it.
            for (double part = 0.1; part < 1; part += 0.05) {
                QVariant time;
                QMetaObject::invokeMethod(chart, "timeFor", Q_RETURN_ARG(QVariant, time), Q_ARG(QVariant, chart->width() * part));
                w.item("historyPanel")->setProperty("hoverTime", time);
                tip->setProperty("width", 230);
                QTest::qWait(5);
                if (!tip->isVisible())
                    continue;
                const QRectF at = tip->mapRectToItem(chart, {0, 0, tip->width(), tip->height()});
                QVERIFY2(at.left() >= 0 && at.right() <= chart->width() + 1,
                         qPrintable(QStringLiteral("%1: %2 to %3").arg(part).arg(at.left()).arg(at.right())));
            }
        }
    }

    // Android may end the app once it is behind others: by then all is saved.
    void leavingSavesWhatWasChanged() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.show(4);
        const auto saved = [&](const char *file, const char *key) {
            QFile f(w.dir.path() + file);
            return f.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(f.readAll()).object().value(QLatin1String(key)) : QJsonValue();
        };
        QTRY_COMPARE(saved("/v.json", "leafOffset").toDouble(), -2.0);
        const QJsonValue stage = saved("/l.json", "stage");
        w.climate->setLeafOffset(-3);
        w.light->setStage(Light::Vegetative);
        QQuickItem *field = w.item("growStart");
        QVERIFY(field);
        field->forceActiveFocus();
        const QDate day = QDate::currentDate().addDays(-33);
        field->setProperty("text", day.toString("d.M.yyyy"));
        w.mixer->set_tapCa(1.7);
        w.alerts->setWatched("humid", false);
        Phone::rest(w.window, *w.climate, *w.light, *w.mixer, *w.alerts);
        QCOMPARE(saved("/s.json", "tapCa").toDouble(), 1.7);
        QCOMPARE(saved("/a.json", "muted").toArray(), QJsonArray{"humid"});
        QCOMPARE(saved("/v.json", "leafOffset").toDouble(), -3.0);
        QCOMPARE(saved("/v.json", "growStart").toString(), day.toString(Qt::ISODate));
        QVERIFY(saved("/l.json", "stage") != stage);
    }

    // H2: neither files nor words of what the phone leaves out.
    void nothingOfTheWeatherOrThePhotos() {
        PhoneWindow w;
        QVERIFY(w.window);
        for (int page = 0; page < 5; ++page) {
            w.show(page);
            const QString words = seenTexts(w.window->contentItem()).join('|');
            for (const char *not_ : {"Weather", "Radar", "photo", "Way there"})
                QVERIFY2(!words.contains(QLatin1String(not_), Qt::CaseInsensitive), qPrintable(words));
        }
        QFile list(QStringLiteral(SRC_DIR "/phone.qrc"));
        QVERIFY(list.open(QIODevice::ReadOnly));
        const QByteArray files = list.readAll();
        for (const char *not_ : {"HomeScreen", "Radar", "Photo", "Plan", "DriveCard", "plant-words"})
            QVERIFY2(!files.contains(not_), not_);
    }

    // H5: a finger on the chart.
    void aFingerReadsTheChart() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.show(1);
        QScopedPointer<QPointingDevice> finger(QTest::createTouchDevice());
        QQuickItem *chart = w.item("historyChart");
        QVERIFY(chart);
        const auto time = [&] { return chart->property("hoverTime").toDouble(); };
        QVERIFY(qIsNaN(time()));
        const QPoint at = w.middle(chart, 0.5, 0.3);
        QTest::touchEvent(w.window, finger.data()).press(0, at);
        QTest::touchEvent(w.window, finger.data()).release(0, at);
        QTRY_VERIFY(!qIsNaN(time()));   // and it stays
        const double first = time();
        const auto drag = [&](QPoint from, QPoint by) {
            QTest::touchEvent(w.window, finger.data()).press(0, from);
            for (int i = 1; i <= 12; ++i) {
                QTest::touchEvent(w.window, finger.data()).move(0, from + by * i / 12);
                QTest::qWait(12);
            }
            QTest::touchEvent(w.window, finger.data()).release(0, from + by);
            QTest::qWait(60);
        };
        QQuickItem *flick = w.item("historyFlick");
        drag(at, {100, 4});
        const double second = time();
        QVERIFY2(second > first + 2 * 3600000, qPrintable(QString::number((second - first) / 3600000)));
        QCOMPARE(flick->property("contentY").toDouble(), 0.0);
        // Up scrolls the page (made low enough to have something to scroll) and leaves the line.
        w.window->setHeight(420);
        QTest::qWait(60);
        drag(w.middle(chart, 0.5, 0.4), {3, -110});
        QVERIFY(flick->property("contentY").toDouble() > 20);
        QCOMPARE(time(), second);
        // A tap on the line takes it away.
        flick->setProperty("contentY", 0);
        QTest::qWait(400);
        QVariant x;
        QMetaObject::invokeMethod(chart, "xFor", Q_RETURN_ARG(QVariant, x), Q_ARG(QVariant, second));
        const QPoint line(qRound(chart->mapToScene({x.toDouble(), 0}).x()), w.middle(chart, 0.5, 0.3).y());
        QTest::touchEvent(w.window, finger.data()).press(0, line);
        QTest::touchEvent(w.window, finger.data()).release(0, line);
        QTRY_VERIFY(qIsNaN(time()));
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // H5: back goes to the first page, then behind the other apps, and only a
    // quit asked for by the system closes the window.
    void backLeadsToTheFirstPage() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.show(2);
        QVERIFY(!w.window->close());
        QCOMPARE(w.page(), 0);
        QVERIFY(!w.window->close());
        QVERIFY(w.window->isVisible());
        w.window->setProperty("quitting", true);
        QVERIFY(w.window->close());
    }

    // H6: all pages at the widths of phones, in both languages, with
    // and without a tent.
    void nothingIsCutOff_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<QString>("language");
        QTest::addColumn<bool>("connected");
        for (const int width : {360, 412})
            for (const char *language : {"en", "de"})
                for (const bool connected : {true, false})
                    QTest::addRow("%d %s %s", width, language, connected ? "tent" : "new") << width << language << connected;
    }
    void nothingIsCutOff() {
        QFETCH(int, width);
        QFETCH(QString, language);
        QFETCH(bool, connected);
        PhoneWindow w(connected, width, language.toUtf8().constData());
        QVERIFY2(w.window, qPrintable(w.problems.join('\n')));
        // Rounded, the values of the recipe are longer.
        w.mixer->set_targetEc(350);
        w.mixer->set_ratio(2.5);
        w.mixer->set_volume(7.3);
        w.mixer->setRoundAmounts(true);
        w.allowed = w.unrestricted = false;
        if (QFile looks(w.dir.path() + "/check.json"); looks.open(QIODevice::WriteOnly)) {
            const double now = double(QDateTime::currentMSecsSinceEpoch());
            looks.write(QJsonDocument(QJsonObject{{"looks", QJsonArray{QJsonArray{now - 600 * Minute, 1, 1}, QJsonArray{now - Minute, 1, 0}}}}).toJson());
        }
        w.notices->wake();
        for (int page = 0; page < 5; ++page) {
            w.show(page);
            const QString cut = cutOff(w.window->contentItem(), width);
            QVERIFY2(cut.isEmpty(), qPrintable(QStringLiteral("page %1: %2").arg(page).arg(cut)));
        }
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // The recipe of the desktop's Water page, from the same values.
    void theRecipeIsTheDesktops() {
        PhoneWindow w;
        QVERIFY2(w.window, qPrintable(w.problems.join('\n')));
        PlanWindow desktop(40, 0, {{"mixer", w.mixer.get()}, {"climate", w.climate.get()}, {"light", w.light.get()}});
        QVERIFY(desktop.window);
        desktop.page(0);
        w.show(3);
        for (const bool round : {false, true}) {
            w.mixer->setRoundAmounts(round);
            QTest::qWait(60);
            const QString all = seenTexts(desktop.window->contentItem()).join('|'), mine = w.texts("phoneWater").join('|');
            for (const QString &text : {QString::number(w.mixer->tapLitres(), 'f', 2) + " l", QString::number(w.mixer->roLitres(), 'f', 2) + " l",
                                        QString::number(w.mixer->epsomGrams(), 'f', 2) + " g", QString::number(w.mixer->ecEstimate(), 'f', 0) + QStringLiteral(" µS/cm")}) {
                QVERIFY2(all.contains(text), qPrintable(text + " in " + all));
                QVERIFY2(mine.contains(text), qPrintable(text + " in " + mine));
            }
        }
        // Round amounts and the copy by a finger.
        const auto tap = [&](const char *name) {
            QQuickItem *button = w.item(name);
            QVERIFY(button);
            QQuickItem *flick = w.item("phoneWater")->property("contentItem").value<QQuickItem *>();
            flick->setProperty("contentY", qMax(0.0, button->mapToItem(flick->property("contentItem").value<QQuickItem *>(), {0, 0}).y() - 200));
            QTest::qWait(60);
            QTest::mouseClick(w.window, Qt::LeftButton, {}, w.middle(button));
        };
        tap("roundChip");
        QVERIFY(!w.mixer->roundAmounts());
        tap("copyRecipe");
        QVERIFY2(QGuiApplication::clipboard()->text().contains(QString::number(w.mixer->tapLitres(), 'f', 2)), qPrintable(QGuiApplication::clipboard()->text()));
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // The desktop's VPD page without its sources, live when asked to.
    void theVpdPageFollowsTheTent() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.climate->setFollowController(false);
        w.climate->setAirTemperature(30);
        w.climate->setHumidity(40);
        w.show(2);
        QTRY_VERIFY(!w.ac->busy());
        QVERIFY2(w.texts("phoneVpd").join('|').contains(QString::number(w.climate->leafVpd(), 'f', 2) + " kPa"), qPrintable(w.texts("phoneVpd").join('|')));
        QVERIFY(!w.texts("phoneVpd").contains("Sources and caveats"));
        QVERIFY(w.texts("phoneVpd").contains("Run a finger over the chart to read its values; a tap takes the temperature and humidity."));
        // A tap in the chart takes its values.
        QQuickItem *chart = w.item("vpdArea");
        QVERIFY(chart);
        QTest::qWait(60);
        QScopedPointer<QPointingDevice> finger(QTest::createTouchDevice());
        const QPoint at = w.middle(chart, 0.5, 0.4);
        QTest::touchEvent(w.window, finger.data()).press(0, at);
        QTest::touchEvent(w.window, finger.data()).release(0, at);
        QTRY_COMPARE(w.climate->airTemperature(), 24.0);
        QCOMPARE(w.climate->humidity(), 50.0);
        w.climate->setFollowController(true);
        QTRY_COMPARE(w.climate->humidity(), 55.0);
        QCOMPARE(w.climate->airTemperature(), 24.0);
        QVERIFY(w.texts("phoneVpd").contains("Live from the AC Infinity controller"));
        QTRY_VERIFY(w.texts("phoneVpd").contains("Run a finger over the chart to read its values."));   // live values are not replaced
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // A finger on the chart reads it at once and wherever it goes; the page
    // stands still meanwhile and no value changes. What was read goes after
    // three seconds.
    void aFingerReadsTheVpdChart_data() {
        QTest::addColumn<bool>("live");
        QTest::newRow("live") << true;
        QTest::newRow("set by hand") << false;
    }
    void aFingerReadsTheVpdChart() {
        QFETCH(bool, live);
        PhoneWindow w;
        QVERIFY(w.window);
        w.window->setHeight(560);   // so that the page could scroll
        w.climate->setFollowController(live);
        if (!live) {
            w.climate->setAirTemperature(30);
            w.climate->setHumidity(40);
        }
        w.show(2);
        QTRY_COMPARE(w.item("phoneVpd")->property("live").toBool(), live);
        QQuickItem *chart = w.item("vpdArea"), *tip = w.item("vpdTip");
        QVERIFY(chart && tip);
        QQuickItem *flick = w.item("phoneVpd")->property("contentItem").value<QQuickItem *>();
        const double air = w.climate->airTemperature(), humidity = w.climate->humidity();
        const auto reads = [&](double t, double h) {
            return tip->isVisible() && seenTexts(tip).join(' ') == QString::fromUtf8("%1 °C · %2 % · %3 kPa").arg(t).arg(h).arg(QString::number(w.climate->leafVpdAt(t, h), 'f', 2));
        };
        const auto unchanged = [&] { return w.climate->airTemperature() == air && w.climate->humidity() == humidity && flick->property("contentY").toDouble() == 0; };
        // Above the finger, which would hide it, and inside the window.
        const auto inSight = [&](const QPoint &finger) {
            const QRectF r = tip->mapRectToScene({0, 0, tip->width(), tip->height()});
            return r.left() >= 0 && r.right() <= w.window->width() && r.top() >= flick->mapToScene({0, 0}).y() && r.bottom() < finger.y() - 15;
        };
        QVERIFY(!tip->isVisible());
        QScopedPointer<QPointingDevice> finger(QTest::createTouchDevice());
        const auto to = [&](double x, double y) {
            const QPoint at = w.middle(chart, x, y);
            QTest::touchEvent(w.window, finger.data()).move(0, at);
            QTest::qWait(12);
            return at;
        };
        const QPoint start = w.middle(chart, 0.5, 0.4);
        QTest::touchEvent(w.window, finger.data()).press(0, start);
        QTRY_VERIFY2(reads(24, 50), qPrintable(seenTexts(tip).join(' ')));
        QVERIFY(inSight(start));
        // Straight down and up, which would scroll the page elsewhere.
        for (double y = 0.4; y < 0.9; y += 0.05)
            to(0.5, y);
        QPoint at = to(0.5, 32.5 / 36);
        QTRY_VERIFY2(reads(42, 50), qPrintable(seenTexts(tip).join(' ')));
        QVERIFY(inSight(at));
        for (double y = 0.9; y > 0.1; y -= 0.05)
            to(0.5, y);
        at = to(45.5 / 51, 0.5 / 36);
        QTRY_VERIFY2(reads(10, 10), qPrintable(seenTexts(tip).join(' ')));
        QVERIFY(inSight(at));
        to(-0.05, -0.02);   // beyond the edge the last cell counts
        QTRY_VERIFY2(reads(10, 100), qPrintable(seenTexts(tip).join(' ')));
        at = to(10.5 / 51, 15.5 / 36);
        QTRY_VERIFY2(reads(25, 80), qPrintable(seenTexts(tip).join(' ')));
        QVERIFY(unchanged());
        QElapsedTimer since;
        since.start();
        QTest::touchEvent(w.window, finger.data()).release(0, at);
        QTest::qWait(50);
        QVERIFY(reads(25, 80) && unchanged());
        QTRY_VERIFY_WITH_TIMEOUT(!tip->isVisible(), 10000);
        QVERIFY2(since.elapsed() >= 2900, qPrintable(QString::number(since.elapsed())));
        // Resting on one place reads as well, and takes nothing.
        QTest::touchEvent(w.window, finger.data()).press(0, start);
        QTest::qWait(700);
        QTest::touchEvent(w.window, finger.data()).release(0, start);
        QTest::qWait(50);
        QVERIFY(reads(24, 50) && unchanged());
        // A tap takes the values, unless they are the controller's.
        QTest::touchEvent(w.window, finger.data()).press(0, start);
        QTest::touchEvent(w.window, finger.data()).release(0, start);
        QTest::qWait(50);
        QVERIFY(reads(24, 50));
        QCOMPARE(w.climate->airTemperature(), live ? air : 24.0);
        QCOMPARE(w.climate->humidity(), live ? humidity : 50.0);
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // Scrolled so far that nothing fits above the finger, it still is in sight.
    void whatIsReadStaysInSight_data() {
        QTest::addColumn<int>("width");
        QTest::newRow("360") << 360;
        QTest::newRow("412") << 412;
    }
    void whatIsReadStaysInSight() {
        QFETCH(int, width);
        PhoneWindow w(true, width);
        QVERIFY(w.window);
        w.window->setHeight(560);
        w.show(2);
        QQuickItem *chart = w.item("vpdArea"), *tip = w.item("vpdTip");
        QVERIFY(chart && tip);
        QQuickItem *flick = w.item("phoneVpd")->property("contentItem").value<QQuickItem *>();
        flick->setProperty("contentY", chart->mapToItem(flick->property("contentItem").value<QQuickItem *>(), {0, chart->height() / 2}).y());
        QTest::qWait(60);
        const double top = flick->mapToScene({0, 0}).y();
        QScopedPointer<QPointingDevice> finger(QTest::createTouchDevice());
        for (double x = 0.02; x < 1; x += 0.06) {
            const QPoint at(w.middle(chart, x).x(), qRound(top) + 12);
            QTest::touchEvent(w.window, finger.data()).press(0, at);
            QTRY_VERIFY(tip->isVisible());
            QTest::qWait(30);
            const QRectF r = tip->mapRectToScene({0, 0, tip->width(), tip->height()});
            QVERIFY2(r.top() >= top && r.left() >= 0 && r.right() <= w.window->width(), qPrintable(QString::number(x)));
            QVERIFY2(!r.contains(at), qPrintable(QString::number(x)));
            // On past the upper edge: it does not follow out of sight.
            const QPoint beyond = at - QPoint(0, 60);
            QTest::touchEvent(w.window, finger.data()).move(0, beyond);
            QTest::qWait(30);
            QVERIFY2(tip->mapToScene({0, 0}).y() >= top, qPrintable(QString::number(x)));
            QTest::touchEvent(w.window, finger.data()).release(0, beyond);
        }
        // Below the lowest rows it lies over the legend, not under it.
        QQuickItem *whole = chart->parentItem();
        for (QQuickItem *other : whole->parentItem()->childItems())
            QVERIFY(other == whole || other->z() < whole->z());
    }

    // The connection lost between touch and letting go: the tap was one on
    // live values and takes nothing.
    void aTapOnLiveValuesTakesNothingLater() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.climate->setFollowController(true);
        w.show(2);
        QTRY_VERIFY(w.item("phoneVpd")->property("live").toBool());
        const double air = w.climate->airTemperature(), humidity = w.climate->humidity();
        QScopedPointer<QPointingDevice> finger(QTest::createTouchDevice());
        const QPoint at = w.middle(w.item("vpdArea"), 0.2, 0.8);
        QTest::touchEvent(w.window, finger.data()).press(0, at);
        w.climate->setFollowController(false);
        QTest::touchEvent(w.window, finger.data()).release(0, at);
        QTest::qWait(50);
        QCOMPARE(w.climate->airTemperature(), air);
        QCOMPARE(w.climate->humidity(), humidity);
    }

    // The chart first, then the leaf VPD as it is now, what is set below.
    void theVpdChartStandsFirst() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.show(2);
        const auto top = [&](const char *name) { return w.item(name)->mapToScene({0, 0}).y(); };
        QVERIFY(top("vpdArea") < 250);
        QVERIFY(top("vpdArea") + w.item("vpdArea")->height() < top("vpdResult"));
        QVERIFY(top("vpdResult") + w.item("vpdResult")->height() < top("vpdStage"));
    }

    // Next to the zone a scale shows on which side of the ideal band the leaf
    // VPD is, how far, and what would help; the same one as on the desktop.
    void theVpdScaleShowsTheWay() {
        PhoneWindow w;
        QVERIFY(w.window);
        PlanWindow desktop(40, 0, {{"climate", w.climate.get()}, {"light", w.light.get()}});
        QVERIFY(desktop.window);
        desktop.page(1);
        w.show(2);
        w.climate->setFollowController(false);
        w.climate->setAirTemperature(26);
        const auto middle = [](QQuickItem *i) { return i->mapToScene({i->width() / 2, 0}).x(); };
        const auto check = [&](QQuickItem *mark, QQuickItem *ideal, QQuickItem *track, QQuickItem *text, double humidity) {
            QVERIFY(mark && ideal && track && text);
            w.climate->setHumidity(humidity);
            QTest::qWait(40);
            const double left = ideal->mapToScene({0, 0}).x(), right = left + ideal->width(), at = middle(mark);
            const double start = track->mapToScene({0, 0}).x(), end = start + track->width();
            QVERIFY(at >= start - 1 && at <= end + 1);
            const double off = w.climate->toIdeal().value("off").toDouble();
            QVERIFY2(off < 0 ? at < left : off > 0 ? at > right : at >= left - 0.5 && at <= right + 0.5,
                     qPrintable(QString("%1 %: %2 in %3..%4").arg(humidity).arg(at).arg(left).arg(right)));
            const QString said = text->property("text").toString();
            QCOMPARE(said.contains("above ideal"), off > 0);
            QCOMPARE(said.contains("below ideal"), off < 0);
            if (off != 0) {
                QVERIFY2(said.contains(QString::number(qAbs(off), 'f', 2) + " kPa"), qPrintable(said));
                const double change = w.climate->toIdeal().value("humidity").toDouble();
                QVERIFY2(said.contains(QString("about %1 % %2").arg(qAbs(change)).arg(change > 0 ? "higher" : "lower")), qPrintable(said));
            }
        };
        for (const double humidity : {5.0, 25.0, 38.0, 45.0, 60.0, 99.0}) {
            check(w.item("vpdMark"), w.item("vpdIdeal"), w.item("vpdTrack"), w.item("vpdWay"), humidity);
            check(desktop.item("vpdMark"), desktop.item("vpdIdeal"), desktop.item("vpdTrack"), desktop.item("vpdWay"), humidity);
        }
        // Where more humidity brings mould it says cooler instead.
        w.climate->setAirTemperature(32);
        w.climate->setHumidity(45);
        QTest::qWait(40);
        QString said = w.item("vpdWay")->property("text").toString();
        QVERIFY2(said.contains("cooler") && !said.contains("higher"), qPrintable(said));
        // Too cold for any humidity: that is not blamed, least of all at 0 %.
        w.climate->setAirTemperature(10);
        w.climate->setHumidity(0);
        QTest::qWait(40);
        said = w.item("vpdWay")->property("text").toString();
        QVERIFY2(said.contains("below ideal.") && !said.contains("humid"), qPrintable(said));
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
        QVERIFY2(desktop.problems.isEmpty(), qPrintable(desktop.problems.join('\n')));
    }

    // M5: a switch for each kind, with the limits that count as text.
    void eachNoticeHasItsSwitch() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.show(4);
        const auto detail = [&](const char *kind) { return w.item(qPrintable(QStringLiteral("noticeLimit:") + kind))->property("text").toString(); };
        QCOMPARE(detail("warm"), QString::fromUtf8("Above 30 °C"));
        w.alerts->setTooWarm(28.5);
        QCOMPARE(detail("warm"), QString::fromUtf8("Above 28.5 °C"));
        QVERIFY2(detail("cold").contains(QString::number(w.alerts->tooCold())), qPrintable(detail("cold")));
        QVERIFY2(detail("humid").contains(QString::number(w.alerts->tooHumid())), qPrintable(detail("humid")));
        QQuickItem *flick = w.item("noticesCard");
        while (flick && !flick->inherits("QQuickFlickable"))
            flick = flick->parentItem();
        QVERIFY(flick);
        const auto tap = [&](const char *name) {
            QQuickItem *item = w.item(name);
            flick->setProperty("contentY", qMax(0.0, item->mapToItem(flick, {0, 0}).y() + flick->property("contentY").toDouble() - 300));
            QTest::qWait(40);
            QTest::mouseClick(w.window, Qt::LeftButton, {}, w.middle(item));
            QTest::qWait(40);
        };
        for (const char *kind : {"warm", "cold", "humid", "missing", "soil"}) {
            const QByteArray name = QByteArray("notice:") + kind;
            QVERIFY(w.item(name)->property("checked").toBool());
            tap(name);
            QVariantMap others = w.alerts->watched();
            QCOMPARE(others.take(kind).toBool(), false);
            QVERIFY2(std::all_of(others.cbegin(), others.cend(), [](const QVariant &on) { return on.toBool(); }), kind);
            QVERIFY(!w.item(name)->property("checked").toBool());
            tap(name);
            QVERIFY(w.alerts->watches(kind));
            QVERIFY(w.item(name)->property("checked").toBool());
        }
        // Changed elsewhere: the switch follows, also after it was tapped.
        w.alerts->setWatched("warm", false);
        QVERIFY(!w.item("notice:warm")->property("checked").toBool());
        // Each pot's limit; without the switch there is none to see.
        QQuickItem *pot = PlanWindow::named(w.item("noticePot:1"), "input");
        QVERIFY(pot && pot->isVisible());
        tap("noticePot:1");
        QTest::mouseClick(w.window, Qt::LeftButton, {}, w.middle(pot));
        QTest::keyClick(w.window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(w.window, Qt::Key_3);
        QVERIFY(!w.alerts->soilBelow().contains("1"));   // 3 % on the way to 35
        QTest::keyClick(w.window, Qt::Key_5);
        QTest::keyClick(w.window, Qt::Key_Return);
        QCOMPARE(w.alerts->soilBelow().value("1").toDouble(), 35.0);
        w.alerts->setWatched("soil", false);
        QVERIFY(!pot->isVisible());
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // Android is asked for no more than is needed, and what it does not allow is said.
    void whatAndroidHasToAllow() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.show(4);
        QVERIFY(w.asked.isEmpty());   // not before the app is on screen
        w.allowed = w.unrestricted = false;
        w.notices->wake();
        QCOMPARE(w.asked, (QStringList{"notices", "look"}));
        QVERIFY(w.item("noticesBlocked")->isVisible() && w.item("noticesHeldBack")->isVisible());
        QVERIFY(QMetaObject::invokeMethod(w.item("noticesOpenSettings"), "clicked"));
        QVERIFY(QMetaObject::invokeMethod(w.item("noticesUnrestrict"), "clicked"));
        QCOMPARE(w.asked.mid(2), (QStringList{"settings", "unrestricted"}));
        w.allowed = w.unrestricted = true;
        w.notices->wake();   // back from Android's settings
        QVERIFY(!w.item("noticesBlocked")->isVisible() && !w.item("noticesHeldBack")->isVisible());
        QCOMPARE(w.asked.mid(4), QStringList{"look"});   // each time, in case Android dropped the looks
        // Nothing wanted: no looks any more, and nothing to complain about.
        w.allowed = w.unrestricted = false;
        w.notices->wake();
        w.asked.clear();
        for (const char *kind : {"warm", "cold", "humid", "missing"})
            w.alerts->setWatched(kind, false);
        QVERIFY(w.asked.isEmpty());   // a pot with a limit is left
        w.alerts->setWatched("soil", false);
        QCOMPARE(w.asked, QStringList{"do not look"});
        QVERIFY(!w.item("noticesBlocked")->isVisible() && !w.item("noticesHeldBack")->isVisible());
        w.alerts->setWatched("humid", true);
        QCOMPARE(w.asked.mid(1), QStringList{"look"});
        w.ac->signOut();
        QCOMPARE(w.asked.mid(2), QStringList{"do not look"});

        QVERIFY(!w.item("noticesLately")->isVisible());

        PhoneWindow fresh(false);   // somebody who has just opened the app
        fresh.show(4);
        fresh.allowed = fresh.unrestricted = false;   // Android has not been asked yet
        fresh.notices->wake();
        QCOMPARE(fresh.asked, QStringList{"do not look"});
        const auto how = [&] { return fresh.item("noticesHow")->property("text").toString(); };
        QVERIFY2(how().contains("sign in"), qPrintable(how()));
        QVERIFY(!fresh.item("noticesBlocked")->isVisible() && !fresh.item("noticesHeldBack")->isVisible() && !fresh.item("noticesLately")->isVisible());
        for (const char *kind : {"warm", "cold", "humid", "missing", "soil"})
            fresh.alerts->setWatched(kind, false);
        QVERIFY2(how().contains("switched off"), qPrintable(how()));
        // The pots alone, without a login: the cloud is not asked, so it has not failed either.
        fresh.alerts->setWatched("soil", true);
        fresh.eco->setHost(fresh.gateway.host());
        QCOMPARE(fresh.asked.mid(1), (QStringList{"notices", "look"}));
        QVERIFY2(how().contains("quarter"), qPrintable(how()));
        if (QFile looks(fresh.dir.path() + "/check.json"); looks.open(QIODevice::WriteOnly))
            looks.write(QJsonDocument(QJsonObject{{"looks", QJsonArray{QJsonArray{double(QDateTime::currentMSecsSinceEpoch() - Minute), 1, 0}}}}).toJson());
        fresh.notices->wake();
        QString text = how();
        fresh.refuses = true;   // no promise of looks that Android does not make
        fresh.notices->wake();
        QVERIFY2(how().contains("did not agree"), qPrintable(how()));
        QVERIFY(!fresh.item("noticesLately")->isVisible());
        fresh.refuses = false;
        fresh.notices->wake();
        QCOMPARE(how(), text);
        const QString lately = fresh.item("noticesLately")->property("text").toString();
        QVERIFY2(lately.contains("Last look") && !lately.contains("did not answer"), qPrintable(lately));
    }

    void theSetupSaysWhenItLastLooked() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.show(4);
        const auto said = [&] { w.notices->wake(); return w.item("noticesLately")->property("text").toString(); };
        QCOMPARE(said(), QString("There has been no look yet."));
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto write = [&](const QList<int> &minutesAgo, int reached) {
            QJsonArray looks;
            for (const int ago : minutesAgo)
                looks << QJsonArray{double(now - ago * Minute), 800, reached};
            QFile f(w.dir.path() + "/check.json");
            QVERIFY(f.open(QIODevice::WriteOnly) && f.write(QJsonDocument(QJsonObject{{"looks", looks}}).toJson()) > 0);
        };
        write({62, 47, 1}, 1);
        QVERIFY2(said().contains("3 in 24 hours, the longest pause was 46 minutes"), qPrintable(said()));
        QVERIFY2(said().contains(QDateTime::fromMSecsSinceEpoch(now - Minute).toString("HH:mm")), qPrintable(said()));
        write({1}, 0);
        QVERIFY2(said().contains("did not answer") && !said().contains("24 hours"), qPrintable(said()));
        for (const char *kind : {"warm", "cold", "humid", "missing"})
            w.alerts->setWatched(kind, false);
        w.alerts->setSoilBelow(1, 30);   // now it is not asked at all
        QVERIFY2(said().contains("Last look") && !said().contains("did not answer"), qPrintable(said()));
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // What the looks have learned of the gateway counts in the app too.
    void whatALookLearnedOfTheGatewayCountsInTheApp() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.gateway.handler = [](const FakeServer::Request &) {
            return QByteArray(R"({"ch_soil":[{"channel":"1","name":"Left","battery":"0","humidity":"41%"}]})");
        };
        QFile f(w.dir.path() + "/check.json");
        QVERIFY(f.open(QIODevice::WriteOnly));
        w.eco->setHost(QString(w.gateway.host()).replace("127.0.0.1", "localhost"));   // not yet known
        f.write(QJsonDocument(QJsonObject{{"bars", w.eco->host()}}).toJson());
        f.close();
        Phone::wake(*w.ac, *w.eco, *w.notices);
        QTRY_COMPARE(w.eco->channels().size(), 1);
        QCOMPARE(w.eco->channels()[0].toMap().value("batteryState").toInt(), int(EcowittApi::BatteryLow));
    }

    // A look that comes while the page is open shows by itself.
    void theLastLookShowsWhileThePageIsOpen() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.show(4);
        w.notices->wake();
        const auto said = [&] { return w.item("noticesLately")->property("text").toString(); };
        QCOMPARE(said(), QString("There has been no look yet."));
        auto *often = w.notices->findChild<QTimer *>();
        QVERIFY(often && often->isActive() && often->interval() <= 60000);
        often->setInterval(10);
        QFile f(w.dir.path() + "/check.json");
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(QJsonDocument(QJsonObject{{"looks", QJsonArray{QJsonArray{double(QDateTime::currentMSecsSinceEpoch() - Minute), 800, 1}}}}).toJson());
        f.close();
        QTRY_VERIFY2(said().contains("Last look"), qPrintable(said()));
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // A controller without its humidity is not live: the sliders stay.
    void halfAReadingIsNotLive() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.climate->setFollowController(true);
        w.show(2);
        QTRY_VERIFY(w.item("phoneVpd")->property("live").toBool());
        const auto answer = w.cloud.server.handler;
        w.cloud.server.handler = [&](const FakeServer::Request &r) -> QByteArray {
            return r.path != "/api/user/devInfoListAll" ? answer(r)
                : R"({"code":200,"data":[{"devId":"77","devName":"Tent","devType":11,"online":1,"temperature":2510},
                                        {"devId":"78","devName":"Other","devType":11,"online":1,"temperature":1800,"humidity":7000}]})";
        };
        const double air = w.climate->airTemperature(), humidity = w.climate->humidity();
        w.ac->refresh();
        QTRY_COMPARE(w.ac->controllers().size(), 2);
        QTRY_VERIFY(!w.item("phoneVpd")->property("live").toBool());   // the other one's humidity does not count
        QCOMPARE(w.climate->airTemperature(), air);
        QCOMPARE(w.climate->humidity(), humidity);
        // The connection may go before the climate, as when the program ends.
        w.engine.reset();
        w.history.reset();
        w.ac.reset();
        w.climate->setFollowController(false);
    }

    // Scrolling with the finger on a slider changes no value.
    void scrollingChangesNothing() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.window->setHeight(560);
        w.climate->setFollowController(false);
        QScopedPointer<QPointingDevice> finger(QTest::createTouchDevice());
        for (const auto &[page, name, slider] : {std::tuple{2, "phoneVpd", "vpdAirSlider"}, {3, "phoneWater", "ecSlider"}, {3, "phoneWater", "volumeSlider"}}) {
            w.show(page);
            const auto values = [&] { return QList<double>{w.climate->airTemperature(), w.climate->humidity(), w.mixer->targetEc(), w.mixer->ratio(), w.mixer->volume()}; };
            QQuickItem *flick = w.item(name)->property("contentItem").value<QQuickItem *>(), *thing = w.item(slider);
            QVERIFY2(flick && thing, slider);
            flick->setProperty("contentY", qMax(0.0, thing->mapToItem(flick->property("contentItem").value<QQuickItem *>(), {0, 0}).y() - 250));
            QTest::qWait(60);
            const double top = flick->property("contentY").toDouble();
            const QList<double> before = values();
            const QPoint from = thing->mapToScene({thing->width() * 0.8, qMin(thing->height() / 2, 100.0)}).toPoint();
            QTest::touchEvent(w.window, finger.data()).press(0, from);
            for (int i = 1; i <= 12; ++i) {
                QTest::touchEvent(w.window, finger.data()).move(0, from + QPoint(i / 4, -120 * i / 12));
                QTest::qWait(12);
            }
            QTest::touchEvent(w.window, finger.data()).release(0, from + QPoint(3, -120));
            QTest::qWait(60);
            QVERIFY2(flick->property("contentY").toDouble() > top + 20, slider);
            QVERIFY2(values() == before, slider);
        }
    }

    // Android's fonts lack the small triangles and other shapes: drawn, not written.
    void noShapesAreWrittenAsText() {
        PhoneWindow w;
        QVERIFY(w.window);
        static const QRegularExpression shapes(QStringLiteral("[\\x{2190}-\\x{21ff}\\x{2300}-\\x{23ff}\\x{25a0}-\\x{27bf}]"));
        w.mixer->setRoundAmounts(true);
        for (int page = 0; page < 5; ++page) {
            w.show(page);
            const QStringList all = seenTexts(w.window->contentItem());
            for (const QString &text : all)
                QVERIFY2(!text.contains(shapes), qPrintable(text));
        }
    }

    // Not signed in yet: it says so and leads to the sign-in.
    void aNewPhoneLeadsToTheSignIn() {
        PhoneWindow w(false);
        QVERIFY(w.window);
        QQuickItem *button = w.item("openConnections");
        QVERIFY(button && button->isVisible());
        QTest::mouseClick(w.window, Qt::LeftButton, {}, w.middle(button));
        QTRY_COMPARE(w.page(), 4);
        QVERIFY(w.item("connectionsCard")->isVisible());
    }

    // Nobody fills in the soil: said where its line is shown.
    void theSoilsHistoryHasANote() {
        PhoneWindow w;
        QVERIFY(w.window);
        QMetaObject::invokeMethod(w.window, "openHistory", Q_ARG(QVariant, QVariant(QStringList{"soil:1"})));
        QTRY_VERIFY(w.item("soilNote")->isVisible());
        QCOMPARE(w.item("historyChart")->property("series").toList().size(), 1);
    }

    // Away from home the gateway does not answer: said once, calmly, and the
    // rest goes on.
    void withoutTheGatewayTheAirStays() {
        PhoneWindow w;
        QVERIFY(w.window);
        w.gateway.handler = [](const FakeServer::Request &) { return FakeServer::Drop; };
        w.eco->refresh();
        QTRY_COMPARE(w.eco->status(), int(Ecowitt::Failed));
        QTest::qWait(50);
        const QString soil = w.texts("soilCard").join('|');
        QVERIFY2(soil.contains("home network"), qPrintable(soil));
        QVERIFY2(!soil.contains("127.0.0.1"), qPrintable(soil));
        QVERIFY(w.texts("phoneNow").contains("24.0"));
    }

    // bin/deploy-phone with a stand-in for adb that keeps the "phone" in a folder.
    void deployScriptCopiesAndClosesAgain() {
        QTemporaryDir dir;
        const QDir root(dir.path());
        const auto write = [&](const char *name, const QByteArray &contents) {
            QFile file(root.filePath(name));
            root.mkpath(QFileInfo(file).path());
            QVERIFY(file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size());
        };
        const auto read = [&](const char *name) {
            QFile file(root.filePath(name));
            return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray("(none)");
        };
        write("bin/x", "");
        QVERIFY(QFile::copy(QStringLiteral(SRC_DIR "/../bin/deploy-phone"), root.filePath("bin/deploy-phone")));
        write("build-phone/growtool.apk", "closed");
        // Says of an APK what the real one does; its version is in a file next to it.
        write("Android/sdk/build-tools/37.0.0/aapt2", "#!/bin/sh\necho \"package: name='x' versionCode='$(cat \"$3.version\" 2>/dev/null || echo 1)' versionName='1'\"\n"
                                                      "[ \"$(cat \"$3\")\" = closed ] || echo application-debuggable\n");
        QVERIFY(QFile::setPermissions(root.filePath("Android/sdk/build-tools/37.0.0/aapt2"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        write("conf/calmag/vpd.json", R"({"leafOffset": -2})");
        write("conf/calmag/sensors.json", "{}");
        write("conf/calmag/drive.json", "{}");
        write("conf/calmag/settings.json", R"({"tapCa": 1.5})");
        write("data/calmag/history.jsonl", "{}\n");
        write("devices", "AAA111\tdevice\n");
        // run-as only works while the open build is on it.
        QVERIFY(root.mkpath("fake") && QFile::copy(QStringLiteral(SRC_DIR "/../tests/fake-adb.sh"), root.filePath("fake/adb")));
        QVERIFY(QFile::setPermissions(root.filePath("fake/adb"), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        QString said;
        const auto run = [&](const QStringList &arguments, const QString &phone = {}) {
            QProcessEnvironment vars;
            vars.insert("PATH", root.filePath("fake") + ":" + qEnvironmentVariable("PATH"));
            vars.insert("HOME", dir.path());
            vars.insert("FAKE", dir.path());
            vars.insert("TMPDIR", dir.path());
            vars.insert("XDG_CONFIG_HOME", root.filePath("conf"));
            vars.insert("XDG_DATA_HOME", root.filePath("data"));
            if (!phone.isEmpty())
                vars.insert("PHONE", phone);
            QProcess process;
            process.setProcessEnvironment(vars);
            process.setProcessChannelMode(QProcess::MergedChannels);
            process.start("sh", QStringList{root.filePath("bin/deploy-phone")} + arguments);
            if (!process.waitForFinished(20000))
                return -1;
            said = QString::fromUtf8(process.readAll());
            return process.exitCode();
        };
        QVERIFY(run({}) != 0);                    // may be another device: named first
        QCOMPARE(read("app"), QByteArray("(none)"));
        QVERIFY(run({"--settings"}, "AAA111") != 0);   // no open build yet
        QCOMPARE(read("app"), QByteArray("(none)"));
        // Two builds that do not belong together: the closed one could not go back over a newer open one.
        write("build-phone/growtool-open.apk", "open");
        write("build-phone/growtool-open.apk.version", "2");
        QVERIFY(run({"--settings"}, "AAA111") != 0);
        QCOMPARE(read("app"), QByteArray("(none)"));
        QVERIFY(QFile::remove(root.filePath("build-phone/growtool-open.apk.version")));
        write("build-phone/growtool.apk", "open");   // built open by mistake
        QVERIFY(run({"--settings"}, "AAA111") != 0);
        QCOMPARE(read("app"), QByteArray("(none)"));
        write("build-phone/growtool.apk", "closed");
        QVERIFY2(run({"--settings"}, "AAA111") == 0, qPrintable(said));
        QCOMPARE(read("phone/files/settings/calmag/vpd.json"), read("conf/calmag/vpd.json"));
        QCOMPARE(read("phone/files/settings/calmag/sensors.json"), QByteArray("{}"));
        QCOMPARE(read("phone/files/calmag/history.jsonl"), QByteArray("{}\n"));
        QCOMPARE(read("phone/files/settings/calmag/drive.json"), QByteArray("(none)"));
        QCOMPARE(read("phone/files/settings/calmag/settings.json"), read("conf/calmag/settings.json"));
        QCOMPARE(read("app"), QByteArray("closed"));
        // Android starts an app that was open again after an update; a second
        // start then hung. So it is closed first, and started by nobody.
        for (const QStringList &how : {QStringList{}, QStringList{"--settings"}}) {
            QFile::remove(root.filePath("log"));
            QVERIFY2(run(how) == 0, qPrintable(said));   // it has the app now
            const QByteArray log = read("log");
            QVERIFY2(log.contains("am force-stop") && log.indexOf("am force-stop") < log.indexOf(" install "), log);
            QVERIFY2(!log.contains("am start"), log);
        }
        // Something went wrong on the way: said, and the open build does not stay.
        // The files before the one that failed are not taken over either.
        const QByteArray before = read("phone/files/settings/calmag/sensors.json");
        write("conf/calmag/sensors.json", R"({"ecowittHost": ""})");
        write("spoil", "vpd.json");
        QVERIFY(run({"--settings"}) != 0);
        QCOMPARE(read("app"), QByteArray("closed"));
        QCOMPARE(read("phone/files/settings/calmag/sensors.json"), before);
        QVERIFY(QFile::remove(root.filePath("spoil")));
        // The cable pulled in between: the closed build goes back once it is there again.
        write("unplug", "");
        QVERIFY(run({"--settings"}) != 0);
        QVERIFY(!QFile::exists(root.filePath("gone")));
        QCOMPARE(read("app"), QByteArray("closed"));
        QVERIFY2(run({"--settings"}) == 0, qPrintable(said));
        QCOMPARE(read("phone/files/settings/calmag/sensors.json"), read("conf/calmag/sensors.json"));
        QVERIFY(!QFile::exists(root.filePath("conf/calmag/vpd.json.new")));
        // Only the watering page's values: the rest of the phone's stays.
        write("conf/calmag/settings.json", R"({"tapCa": 1.6})");
        write("conf/calmag/vpd.json", R"({"leafOffset": -3})");
        write("data/calmag/history.jsonl", "{\"t\": 1}\n");
        QVERIFY2(run({"--water"}) == 0, qPrintable(said));
        QCOMPARE(read("phone/files/settings/calmag/settings.json"), read("conf/calmag/settings.json"));
        QCOMPARE(read("phone/files/settings/calmag/vpd.json"), QByteArray(R"({"leafOffset": -2})"));
        QCOMPARE(read("phone/files/calmag/history.jsonl"), QByteArray("{}\n"));
        QCOMPARE(read("app"), QByteArray("closed"));
        // JSON, but not what the app can read: the phone's values stay.
        const QByteArray values = read("phone/files/settings/calmag/settings.json");
        write("conf/calmag/settings.json", "[]");
        QVERIFY(run({"--water"}) != 0);
        QCOMPARE(read("phone/files/settings/calmag/settings.json"), values);
        QVERIFY(QFile::remove(root.filePath("conf/calmag/settings.json")));
        QVERIFY(run({"--water"}) != 0);
    }
};

QTEST_MAIN(PhoneTests)
#include "phone_tests.moc"
