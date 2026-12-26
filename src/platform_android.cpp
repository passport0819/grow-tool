// The Android side of platform.h: no desktop theme or language file, the
// login in the Android Keystore (VaultStore), no recorder and no notices.

#include "platform.h"

#include <QCoreApplication>
#include <QJniObject>
#include <QLocale>
#include <QStandardPaths>
#include <QTimer>

#include "secretstore.h"

namespace Platform {

QString dataDirectory() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/calmag";
}

QString themeDirectory() { return {}; }
QString hyprctl() { return {}; }
QString hyprlandEvents() { return {}; }
QString desktopFont() { return {}; }

QString languageFile() { return {}; }
QString systemLanguage() {
    const QString code = QLocale::system().name().section('_', 0, 0);
    return code.isEmpty() ? QStringLiteral("en") : code;
}

std::unique_ptr<SecretStore> secretStore() { return std::make_unique<VaultStore>(); }

bool hasRecorderService() { return false; }
bool recorderRunning() { return false; }

void setRecorder(QObject *context, bool, std::function<void(bool)> done) {
    QTimer::singleShot(0, context, [done] { done(false); });
}

bool notify(const QString &, const QString &, bool, const QString &) { return false; }

void toBackground() {
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([] {
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        activity.callMethod<jboolean>("moveTaskToBack", "(Z)Z", jboolean(true));
    });
}

}
