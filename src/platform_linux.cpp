// The Linux desktop side of platform.h: Omarchy's theme, font and language
// files, the desktop keyring and the systemd user service that records.

#include "platform.h"

#include <QDir>
#include <QProcess>
#include <QStandardPaths>

#include "secretstore.h"

namespace {
const QString Service = QStringLiteral("calmag-recorder.service");
}

namespace Platform {

QString dataDirectory() {
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + "/calmag";
}

QString themeDirectory() { return QDir::homePath() + "/.local/state/omarchy/current"; }

QString hyprctl() {
    return qEnvironmentVariableIsEmpty("HYPRLAND_INSTANCE_SIGNATURE") ? QString()
                                                                       : QStandardPaths::findExecutable("hyprctl");
}

QString hyprlandEvents() {
    const QString instance = qEnvironmentVariable("HYPRLAND_INSTANCE_SIGNATURE"), runtime = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return instance.isEmpty() || runtime.isEmpty() ? QString() : runtime + "/hypr/" + instance + "/.socket2.sock";
}

// The desktop font is set with omarchy-font-set, which a theme switch does not touch.
QString desktopFont() {
    const QString command = QStandardPaths::findExecutable("omarchy-font-current");
    if (command.isEmpty())
        return {};
    QProcess process;
    process.start(command, {});
    if (!process.waitForFinished(500)) {
        process.kill();
        process.waitForFinished(200);
        return {};
    }
    return process.exitCode() == 0 ? QString::fromUtf8(process.readAllStandardOutput()).trimmed() : QString();
}

QString languageFile() { return QDir::homePath() + "/.config/omarchy/language"; }
QString systemLanguage() { return QStringLiteral("en"); }

std::unique_ptr<SecretStore> secretStore() { return std::make_unique<KeyringStore>(); }

bool hasRecorderService() { return true; }

bool recorderRunning() {
    QProcess p;
    p.start("systemctl", {"--user", "is-active", Service});
    p.waitForFinished(3000);
    const QByteArray state = p.readAllStandardOutput().trimmed();
    return state == "active" || state == "activating" || state == "reloading";
}

void setRecorder(QObject *context, bool on, std::function<void(bool)> done) {
    auto *process = new QProcess(context);
    auto finish = [process, done](bool ok) {
        process->deleteLater();
        done(ok);
    };
    QObject::connect(process, &QProcess::finished, context, [finish](int code, QProcess::ExitStatus status) {
        finish(status == QProcess::NormalExit && code == 0);
    });
    QObject::connect(process, &QProcess::errorOccurred, context, [finish](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            finish(false);
    });
    process->start("systemctl", {"--user", on ? "enable" : "disable", "--now", Service});
}

bool notify(const QString &title, const QString &body, bool urgent, const QString &) {
    // The body may be read as markup, and names from outside stand in it.
    QString text = body;
    text.replace('&', "&amp;").replace('<', "&lt;").replace('>', "&gt;");
    // "--": the title could start with a dash.
    return QProcess::startDetached("notify-send", {"-a", "Grow Tool", "-u", urgent ? "critical" : "normal", "--", title, text});
}

bool noticesAllowed() { return true; }
void askForNotices(const QString &, const QString &) {}
void openNoticeSettings() {}
bool runsUnrestricted() { return true; }
void askToRunUnrestricted() {}
bool lookInBackground(bool) { return true; }
void lookDone() {}

void toBackground() {}

}
