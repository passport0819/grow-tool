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
#include "translator.h"

int main(int argc, char *argv[]) {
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
    Alerts alerts;   // only for the pots' limits; no notices go out yet

    Device device;   // before the engine, so it outlives it
    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    const QList<QPair<const char *, QObject *>> objects{
        {"translator", &translator}, {"theme", &theme}, {"climate", &climate}, {"light", &light}, {"mixer", &mixer}, {"acinfinity", &acinfinity},
        {"ecowitt", &ecowitt}, {"history", &history}, {"alerts", &alerts}, {"device", &device}};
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
            Phone::wake(acinfinity, ecowitt);
        else
            Phone::rest(engine.rootObjects().first(), climate, light, mixer);
    });
    // Otherwise the change to it is still to come.
    if (app.applicationState() == Qt::ApplicationActive)
        Phone::wake(acinfinity, ecowitt);
    return app.exec();
}
