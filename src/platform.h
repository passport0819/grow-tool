#pragma once

#include <QEvent>
#include <QObject>
#include <QString>
#include <QVariant>
#include <functional>
#include <memory>

class SecretStore;

// What differs between the Linux desktop (Omarchy) and Android. Everything
// else in the app is the same on both; platform_linux.cpp and
// platform_android.cpp implement this, and only one of them is built.
namespace Platform {

// Where the app keeps its recordings and caches: ~/.local/share/calmag on
// Linux, the app's private files on Android (Qt's generic data folder there
// is the shared storage, which an app may not write since Android 11).
QString dataDirectory();

// The folder of the desktop's current theme; empty when there is none.
QString themeDirectory();
// hyprctl when the app runs under Hyprland, otherwise empty.
QString hyprctl();
// The socket on which Hyprland tells what happens; empty without it.
QString hyprlandEvents();
// The desktop's font family, or empty to keep the default.
QString desktopFont();

// The file holding the language code the app follows; empty: follow the
// system's language instead (systemLanguage()).
QString languageFile();
QString systemLanguage();

// Where the cloud login is kept.
std::unique_ptr<SecretStore> secretStore();

// Whether a separate recorder process can run (Linux: the user service
// calmag-recorder.service). There is none on Android.
bool hasRecorderService();
// Whether that recorder runs right now.
bool recorderRunning();
// Turns it on or off without blocking; done(ok) is called later.
void setRecorder(QObject *context, bool on, std::function<void(bool ok)> done);


// Shows a notice outside the app's window: a desktop notification, or one of
// Android's. key tells notices apart; a new one with the same
// key replaces the old. Returns whether it went out.
bool notify(const QString &title, const QString &body, bool urgent, const QString &key = {});

// What Android wants to be asked for before the phone can tell of the tent;
// the desktop has no such questions, everything is allowed there.
bool noticesAllowed();
// Android asks the user once, with the first call while the app is on screen.
// The two kinds of notices go by these names in Android's settings.
void askForNotices(const QString &tent, const QString &water);
void openNoticeSettings();
// Whether the looks in the background may go on while the phone lies still.
bool runsUnrestricted();
void askToRunUnrestricted();
// Whether to look at the tent about every quarter of an hour from now on, in
// a process that begins with --check (returns whether the system does so),
// and that such a look is over.
bool lookInBackground(bool on);
void lookDone();

// Puts the app behind other apps without quitting it, as the back gesture
// does in other Android apps. Nothing on Linux.
void toBackground();

}

// What QML needs of the above, as "device".
class Device : public QObject {
    Q_OBJECT
public:
    using QObject::QObject;
    Q_INVOKABLE void toBackground() { Platform::toBackground(); }
};

// Tells the window that the app is asked to quit. When Android ends the
// activity (swiped out of the recent apps, or started anew), Qt asks the app
// to quit and waits for it; quitting closes the window first. On the phone
// the window refuses a close, because the back gesture must not quit the
// app, and a refused close cancels the quit: Android then waits for ever and
// the app hangs. Installed as an event filter on the
// application, this sets the window's "quitting" before the close comes.
class QuitWatch : public QObject {
public:
    explicit QuitWatch(QObject *window, QObject *parent = nullptr) : QObject(parent), m_window(window) {}
    bool eventFilter(QObject *, QEvent *event) override {
        if (event->type() == QEvent::Quit && m_window)
            m_window->setProperty("quitting", QVariant(true));
        return false;
    }

private:
    QObject *m_window;
};
