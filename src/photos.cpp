#include "photos.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QJsonDocument>
#include <QLockFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <cmath>
#include <fcntl.h>
#include <sys/file.h>
#include <unistd.h>
#include <utility>

#include "platform.h"

namespace {

// The camera's folder has this name on every Android phone.
const QString CameraFolder = QStringLiteral("DCIM/Camera");
// Fetched together; phone-companion copies them one after the other.
constexpr int Together = 6;
constexpr int ListSeconds = 60, FetchSeconds = 300;
constexpr int UndoSteps = 50;

const QMap<Photos::State, QString> &stateNames() {
    static const QMap<Photos::State, QString> names{{Photos::Plant, "plant"}, {Photos::Unsure, "unsure"}, {Photos::No, "no"},
                                                    {Photos::Early, "early"}, {Photos::Unreadable, "unreadable"}};
    return names;
}

QString findCompanion() {
    if (const QString found = QStandardPaths::findExecutable("phone-companion"); !found.isEmpty())
        return found;
    // An app started from the launcher may not have this folder on its path.
    return QStandardPaths::findExecutable("phone-companion", {QDir::homePath() + "/.local/bin"});
}

// The previews phone-companion made for us are whole photos, also of what is
// no plant: they do not stay in its cache. Those from before stay.
void dropPreview(const QString &path, const QDateTime &asked) {
    const QFileInfo file(path);
    const QString cache = QFileInfo(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/phone-companion").canonicalFilePath();
    // Where it really lies, whatever ".." or links the path goes through.
    if (!cache.isEmpty() && file.isFile() && !file.isSymLink() && file.canonicalFilePath().startsWith(cache + '/') && file.lastModified() >= asked)
        QFile::remove(path);
}

bool isHash(const QString &text) {
    static const QRegularExpression form("^[0-9a-f]{64}$");
    return form.match(text).hasMatch();
}

}

Photos::Photos(const QString &dir, const QString &companion, QObject *parent)
    : QObject(parent), m_dir(dir.isEmpty() ? Platform::dataDirectory() + "/photos" : dir),
      m_companion(companion.isEmpty() ? findCompanion() : companion) {
    m_pool.setMaxThreadCount(1);
    m_limit.setSingleShot(true);
    connect(&m_limit, &QTimer::timeout, this, [this] {
        if (m_process)
            m_process->kill();
    });
    connect(&m_timer, &QTimer::timeout, this, &Photos::look);
    // Every file that comes or goes is told, so a moment's quiet is waited for.
    m_reload.setSingleShot(true);
    m_reload.setInterval(200);
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_reload, qOverload<>(&QTimer::start));
    connect(&m_reload, &QTimer::timeout, this, [this] {
        const int before = m_revision;
        load();
        if (before != m_revision)
            emit changed();
    });
    load();
    if (QDir(m_dir).exists()) {
        join();
        sweep();   // what was turned down before a crash
    }
}

Photos::~Photos() {
    m_ending = true;
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(2000);
    }
    m_pool.waitForDone();
    if (m_windows >= 0) {
        sweep();
        ::close(m_windows);
    }
}

void Photos::join() {
    if (m_windows >= 0)
        return;
    m_watcher.addPath(m_dir);
    m_windows = ::open(QFile::encodeName(m_dir + "/windows.lock").constData(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (m_windows >= 0)
        ::flock(m_windows, LOCK_SH);
}

void Photos::sweep() {
    // The lock goes with its process, also after a crash. Read anew: another
    // window may have taken something back.
    if (m_windows < 0)
        return;
    if (::flock(m_windows, LOCK_EX | LOCK_NB) == 0 && load())
        for (const Photo &p : std::as_const(m_photos))
            if (p.state == No)
                removeCopies(p.hash);
    ::flock(m_windows, LOCK_SH);
}

bool Photos::counts(const Photo &photo) const {
    return !m_since.isValid() || QDateTime::fromMSecsSinceEpoch(photo.time).date() >= m_since;
}

int Photos::sortedOut() const {
    return int(std::count_if(m_photos.cbegin(), m_photos.cend(), [](const Photo &p) { return p.state == No && !p.byUser; }));
}

void Photos::setJudge(const Judge &judge, double no, double yes) {
    m_judge = judge;
    m_no = no;
    m_yes = yes;
    ++m_revision;
    emit changed();
}

void Photos::setSince(const QDate &day) {
    if (day == m_since)
        return;
    m_since = day;
    m_queue.clear();   // of a look that is under way; the next one goes by the new day
    m_anew = m_status == Looking;
    ++m_revision;
    emit changed();
    if (m_timer.isActive())
        look();
}

void Photos::start(int minutes) {
    if (!available())
        return;
    m_timer.start(minutes * 60 * 1000);
    look();
}

QString Photos::pathOf(const QString &hash, bool thumb) const {
    return m_dir + '/' + hash + (thumb ? "-small.jpg" : ".jpg");
}

QVariantList Photos::listed(State state) const {
    QList<Photo> found;
    for (const Photo &p : m_photos)
        if (p.state == state && counts(p))
            found << p;
    std::sort(found.begin(), found.end(), [](const Photo &a, const Photo &b) { return a.time != b.time ? a.time < b.time : a.hash < b.hash; });
    QVariantList out;
    for (const Photo &p : std::as_const(found))
        out << QVariantMap{{"id", p.hash}, {"date", QDateTime::fromMSecsSinceEpoch(p.time).date().toString(Qt::ISODate)},
                           {"time", double(p.time)}, {"image", QUrl::fromLocalFile(pathOf(p.hash, false))},
                           {"thumb", QUrl::fromLocalFile(pathOf(p.hash, true))}};
    return out;
}

// ---- fetching ----

void Photos::look() {
    if (!available() || !m_since.isValid() || m_status == Looking)
        return;
    if (!QDir().mkpath(m_dir) || !QFile::setPermissions(m_dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner)) {
        setStatus(Failed, tr("The folder for the photos cannot be used."));
        return;
    }
    join();
    // One window at a time; the others show what it finds.
    auto lock = std::make_unique<QLockFile>(m_dir + "/look.lock");
    lock->setStaleLockTime(0);
    const int before = m_revision;
    if (!load()) {
        setStatus(Failed, tr("The list of the photos cannot be read."));
        return;
    }
    if (before != m_revision)
        emit changed();
    if (!lock->tryLock())
        return;
    m_lookLock = std::move(lock);
    m_truncated = false;
    setStatus(Looking, {});
    run({"recent", "album-json", CameraFolder, "--limit", QString::number(MostListed)}, ListSeconds,
        [this](int code, const QByteArray &out) { listArrived(code, out); });
}

void Photos::run(const QStringList &arguments, int seconds, const std::function<void(int, const QByteArray &)> &done) {
    m_process = std::make_unique<QProcess>();
    m_process->setStandardErrorFile(QProcess::nullDevice());
    m_process->setStandardInputFile(QProcess::nullDevice());
    // Not from within the process's own signal, as the next step replaces it.
    const auto end = [this, done](int code) {
        const QByteArray out = m_process->readAllStandardOutput();
        m_limit.stop();
        m_process->disconnect(this);
        m_process.release()->deleteLater();
        done(code, out);
    };
    connect(m_process.get(), &QProcess::finished, this, [end](int code, QProcess::ExitStatus how) { end(how == QProcess::NormalExit ? code : -1); });
    connect(m_process.get(), &QProcess::errorOccurred, this, [end](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            end(-1);
    });
    m_limit.start(seconds * 1000);
    m_process->start(m_companion, arguments);
}

void Photos::listArrived(int code, const QByteArray &out) {
    const QJsonObject answer = QJsonDocument::fromJson(out).object();
    if (!answer.contains("online")) {
        finish(Failed, tr("The phone's photos could not be listed."));
        return;
    }
    if (!answer.value("online").toBool() || code != 0) {
        finish(NoPhone);
        return;
    }
    if (!m_since.isValid()) {   // taken away meanwhile
        finish(Idle);
        return;
    }
    m_anew = false;   // from here on by the day as it is now
    m_phone = answer.value("phone").toString();
    const qint64 since = m_since.startOfDay().toSecsSinceEpoch();
    const QJsonArray files = answer.value("files").toArray();
    m_queue.clear();
    int left = 0;
    qint64 oldest = std::numeric_limits<qint64>::max();
    for (const QJsonValue &value : files) {
        const QJsonObject file = value.toObject();
        Row row{file.value("id").toInteger(), file.value("added").toInteger(), file.value("size").toInteger(), {}};
        oldest = std::min(oldest, row.added);
        if (row.id <= 0 || row.added < since || !file.value("mime").toString().startsWith("image/"))
            continue;
        row.key = QString("%1~%2~%3-%4").arg(m_phone).arg(row.id).arg(row.size).arg(row.added);
        if (const auto known = m_photos.constFind(row.key); known != m_photos.cend()) {
            // Taken before the first day of the grow, which may have moved.
            if (known->state != Early || QDateTime::fromMSecsSinceEpoch(known->time).date() < m_since)
                continue;
        }
        if (row.size > MostBytes) {
            ++left;
            continue;
        }
        m_queue << row;
    }
    m_truncated = files.size() >= MostListed && oldest > since && !m_queue.isEmpty() && m_queue.last().added == oldest;
    if (left > 0)
        m_error = tr("Photos over 25 MB are left out: %1").arg(left);
    emit statusChanged();
    fetchNext();
}

void Photos::fetchNext() {
    if (m_queue.isEmpty()) {
        if (!m_anew)
            m_ask.clear();
        finish(Idle, m_truncated ? tr("Only the newest %1 photos on the phone were looked at.").arg(MostListed) : m_error);
        return;
    }
    const QList<Row> rows = m_queue.mid(0, Together);
    QStringList arguments{"recent", "thumbs"};
    if (!m_phone.isEmpty())
        arguments << "--phone" << m_phone;
    for (const Row &row : rows)
        arguments << QString::number(row.id);
    // A second earlier, as a file system may keep whole seconds only.
    const QDateTime asked = QDateTime::currentDateTime().addSecs(-1);
    run(arguments, FetchSeconds, [this, rows, asked](int code, const QByteArray &out) { filesArrived(rows, asked, code, out); });
}

void Photos::filesArrived(const QList<Row> &rows, const QDateTime &asked, int code, const QByteArray &out) {
    const QJsonDocument answer = QJsonDocument::fromJson(out);
    if (code != 0 || !answer.isObject()) {
        finish(NoPhone);   // gone meanwhile; the rest comes at the next look
        return;
    }
    QList<QPair<Row, QString>> files;
    for (const Row &row : rows)
        if (const QString path = answer.object().value(QString::number(row.id)).toString(); !path.isEmpty())
            files.append({row, path});
    if (m_anew) {   // asked for by a first day that does not count any more
        for (const auto &[row, path] : std::as_const(files))
            dropPreview(path, asked);
        finish(Idle);
        return;
    }
    m_pool.start([this, files, asked, since = m_since, ask = m_ask] {
        QList<Result> results;
        for (const auto &[row, path] : files) {
            if (!m_ending)
                results << examine(row, path, since, ask.contains(row.key));
            dropPreview(path, asked);
        }
        QMetaObject::invokeMethod(this, [this, results] { store(results); }, Qt::QueuedConnection);
    });
}

Photos::Result Photos::examine(const Row &row, const QString &path, const QDate &since, bool askAll) const {
    Result result;
    Photo &photo = result.photo;
    photo.key = row.key;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        result.error = tr("A photo could not be read.");
        return result;
    }
    const QByteArray data = file.read(MostBytes + 1);
    photo.hash = QString::fromLatin1(QCryptographicHash::hash(data, QCryptographicHash::Sha256).toHex());
    const QDateTime taken = takenAt(data);
    photo.time = taken.isValid() ? taken.toMSecsSinceEpoch() : row.added * 1000;
    if (QDateTime::fromMSecsSinceEpoch(photo.time).date() < since) {
        photo.state = Early;
        return result;
    }
    QBuffer buffer;
    buffer.setData(data);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    if (const QSize size = reader.size(); size.isValid() && std::max(size.width(), size.height()) > LongSide)
        reader.setScaledSize(size.scaled(LongSide, LongSide, Qt::KeepAspectRatio));
    QImage image = reader.read();
    if (image.isNull()) {
        photo.state = Unreadable;
        return result;
    }
    const double sure = m_judge ? m_judge(image) : qQNaN();
    photo.state = !std::isfinite(sure) ? Unsure : sure >= m_yes ? Plant : sure < m_no && !askAll ? No : Unsure;
    if (photo.state == No) {
        photo.time = 0;   // no matter when
        return result;
    }
    // Painted anew: nothing of the original but the picture itself goes along.
    image = image.convertToFormat(QImage::Format_RGB32);
    for (const QString &key : image.textKeys())
        image.setText(key, {});
    for (const bool thumb : {false, true}) {
        const QImage copy = thumb ? image.scaled(ThumbSide, ThumbSide, Qt::KeepAspectRatio, Qt::SmoothTransformation) : image;
        QSaveFile out(pathOf(photo.hash, thumb));
        if (!out.open(QIODevice::WriteOnly) || !copy.save(&out, "JPG", thumb ? 82 : 88) || !out.commit()) {
            result.error = tr("A photo could not be saved.");
            return result;
        }
    }
    return result;
}

void Photos::store(const QList<Result> &results) {
    if (m_anew) {
        // Judged by a first day that does not count any more. The copies go,
        // but for those of pictures that are here already.
        const int before = m_revision;
        const bool known = load();
        if (before != m_revision)   // another window's word
            emit changed();
        if (known)
            for (const Result &r : results)
                if (!canComeBack(r.photo.hash) && std::none_of(m_photos.cbegin(), m_photos.cend(), [&](const Photo &p) {
                        return p.hash == r.photo.hash && (p.state == Plant || p.state == Unsure);
                    }))
                    removeCopies(r.photo.hash);
        finish(Idle);
        return;
    }
    QString error;
    QStringList refused;   // before, and copied again just now
    const bool written = change([&] {
        for (const Result &r : results) {
            if (!r.error.isEmpty()) {
                error = r.error;
                continue;
            }
            Photo photo = r.photo;
            // The same picture under another number (the phone was set up
            // anew, say): what was said of it holds, and it is there once.
            for (const Photo &other : std::as_const(m_photos))
                if (other.hash == photo.hash && other.key != photo.key && other.state != Early) {
                    const bool asked = m_ask.contains(photo.key) && other.state == No && !other.byUser;
                    const QString old = other.key;
                    if (!asked) {
                        photo.state = other.state;
                        photo.byUser = other.byUser;
                        if (photo.time == 0)   // the judge did not want it again
                            photo.time = other.time;
                        if (photo.state == No)
                            refused << photo.hash;
                    }
                    m_photos.remove(old);
                    break;
                }
            m_photos.insert(photo.key, photo);
        }
    });
    if (!written || !error.isEmpty()) {
        finish(Failed, written ? error : tr("The list of the photos cannot be written."));
        return;
    }
    for (const QString &hash : std::as_const(refused))
        if (!canComeBack(hash))
            removeCopies(hash);
    m_queue.remove(0, std::min<qsizetype>(Together, m_queue.size()));
    emit statusChanged();
    fetchNext();
}

// Whether undoing would need the copies of a picture.
bool Photos::canComeBack(const QString &hash) const {
    return std::any_of(m_undo.cbegin(), m_undo.cend(), [&](const QList<Photo> &step) {
        return std::any_of(step.cbegin(), step.cend(), [&](const Photo &p) { return p.hash == hash; });
    });
}

void Photos::finish(Status status, const QString &error) {
    m_queue.clear();
    m_lookLock.reset();
    setStatus(status, error);
    if (std::exchange(m_anew, false))
        look();
}

void Photos::setStatus(Status status, const QString &error) {
    m_status = status;
    m_error = error;
    emit statusChanged();
}

// ---- the user's word ----

void Photos::decide(const QString &id, bool plant) { decide(QStringList{id}, plant); }

void Photos::decideAll(bool plant) {
    QStringList hashes;
    for (const Photo &p : std::as_const(m_photos))
        if (p.state == Unsure && counts(p))
            hashes << p.hash;
    decide(hashes, plant);
}

void Photos::decide(const QStringList &hashes, bool plant) {
    QList<Photo> before;
    if (!change([&] {
            for (Photo &p : m_photos)
                if (hashes.contains(p.hash) && (p.state == Plant || p.state == Unsure || (p.state == No && p.byUser))) {
                    before << p;
                    p.state = plant ? Plant : No;
                    p.byUser = true;
                }
        }) || before.isEmpty())
        return;
    m_undo << before;
    if (m_undo.size() > UndoSteps)
        m_undo.removeFirst();
    ++m_revision;
    emit changed();
}

void Photos::undo() {
    if (m_undo.isEmpty())
        return;
    const QList<Photo> before = m_undo.last();
    if (change([&] {
            for (const Photo &p : before)
                if (QFile::exists(pathOf(p.hash, false)))
                    m_photos.insert(p.key, p);
        })) {
        m_undo.removeLast();
        ++m_revision;
        emit changed();
    }
}

void Photos::askAboutSortedOut() {
    if (m_status == Looking)
        return;
    // Only these: a photo taken since then is judged like any other.
    QSet<QString> keys;
    if (!change([&] {
            m_photos.removeIf([&keys](const auto &entry) {
                const bool out = entry.value().state == No && !entry.value().byUser;
                if (out)
                    keys << entry.key();
                return out;
            });
        }))
        return;
    m_ask += keys;
    look();
}

// ---- the list on the disk ----

void Photos::removeCopies(const QString &hash) const {
    if (!isHash(hash))
        return;
    QFile::remove(pathOf(hash, false));
    QFile::remove(pathOf(hash, true));
}

bool Photos::load() {
    QFile file(m_dir + "/photos.json");
    if (!file.exists())
        return true;
    if (!file.open(QIODevice::ReadOnly))
        return false;
    const QByteArray data = file.readAll();
    const QJsonDocument document = QJsonDocument::fromJson(data);
    if (!document.isObject()) {
        // Damaged: put aside, and the photos are fetched anew.
        file.close();
        return QFile::rename(file.fileName(), file.fileName() + ".damaged-" + QString::number(QDateTime::currentMSecsSinceEpoch()));
    }
    QMap<QString, Photo> photos;
    for (const QJsonValue &value : document.object().value("photos").toArray()) {
        const QJsonObject o = value.toObject();
        const Photo p{o.value("key").toString(), o.value("hash").toString(), o.value("time").toInteger(),
                      stateNames().key(o.value("state").toString(), Unreadable), o.value("byUser").toBool()};
        if (!p.key.isEmpty() && isHash(p.hash))
            photos.insert(p.key, p);
    }
    const auto same = [](const Photo &a, const Photo &b) { return a.key == b.key && a.hash == b.hash && a.time == b.time && a.state == b.state && a.byUser == b.byUser; };
    if (photos.size() != m_photos.size() || !std::equal(photos.cbegin(), photos.cend(), m_photos.cbegin(), same)) {
        m_photos = photos;
        ++m_revision;
    }
    return true;
}

bool Photos::change(const std::function<void()> &how) {
    if (!QDir().mkpath(m_dir))
        return false;
    join();
    QLockFile lock(m_dir + "/photos.lock");
    if (!lock.tryLock(2000) || !load())
        return false;
    const QMap<QString, Photo> before = m_photos;
    how();
    QJsonArray list;
    for (const Photo &p : std::as_const(m_photos))
        list << QJsonObject{{"key", p.key}, {"hash", p.hash}, {"time", p.time}, {"state", stateNames().value(p.state)}, {"byUser", p.byUser}};
    QSaveFile file(m_dir + "/photos.json");
    const QByteArray data = QJsonDocument(QJsonObject{{"version", 1}, {"photos", list}}).toJson(QJsonDocument::Compact);
    if (!file.open(QIODevice::WriteOnly) || file.write(data) != data.size() || !file.commit()) {
        m_photos = before;
        return false;
    }
    ++m_revision;
    emit changed();
    return true;
}

// ---- when a photo was taken ----

QDateTime Photos::takenAt(const QByteArray &jpeg) {
    const auto byte = [&](qsizetype at) { return at >= 0 && at < jpeg.size() ? quint32(quint8(jpeg[at])) : 0u; };
    if (byte(0) != 0xff || byte(1) != 0xd8)
        return {};
    // The parts of the file up to the picture itself; Exif is one of them.
    for (qsizetype at = 2; at + 4 <= jpeg.size() && byte(at) == 0xff && byte(at + 1) != 0xda;) {
        const qsizetype length = byte(at + 2) << 8 | byte(at + 3);
        if (length < 2)
            return {};
        if (byte(at + 1) != 0xe1 || jpeg.mid(at + 4, 6) != QByteArray("Exif\0\0", 6)) {
            at += 2 + length;
            continue;
        }
        // A small TIFF: directories of entries of twelve bytes, places
        // counted from its start.
        const QByteArray tiff = jpeg.mid(at + 10, length - 8);
        const bool little = tiff.startsWith("II");
        if (!little && !tiff.startsWith("MM"))
            return {};
        const auto number = [&](qsizetype from, int bytes) -> quint32 {
            if (from < 0 || from + bytes > tiff.size())
                return 0;
            quint32 v = 0;
            for (int i = 0; i < bytes; ++i)
                v |= quint32(quint8(tiff[from + i])) << 8 * (little ? i : bytes - 1 - i);
            return v;
        };
        const auto entry = [&](quint32 directory, quint32 tag) -> std::optional<quint32> {
            const quint32 count = directory == 0 ? 0 : number(directory, 2);
            for (quint32 i = 0; i < count; ++i)
                if (const qsizetype from = qsizetype(directory) + 2 + 12 * qsizetype(i); number(from, 2) == tag)
                    return number(from + 8, 4);
            return {};
        };
        const auto camera = entry(number(4, 4), 0x8769);
        const auto taken = camera ? entry(*camera, 0x9003) : std::nullopt;
        if (!taken)
            return {};
        return QDateTime::fromString(QString::fromLatin1(tiff.mid(*taken, 19)), "yyyy:MM:dd HH:mm:ss");
    }
    return {};
}
