#pragma once

#include <QFileSystemWatcher>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QString>
#include <QTimer>
#include <functional>

// A page's settings in a small JSON file that two windows may have open at
// once. Only what was changed here is written; the rest of the file is taken
// over, so a window that is still open does not put back what another one
// has changed since. (The light page does the same with its own file.)
class SettingsFile : public QObject {
    Q_OBJECT
public:
    explicit SettingsFile(const QString &path, QObject *parent = nullptr);

    QString path() const { return m_path; }
    QJsonObject read() const;

    // Marks a value as changed here and writes it once things settle.
    void touch(const QString &key);
    void touch(const QStringList &keys);
    // Changes not written yet, also after a try that failed.
    bool pending() const { return m_timer.isActive() || !m_dirty.isEmpty(); }
    bool changedHere(const QString &key) const { return m_dirty.contains(key); }

    // values: all of the page's values as they are here. Those not changed
    // here come from the file and are handed out by changedOutside first.
    // While another window is writing (longer than waitMs) the changes stay
    // here and are tried again. Returns false when nothing was written;
    // error() then says why, or is empty for the wait.
    bool save(const std::function<QJsonObject()> &values, int waitMs = 200);
    QString error() const { return m_error; }

    // Before a file of settings is written anew: what is there but cannot be
    // read stays, what is damaged is put aside beside it. Returns why it must
    // not be written, or nothing.
    static QString spare(const QString &path);

signals:
    // Things have settled: time to call save().
    void saveDue();
    // The file holds something new; take over what changedHere() does not name.
    void changedOutside(const QJsonObject &object);

private:
    void watch();
    void look();

    QString m_path, m_error;
    QTimer m_timer, m_debounce;
    QSet<QString> m_dirty;
    // The file as last read or written, to tell someone else's change from our own.
    mutable QByteArray m_seen;
    QFileSystemWatcher m_watcher;
};
