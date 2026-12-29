// Pictures of every page with made-up readings, without a screen: what the
// program looks like, for whoever changes its pages. Run it with bin/look.
//
// look <folder> [width] [height]: height 0 shows each page at its full length.

#include <QFile>
#include <QGuiApplication>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRandomGenerator>
#include <QTemporaryDir>
#include <QtMath>
#include <QtTest>

#include "acinfinity.h"
#include "alerts.h"
#include "climate.h"
#include "drive.h"
#include "ecowitt.h"
#include "exporter.h"
#include "fakecloud.h"
#include "history.h"
#include "light.h"
#include "mixer.h"
#include "phone.h"
#include "photos.h"
#include "plan.h"
#include "recording.h"
#include "secretstore.h"
#include "theme.h"
#include "translator.h"
#include "vpd.h"

namespace {

// The made-up tent: lamps on from 20 to 8 o'clock.
struct Air { double temperature, humidity; int level; double soil1, soil2; };

Air airAt(qint64 time) {
    // CALMAG_LOOK_AIR=<°C>,<%>: now something else than the tent's usual air.
    const QStringList other = qEnvironmentVariable("CALMAG_LOOK_AIR").split(',');
    if (other.size() == 2 && time > QDateTime::currentMSecsSinceEpoch() - 60000)
        return {other[0].toDouble(), other[1].toDouble(), 7, 35, 36};
    const QTime clock = QDateTime::fromMSecsSinceEpoch(time).time();
    const double hour = clock.hour() + clock.minute() / 60.0;
    const bool on = hour >= 20 || hour < 8;
    const double wave = qSin(time / 2.1e6), slow = qSin(time / 1.7e7);
    const double sinceWatering = (time / 3600000) % 96 / 96.0;
    return {(on ? 24.6 : 19.2) + 0.5 * wave + 0.4 * slow, (on ? 52 : 57) + 2.5 * wave - 2 * slow, on ? 7 : 0,
            52 - 22 * sinceWatering, 47 - 15 * sinceWatering};
}

void writeHistory(const QString &path, int days) {
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly))
        return;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (qint64 t = Days::startOf(QDate::currentDate().addDays(-days)); t < now; t += History::SpacingMs) {
        const Air air = airAt(t);
        file.write(QJsonDocument(QJsonObject{
            {"t", t}, {"temp", air.temperature}, {"rh", air.humidity},
            {"fan", QJsonObject{{"1", air.level}, {"2", air.level}, {"3", air.level > 0 ? 6 : 3}}},
            {"soil", QJsonObject{{"1", qRound(air.soil1)}, {"2", qRound(air.soil2)}}}}).toJson(QJsonDocument::Compact) + '\n');
    }
}

// A phone with photos of something green, and phone-companion's stand-in.
struct Camera {
    QTemporaryDir dir;
    Camera() {
        qputenv("XDG_CACHE_HOME", (dir.path() + "/cache").toUtf8());
        QDir().mkpath(dir.path() + "/cache/phone-companion/recent");
        QDir().mkpath(dir.path() + "/phone");
        QFile::copy(COMPANION, command());
        QFile::setPermissions(command(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        QJsonArray files;
        QRandomGenerator random(7);
        for (int i = 0; i < 9; ++i) {
            QImage image(640, 480, QImage::Format_RGB32);
            image.fill(QColor(40, 34, 30));
            QPainter painter(&image);
            painter.setPen(Qt::NoPen);
            for (int leaf = 0; leaf < 60 + 40 * i; ++leaf) {
                painter.setBrush(QColor::fromHsv(100 + random.bounded(35), 170, 90 + random.bounded(130)));
                const int size = 30 + random.bounded(50);
                painter.drawEllipse(QPoint(320 + random.bounded(-90 - 22 * i, 90 + 22 * i), 300 - random.bounded(60 + 26 * i)), size, size / 3);
            }
            painter.end();
            const QString path = dir.path() + "/phone/" + QString::number(i + 1);
            image.save(path, "JPG");
            files.prepend(QJsonObject{{"id", i + 1}, {"name", "x.jpg"}, {"dir", "DCIM/Camera"}, {"mime", "image/jpeg"},
                                      {"size", QFileInfo(path).size()}, {"kind", "photos"},
                                      {"added", QDateTime(QDate::currentDate().addDays(-46 + 5 * i), QTime(18, 30)).toSecsSinceEpoch()}});
        }
        QFile album(dir.path() + "/album.json");
        if (album.open(QIODevice::WriteOnly))
            album.write(QJsonDocument(QJsonObject{{"online", true}, {"phone", "PHONE1"}, {"files", files}}).toJson());
    }
    QString command() const { return dir.path() + "/phone-companion"; }
};

QQuickItem *named(QQuickItem *root, const QString &name) {
    if (!root || root->objectName() == name)
        return root;
    for (QQuickItem *child : root->childItems())
        if (QQuickItem *found = named(child, name))
            return found;
    return nullptr;
}

// The page's scrolled content, to know how long it is.
double contentHeight(QQuickItem *root) {
    double height = 0;
    if (root->isVisible() && (root->inherits("QQuickScrollView") || root->inherits("QQuickFlickable")))
        height = root->property("contentHeight").toDouble();
    for (QQuickItem *child : root->childItems())
        if (child->isVisible())
            height = qMax(height, contentHeight(child));
    return height;
}

}

int main(int argc, char *argv[]) {
    QGuiApplication app(argc, argv);
    if (argc < 2) {
        fprintf(stderr, "look <folder> [width] [height]\n");
        return 2;
    }
    const QString folder = QString::fromLocal8Bit(argv[1]);
    const int width = argc > 2 ? atoi(argv[2]) : 480, height = argc > 3 ? atoi(argv[3]) : 860;
    QDir().mkpath(folder);
    QQuickStyle::setStyle("Material");

    if (const QString font = qEnvironmentVariable("CALMAG_TEST_FONT"); !font.isEmpty())
        app.setFont(QFont(font));

    QTemporaryDir dir;
    QDir().mkpath(dir.path() + "/lang");
    QFile language(dir.path() + "/lang/language");
    if (language.open(QIODevice::WriteOnly))
        language.write(qEnvironmentVariable("CALMAG_TEST_LANGUAGE", "en").toUtf8());
    language.close();
    if (const QString colors = qEnvironmentVariable("CALMAG_TEST_COLORS"); !colors.isEmpty()) {
        QDir().mkpath(dir.path() + "/theme/theme");
        QFile::copy(colors, dir.path() + "/theme/theme/colors.toml");
    }
    writeHistory(dir.path() + "/history.jsonl", 29);

    const QDate today = QDate::currentDate();
    const QString bare = qEnvironmentVariable("CALMAG_LOOK_STATE");   // "new": nothing set up yet
    const bool fresh = bare == "new", growth = bare == "growth";
    Translator translator(language.fileName(), ":/i18n");
    app.installTranslator(&translator);
    const bool onPhone = qEnvironmentVariableIsSet("CALMAG_LOOK_PHONE");   // the phone's window instead
    Theme theme(onPhone ? QString(Phone::Look) : dir.path() + "/theme");
    if (onPhone)
        theme.setRadius(Phone::Radius);
    Mixer mixer(dir.path() + "/s.json");
    Climate climate(dir.path() + "/v.json");
    LightCalc light(dir.path() + "/l.json");
    linkStages(climate, light);
    if (!fresh) {
        climate.setGrowStart(today.addDays(growth ? -30 : -52).toString(Qt::ISODate));
        climate.setFollowController(true);
        light.setStageIndex(growth ? 2 : 3);
        climate.setLeafOffset(-1);
        climate.setLeafOffsetDark(-0.5);
        if (!growth) {
            climate.setBloomStart(today.addDays(-6).toString(Qt::ISODate));
            climate.addStrain("Strain A", 56, 63);
            climate.addStrain("Strain B", 49, 55);
        }
    }
    Plan plan(&climate, &light, dir.path() + "/p.json");
    FakeCloud::Cloud cloud;
    cloud.furnish();
    const auto answer = cloud.server.handler;
    cloud.server.handler = [&](const FakeServer::Request &r) -> QByteArray {
        if (r.path != "/api/user/devInfoListAll")
            return answer(r);
        const Air air = airAt(QDateTime::currentMSecsSinceEpoch());
        QJsonArray ports;
        const char *const names[] = {"Lamp left", "Lamp right", "Exhaust fan", "Humidifier"};
        for (int port = 1; port <= 4; ++port)
            ports.append(QJsonObject{{"port", port}, {"online", port < 4 ? 1 : 0}, {"portName", names[port - 1]},
                                     {"speak", port < 3 ? air.level : port == 3 ? 4 : 0}, {"isOpenAutomation", 1}});
        return QJsonDocument(QJsonObject{{"code", 200}, {"data", QJsonArray{QJsonObject{
            {"devId", "77"}, {"devName", "Tent"}, {"devType", 11}, {"online", 1}, {"temperature", qRound(air.temperature * 100)},
            {"humidity", qRound(air.humidity * 100)}, {"vpdnums", 118}, {"deviceInfo", QJsonObject{{"ports", ports}}}}}}}).toJson();
    };
    MemoryStore store;
    if (!fresh)
        store.write("acinfinity-token", "tok");
    AcInfinity ac(&store, cloud.server.url());
    ac.setPollInterval(0);
    FakeServer gateway;
    gateway.handler = [](const FakeServer::Request &) -> QByteArray {
        const Air air = airAt(QDateTime::currentMSecsSinceEpoch());
        return QJsonDocument(QJsonObject{{"ch_soil", QJsonArray{
            QJsonObject{{"channel", "1"}, {"name", "Pot left"}, {"battery", "5"}, {"humidity", QString::number(qRound(air.soil1)) + '%'}},
            QJsonObject{{"channel", "2"}, {"name", "Pot right"}, {"battery", "4"}, {"humidity", QString::number(qRound(air.soil2)) + '%'}}}}}).toJson();
    };
    Ecowitt eco(dir.path() + "/e.json");
    if (!fresh)
        eco.setHost(gateway.host());
    History history(dir.path(), {climate.leafOffset(), climate.stage()});
    recordReadings(history, ac, eco, &climate);
    Alerts alerts(dir.path() + "/a.json", dir.path() + "/sent.json");
    if (!fresh)
        alerts.setSoilBelow(1, 35);
    Notices notices(alerts, ac, eco, Notices::System::ofThisDevice(), dir.path() + "/check.json");
    if (QFile looks(dir.path() + "/check.json"); looks.open(QIODevice::WriteOnly)) {
        QJsonArray list;
        for (int i = 95; i >= 0; --i)
            list << QJsonArray{double(QDateTime::currentMSecsSinceEpoch() - i * 15 * 60000 - 240000), 900, 1};
        looks.write(QJsonDocument(QJsonObject{{"looks", list}}).toJson());
    }
    notices.wake();
    Exporter exporter(&history, &climate, &light);
    Driver driver(&ac, &plan, dir.path() + "/d.json", dir.path() + "/backup");
    driver.setDelays(20, 0, 60);
    Camera phone;
    Photos photos(dir.path() + "/photos", phone.command());
    int seen = 0;
    photos.setJudge([&seen](const QImage &) { return ++seen % 4 == 0 ? 0.5 : 0.9; }, 0.2, 0.8);
    photos.setSince(climate.growStartDate());

    QQmlApplicationEngine engine;
    QObject::connect(&engine, &QQmlApplicationEngine::warnings, &engine, [](const QList<QQmlError> &list) {
        for (const QQmlError &e : list)
            fprintf(stderr, "%s\n", qPrintable(e.toString()));
    });
    const QList<QPair<const char *, QObject *>> objects{
        {"translator", &translator}, {"theme", &theme}, {"mixer", &mixer}, {"climate", &climate}, {"light", &light}, {"plan", &plan},
        {"driver", &driver}, {"acinfinity", &ac}, {"ecowitt", &eco}, {"history", &history}, {"alerts", &alerts},
        {"exporter", &exporter}, {"notices", &notices}, {"photos", &photos}};
    for (const auto &[name, object] : objects)
        engine.rootContext()->setContextProperty(QLatin1String(name), object);
    // As main() does it: the VPD page follows the controller.
    QObject::connect(&ac, &AcInfinity::controllersChanged, &climate, [&] {
        double t = 0, h = 0;
        if (climate.followController() && liveAir(ac, t, h)) {
            climate.setAirTemperature(t);
            climate.setHumidity(qRound(h));
            climate.setLampsOn(liveLight(ac.controllers()) != 0);
        }
    });
    ac.start();
    eco.refresh();
    if (!fresh) {
        photos.look();
        // Long enough for a busy computer; pictures of something else are none.
        const auto wait = [](const char *what, const std::function<bool()> &there) {
            if (QTest::qWaitFor(there, 30000))
                return true;
            fprintf(stderr, "look: %s did not come, no pictures\n", what);
            return false;
        };
        if (!wait("the photos and the controller", [&] { return photos.status() == Photos::Idle && ac.status() == AcInfinity::Connected; })
            || !wait("the plan's groups", [&] { return driver.preview().value("ready").toBool(); }))
            return 1;
        driver.takeOver();
        if (!wait("the plan's hold on the controller", [&] { return driver.on() && !driver.waiting(); }))
            return 1;
    }
    engine.load(QUrl(onPhone ? "qrc:/Phone.qml" : "qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
    window->setWidth(width);
    window->setHeight(height > 0 ? height : 860);
    (void)QTest::qWaitForWindowExposed(window);
    const int pages = int(window->property("pageList").toList().size());
    bool saved = true;
    const auto shoot = [&](const QString &name) {
        QTest::qWait(250);
        const double length = contentHeight(window->contentItem());
        if (height == 0) {
            window->setHeight(qMin(16000, qCeil(length) + (onPhone ? 150 : 60)));
            QTest::qWait(250);
        }
        if (const QString path = folder + '/' + name + ".png"; !window->grabWindow().save(path)) {
            fprintf(stderr, "look: %s could not be saved\n", qPrintable(path));
            saved = false;
        } else {
            printf("%s: %d px long, window %d x %d\n", qPrintable(name), int(length), window->width(), window->height());
        }
        if (height == 0)
            window->setHeight(860);
    };
    if (onPhone) {
        const char *const names[] = {"1-now", "2-history", "3-vpd", "4-water", "5-setup"};
        for (int page = 0; page < 5; ++page) {
            window->setProperty("page", page);
            shoot(names[page]);
        }
        QMetaObject::invokeMethod(window, "openHistory", Q_ARG(QVariant, QVariant(QStringList{"temperature", "humidity", "vpd", "soil:1", "soil:2", "fan:3", "light"})));
        shoot("6-history-all");
        return saved ? 0 : 1;
    }
    // The pages in the order of the tabs, the plan with both its parts.
    const QVariantList order = window->property("tabOrder").toList();
    for (int place = 0; place < pages; ++place) {
        const int page = order.value(place, place).toInt();
        QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, page));
        const QString title = window->title().section(QString::fromUtf8("· "), 1).toLower().replace(' ', '-');
        shoot(QStringLiteral("%1-%2").arg(place + 1).arg(title));
        if (QQuickItem *part = named(window->contentItem(), "planPart"); part && part->isVisible()) {
            QMetaObject::invokeMethod(part, "picked", Q_ARG(int, 1));
            shoot(QStringLiteral("%1-%2-curves").arg(place + 1).arg(title));
        }
    }
    return saved ? 0 : 1;
}
