// calmag: grow helpers. Mixes tap water, RO water and Epsom salt to a target
// EC and Ca:Mg ratio, shows the leaf VPD and the daily light, and reads the
// grow room from an AC Infinity controller and Ecowitt soil sensors.
//
// "calmag --record" runs without a window and only records the readings
// (started by the user service calmag-recorder.service).

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QTimer>
#include <QUrl>
#include <cmath>

#include "acinfinity.h"
#include "alerts.h"
#include "climate.h"
#include "drive.h"
#include "ecowitt.h"
#include "exporter.h"
#include "history.h"
#include "light.h"
#include "mixer.h"
#include "plan.h"
#include "photos.h"
#include "planteye.h"
#include "platform.h"
#include "recording.h"
#include "secretstore.h"
#include "theme.h"
#include "translator.h"

// A failed sign-in or an unreachable gateway is tried again later; also
// picks up a login or an address saved meanwhile. Used where the process is
// the one that records.
static void keepTrying(QTimer &retry, AcInfinity &ac, Ecowitt &ecowitt) {
    retry.setInterval(int(History::SpacingMs));
    QObject::connect(&retry, &QTimer::timeout, &ac, [&ac, &ecowitt] {
        if (ac.status() == AcInfinity::Failed || ac.status() == AcInfinity::SignedOut)
            ac.start();
        if (ecowitt.status() == Ecowitt::Failed || ecowitt.status() == Ecowitt::NotSet)
            ecowitt.refresh();
    });
    retry.start();
}

// Sends the desktop notice for a lamp step-up that is about to start again,
// each one once (the last one sent is kept in a small file).
static void remindLightDrop(const AcInfinity &ac) {
    const QVariantMap notice = lightDropNotice(ac.lightDrop(), QDateTime::currentDateTime());
    if (notice.isEmpty())
        return;
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QFile marker(dir + "/light-drop-notice");
    const QString mark = notice.value("mark").toString();
    if (marker.open(QIODevice::ReadOnly) && QString::fromUtf8(marker.readAll()).trimmed() == mark)
        return;
    marker.close();
    if (!Platform::notify(notice.value("title").toString(), notice.value("body").toString(),
                          notice.value("urgency").toString() == "critical"))
        return;   // tried again at the next refresh
    QDir().mkpath(dir);
    if (marker.open(QIODevice::WriteOnly | QIODevice::Truncate))
        marker.write(mark.toUtf8() + '\n');
}

static int record(int argc, char *argv[]) {
    QCoreApplication app(argc, argv);
    app.setApplicationName("calmag");
    Translator translator;
    app.installTranslator(&translator);
    const auto secrets = Platform::secretStore();
    AcInfinity ac(secrets.get());
    ac.setPollInterval(int(History::SpacingMs));
    Ecowitt ecowitt;
    ecowitt.setPollInterval(int(History::SpacingMs));
    Climate climate;   // only read here: leaf offset, stage, start of the grow
    LightCalc light;   // only read here, as the plan is: for the reminders
    Plan plan(&climate, &light);
    History history({}, {climate.leafOffset(), climate.stage()});
    history.setRecorder(true);
    recordReadings(history, ac, ecowitt, &climate);
    Alerts alerts;
    alerts.setSender([](const QString &title, const QString &body, bool urgent, const QString &key) {
        return Platform::notify(title, body, urgent, key);
    });
    QTimer watch;
    watchTent(alerts, history, ac, ecowitt, watch, &plan);
    Driver driver(&ac, &plan);
    driver.setNotice([](const QString &title, const QString &body, bool urgent, const QString &key) {
        return Platform::notify(title, body, urgent, key);
    });
    QTimer drive;
    driveController(driver, history, drive);
    QObject::connect(&ac, &AcInfinity::controllersChanged, &ac, [&ac] { remindLightDrop(ac); });
    ac.start();
    ecowitt.refresh();
    QTimer retry;
    keepTrying(retry, ac, ecowitt);
    return app.exec();
}

// The settings, the recordings and the backups are nobody else's on this computer.
static void closeFolders() {
    for (const QString &dir : {QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/calmag", Platform::dataDirectory()})
        if (QDir().mkpath(dir))
            QFile::setPermissions(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
}

int main(int argc, char *argv[]) {
    closeFolders();
    for (int i = 1; i < argc; ++i)
        if (qstrcmp(argv[i], "--record") == 0)
            return record(argc, argv);

    QGuiApplication app(argc, argv);
    app.setApplicationName("calmag");
    app.setApplicationVersion(CALMAG_VERSION);

    // Matches the window to calmag.desktop, so the compositor (Wayland app_id)
    // and the launcher pick up the installed icon.
    app.setDesktopFileName("calmag");
    app.setWindowIcon(QIcon::fromTheme("calmag"));

    QQuickStyle::setStyle("Material");

    // Installed before anything is translated, and every qsTr() binding is
    // re-evaluated when the Omarchy language changes.
    Translator translator;
    app.installTranslator(&translator);

    Theme theme;
    Mixer mixer;
    Climate climate;
    LightCalc light;
    linkStages(climate, light);
    Plan plan(&climate, &light);
    const auto secrets = Platform::secretStore();
    AcInfinity acinfinity(secrets.get());
    Ecowitt ecowitt;
    History history({}, {climate.leafOffset(), climate.stage()});
    recordReadings(history, acinfinity, ecowitt, &climate);
    Exporter exporter(&history, &climate, &light);
    // Notices go out from the process that records: this one while no
    // background recorder runs.
    Alerts alerts;
    alerts.setSender([](const QString &title, const QString &body, bool urgent, const QString &key) {
        return Platform::notify(title, body, urgent, key);
    });
    QTimer watch;
    watchTent(alerts, history, acinfinity, ecowitt, watch, &plan);
    Driver driver(&acinfinity, &plan);
    driver.setNotice([](const QString &title, const QString &body, bool urgent, const QString &key) {
        return Platform::notify(title, body, urgent, key);
    });
    QTimer drive;
    driveController(driver, history, drive);

    // The VPD page follows the controller when asked to.
    const auto follow = [&climate, &acinfinity] {
        double t = 0, h = 0;
        if (climate.followController() && liveAir(acinfinity, t, h) && std::isfinite(h)) {
            climate.setAirTemperature(std::round(t * 10) / 10);
            climate.setHumidity(std::round(h));
        }
    };
    QObject::connect(&acinfinity, &AcInfinity::controllersChanged, &climate, follow);
    QObject::connect(&climate, &Climate::followControllerChanged, &climate, follow);

    // The photos of the plants from the phone.
    const std::unique_ptr<PlantEye> eye = PlantEye::open();
    Photos photos;
    if (eye) {
        photos.setJudge([&eye](const QImage &image) { return eye->look(image); }, PlantEye::SurelyNot, PlantEye::SurelyPlants);
        // No picture is being looked at once a look at the phone is over.
        QObject::connect(&photos, &Photos::statusChanged, &photos, [&eye, &photos] {
            if (photos.status() != Photos::Looking)
                eye->rest();
        });
    }
    const auto since = [&climate, &photos] { photos.setSince(climate.growStartDate()); };
    QObject::connect(&climate, &Climate::growStartChanged, &photos, since);
    since();

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("mixer", &mixer);
    engine.rootContext()->setContextProperty("climate", &climate);
    engine.rootContext()->setContextProperty("light", &light);
    engine.rootContext()->setContextProperty("plan", &plan);
    engine.rootContext()->setContextProperty("driver", &driver);
    engine.rootContext()->setContextProperty("acinfinity", &acinfinity);
    engine.rootContext()->setContextProperty("ecowitt", &ecowitt);
    engine.rootContext()->setContextProperty("history", &history);
    engine.rootContext()->setContextProperty("exporter", &exporter);
    engine.rootContext()->setContextProperty("alerts", &alerts);
    engine.rootContext()->setContextProperty("photos", &photos);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    acinfinity.start();
    ecowitt.refresh();
    photos.start();

    // Changes not yet written go out in the destructors. No save here
    // otherwise, so closing one window cannot overwrite newer settings
    // that a second window has written in the meantime.
    return app.exec();
}
