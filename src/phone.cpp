// The Grow Tool on a phone: see phone.h.

#include <QGuiApplication>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QSslSocket>
#include <QUrl>

#include "alerts.h"
#include "light.h"
#include "phone.h"
#include "platform.h"
#include "secretstore.h"
#include "theme.h"
#include "tentcheck.h"
#include "translator.h"

#ifdef Q_OS_ANDROID
#include <QtCore/private/qandroidextras_p.h>
#endif

// One look at the tent for the notices, without a window; Android starts it
// in a process of its own (CheckJob.java).
static void check(int argc, char *argv[]) {
#ifdef Q_OS_ANDROID
    QAndroidService app(argc, argv);
#else
    QCoreApplication app(argc, argv);
#endif
    app.setApplicationName("calmag");
    Translator translator;
    app.installTranslator(&translator);
    const auto secrets = Platform::secretStore();
    AcInfinity ac(secrets.get());
    Ecowitt ecowitt;
    Alerts alerts;
    alerts.setSender([](const QString &title, const QString &body, bool urgent, const QString &key) {
        return Platform::notify(title, body, urgent, key);
    });
    TentCheck look(ac, ecowitt, alerts);
    look.start([&app] { app.quit(); });
    app.exec();
}

int main(int argc, char *argv[]) {
    if (argc > 1 && qstrcmp(argv[1], "--check") == 0) {
        check(argc, argv);
        Platform::lookDone();
        return 0;
    }
    QGuiApplication app(argc, argv);
    app.setApplicationName("calmag");
    app.setApplicationVersion(CALMAG_VERSION);
    qInfo("growtool: %s, TLS %s (%s)", CALMAG_VERSION, QSslSocket::supportsSsl() ? "available" : "missing",
          qPrintable(QSslSocket::sslLibraryVersionString()));
    QQuickStyle::setStyle("Material");

    Translator translator;
    app.installTranslator(&translator);
    Theme theme(Phone::Look);
    theme.setRadius(Phone::Radius);
    Climate climate;
    LightCalc light;
    linkStages(climate, light);
    Mixer mixer;
    const auto secrets = Platform::secretStore();
    AcInfinity acinfinity(secrets.get());
    Ecowitt ecowitt;
    History history({}, {climate.leafOffsets(), climate.stage()});
    Phone::setUp(acinfinity, ecowitt, history, climate);
    Alerts alerts;   // its notices come from check()
    Notices notices(alerts, acinfinity, ecowitt);

    Device device;   // before the engine, so it outlives it
    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    const QList<QPair<const char *, QObject *>> objects{
        {"translator", &translator}, {"theme", &theme}, {"climate", &climate}, {"light", &light}, {"mixer", &mixer}, {"acinfinity", &acinfinity},
        {"ecowitt", &ecowitt}, {"history", &history}, {"alerts", &alerts}, {"notices", &notices}, {"device", &device}};
    for (const auto &[name, object] : objects)
        engine.rootContext()->setContextProperty(QLatin1String(name), object);
    engine.load(QUrl("qrc:/Phone.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;
    // A quit that Android asks for must get through the window's "no" to
    // closing (see QuitWatch).
    QuitWatch quitWatch(engine.rootObjects().first());
    app.installEventFilter(&quitWatch);
    QObject::connect(&app, &QGuiApplication::applicationStateChanged, &acinfinity, [&](Qt::ApplicationState state) {
        if (state == Qt::ApplicationActive)
            Phone::wake(acinfinity, ecowitt, notices);
        else
            Phone::rest(engine.rootObjects().first(), climate, light, mixer, alerts);
    });
    // Otherwise the change to it is still to come.
    if (app.applicationState() == Qt::ApplicationActive)
        Phone::wake(acinfinity, ecowitt, notices);
    return app.exec();
}
