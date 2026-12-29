// How the program is laid out: the order of the tabs, columns that fit every
// width, what is folded away and how it opens, and that a warning shows
// without being looked for.

#include <QClipboard>
#include <QPointer>
#include <QScopeGuard>

#include "recording.h"
#include "alerts.h"
#include "fakecloud.h"
#include "planwindow.h"

// The whole program with a made-up tent: a controller, two soil sensors.
struct Tent {
    FakeCloud::Cloud cloud;
    FakeServer gateway;
    QTemporaryDir dir;
    MemoryStore store;
    std::unique_ptr<AcInfinity> ac;
    Ecowitt eco;
    Alerts alerts;
    int left = 41, right = 30, battery = 4;
    std::unique_ptr<PlanWindow> w;

    explicit Tent(int width = 480, bool connected = true, const QMap<QString, QObject *> &more = {})
        : eco(dir.path() + "/e.json"), alerts(dir.path() + "/a.json", dir.path() + "/sent.json") {
        cloud.furnish();
        gateway.handler = [this](const FakeServer::Request &) {
            return QStringLiteral(R"({"ch_soil":[{"channel":"1","name":"Left","battery":"5","humidity":"%1%"},
                                                 {"channel":"2","name":"Right","battery":"%3","humidity":"%2%"}]})").arg(left).arg(right).arg(battery).toUtf8();
        };
        if (connected)
            store.write("acinfinity-token", "tok");
        ac = std::make_unique<AcInfinity>(&store, cloud.server.url());
        ac->setPollInterval(0);
        if (connected) {
            eco.setHost(gateway.host());
            ac->start();
        }
        QMap<QString, QObject *> objects{{"acinfinity", ac.get()}, {"ecowitt", &eco}, {"alerts", &alerts}};
        objects.insert(more);
        w = std::make_unique<PlanWindow>(38, 6, objects, 1054);
        if (!w->window)
            return;
        w->window->setWidth(width);
        w->page(3);
        QTest::qWait(80);
    }
};

// What the plan page asks of the driver, to show any state of it.
class FakeDriver : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool on MEMBER on NOTIFY changed)
    Q_PROPERTY(bool waiting MEMBER no NOTIFY changed)
    Q_PROPERTY(bool checking MEMBER no NOTIFY changed)
    Q_PROPERTY(bool unfinished MEMBER no NOTIFY changed)
    Q_PROPERTY(QStringList inTheWay MEMBER inTheWay NOTIFY changed)
    Q_PROPERTY(QStringList before MEMBER before NOTIFY changed)
    Q_PROPERTY(QString error MEMBER error NOTIFY changed)
    Q_PROPERTY(double writtenAt MEMBER writtenAt NOTIFY changed)
    Q_PROPERTY(int fanAfterOn MEMBER zero CONSTANT)
    Q_PROPERTY(int fanAfterOff MEMBER zero CONSTANT)

public:
    bool on = true, no = false;
    QStringList inTheWay, before;
    QString error;
    double writtenAt = 0;
    int zero = 0;
    Q_INVOKABLE QVariantMap preview() const { return {{"ready", true}, {"lines", QStringList()}, {"switchOff", QStringList()}, {"why", ""}}; }

signals:
    void changed();
};

QString wordsOf(QQuickItem *item) {
    QString out = item->property("text").toString();
    for (QQuickItem *child : item->childItems())
        out += '|' + wordsOf(child);
    return out;
}

// The first thing in a block that is wider than the block, by its text or
// kind; nothing in what scrolls by itself.
QString sticksOut(QQuickItem *item, const QRectF &room) {
    for (QQuickItem *child : item->childItems()) {
        if (!child->isVisible() || child->width() <= 0 || child->height() <= 0)
            continue;
        const QRectF r = child->mapRectToScene({0, 0, child->width(), child->height()});
        if (r.left() < room.left() - 1 || r.right() > room.right() + 1)
            return QStringLiteral("%1 “%2” %3 to %4 in %5 to %6").arg(QLatin1String(child->metaObject()->className()),
                child->objectName() + wordsOf(child).left(80)).arg(r.left()).arg(r.right()).arg(room.left()).arg(room.right());
        if (child->clip() || child->inherits("QQuickFlickable") || child->inherits("QQuickCanvasItem")
            || child->inherits("QQuickAbstractButton"))   // its shadow is larger
            continue;
        if (const QString found = sticksOut(child, room); !found.isEmpty())
            return found;
    }
    return {};
}

// Every item of that kind that can be seen.
QList<QQuickItem *> seen(QQuickItem *root, const char *property) {
    QList<QQuickItem *> out;
    if (!root->isVisible())
        return out;
    if (root->property(property).isValid())
        out << root;
    for (QQuickItem *child : root->childItems())
        out << seen(child, property);
    return out;
}

class LayoutTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English)); }

    // The tent first, what is set up once last; the keys follow the tabs.
    void theTabsStandInTheOrderOfUse() {
        PlanWindow w(38, 0);
        QVERIFY2(w.window, qPrintable(w.problems.join('\n')));
        const auto title = [&] { return w.window->title().section(QString::fromUtf8("· "), 1); };
        const QStringList order{"Tent", "Plan", "Watering Mixer", "VPD", "Light", "Setup"};
        for (int i = 0; i < order.size(); ++i) {
            w.key(Qt::Key(Qt::Key_1 + i));
            QCOMPARE(title(), order[i]);
            QCOMPARE(w.item("tabs")->property("currentIndex").toInt(), i);
        }
        w.key(Qt::Key_Tab, Qt::ControlModifier);
        QCOMPARE(title(), order.first());
        w.key(Qt::Key_Tab, Qt::ControlModifier);
        QCOMPARE(title(), order[1]);
        w.key(Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier);
        w.key(Qt::Key_Backtab, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(title(), order.last());
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    void itBeginsWithTheTent() {
        // PlanWindow goes to the plan by itself; here a window that was not told to.
        PlanWindow w(38, 0);
        QQmlApplicationEngine engine;
        for (const char *name : {"translator", "theme", "mixer", "climate", "light", "plan", "acinfinity", "ecowitt", "history"})
            engine.rootContext()->setContextProperty(QLatin1String(name), w.engine->rootContext()->contextProperty(QLatin1String(name)));
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        QVERIFY(engine.rootObjects().first()->property("title").toString().endsWith("Tent"));
    }

    // At every width the blocks lie beside or below each other, never on top,
    // and nothing sticks out of the window.
    void theColumnsFitTheWindow_data() {
        QTest::addColumn<int>("width");
        QTest::addColumn<int>("columns");
        // Omarchy's fonts are monospaced, so wider than the tests' own one.
        QTest::addColumn<QString>("font");
        QTest::newRow("smallest") << 380 << 1 << "monospace";
        QTest::newRow("narrow") << 480 << 1 << "monospace";
        QTest::newRow("before two") << 699 << 1 << "monospace";
        QTest::newRow("two") << 700 << 2 << "monospace";
        QTest::newRow("two, other font") << 700 << 2 << "";
        QTest::newRow("half a screen") << 955 << 2 << "monospace";
        QTest::newRow("three") << 1400 << 3 << "monospace";
        QTest::newRow("a whole screen") << 1920 << 3 << "monospace";
        QTest::newRow("a large screen") << 2560 << 3 << "";
    }
    void theColumnsFitTheWindow() {
        QFETCH(int, width);
        QFETCH(int, columns);
        QFETCH(QString, font);
        const QFont before = QGuiApplication::font();
        const auto back = qScopeGuard([&] { QGuiApplication::setFont(before); });
        if (!font.isEmpty())
            QGuiApplication::setFont(QFont(font));
        Tent t(width);
        QVERIFY2(t.w->window, qPrintable(t.w->problems.join('\n')));
        QTRY_VERIFY(t.ac->status() == AcInfinity::Connected && t.eco.channels().size() == 2);
        QStringList tooWide;
        for (int page = 0; page < 6; ++page) {
            t.w->page(page);
            for (int part = 0; part < (page == 4 ? 2 : 1); ++part) {
                if (page == 4)
                    t.w->part(part);
                QTest::qWait(80);
                const QList<QQuickItem *> layouts = seen(t.w->window->contentItem(), "tops");
                QCOMPARE(layouts.size(), 1);
                QQuickItem *layout = layouts.first();
                QCOMPARE(layout->property("count").toInt(), qMin(columns, layout->property("most").toInt()));
                QList<QRectF> blocks;
                for (QQuickItem *block : layout->childItems()) {
                    if (!block->isVisible() || block->height() < 1)
                        continue;
                    const QRectF r = block->mapRectToScene({0, 0, block->width(), block->height()});
                    const QByteArray where = QByteArray::number(page) + '/' + QByteArray::number(part);
                    QVERIFY2(r.left() >= 0 && r.right() <= width + 0.5, where);
                    if (const QString wide = sticksOut(block, r); !wide.isEmpty())
                        tooWide << where + ": " + wide;
                    for (const QRectF &other : std::as_const(blocks))
                        QVERIFY2(!r.adjusted(1, 1, -1, -1).intersects(other), where);
                    blocks << r;
                }
                QVERIFY(blocks.size() >= 2);
                double end = 0;
                for (const QRectF &r : std::as_const(blocks))
                    end = qMax(end, r.bottom());
                QVERIFY(std::abs(layout->mapRectToScene({0, 0, 1, layout->height()}).bottom() - end) < 1);
            }
        }
        QVERIFY2(tooWide.isEmpty(), qPrintable(tooWide.join('\n')));
        QVERIFY2(t.w->problems.isEmpty(), qPrintable(t.w->problems.join('\n')));
    }

    // The VPD page's chart is on the left, on top where there is one column;
    // the sources come last.
    void theVpdChartStandsFirst_data() {
        QTest::addColumn<int>("columns");
        QTest::newRow("480") << 1;
        QTest::newRow("955") << 2;
        QTest::newRow("1920") << 3;
    }
    void theVpdChartStandsFirst() {
        QFETCH(int, columns);
        PlanWindow w(38, 0);
        QVERIFY2(w.window, qPrintable(w.problems.join('\n')));
        w.window->setWidth(QByteArray(QTest::currentDataTag()).toInt());
        w.page(1);
        QTRY_VERIFY(w.shown("vpdArea") && w.item("vpdResult"));
        QTest::qWait(80);
        const auto place = [&](const char *name) { QQuickItem *i = w.item(name); return i->mapRectToScene({0, 0, i->width(), i->height()}); };
        const QRectF chart = place("vpdArea"), set = place("vpdStage"), result = place("vpdResult"), sources = place("vpdSources");
        QVERIFY(chart.top() < 250);
        if (columns == 1) {
            QVERIFY(chart.bottom() < set.top() && set.bottom() < result.top() && result.bottom() < sources.top());
        } else {
            QVERIFY(chart.right() < set.left() && chart.right() < result.left());
            QVERIFY(columns == 2 ? set.bottom() < result.top() : set.right() < result.left());
            QVERIFY(chart.bottom() < sources.top() && sources.right() < set.left());
        }
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // Every tab's word can be read in a narrow window, also in German.
    void theTabsAreNotCutOff_data() {
        QTest::addColumn<QByteArray>("language");
        QTest::addColumn<int>("width");
        for (const char *language : {"en", "de"})
            for (int width : {380, 480, 955})
                QTest::addRow("%s %d", language, width) << QByteArray(language) << width;
    }
    void theTabsAreNotCutOff() {
        QFETCH(QByteArray, language);
        QFETCH(int, width);
        qputenv("CALMAG_TEST_LANGUAGE", language);
        const QFont before = QGuiApplication::font();
        QGuiApplication::setFont(QFont("monospace"));
        const auto back = qScopeGuard([&] { qunsetenv("CALMAG_TEST_LANGUAGE"); QGuiApplication::setFont(before); });
        PlanWindow w(38, 0);
        w.window->setWidth(width);
        QTest::qWait(80);
        int seenTabs = 0;
        double end = 0;
        for (int i = 0; i < w.item("tabs")->property("count").toInt(); ++i) {
            QQuickItem *tab = nullptr;
            QVERIFY(QMetaObject::invokeMethod(w.item("tabs"), "itemAt", Q_RETURN_ARG(QQuickItem *, tab), Q_ARG(int, i)) && tab);
            auto *label = tab->property("contentItem").value<QQuickItem *>();
            QVERIFY(label);
            QVERIFY2(label->width() >= label->implicitWidth() - 0.5, qPrintable(tab->property("text").toString()));
            const QRectF r = tab->mapRectToScene({0, 0, tab->width(), tab->height()});
            QVERIFY(r.left() >= end - 0.5 && r.right() <= width + 0.5);
            end = r.right();
            ++seenTabs;
        }
        QCOMPARE(seenTabs, 6);
    }

    // Nothing of the tent has to be scrolled to on a whole screen.
    void theTentFitsOnAScreen() {
        Tent t(1920);
        QTRY_VERIFY(t.ac->status() == AcInfinity::Connected && t.eco.channels().size() == 2);
        QTest::qWait(80);
        QQuickItem *layout = seen(t.w->window->contentItem(), "tops").first();
        const double end = layout->mapRectToScene({0, 0, 1, layout->height()}).bottom();
        QVERIFY2(end <= 1054, qPrintable(QString::number(end)));
    }

    // A device is one line; a click or a key opens its controls, one at a time.
    // F-013 of 26.12.2026: the number goes with its verdict.
    void anotherLeafOffsetShowsAtTheTent() {
        Tent t;
        QTRY_COMPARE(t.ac->status(), AcInfinity::Connected);
        const auto number = [&] { return t.w->item("airVpd")->property("number").toString(); };
        QTRY_VERIFY(t.w->shown("airVpd") && number() != "–");
        const QString before = number();
        t.w->climate->setLeafOffset(3);
        QVERIFY(number() != before);
    }

    // With the lamps off the tent's leaf VPD takes the offset for that, and the
    // VPD page that follows the controller says the same.
    void inTheDarkTheOtherLeafOffsetCounts() {
        Tent t;
        Climate *climate = t.w->climate.get();
        climate->setLeafOffset(-2);
        climate->setLeafOffsetDark(1);
        followAir(*climate, *t.ac);
        climate->setFollowController(true);
        const auto number = [&] { return t.w->item("airVpd")->property("number").toString(); };
        const auto with = [&](double offset) {
            const QVariantMap c = t.ac->controllers().value(t.ac->tentIndex()).toMap();
            return QString::number(Vpd::leafVpd(c.value("temperature").toDouble(), c.value("humidity").toDouble(), offset), 'f', 2);
        };
        QTRY_VERIFY(t.w->shown("airVpd") && liveLight(t.ac->controllers()) == 0);
        QTRY_COMPARE(number(), with(1));
        QVERIFY(!climate->lampsOn());
        t.cloud.speed = 7;
        t.ac->refresh();
        QTRY_COMPARE(liveLight(t.ac->controllers()), 1);
        QTRY_COMPARE(number(), with(-2));
        QVERIFY(climate->lampsOn());
        QCOMPARE(liveLight({}), -1);
        // Offline the last readings stay, and so does the offset they had.
        t.cloud.speed = 0;
        t.ac->refresh();
        QTRY_COMPARE(number(), with(1));
        t.cloud.online = false;
        t.ac->refresh();
        QTRY_VERIFY(!t.ac->controllers().value(t.ac->tentIndex()).toMap().value("online").toBool() && !t.ac->busy());
        QTest::qWait(60);
        QCOMPARE(number(), with(1));
        QVERIFY2(t.w->problems.isEmpty(), qPrintable(t.w->problems.join('\n')));
    }

    // By hand the page is told whether the lamps are on, once that matters.
    void theVpdPageAsksForTheLamps() {
        PlanWindow w(38, 6);
        w.page(1);
        QTest::qWait(80);
        w.climate->setFollowController(false);
        QVERIFY(!w.shown("vpdLamps") && w.shown("leafOffsetDark"));
        QVERIFY(w.text("leafOffsetHint").startsWith("With the lamps off the same"));
        w.climate->setLeafOffsetDark(1);
        QTRY_VERIFY(w.shown("vpdLamps") && w.item("vpdLamps")->width() > 100);
        const double lit = w.climate->leafVpd();
        w.click("vpdLamps", 0.75);
        QVERIFY(!w.climate->lampsOn() && w.climate->leafVpd() > lit);
        w.click("vpdLamps", 0.25);
        QCOMPARE(w.climate->leafVpd(), lit);
        // Emptied, the field is the lamps-on value again.
        w.click("leafOffsetDark", 0.8);
        w.key(Qt::Key_A, Qt::ControlModifier);
        w.key(Qt::Key_Delete);
        QVERIFY(!w.climate->leafOffsetDarkSet());
        QTRY_VERIFY(!w.shown("vpdLamps"));
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    void aDeviceOpensOnAClick() {
        Tent t;
        QTRY_VERIFY(t.w->item("port:1") && t.w->item("port:1")->width() > 0);
        QTest::qWait(60);
        QVERIFY(!t.w->shown("portMode:1") && !t.w->shown("portMode:3"));
        t.w->click("port:1");
        QVERIFY(t.w->shown("portMode:1") && !t.w->shown("portMode:3"));
        QTest::qWait(60);
        t.w->click("port:3");
        QVERIFY(!t.w->shown("portMode:1") && t.w->shown("portMode:3"));
        // It stays open when the next readings come.
        t.ac->refresh();
        QTRY_VERIFY(!t.ac->busy());
        QTest::qWait(60);
        QVERIFY(t.w->shown("portMode:3"));
        t.w->click("port:3");
        QVERIFY(!t.w->shown("portMode:3"));
        QPointer<QQuickItem> row = t.w->item("port:2");
        row->forceActiveFocus();
        t.w->key(Qt::Key_Space);
        QVERIFY(t.w->shown("portMode:2"));
        // New readings leave the keyboard where it was.
        t.ac->refresh();
        QTRY_VERIFY(!t.ac->busy());
        QTest::qWait(60);
        QVERIFY(row && row->hasActiveFocus() && t.w->shown("portMode:2"));
        QVERIFY2(t.w->problems.isEmpty(), qPrintable(t.w->problems.join('\n')));
    }

    // The pot below its limit says so; without a limit none does.
    void aDryPotSaysSo() {
        Tent t;
        QTRY_VERIFY(t.w->item("soilDry:2") && t.eco.channels().size() == 2);
        QVERIFY(!t.w->shown("soilDry:1") && !t.w->shown("soilDry:2"));
        t.alerts.setSoilBelow(1, 35);
        t.alerts.setSoilBelow(2, 35);
        QTRY_VERIFY(t.w->shown("soilDry:2"));
        QVERIFY(!t.w->shown("soilDry:1"));
        QCOMPARE(t.w->text("soilDry:2"), QString("water now"));
        t.right = 60;
        t.eco.refresh();
        QTRY_VERIFY(!t.w->shown("soilDry:2"));
    }

    void aLowSensorBatteryShowsAtItsPot() {
        Tent t;
        QTRY_VERIFY(t.w->item("soilBattery:2") && t.eco.channels().size() == 2);
        QVERIFY(!t.w->shown("soilBattery:1") && !t.w->shown("soilBattery:2"));
        t.battery = 1;
        t.eco.refresh();
        QTRY_VERIFY(t.w->shown("soilBattery:2"));
        const auto known = [&t](int sinceSecs) {
            return tentReading(*t.ac, t.eco, QDateTime::currentDateTime().addSecs(sinceSecs)).soilBattery;
        };
        QCOMPARE(known(0), (QMap<int, int>{{1, EcowittApi::BatteryGood}, {2, EcowittApi::BatteryLow}}));
        QVERIFY(known(700).isEmpty());   // old readings do not count
        QVERIFY(!t.w->shown("soilBattery:1"));
        t.battery = 3;
        t.eco.refresh();
        QTRY_VERIFY(!t.w->shown("soilBattery:2"));
        t.battery = 0;   // this gateway counts bars (the other pot has five), so empty
        t.eco.refresh();
        QTRY_VERIFY(t.w->shown("soilBattery:2"));
    }

    // Without a controller the page says so and leads to the connections.
    void withoutAControllerItLeadsToTheConnections() {
        Tent t(480, false);
        t.w->window->setHeight(860);
        QTest::qWait(60);
        QVERIFY(t.w->shown("notConnected") && !t.w->shown("soilCard"));
        t.w->click("openConnections");
        QTRY_VERIFY(t.w->shown("connectionsCard"));
        QVERIFY(t.w->window->title().endsWith("Setup"));
        // The card itself, not only its page, which begins with others; and
        // the way to the grow leads to the top again.
        const auto top = [&](const char *name) { return t.w->item(name)->mapToScene({0, 0}).y(); };
        const auto inSight = [&] {
            return top("connectionsCard") > 0 && top("connectionsCard") + qMin(t.w->item("connectionsCard")->height(), 400.0) <= t.w->window->height();
        };
        QTRY_VERIFY(inSight());
        QVERIFY(top("tentStage") < 0);   // it had to be scrolled to
        t.w->page(3);
        QTest::qWait(60);
        t.w->click("growChange");
        QTRY_VERIFY(top("tentStage") > 0 && top("tentStage") < 300);
        QVERIFY2(t.w->problems.isEmpty(), qPrintable(t.w->problems.join('\n')));
    }

    // Without devices the history takes their room.
    void withoutDevicesNoColumnStaysEmpty() {
        Tent t(1920, false);
        QTest::qWait(80);
        QQuickItem *layout = seen(t.w->window->contentItem(), "tops").first();
        double right = 0;
        for (QQuickItem *block : layout->childItems())
            if (block->isVisible() && block->height() > 1)
                right = qMax(right, block->x() + block->width());
        QVERIFY(std::abs(right - layout->width()) < 1);
        QVERIFY(t.w->item("historySpan")->width() > layout->width() / 2);
    }

    // The driver's trouble shows beside the curves too, and the way to the
    // photos leads to the overview.
    void theCurvesDoNotHideTrouble() {
        FakeDriver driver;
        PlanWindow w(38, 0, {{"driver", &driver}});
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
        w.part(1);
        QVERIFY(!w.shown("driveWarning"));
        driver.inTheWay = QStringList{"my light"};
        emit driver.changed();
        QTRY_VERIFY(w.shown("driveWarning") && w.text("driveWarning").contains("my light"));
        driver.error = "No answer.";
        emit driver.changed();
        QTRY_COMPARE(w.text("driveWarning"), QString("No answer."));
        w.page(3);
        QMetaObject::invokeMethod(w.window, "showPhotoQuestions");
        QTRY_VERIFY(w.shown("planTimeline") && !w.shown("driveWarning"));
    }

    // What is due stands on the tent page, and can be ticked there.
    void whatIsDueStandsOnTheTent() {
        Tent t;
        t.w->climate->setBloomStart(t.w->now.addDays(-2).toString(Qt::ISODate));
        QTRY_VERIFY(t.w->item("tent:careDone:topdress"));   // seven days before the change, so past
        QVERIFY(!t.w->item("tent:careDone:stripBloom"));    // not yet
        QTest::qWait(60);
        t.w->click("tent:careDone:topdress");
        QTRY_VERIFY(!t.w->item("tent:careDone:topdress"));
        for (const QVariant &c : t.w->plan->care())
            if (c.toMap().value("key") == "topdress")
                QVERIFY(!c.toMap().value("done").toString().isEmpty());
        QVERIFY(t.w->text("growNow").contains("day 3"));
        t.w->climate->addStrain("First", 56, 63);
        QTRY_VERIFY(t.w->shown("tentHarvest:0"));
        QVERIFY(t.w->text("tentHarvest:0").contains("First") && t.w->text("tentHarvest:0").contains("54"));
        t.w->click("growChange");
        QTRY_VERIFY(t.w->shown("tentStage"));
        QVERIFY2(t.w->problems.isEmpty(), qPrintable(t.w->problems.join('\n')));
    }

    // The plan's parts: nothing stays chosen where it cannot be seen, and a
    // change on either can be taken back from both.
    void thePlansTwoParts() {
        PlanWindow w;
        QVERIFY(w.shown("planTimeline") && !w.shown("planView"));
        w.choose(w.plan->todayAt() + 0.5);   // yesterday may be in the week before
        QVERIFY(w.shown("timelineCard"));
        w.part(1);
        QVERIFY(!w.shown("planTimeline") && w.shown("planView"));
        QCOMPARE(w.item("planTimeline")->property("picked").toString(), QString());
        w.plan->remember("stripBloom");
        w.plan->moveCare("stripBloom", w.plan->bloomAt() + 25);
        const QDate moved = w.careDate("stripBloom");
        w.part(0);
        QTRY_VERIFY(w.item("planUndo")->isEnabled());
        w.click("planUndo");
        QVERIFY(w.careDate("stripBloom") != moved);
        w.part(1);
        w.key(Qt::Key_1);
        w.key(Qt::Key_2);
        QVERIFY(w.shown("planView"));   // stays where it was
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    // Folded parts open with the mouse and the keyboard.
    void whatIsFoldedOpens() {
        PlanWindow w(38, 0);
        for (const auto &[page, fold] : QList<QPair<int, QByteArray>>{{0, "waterFold"}, {0, "waterSources"}, {1, "vpdSources"}, {2, "levelTable"},
                                                                       {2, "lightStudies"}, {2, "lightSources"}}) {
            w.page(page);
            QTest::qWait(60);
            QQuickItem *part = w.item(fold);
            QVERIFY2(part && !part->property("open").toBool(), fold);
            const double closed = part->implicitHeight();
            w.click(fold + "Header");
            QVERIFY2(part->property("open").toBool(), fold);
            QTRY_VERIFY2(part->implicitHeight() > closed + 40, fold);
            w.item(fold + "Header")->forceActiveFocus();
            w.key(Qt::Key_Space);
            QVERIFY2(!part->property("open").toBool(), fold);
        }
        // The key of the water page still works.
        w.page(0);
        w.key(Qt::Key_1);
        w.key(Qt::Key_3);
        w.key(Qt::Key_W);
        QVERIFY(w.item("waterFold")->property("open").toBool());
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    void theRecipeIsCopiedWithAButton() {
        PlanWindow w(38, 0);
        w.page(0);
        QTest::qWait(60);
        QGuiApplication::clipboard()->clear();
        w.click("copyRecipe");
        QTRY_VERIFY(QGuiApplication::clipboard()->text().contains("RO water"));
        QCOMPARE(w.text("copyRecipe"), QString("Recipe copied"));
    }
};

QTEST_MAIN(LayoutTests)
#include "layout_tests.moc"
