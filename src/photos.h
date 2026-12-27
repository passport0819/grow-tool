#pragma once

#include <QDate>
#include <QDateTime>
#include <QFileSystemWatcher>
#include <QImage>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QProcess>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <atomic>
#include <functional>
#include <memory>
#include <optional>

class QLockFile;

// The photos of the plants, by the day they were taken. They come from the
// phone's camera folder through the phone-companion command (over adb, no
// cloud), are looked at on this computer only, and those of the plants are
// kept smaller and without their place and camera data in
// ~/.local/share/calmag/photos, which only the user can read.
//
// A photo that is surely of the plants goes to its day, one that surely is
// not leaves nothing behind but its number, so it is not fetched again; the
// user is asked about the others. Without a judge the user is asked about all.
class Photos : public QObject {
    Q_OBJECT
    // Counts up with every change, for bindings on the functions below.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    // Whether the phone-companion command is there; else photos stay away.
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(Status status READ status NOTIFY statusChanged)
    // What went wrong at the last look, or empty.
    Q_PROPERTY(QString error READ error NOTIFY statusChanged)
    // Photos still to be fetched in this look.
    Q_PROPERTY(int waiting READ waiting NOTIFY statusChanged)
    Q_PROPERTY(int sortedOut READ sortedOut NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(bool recognizes READ recognizes NOTIFY changed)

public:
    enum Status { Idle, Looking, NoPhone, Failed };
    Q_ENUM(Status)
    enum State { Plant, Unsure, No, Early, Unreadable };

    struct Photo {
        QString key;    // of the file on the phone
        QString hash;   // of its content, also the name of the copy here
        qint64 time = 0;   // when it was taken, ms since the epoch
        State state = Unsure;
        bool byUser = false;
    };

    // How surely a picture shows the plants, the higher the surer; NaN: cannot
    // say. Called from another thread, one picture at a time.
    using Judge = std::function<double(const QImage &)>;

    static constexpr int LongSide = 2048, ThumbSide = 320;
    // As many as phone-companion lists of one folder.
    static constexpr int MostListed = 300;
    static constexpr qint64 MostBytes = 25LL * 1024 * 1024;   // phone-companion's own limit

    // dir: where the photos live, companion: the command; empty: the usual ones.
    explicit Photos(const QString &dir = {}, const QString &companion = {}, QObject *parent = nullptr);
    ~Photos() override;

    int revision() const { return m_revision; }
    bool available() const { return !m_companion.isEmpty(); }
    Status status() const { return m_status; }
    QString error() const { return m_error; }
    int waiting() const { return int(m_queue.size()); }
    int sortedOut() const;
    bool canUndo() const { return !m_undo.isEmpty(); }
    bool recognizes() const { return bool(m_judge); }

    // Below `no` a picture is sorted out, from `yes` on it is one of the plants.
    void setJudge(const Judge &judge, double no, double yes);
    // Only photos from this day on count: the first day of the grow. An
    // invalid one: none are fetched. Those from before it that are here
    // already stay out of sight, in case the day is moved back again.
    void setSince(const QDate &day);
    // Looks now and every `minutes` from now on.
    void start(int minutes = 15);

    Q_INVOKABLE void look();
    // [{id, date (yyyy-MM-dd), time (ms), image, thumb (urls)}], oldest first.
    Q_INVOKABLE QVariantList plants() const { return listed(Plant); }
    Q_INVOKABLE QVariantList unsure() const { return listed(Unsure); }
    // The user's word on a photo. The copy of one that is not of the plants
    // goes when the last window closes, so undo() can take it back until then.
    Q_INVOKABLE void decide(const QString &id, bool plant);
    Q_INVOKABLE void decideAll(bool plant);
    Q_INVOKABLE void undo();
    // Asks about every photo the judge sorted out, instead of believing it.
    Q_INVOKABLE void askAboutSortedOut();

    // When a JPEG says it was taken (its DateTimeOriginal), in local time.
    static QDateTime takenAt(const QByteArray &jpeg);

signals:
    void changed();
    void statusChanged();

private:
    struct Row { qint64 id = 0, added = 0, size = 0; QString key; };
    // What came of one file, worked out in the other thread.
    struct Result { Photo photo; QString error; };

    QVariantList listed(State state) const;
    QString pathOf(const QString &hash, bool thumb) const;
    void run(const QStringList &arguments, int seconds, const std::function<void(int code, const QByteArray &out)> &done);
    void listArrived(int code, const QByteArray &out);
    void fetchNext();
    void filesArrived(const QList<Row> &rows, const QDateTime &asked, int code, const QByteArray &out);
    Result examine(const Row &row, const QString &path, const QDate &since, bool askAll) const;
    void store(const QList<Result> &results);
    bool canComeBack(const QString &hash) const;
    void finish(Status status, const QString &error = {});
    void setStatus(Status status, const QString &error);

    // Reads the list from the disk; false when it is there but cannot be read.
    bool load();
    // Changes the list as it is on the disk now, as another window may have
    // changed it. Returns whether it was written.
    bool change(const std::function<void()> &how);
    void decide(const QStringList &hashes, bool plant);
    void removeCopies(const QString &hash) const;
    bool counts(const Photo &photo) const;
    // One of the windows that use the folder: hears of what the others change.
    void join();
    // Removes the copies of what was turned down, unless another window is
    // open that could still take it back.
    void sweep();

    QString m_dir, m_companion;
    QDate m_since;
    Judge m_judge;
    double m_no = 0, m_yes = 1;
    QMap<QString, Photo> m_photos;   // by key
    bool m_anew = false;             // the first day changed during a look
    QSet<QString> m_ask;             // keys of photos to ask about whatever the judge says
    QList<QList<Photo>> m_undo;
    int m_revision = 0;
    Status m_status = Idle;
    QString m_error, m_phone;
    QList<Row> m_queue;
    bool m_truncated = false;
    std::unique_ptr<QProcess> m_process;
    std::unique_ptr<QLockFile> m_lookLock;
    QTimer m_timer, m_limit, m_reload;
    QFileSystemWatcher m_watcher;
    int m_windows = -1;   // the file every open window holds a shared lock on
    QThreadPool m_pool;
    std::atomic_bool m_ending{false};
};
