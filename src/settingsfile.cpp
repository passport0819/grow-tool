#include "settingsfile.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QLockFile>
#include <QSaveFile>

SettingsFile::SettingsFile(const QString &path, QObject *parent) : QObject(parent), m_path(path) {
    // Slider drags change values many times a second; write once they settle.
    m_timer.setSingleShot(true);
    m_timer.setInterval(400);
    connect(&m_timer, &QTimer::timeout, this, &SettingsFile::saveDue);
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(100);
    connect(&m_debounce, &QTimer::timeout, this, &SettingsFile::look);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_debounce, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_debounce, qOverload<>(&QTimer::start));
    // The folder has to be there to be watched, also before the first save.
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    watch();
}

// The folder tells of a new or replaced file, the file of a write in place;
// a replaced file has to be watched anew.
void SettingsFile::watch() {
    const QString dir = QFileInfo(m_path).absolutePath();
    if (!m_watcher.directories().contains(dir) && QFileInfo(dir).isDir())
        m_watcher.addPath(dir);
    if (!m_watcher.files().contains(m_path) && QFileInfo::exists(m_path))
        m_watcher.addPath(m_path);
}

QJsonObject SettingsFile::read() const {
    QFile file(m_path);
    if (!file.open(QIODevice::ReadOnly))
        return {};
    m_seen = file.readAll();
    return QJsonDocument::fromJson(m_seen).object();
}

void SettingsFile::look() {
    watch();
    const QByteArray before = m_seen;
    const QJsonObject object = read();
    if (m_seen != before && !object.isEmpty())
        emit changedOutside(object);
}

void SettingsFile::touch(const QString &key) { touch(QStringList{key}); }

void SettingsFile::touch(const QStringList &keys) {
    for (const QString &key : keys)
        m_dirty.insert(key);
    m_timer.start();
}

QString SettingsFile::spare(const QString &path) {
    QFile file(path);
    if (!file.exists())
        return {};
    if (!file.open(QIODevice::ReadOnly))
        return file.errorString();
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        return file.errorString();   // not read, which is not damaged
    file.close();
    if (bytes.trimmed().isEmpty() || QJsonDocument::fromJson(bytes).isObject())
        return {};
    // Moved, not copied: that needs no room on the disk.
    return file.rename(path + ".damaged-" + QString::number(QDateTime::currentMSecsSinceEpoch())) ? QString() : file.errorString();
}

bool SettingsFile::save(const std::function<QJsonObject()> &values, int waitMs) {
    m_timer.stop();
    m_error.clear();
    const QString dir = QFileInfo(m_path).absolutePath();
    if (!QDir().mkpath(dir)) {
        m_error = tr("Could not create %1").arg(dir);
        return false;
    }
    // Reading, merging and writing in one go, so two windows saving at the
    // same moment cannot both start from the old file. Where no lock can be
    // made, no file can be written either, and that gives the message.
    QLockFile lock(m_path + ".lock");
    if (!lock.tryLock(waitMs) && lock.error() == QLockFile::LockFailedError) {
        m_timer.start();
        return false;
    }
    if (const QString why = spare(m_path); !why.isEmpty()) {
        m_error = tr("Could not save settings to %1: %2").arg(m_path, why);
        return false;
    }
    QJsonObject object = read();
    if (!object.isEmpty())
        emit changedOutside(object);
    // Keys this version does not know stay in the file.
    const QJsonObject own = values();
    for (auto it = own.begin(); it != own.end(); ++it)
        object.insert(it.key(), it.value());
    const QByteArray bytes = QJsonDocument(object).toJson();
    QSaveFile file(m_path);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) < 0 || !file.commit()) {
        m_error = tr("Could not save settings to %1: %2").arg(m_path, file.errorString());
        return false;
    }
    m_seen = bytes;
    m_dirty.clear();
    watch();
    return true;
}
