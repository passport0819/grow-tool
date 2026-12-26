#pragma once

#include <QStringList>

#include <QFileSystemWatcher>
#include <QHash>
#include <QLocalSocket>
#include <QObject>
#include <QProcess>
#include <QTimer>

// Follows the current Omarchy theme live: its colours, light or dark mode,
// the desktop font, and Hyprland's window rounding.
class Theme : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString accent READ accent NOTIFY changed)
    Q_PROPERTY(QString accentForeground READ accentForeground NOTIFY changed)
    Q_PROPERTY(QString background READ background NOTIFY changed)
    Q_PROPERTY(QString surface READ surface NOTIFY changed)
    Q_PROPERTY(QString foreground READ foreground NOTIFY changed)
    Q_PROPERTY(QString muted READ muted NOTIFY changed)
    Q_PROPERTY(QString warning READ warning NOTIFY changed)
    // Colours for lines that must tell apart: the accent first, then the
    // theme's named colours, each once.
    Q_PROPERTY(QStringList palette READ palette NOTIFY changed)
    Q_PROPERTY(bool dark READ dark NOTIFY changed)
    Q_PROPERTY(QString font READ font NOTIFY changed)
    Q_PROPERTY(int radius READ radius NOTIFY changed)

public:
    explicit Theme(const QString &currentDirectory = {}, QObject *parent = nullptr, const QString &hyprctl = {},
                   const QString &hyprEvents = {});
    ~Theme() override;

    QString accent() const { return color("accent"); }
    QString accentForeground() const;
    QString background() const { return color("background"); }
    QString surface() const { return color("lighter_background"); }
    QString foreground() const { return color("foreground"); }
    QString muted() const { return color("muted"); }
    QString warning() const { return color("yellow"); }
    QStringList palette() const;
    bool dark() const { return m_dark; }
    QString font() const { return m_font; }
    int radius() const { return m_radius; }
    // Where no desktop says how round the corners are.
    void setRadius(int value) { m_radius = value; emit changed(); }

    static QHash<QString, QString> readColors(const QString &path);
    static QString readAccent(const QString &path) { return readColors(path).value("accent", "#FFD60A"); }

signals:
    void changed();

private:
    QString color(const QString &key) const;
    void reload();
    void refreshRounding();
    void refreshFont();

    QString m_directory;
    QHash<QString, QString> m_colors;
    bool m_dark = true;
    QString m_font;
    QFileSystemWatcher m_watcher;
    QTimer m_debounce;
    QString m_hyprctl;
    bool m_system = false;
    int m_radius = 0;
    bool m_roundingAgain = false;
    QProcess m_roundingProcess;
    QTimer m_roundingTimeout;
    QLocalSocket m_hyprland;   // what Hyprland tells
};
