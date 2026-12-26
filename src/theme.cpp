// Theme watching follows Omacut (MIT, David Heinemeier Hansson).
#include "theme.h"
#include "platform.h"

#include <QColor>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGuiApplication>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QStandardPaths>
#include <cmath>

namespace {
// Used when Omarchy isn't there: a plain dark palette with Omarchy's default accent.
const QHash<QString, QString> fallbackColors{
    {"accent", "#FFD60A"},     {"background", "#0e0e10"}, {"lighter_background", "#1c1c20"},
    {"foreground", "#e6e6e6"}, {"muted", "#8a8a8a"},      {"yellow", "#f0b060"},
};
}

Theme::Theme(const QString &directory, QObject *parent, const QString &hyprctl, const QString &hyprEvents)
    : QObject(parent),
      m_directory(directory.isEmpty() ? Platform::themeDirectory() : directory),
      m_system(directory.isEmpty()) {
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(80);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, this, [this] { m_debounce.start(); });
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, this, [this] { m_debounce.start(); });
    connect(&m_debounce, &QTimer::timeout, this, &Theme::reload);

    // Corners follow Hyprland's effective rounding, which themes and personal
    // overrides can both set, so ask hyprctl rather than reading its config.
    // Without Hyprland the corners stay sharp, like Omarchy's default.
    m_hyprctl = !hyprctl.isEmpty() ? hyprctl
              : m_system ? Platform::hyprctl() : QString();
    m_roundingTimeout.setSingleShot(true);
    m_roundingTimeout.setInterval(500);
    connect(&m_roundingTimeout, &QTimer::timeout, &m_roundingProcess, &QProcess::kill);
    connect(&m_roundingProcess, &QProcess::errorOccurred, this, [this] { m_roundingTimeout.stop(); });
    connect(&m_roundingProcess, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_roundingTimeout.stop();
        if (m_roundingAgain)
            QTimer::singleShot(0, this, &Theme::refreshRounding);
        const auto value = QJsonDocument::fromJson(m_roundingProcess.readAllStandardOutput()).object().value("int");
        if (code != 0 || status != QProcess::NormalExit || !value.isDouble() || value.toInt(-1) < 0)
            return;
        if (value.toInt() != m_radius) {
            m_radius = value.toInt();
            emit changed();
        }
    });
    // Asked again when Hyprland has read its settings anew, which a theme
    // switch makes it do as well, and when the window comes to the front, for
    // what was set without that (hyprctl keyword).
    connect(&m_hyprland, &QLocalSocket::readyRead, this, [this] {
        bool reloaded = false;
        while (m_hyprland.canReadLine())
            reloaded = m_hyprland.readLine().startsWith("configreloaded>>") || reloaded;
        if (reloaded)
            refreshRounding();
    });
    if (!m_hyprctl.isEmpty()) {
        const QString events = !hyprEvents.isEmpty() ? hyprEvents : m_system ? Platform::hyprlandEvents() : QString();
        if (!events.isEmpty())
            m_hyprland.connectToServer(events, QIODevice::ReadOnly);
        if (auto *app = qobject_cast<QGuiApplication *>(QCoreApplication::instance()))
            connect(app, &QGuiApplication::applicationStateChanged, this, [this](Qt::ApplicationState state) {
                if (state == Qt::ApplicationActive)
                    refreshRounding();
            });
    }
    reload();
}

Theme::~Theme() {
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingProcess.kill();
        m_roundingProcess.waitForFinished(1000);
    }
}

QString Theme::color(const QString &key) const {
    const QString value = m_colors.value(key);
    return value.isEmpty() ? fallbackColors.value(key) : value;
}

QStringList Theme::palette() const {
    QStringList out;
    for (const char *key : {"accent", "blue", "green", "red", "yellow", "magenta", "cyan", "orange"}) {
        const QColor c(color(QString::fromLatin1(key)));
        if (c.isValid() && !out.contains(c.name()))
            out << c.name();
    }
    if (out.isEmpty())
        out << QColor(accent()).name();
    return out;
}

void Theme::refreshRounding() {
    if (m_hyprctl.isEmpty())
        return;
    if (m_roundingProcess.state() != QProcess::NotRunning) {
        m_roundingAgain = true;   // its answer may be from before the change
        return;
    }
    m_roundingAgain = false;
    m_roundingProcess.start(m_hyprctl, {"-j", "getoption", "decoration:rounding"});
    m_roundingTimeout.start();
}

// Asking once per reload is enough to pick up a font change soon after.
void Theme::refreshFont() {
    if (!m_system)
        return;
    const QString font = Platform::desktopFont();
    if (!font.isEmpty() && font != m_font) {
        m_font = font;
        emit changed();
    }
}

QHash<QString, QString> Theme::readColors(const QString &path) {
    QHash<QString, QString> colors;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly))
        return colors;
    const QRegularExpression expression(R"re(^\s*([a-z_]+)\s*=\s*["']([^"']*)["'])re",
                                        QRegularExpression::MultilineOption);
    auto it = expression.globalMatch(QString::fromUtf8(file.readAll()));
    static const QRegularExpression hex("^#[0-9a-fA-F]{6}$");
    while (it.hasNext()) {
        const auto match = it.next();
        const QString key = match.captured(1), value = match.captured(2);
        if (key == "mode" || hex.match(value).hasMatch())
            colors.insert(key, value);
    }
    return colors;
}

// Black or white, whichever reads on the accent (WCAG relative luminance).
QString Theme::accentForeground() const {
    const QColor c(accent());
    auto linear = [](double v) { return v <= .04045 ? v / 12.92 : std::pow((v + .055) / 1.055, 2.4); };
    const double luminance = .2126 * linear(c.redF()) + .7152 * linear(c.greenF()) + .0722 * linear(c.blueF());
    return luminance > .179 ? "black" : "white";
}

void Theme::reload() {
    refreshRounding();
    refreshFont();
    const auto paths = m_watcher.files() + m_watcher.directories();
    if (!paths.isEmpty())
        m_watcher.removePaths(paths);

    // A theme switch replaces symlinks and files, so watch the parents too and
    // re-arm after every change. Watching the nearest existing ancestor means
    // installing Omarchy later works without restarting the app.
    if (m_directory.isEmpty())
        return;   // no desktop theme on this system: the fallback palette stays
    const bool builtIn = m_directory.startsWith(':');   // in the program, never changes
    QString ancestor = m_directory;
    while (!QFileInfo::exists(ancestor) && ancestor != "/")
        ancestor = QFileInfo(ancestor).absolutePath();
    QStringList candidates{ancestor, QFileInfo(ancestor).absolutePath(), m_directory,
                           m_directory + "/theme", m_directory + "/theme/colors.toml"};
    candidates.removeDuplicates();
    for (const auto &path : candidates)
        if (!builtIn && QFileInfo::exists(path))
            m_watcher.addPath(path);

    const auto colors = readColors(m_directory + "/theme/colors.toml");
    // Older themes have no mode line; judge by the background then.
    const QString mode = colors.value("mode");
    const bool dark = mode == "light" ? false
                    : mode == "dark"  ? true
                    : QColor(colors.value("background", "#000000")).lightnessF() < 0.5;
    if (colors != m_colors || dark != m_dark) {
        m_colors = colors;
        m_dark = dark;
        emit changed();
    }
}
