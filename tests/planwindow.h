#pragma once

// The program's window at its Plan page, with a grow of some weeks behind it,
// for tests that click on it.

#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTemporaryDir>
#include <QtTest>
#include <memory>

#include "acinfinity.h"
#include "climate.h"
#include "ecowitt.h"
#include "history.h"
#include "light.h"
#include "mixer.h"
#include "plan.h"
#include "recording.h"
#include "secretstore.h"
#include "theme.h"
#include "translator.h"
#include "vpd.h"

struct PlanWindow {
    QTemporaryDir dir;
    QDate now = QDate::currentDate();
    std::unique_ptr<Theme> theme;
    std::unique_ptr<Translator> translator;
    std::unique_ptr<Mixer> mixer;
    std::unique_ptr<Climate> climate;
    std::unique_ptr<LightCalc> light;
    std::unique_ptr<Plan> plan;
    MemoryStore store;
    std::unique_ptr<AcInfinity> ac;
    std::unique_ptr<Ecowitt> eco;
    std::unique_ptr<History> history;
    std::unique_ptr<QQmlApplicationEngine> engine;
    QQuickWindow *window = nullptr;
    QStringList problems;

    // Readings every five minutes since `recorded` days ago: lamps on level 4
    // from 6 to 24 o'clock at 25 °C and 60 %, else off at 19 °C and 55 %.
    explicit PlanWindow(int growDays = 38, int recorded = 6, const QMap<QString, QObject *> &more = {}, int height = 3400) {
        static const bool once = [] { QQuickStyle::setStyle("Material"); return true; }();
        Q_UNUSED(once);
        QFile file(dir.path() + "/history.jsonl");
        if (recorded > 0 && file.open(QIODevice::WriteOnly)) {
            for (qint64 t = Days::startOf(now.addDays(-recorded)); t < QDateTime::currentMSecsSinceEpoch(); t += History::SpacingMs) {
                const bool on = QDateTime::fromMSecsSinceEpoch(t).time().hour() >= 6;
                const int level = on ? 4 : 0;
                file.write(QJsonDocument(QJsonObject{{"t", t}, {"temp", on ? 25 : 19}, {"rh", on ? 60 : 55},
                                                     {"fan", QJsonObject{{"1", level}, {"2", level}, {"3", 5}}}}).toJson(QJsonDocument::Compact) + '\n');
            }
            file.close();
        }
        QDir().mkpath(dir.path() + "/lang");
        QFile language(dir.path() + "/lang/language");
        if (language.open(QIODevice::WriteOnly))
            language.write(qEnvironmentVariable("CALMAG_TEST_LANGUAGE", "en").toUtf8());
        language.close();
        translator = std::make_unique<Translator>(language.fileName(), ":/i18n");
        QCoreApplication::installTranslator(translator.get());
        if (const QString colors = qEnvironmentVariable("CALMAG_TEST_COLORS"); !colors.isEmpty()) {
            QDir().mkpath(dir.path() + "/theme/theme");
            QFile::copy(colors, dir.path() + "/theme/theme/colors.toml");
        }
        theme = std::make_unique<Theme>(dir.path() + "/theme");
        mixer = std::make_unique<Mixer>(dir.path() + "/s.json");
        climate = std::make_unique<Climate>(dir.path() + "/v.json");
        light = std::make_unique<LightCalc>(dir.path() + "/l.json");
        climate->setStage(Vpd::Veg);
        climate->setLeafOffset(-2);
        climate->setGrowStart(now.addDays(-growDays).toString(Qt::ISODate));
        plan = std::make_unique<Plan>(climate.get(), light.get(), dir.path() + "/p.json", now);
        ac = std::make_unique<AcInfinity>(&store, "http://127.0.0.1:1");
        eco = std::make_unique<Ecowitt>(dir.path() + "/e.json");
        history = std::make_unique<History>(dir.path(), History::DayContext{-2, Vpd::Veg});
        recordReadings(*history, *ac, *eco, climate.get());
        engine = std::make_unique<QQmlApplicationEngine>();
        QObject::connect(engine.get(), &QQmlApplicationEngine::warnings, engine.get(), [this](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        QMap<QString, QObject *> objects{{"translator", translator.get()}, {"theme", theme.get()}, {"mixer", mixer.get()},
            {"climate", climate.get()}, {"light", light.get()}, {"plan", plan.get()}, {"acinfinity", ac.get()},
            {"ecowitt", eco.get()}, {"history", history.get()}};
        objects.insert(more);
        for (auto it = objects.cbegin(); it != objects.cend(); ++it)
            engine->rootContext()->setContextProperty(it.key(), it.value());
        engine->load(QUrl("qrc:/Main.qml"));
        if (engine->rootObjects().isEmpty())
            return;
        window = qobject_cast<QQuickWindow *>(engine->rootObjects().first());
        window->setHeight(height);
        if (const int width = qEnvironmentVariableIntValue("CALMAG_TEST_WIDTH"); width > 0)
            window->setWidth(width);
        page(4);
        if (QTest::qWaitForWindowExposed(window))
            QTest::qWait(100);
    }
    ~PlanWindow() {
        engine.reset();
        QCoreApplication::removeTranslator(translator.get());
        QLocale::setDefault(QLocale(QLocale::English));
    }

    static QQuickItem *named(QQuickItem *root, const QString &name) {
        if (!root || root->objectName() == name)
            return root;
        for (QQuickItem *child : root->childItems())
            if (QQuickItem *found = named(child, name))
                return found;
        return nullptr;
    }
    QQuickItem *item(const char *name) const { return named(window->contentItem(), QLatin1String(name)); }
    QString text(const char *name) const { return item(name)->property("text").toString(); }
    bool shown(const char *name) const { const QQuickItem *i = item(name); return i && i->isVisible(); }
    // The plan's parts: 0 the overview, 1 the curves.
    void part(int which) { click("planPart", which == 0 ? 0.25 : 0.75); QTest::qWait(60); }
    void page(int index) { QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, index)); }
    void click(const char *name, double x = 0.5) {
        QQuickItem *where = item(name);
        QTest::mouseClick(window, Qt::LeftButton, {}, where->mapToScene({where->width() * x, where->height() / 2}).toPoint());
        QTest::qWait(40);
    }
    void key(Qt::Key which, Qt::KeyboardModifiers with = {}) { QTest::keyClick(window, which, with); QTest::qWait(30); }

    // The timeline: its views (0 day, 1 week, 2 month, 3 grow, 4 year), its
    // days, and a place on it at the height of an item.
    int from() const { return item("planTimeline")->property("from").toInt(); }
    int to() const { return item("planTimeline")->property("to").toInt(); }
    void view(int which) { click("timelineView", (which + 0.5) / 5); }
    QPoint at(double day, const char *beside = "timelineLane:light") const {
        QVariant x;
        QMetaObject::invokeMethod(item("planTimeline"), "xFor", Q_RETURN_ARG(QVariant, x), Q_ARG(QVariant, day));
        QQuickItem *level = item(beside);
        return QPoint(qRound(item("timelineChart")->mapToScene({x.toDouble(), 0}).x()),
                      qRound(level->mapToScene({0, level->height() * 0.7}).y()));
    }
    void choose(double day) { QTest::mouseClick(window, Qt::LeftButton, {}, at(day)); QTest::qWait(40); }
    void drag(QPoint start, QPoint end) {
        QTest::mousePress(window, Qt::LeftButton, {}, start);
        for (int i = 1; i <= 10; ++i)
            QTest::mouseMove(window, start + (end - start) * i / 10, 5);
        QTest::mouseRelease(window, Qt::LeftButton, {}, end);
        QTest::qWait(40);
    }
    QDate careDate(const char *key) const {
        for (const QVariant &c : plan->care())
            if (c.toMap().value("key").toString() == QLatin1String(key))
                return QDate::fromString(c.toMap().value("date").toString(), Qt::ISODate);
        return {};
    }
    static QString dateText(const QDate &d) { return d.toString("d.M.yyyy"); }
    void shoot(const char *name) const {
        const QString folder = qEnvironmentVariable("CALMAG_TEST_SHOTS");
        if (folder.isEmpty())
            return;
        QTest::qWait(250);
        window->grabWindow().save(folder + '/' + name + ".png");
    }
};
