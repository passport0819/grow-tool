// The timeline on the Plan page: what a review of 0.12.0 found (24.12.2026).

#include "planwindow.h"

class TimelineTests : public QObject {
    Q_OBJECT

public:
    // As a private slot it would never be called.
    static void initMain() { qputenv("TZ", "Europe/Paris"); }

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English)); }

    // F-001
    void escapeClosesTheCardWhereverTheKeysGo() {
        PlanWindow w;
        QSignalSpy quits(w.engine.get(), &QQmlEngine::quit);
        const int today = w.plan->todayAt();
        w.view(3);
        w.choose(today - 2 + 0.5);
        QVERIFY(w.shown("timelineCard"));
        w.view(2);   // takes the keys away from the timeline
        QVERIFY(w.shown("timelineCard"));
        w.key(Qt::Key_Escape);
        QCOMPARE(quits.size(), 0);
        QVERIFY(!w.shown("timelineCard"));
        // The help over it goes first.
        w.choose(today - 2 + 0.5);
        w.key(Qt::Key_Question);
        QVERIFY(w.window->property("helpVisible").toBool());
        w.key(Qt::Key_Escape);
        QVERIFY(!w.window->property("helpVisible").toBool());
        QVERIFY(w.shown("timelineCard"));
        // On another page the card is out of sight and does not count.
        w.page(3);
        w.key(Qt::Key_Escape);
        QCOMPARE(quits.size(), 1);
        QCOMPARE(w.problems, QStringList());
    }

    // F-002
    void todayIsGrowthUntilTheButtonIsPressed() {
        PlanWindow w(45);
        QCOMPARE(w.plan->bloomAt(), w.plan->todayAt());
        QVERIFY(!w.plan->flipped());
        w.view(0);
        QVERIFY(w.shown("timelineStage:0") && !w.shown("timelineStage:1"));
        w.view(3);
        const double border = w.item("timelineStage:1")->x();
        QVERIFY(std::abs(w.item("timelineChart")->mapToScene({border, 0}).x() - w.at(w.plan->todayAt() + 1).x()) <= 1);
        w.plan->flipNow();
        w.view(0);
        QVERIFY(!w.shown("timelineStage:0") && w.shown("timelineStage:1"));
    }

    // F-003
    void workFollowsThePointerToTheEdge() {
        // The top-dressing is planned for the second day of this week.
        const QDate now = QDate::currentDate();
        const int weekday = (now.dayOfWeek() - int(QLocale().firstDayOfWeek()) + 7) % 7;
        PlanWindow w(35 + weekday - 1);
        const QDate before = w.careDate("topdress");
        QCOMPARE(before, now.addDays(1 - weekday));
        // Held at its name, a day behind the bar itself.
        QQuickItem *name = w.item("timelineBar:care:topdress")->childItems().last();
        const QPoint start = name->mapToScene({name->property("width").toDouble() * 0.15, 8}).toPoint();
        QVERIFY(start.x() > w.at(w.from() + 2).x());
        const QPoint end = start + QPoint(qRound(5 * w.item("planTimeline")->property("perDay").toDouble()), 0);
        QVERIFY(end.x() > w.at(w.to()).x() && end.x() < w.window->width());
        w.drag(start, end);
        QCOMPARE(w.careDate("topdress"), before.addDays(5));
    }
    void aShortWayMovesNoDay() {
        PlanWindow w;
        w.item("timelineChart")->forceActiveFocus();
        const QDate before = w.careDate("topdress");
        w.view(3);
        w.choose(w.plan->todayAt() + int(w.now.daysTo(before)) + 0.5);
        w.view(1);   // the week with the work in it
        const double perDay = w.item("planTimeline")->property("perDay").toDouble();
        QVERIFY(perDay > 20);
        const QPoint held = w.item("timelineBar:care:topdress")->mapToScene({3, 8}).toPoint();
        w.drag(held, held - QPoint(qRound(perDay * 0.3), 0));
        QCOMPARE(w.careDate("topdress"), before);
        w.drag(held, held + QPoint(qRound(perDay * 0.8), 0));
        QCOMPARE(w.careDate("topdress"), before.addDays(1));
    }

    // F-004: the clocks go back on 25.10.2026 and on on 28.3.2027.
    void aLongDayRunsForwardOnly() {
        for (const QDate &day : {QDate(2026, 10, 25), QDate(2027, 3, 28), QDate(2026, 12, 1)}) {
            const qint64 begin = Days::startOf(day), end = Days::startOf(day.addDays(1));
            double last = -1;
            for (qint64 t = begin; t < end; t += History::SpacingMs) {
                const double at = History::dayPlace(t, day);
                QVERIFY(at > last && at >= 0 && at < 1);
                last = at;
            }
            QCOMPARE(History::dayPlace(begin, day.addDays(-2)), 2.0);
            QCOMPARE(History::dayPlace(end, day), 1.0);
        }
        QCOMPARE((Days::startOf({2026, 10, 26}) - Days::startOf({2026, 10, 25})) / 3600000, 25);   // the test's zone does it
    }

    // F-005
    void anotherLeafOffsetShowsAtOnce() {
        PlanWindow w(38, 14);   // so that the week before has readings, whatever day it is
        const auto first = [&] { return w.item("timelineLane:vpd")->property("points").toList().value(0).toList().value(1).toDouble(); };
        w.click("timelineBack");
        const double before = first();
        QVERIFY(before > 0);
        w.climate->setLeafOffset(0);
        QTest::qWait(50);
        QVERIFY(std::abs(first() - before) > 0.05);
    }

    // F-006
    void theChosenDayStaysInSight() {
        PlanWindow w;
        w.view(3);
        w.choose(0.5);
        QVERIFY(w.shown("timelineCard"));
        const QString day = w.text("timelineCardTitle");
        for (int i = 0; i < 3; ++i)
            w.key(Qt::Key_Left);
        QVERIFY(w.shown("timelineCard"));
        QCOMPARE(w.text("timelineCardTitle"), day);
        w.key(Qt::Key_Right);
        QVERIFY(w.text("timelineCardTitle") != day);
        w.choose(w.to() - 0.5);
        w.key(Qt::Key_Right);
        QVERIFY(w.shown("timelineCard"));
        // Where the pages go on, so does the day.
        w.view(1);
        w.click("timelineCardClose");
        w.item("timelineChart")->forceActiveFocus();
        w.key(Qt::Key_Home);
        w.choose(w.to() - 0.5);
        const int before = w.from();
        w.key(Qt::Key_Right);
        QCOMPARE(w.from(), before + 7);
        QVERIFY(w.shown("timelineCard"));
    }

    // F-007
    void anotherFirstDayKeepsTheDatesInSight() {
        PlanWindow w;
        w.view(2);
        w.click("timelineBack");
        const QString title = w.text("timelineTitle");
        w.climate->setGrowStart(w.now.addDays(-8).toString(Qt::ISODate));
        QTest::qWait(50);
        QCOMPARE(w.text("timelineTitle"), title);
        w.click("timelineToday");
        QVERIFY(w.from() <= w.plan->todayAt() && w.plan->todayAt() < w.to());
    }

    // F-008
    void theKeysMoveTheWorkThatWasClicked() {
        PlanWindow w;
        const QDate strip = w.careDate("stripBefore"), dress = w.careDate("topdress");
        QCOMPARE(strip, dress);
        w.view(3);
        const int x = w.plan->todayAt() + int(w.now.daysTo(dress));
        QTest::mouseClick(w.window, Qt::LeftButton, {}, w.at(x + 0.5, "timelineBar:care:topdress"));
        QTest::qWait(40);
        w.key(Qt::Key_Right, Qt::ShiftModifier);
        w.key(Qt::Key_Right, Qt::ShiftModifier);
        QCOMPARE(w.careDate("topdress"), dress.addDays(2));
        QCOMPARE(w.careDate("stripBefore"), strip);
    }

    // F-011: the fan changes its rule later than the lamps when the plan sets it.
    void theFansLimitsChangeWhenTheFanDoes() {
        PlanWindow w;
        QQuickItem *timeline = w.item("planTimeline");
        const auto parts = [&](const char *metric, int line) {
            QVariant lines;
            QMetaObject::invokeMethod(timeline, "planLines", Q_RETURN_ARG(QVariant, lines), Q_ARG(QVariant, QString(metric)));
            return lines.toList().value(line).toMap().value("parts").toList();
        };
        w.view(0);
        const int today = w.plan->todayAt();
        const double on = w.plan->setting("lampsOnGrowth") / 1440.0;
        const auto edges = [&](const QVariantList &list) {
            QList<int> out;   // minutes of the day
            for (const QVariant &p : list)
                for (int i : {0, 1})
                    out << qRound((p.toList()[i].toDouble() - today) * 1440);
            return out;
        };
        w.plan->setVpdWhenOn(false);
        const int start = qRound(on * 1440), hours = qRound(w.plan->valueToday("hours") * 60);
        const auto wrapped = [](int m) { return m % 1440; };
        QVERIFY(edges(parts("temperature", 0)).contains(start));
        QVERIFY(timeline->setProperty("fanAfterOn", 30) && timeline->setProperty("fanAfterOff", 15));
        const QList<int> later = edges(parts("temperature", 0));
        QVERIFY(later.contains(wrapped(start + 30)) && !later.contains(start));
        QVERIFY(later.contains(wrapped(start + hours + 15)));
        // The lamps themselves stay where they are.
        QVERIFY(edges(parts("light", 0)).contains(start));
        // Lamps on all day: nothing to change over.
        w.plan->movePoint("hours", 0, 0, 0, 24);
        if (w.plan->valueToday("hours") >= 24)
            QCOMPARE(edges(parts("temperature", 0)), (QList<int>{0, 1440}));
    }

    // F-012: a day whose single readings are gone still says what it was like.
    void anOldDayKeepsItsValuesInTheCard() {
        PlanWindow w(38, 36);
        const int today = w.plan->todayAt();
        w.view(3);
        w.choose(today - 33 + 0.5);
        QVERIFY(w.text("timelineCardMeasured:temperature").contains("19"));
        w.click("timelineOpenDay");
        w.choose(today - 33 + 0.5);
        QVERIFY(w.item("timelineLane:temperature")->property("points").toList().isEmpty());
        QVERIFY(w.text("timelineCardMeasured:temperature").contains("19") && w.text("timelineCardMeasured:temperature").contains("25"));
        QCOMPARE(w.text("timelineCardWhen"), "Measured");
        QCOMPARE(w.problems, QStringList());
    }
};

QTEST_MAIN(TimelineTests)
#include "timeline_tests.moc"
