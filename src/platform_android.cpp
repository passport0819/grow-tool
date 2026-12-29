// The Android side of platform.h: no desktop theme or language file, the
// login in the Android Keystore (VaultStore), no recorder; the notices and the
// looks in the background through Notices.java and CheckJob.java.

#include "platform.h"

#include <QCoreApplication>
#include <QJniObject>
#include <QStandardPaths>
#include <QTimer>

#include "secretstore.h"

namespace {
const char *const Notices = "org/omarchy/calmag/Notices";
const char *const CheckJob = "org/omarchy/calmag/CheckJob";
// The app's activity, or the service of a look in the background.
QJniObject context() { return QNativeInterface::QAndroidApplication::context(); }
QJniObject java(const QString &text) { return QJniObject::fromString(text); }
}

namespace Platform {

QString dataDirectory() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/calmag";
}

QString themeDirectory() { return {}; }
QString hyprctl() { return {}; }
QString hyprlandEvents() { return {}; }
QString desktopFont() { return {}; }

QString languageFile() { return {}; }
// From Java: QLocale::system() knows it only with the app's window.
QString systemLanguage() {
    const QJniObject locale = QJniObject::callStaticObjectMethod("java/util/Locale", "getDefault", "()Ljava/util/Locale;");
    const QString code = locale.callObjectMethod("toLanguageTag", "()Ljava/lang/String;").toString().section('-', 0, 0);
    return code.isEmpty() || code == "und" ? QStringLiteral("en") : code;
}

std::unique_ptr<SecretStore> secretStore() { return std::make_unique<VaultStore>(); }

bool hasRecorderService() { return false; }
bool recorderRunning() { return false; }

void setRecorder(QObject *context, bool, std::function<void(bool)> done) {
    QTimer::singleShot(0, context, [done] { done(false); });
}

bool notify(const QString &title, const QString &body, bool urgent, const QString &key) {
    return QJniObject::callStaticMethod<jboolean>(
        Notices, "show", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;ZLjava/lang/String;)Z", context().object(),
        java(title).object<jstring>(), java(body).object<jstring>(), jboolean(urgent), java(key).object<jstring>());
}

bool noticesAllowed() {
    return QJniObject::callStaticMethod<jboolean>(Notices, "allowed", "(Landroid/content/Context;)Z", context().object());
}

void askForNotices(const QString &tent, const QString &water) {
    QJniObject::callStaticMethod<void>(Notices, "createChannels", "(Landroid/content/Context;Ljava/lang/String;Ljava/lang/String;)V",
                                       context().object(), java(tent).object<jstring>(), java(water).object<jstring>());
}

void openNoticeSettings() {
    QJniObject::callStaticMethod<void>(Notices, "openSettings", "(Landroid/content/Context;)V", context().object());
}

bool runsUnrestricted() {
    return QJniObject::callStaticMethod<jboolean>(Notices, "unrestricted", "(Landroid/content/Context;)Z", context().object());
}

void askToRunUnrestricted() {
    QJniObject::callStaticMethod<void>(Notices, "askUnrestricted", "(Landroid/content/Context;)V", context().object());
}

bool lookInBackground(bool on) {
    return QJniObject::callStaticMethod<jboolean>(CheckJob, "plan", "(Landroid/content/Context;Z)Z", context().object(), jboolean(on));
}

void lookDone() { QJniObject::callStaticMethod<void>(CheckJob, "done", "()V"); }

void toBackground() {
    QNativeInterface::QAndroidApplication::runOnAndroidMainThread([] {
        QJniObject activity = QNativeInterface::QAndroidApplication::context();
        activity.callMethod<jboolean>("moveTaskToBack", "(Z)Z", jboolean(true));
    });
}

}
