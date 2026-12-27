// The photos of the plants: fetched through a stand-in for phone-companion,
// sorted, kept, and shown by day.

#include <atomic>
#include <QImage>
#include <QImageReader>
#include <QBuffer>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>

#include "acinfinity.h"
#include "climate.h"
#include "ecowitt.h"
#include "history.h"
#include "light.h"
#include "mixer.h"
#include "photos.h"
#include "plan.h"
#include "planteye.h"
#include "recording.h"
#include "secretstore.h"
#include "theme.h"
#include "translator.h"
#include "vpd.h"

namespace {

// A JPEG of one colour that says when it was taken (empty: does not), and
// where, which must not be kept.
QByteArray jpegOf(const QColor &color, const QByteArray &taken, bool little = true, QSize size = {640, 480}) {
    QImage image(size, QImage::Format_RGB32);
    image.fill(color);
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    image.save(&buffer, "JPG");
    if (taken.isEmpty())
        return jpeg;
    QByteArray tiff;
    const auto put = [&](quint32 v, int bytes) {
        for (int i = 0; i < bytes; ++i)
            tiff += char(v >> 8 * (little ? i : bytes - 1 - i));
    };
    tiff += little ? "II" : "MM";
    put(42, 2);
    put(8, 4);
    put(1, 2); put(0x8769, 2); put(4, 2); put(1, 4); put(26, 4); put(0, 4);    // 8..26: where the camera's part is
    put(1, 2); put(0x9003, 2); put(2, 2); put(20, 4); put(44, 4); put(0, 4);   // 26..44: where the time is
    tiff += taken + '\0' + "SECRETPLACE";
    const QByteArray exif = QByteArray("Exif\0\0", 6) + tiff;
    const int length = int(exif.size()) + 2;
    return jpeg.left(2) + "\xff\xe1" + char(length >> 8) + char(length & 0xff) + exif + jpeg.mid(2);
}

qint64 secondsAt(const QString &time) { return QDateTime::fromString(time, Qt::ISODate).toSecsSinceEpoch(); }

QByteArray contents(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

// A phone: its files, and a stand-in for phone-companion that knows them.
struct Phone {
    QTemporaryDir dir;
    QJsonArray files;
    QString serial = "PHONE1";
    QString command() const { return dir.path() + "/phone-companion"; }
    QString photos() const { return dir.path() + "/photos"; }
    // The previews' folder, where the real one has it.
    QString cache() const { return dir.path() + "/cache/phone-companion/recent"; }

    Phone() {
        qputenv("XDG_CACHE_HOME", (dir.path() + "/cache").toUtf8());
        QDir().mkpath(cache());
        QDir().mkpath(dir.path() + "/phone");
        QFile::copy(COMPANION, command());
        QFile::setPermissions(command(), QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        write();
    }
    void add(int id, const QString &added, const QByteArray &data, const QString &mime = "image/jpeg", qint64 size = 0) {
        QFile file(dir.path() + "/phone/" + QString::number(id));
        if (file.open(QIODevice::WriteOnly))
            file.write(data);
        files.prepend(QJsonObject{{"id", id}, {"name", "x.jpg"}, {"dir", "DCIM/Camera"}, {"mime", mime},
                                  {"size", size > 0 ? size : data.size()}, {"added", secondsAt(added)}, {"kind", "photos"}});
        write();
    }
    void write(bool online = true) {
        QFile album(dir.path() + "/album.json");
        if (album.open(QIODevice::WriteOnly))
            album.write(QJsonDocument(QJsonObject{{"online", online}, {"phone", serial}, {"files", online ? files : QJsonArray()}}).toJson());
    }
    void mark(const char *name, bool there) {
        QFile file(dir.path() + '/' + name);
        if (there)
            QVERIFY(file.open(QIODevice::WriteOnly));
        else
            file.remove();
    }
    int asks(const char *what) const { return int(contents(dir.path() + "/calls").count(what)); }
};

// Green is a plant, red is none, all else is unclear.
double byColour(const QImage &image) {
    const QColor c = image.pixelColor(image.width() / 2, image.height() / 2);
    return c.green() > 200 && c.red() < 80 ? 0.9 : c.red() > 200 && c.green() < 80 ? 0.1 : 0.5;
}

QStringList datesOf(const QVariantList &list) {
    QStringList out;
    for (const QVariant &v : list)
        out << v.toMap().value("date").toString();
    return out;
}

QQuickItem *itemNamed(QQuickItem *root, const QString &name) {
    if (!root || root->objectName() == name)
        return root;
    for (QQuickItem *child : root->childItems())
        if (QQuickItem *found = itemNamed(child, name))
            return found;
    return nullptr;
}

#define LOOK(photos) \
    photos.look(); \
    QTRY_VERIFY_WITH_TIMEOUT(photos.status() != Photos::Looking, 15000)

const QDate Since(2025, 11, 3);

}

class PhotoTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QLocale::setDefault(QLocale(QLocale::English)); }

    // F2
    void theDayIsTheOneThePhotoSays_data() {
        QTest::addColumn<QByteArray>("jpeg");
        QTest::addColumn<QString>("time");
        QTest::newRow("little") << jpegOf(Qt::green, "2025:12:01 23:59:58", true) << "2025-12-01T23:59:58";
        QTest::newRow("big") << jpegOf(Qt::green, "2025:12:01 00:00:01", false) << "2025-12-01T00:00:01";
        QTest::newRow("none") << jpegOf(Qt::green, {}) << "";
        QTest::newRow("no date in it") << jpegOf(Qt::green, "    :  :     :  :  ") << "";
        QTest::newRow("cut") << jpegOf(Qt::green, "2025:12:01 00:00:01").left(60) << "";
        QTest::newRow("no picture") << QByteArray("hello") << "";
        QTest::newRow("empty") << QByteArray() << "";
    }
    void theDayIsTheOneThePhotoSays() {
        QFETCH(QByteArray, jpeg);
        QFETCH(QString, time);
        QCOMPARE(Photos::takenAt(jpeg), QDateTime::fromString(time, Qt::ISODate));
    }

    // F2, F3, F4
    void photosAreSortedAndKeptSmaller() {
        Phone phone;
        phone.add(1, "2025-10-20T12:00:00", jpegOf(Qt::green, "2025:10:20 12:00:00"));    // before the grow
        phone.add(2, "2025-11-05T12:00:00", jpegOf(Qt::green, "2025:10:21 12:00:00"));    // copied to the phone later
        phone.add(3, "2025-11-20T12:00:00", jpegOf(Qt::green, "2025:11:10 23:30:00", true, {4000, 3000}));
        phone.add(4, "2025-11-12T12:00:00", jpegOf(Qt::red, "2025:11:12 12:00:00"));
        phone.add(5, "2025-11-13T12:00:00", jpegOf(Qt::blue, {}));
        phone.add(6, "2025-11-14T12:00:00", "not a picture");
        phone.add(7, "2025-11-15T12:00:00", "film", "video/mp4");
        phone.add(8, "2025-11-16T12:00:00", "x", "image/jpeg", 30 * 1024 * 1024);
        // One the companion had before: that stays in its cache.
        const QString before = phone.cache() + "/other.jpg";
        QVERIFY(QFile::copy(phone.dir.path() + "/phone/1", before));

        Photos photos(phone.photos(), phone.command());
        photos.setJudge(byColour, 0.2, 0.8);
        photos.look();
        QCOMPARE(photos.status(), Photos::Idle);   // the first day of the grow is not known
        photos.setSince(Since);
        LOOK(photos);
        QCOMPARE(photos.status(), Photos::Idle);
        QVERIFY(photos.error().contains("25 MB"));
        QCOMPARE(datesOf(photos.plants()), QStringList{"2025-11-10"});
        QCOMPARE(datesOf(photos.unsure()), QStringList{"2025-11-13"});
        QCOMPARE(photos.sortedOut(), 1);

        const QVariantMap plant = photos.plants().first().toMap();
        const QString image = plant.value("image").toUrl().toLocalFile(), thumb = plant.value("thumb").toUrl().toLocalFile();
        QCOMPARE(QImageReader(image).size(), QSize(2048, 1536));
        QCOMPARE(QImageReader(thumb).size(), QSize(320, 240));
        for (const QString &path : {image, thumb})
            QVERIFY(!contents(path).contains("Exif") && !contents(path).contains("SECRETPLACE"));
        // Two photos of two files each, the list, nothing of the others.
        QCOMPARE(QDir(phone.photos()).entryList({"*.jpg"}, QDir::Files).size(), 4);
        QCOMPARE(QFile::permissions(phone.photos()) & (QFile::ReadGroup | QFile::ReadOther | QFile::ExeOther | QFile::WriteOther), QFile::Permissions());
        QCOMPARE(QDir(phone.cache()).entryList(QDir::Files), QStringList{"other.jpg"});

        // What is known is not fetched again.
        const int fetched = phone.asks("thumbs");
        LOOK(photos);
        QCOMPARE(phone.asks("thumbs"), fetched);
        // The grow began earlier than thought: the old ones count now.
        photos.setSince({2025, 10, 1});
        LOOK(photos);
        QCOMPARE(datesOf(photos.plants()), (QStringList{"2025-10-20", "2025-10-21", "2025-11-10"}));
    }

    // F4
    void withoutAJudgeTheUserIsAsked() {
        Phone phone;
        phone.add(1, "2025-11-12T12:00:00", jpegOf(Qt::red, {}));
        phone.add(2, "2025-11-13T12:00:00", jpegOf(Qt::green, {}));
        Photos photos(phone.photos(), phone.command());
        photos.setSince(Since);
        LOOK(photos);
        QCOMPARE(photos.unsure().size(), 2);
        QCOMPARE(photos.plants().size(), 0);
    }

    // F3, F5
    void theUsersWordHoldsAndCanBeTakenBack() {
        Phone phone;
        for (int id = 1; id <= 9; ++id)   // more than are fetched at once
            phone.add(id, QString("2025-11-%1T12:00:00").arg(9 + id), jpegOf(QColor(0, 0, 100 + id * 10), {}));
        {
            Photos photos(phone.photos(), phone.command());
            photos.setSince(Since);
            LOOK(photos);
            QCOMPARE(photos.unsure().size(), 9);
            const QString first = photos.unsure().at(0).toMap().value("id").toString(), second = photos.unsure().at(1).toMap().value("id").toString();
            photos.decide(first, true);
            photos.decide(second, false);
            QCOMPARE(photos.unsure().size(), 7);
            QCOMPARE(datesOf(photos.plants()), QStringList{"2025-11-10"});
            photos.undo();
            QCOMPARE(photos.unsure().size(), 8);
            photos.decide(second, false);
            photos.decideAll(false);
            QCOMPARE(photos.unsure().size(), 0);
            photos.undo();
            QCOMPARE(photos.unsure().size(), 7);
            // One of the plants after all none.
            photos.decide(first, false);
            QCOMPARE(photos.plants().size(), 0);
            photos.undo();
            QCOMPARE(photos.plants().size(), 1);
        }
        QCOMPARE(QDir(phone.photos()).entryList({"*.jpg"}, QDir::Files).size(), 16);   // the refused one is gone
        // The phone was set up anew: the same pictures under other numbers.
        phone.serial = "PHONE2";
        phone.write();
        Photos photos(phone.photos(), phone.command());
        QCOMPARE(photos.unsure().size(), 7);
        photos.setSince(Since);
        LOOK(photos);
        QCOMPARE(photos.plants().size(), 1);
        QCOMPARE(photos.unsure().size(), 7);
    }

    // F-006 of 26.12.2026: refused before, and there again under another number.
    void aRefusedPhotoIsNotCopiedAgain() {
        Phone phone;
        phone.add(1, "2025-11-12T12:00:00", jpegOf(Qt::blue, {}));
        phone.add(2, "2025-11-13T12:00:00", jpegOf(Qt::darkBlue, {}));
        {
            Photos photos(phone.photos(), phone.command());
            photos.setSince(Since);
            LOOK(photos);
            photos.decide(photos.unsure().at(0).toMap().value("id").toString(), false);
        }
        QCOMPARE(QDir(phone.photos()).entryList({"*.jpg"}, QDir::Files).size(), 2);
        phone.serial = "PHONE2";
        phone.write();
        Photos photos(phone.photos(), phone.command());
        photos.setSince(Since);
        LOOK(photos);
        QCOMPARE(photos.unsure().size(), 1);
        QCOMPARE(QDir(phone.photos()).entryList({"*.jpg"}, QDir::Files).size(), 2);
        // Nor does a copy stay when the look is given up halfway.
        phone.serial = "PHONE3";
        phone.write();
        Photos again(phone.photos(), phone.command());
        again.setSince(Since);
        // Another window's word that is met on the way is shown as well.
        Photos other(phone.photos(), phone.command());
        const int before = again.revision();
        int told = before;
        connect(&again, &Photos::changed, this, [&] { told = again.revision(); });
        bool once = false;
        std::atomic_bool judged = false;
        again.setJudge([&](const QImage &) {
            if (!judged.exchange(true))
                QMetaObject::invokeMethod(&again, [&] {
                    once = true;
                    other.decide(other.unsure().at(0).toMap().value("id").toString(), true);
                    again.setSince({});
                }, Qt::BlockingQueuedConnection);
            return 0.5;
        }, 0.2, 0.8);
        again.look();
        QTRY_VERIFY(once && again.status() != Photos::Looking);
        QVERIFY(again.revision() != before);
        QCOMPARE(told, again.revision());
        QCOMPARE(QDir(phone.photos()).entryList({"*.jpg"}, QDir::Files).size(), 2);
    }

    // The first day of the grow is put right while photos are being fetched.
    void anotherFirstDayBeginsTheLookAnew() {
        Phone phone;
        for (int i = 1; i <= 30; ++i)
            phone.add(i, QString("2025-11-%1T12:00:00").arg(i, 2, 10, QChar('0')), jpegOf(QColor(i, 230, i * 8), {}));
        Photos photos(phone.photos(), phone.command());
        photos.setJudge(byColour, 0.2, 0.8);
        photos.setSince(QDate(2025, 11, 1));
        bool once = false;
        connect(&photos, &Photos::statusChanged, this, [&] {
            if (photos.waiting() > 0 && !std::exchange(once, true))
                QTimer::singleShot(0, this, [&] { photos.setSince(QDate(2025, 11, 11)); });
        });
        photos.look();
        QTRY_VERIFY(once);
        QTRY_COMPARE_WITH_TIMEOUT(photos.plants().size(), 20, 15000);
        QTRY_COMPARE(photos.status(), Photos::Idle);
        // Without a first day none are fetched, nor is what was under way kept.
        Phone other;
        for (int i = 1; i <= 3; ++i)
            other.add(i, "2025-11-12T12:00:00", jpegOf(QColor(i, 230, i * 8), {}));
        Photos none(other.photos(), other.command());
        none.setJudge(byColour, 0.2, 0.8);
        none.setSince(QDate(2025, 11, 1));
        once = false;
        const auto fetching = connect(&none, &Photos::statusChanged, this, [&] {
            if (none.waiting() > 0 && !std::exchange(once, true))
                QTimer::singleShot(0, this, [&] { none.setSince({}); });
        });
        none.look();
        QTRY_VERIFY(once && none.status() != Photos::Looking);
        QTest::qWait(100);
        QCOMPARE(none.status(), Photos::Idle);
        QVERIFY(none.plants().isEmpty() && none.unsure().isEmpty());
        QCOMPARE(QDir(other.photos()).entryList({"*.jpg"}, QDir::Files), QStringList());
        QCOMPARE(QDir(other.cache()).entryList(QDir::Files), QStringList());
        // The same while the list is asked for: not one is fetched.
        none.setSince(QDate(2025, 11, 1));
        const int fetched = other.asks("thumbs");
        none.look();
        none.setSince({});
        QTRY_VERIFY(none.status() != Photos::Looking);
        QCOMPARE(other.asks("thumbs"), fetched);
        // And while they are judged: no copy stays.
        disconnect(fetching);
        once = false;
        std::atomic_bool judged = false;
        none.setJudge([&](const QImage &image) {
            if (!judged.exchange(true))
                QMetaObject::invokeMethod(&none, [&] { once = true; none.setSince({}); }, Qt::QueuedConnection);
            return byColour(image);
        }, 0.2, 0.8);
        none.setSince(QDate(2025, 11, 1));
        none.look();
        QTRY_VERIFY(once && none.status() != Photos::Looking);
        QTest::qWait(100);
        QVERIFY(none.plants().isEmpty() && none.unsure().isEmpty());
        QCOMPARE(QDir(other.photos()).entryList({"*.jpg"}, QDir::Files), QStringList());
        // The first day again: now they come.
        none.setSince(QDate(2025, 11, 1));
        LOOK(none);
        QCOMPARE(none.plants().size(), 3);
    }

    void theSortedOutCanBeAskedAbout() {
        Phone phone;
        phone.add(1, "2025-11-12T12:00:00", jpegOf(Qt::red, {}));
        phone.add(2, "2025-11-13T12:00:00", jpegOf(Qt::blue, {}));
        Photos photos(phone.photos(), phone.command());
        photos.setJudge(byColour, 0.2, 0.8);
        photos.setSince(Since);
        LOOK(photos);
        QCOMPARE(photos.sortedOut(), 1);
        photos.decideAll(false);
        photos.askAboutSortedOut();
        QTRY_COMPARE(photos.status(), Photos::Idle);
        QCOMPARE(datesOf(photos.unsure()), QStringList{"2025-11-12"});   // not the one the user refused
        QCOMPARE(photos.sortedOut(), 0);
    }

    // F-035 of the re-check for 0.16.0: the phone is away when it is asked, and
    // a new photo is there when it is back.
    void aNewPhotoIsNotAskedAboutAlong() {
        Phone phone;
        phone.add(1, "2025-11-12T12:00:00", jpegOf(Qt::red, {}));
        Photos photos(phone.photos(), phone.command());
        photos.setJudge(byColour, 0.2, 0.8);
        photos.setSince(Since);
        LOOK(photos);
        QCOMPARE(photos.sortedOut(), 1);
        phone.write(false);
        photos.askAboutSortedOut();
        QTRY_COMPARE(photos.status(), Photos::NoPhone);
        phone.add(2, "2025-11-13T12:00:00", jpegOf(QColor(250, 10, 10), {}));
        LOOK(photos);
        QCOMPARE(datesOf(photos.unsure()), QStringList{"2025-11-12"});
        QCOMPARE(photos.sortedOut(), 1);
        QCOMPARE(QDir(phone.photos()).entryList({"*.jpg"}, QDir::Files).size(), 2);
    }

    // F-034 of the same: the judge does not want it, the user does, and then
    // it comes under another number.
    void aPhotoTheUserWantedKeepsItsDay() {
        Phone phone;
        phone.add(1, "2025-11-12T12:00:00", jpegOf(Qt::red, {}));
        Photos photos(phone.photos(), phone.command());
        photos.setJudge(byColour, 0.2, 0.8);
        photos.setSince(Since);
        LOOK(photos);
        photos.askAboutSortedOut();
        QTRY_COMPARE(photos.unsure().size(), 1);
        QTRY_COMPARE(photos.status(), Photos::Idle);
        photos.decideAll(true);
        QCOMPARE(datesOf(photos.plants()), QStringList{"2025-11-12"});
        phone.serial = "PHONE2";
        phone.write();
        LOOK(photos);
        QCOMPARE(datesOf(photos.plants()), QStringList{"2025-11-12"});
    }

    // F1
    void aPhoneThatIsAwayIsNoTrouble() {
        Phone phone;
        phone.add(1, "2025-11-12T12:00:00", jpegOf(Qt::green, {}));
        Photos photos(phone.photos(), phone.command());
        photos.setSince(Since);
        phone.mark("away", true);
        phone.write(false);
        LOOK(photos);
        QCOMPARE(photos.status(), Photos::NoPhone);
        QVERIFY(photos.error().isEmpty());
        // It goes in the middle of it.
        phone.mark("away", false);
        phone.write();
        phone.mark("lost", true);
        LOOK(photos);
        QCOMPARE(photos.status(), Photos::NoPhone);
        phone.mark("lost", false);
        LOOK(photos);
        QCOMPARE(photos.status(), Photos::Idle);
        QCOMPARE(photos.unsure().size(), 1);
        // An answer that is none.
        QFile album(phone.dir.path() + "/album.json");
        QVERIFY(album.open(QIODevice::WriteOnly) && album.write("oops"));
        album.close();
        LOOK(photos);
        QCOMPARE(photos.status(), Photos::Failed);
        QCOMPARE(photos.unsure().size(), 1);

        Photos none(phone.photos(), phone.dir.path() + "/nothing-here");
        none.setSince(Since);
        LOOK(none);
        QCOMPARE(none.status(), Photos::Failed);
    }

    void closingDoesNotWaitForThePhone() {
        Phone phone;
        phone.mark("slow", true);
        QElapsedTimer clock;
        clock.start();
        {
            Photos photos(phone.photos(), phone.command());
            photos.setSince(Since);
            photos.look();
            QTRY_COMPARE(phone.asks("album-json"), 1);
        }
        QVERIFY(clock.elapsed() < 10000);
    }

    void aDamagedListIsPutAside() {
        Phone phone;
        QVERIFY(QDir().mkpath(phone.photos()));
        QFile list(phone.photos() + "/photos.json");
        QVERIFY(list.open(QIODevice::WriteOnly) && list.write("{\"photos\": [") > 0);
        list.close();
        phone.add(1, "2025-11-12T12:00:00", jpegOf(Qt::green, {}));
        Photos photos(phone.photos(), phone.command());
        photos.setSince(Since);
        LOOK(photos);
        QCOMPARE(photos.unsure().size(), 1);
        QCOMPARE(QDir(phone.photos()).entryList({"photos.json.damaged-*"}, QDir::Files).size(), 1);
    }

    void twoWindowsDoNotUndoEachOther() {
        Phone phone;
        phone.add(1, "2025-11-12T12:00:00", jpegOf(Qt::green, {}));
        phone.add(2, "2025-11-13T12:00:00", jpegOf(Qt::blue, {}));
        Photos one(phone.photos(), phone.command());
        one.setSince(Since);
        LOOK(one);
        Photos two(phone.photos(), phone.command());
        one.decide(one.unsure().at(0).toMap().value("id").toString(), true);
        two.decide(two.unsure().at(1).toMap().value("id").toString(), true);
        QCOMPARE(two.plants().size(), 2);
        LOOK(one);
        QCOMPARE(one.plants().size(), 2);
    }

    // F4
    void theEyeNeedsItsModel() {
        QTemporaryDir dir;
        QVERIFY(!PlantEye::open(dir.path() + "/none.onnx"));
        // Something else under the model's name: it cannot say, and the user is asked.
        QFile broken(dir.path() + "/broken.onnx");
        QVERIFY(broken.open(QIODevice::WriteOnly) && broken.write("no model") > 0);
        broken.close();
        if (const auto eye = PlantEye::open(broken.fileName()))
            QVERIFY(std::isnan(eye->look(QImage(64, 64, QImage::Format_RGB32))));
        const QString model = qEnvironmentVariable("CALMAG_TEST_MODEL", PlantEye::modelPath());
        if (!QFile::exists(model))
            QSKIP("The model is not on this computer (bin/get-plant-model).");
        const auto eye = PlantEye::open(model);
        if (!eye)
            QSKIP("Built without the ONNX runtime.");
        QImage plain(640, 480, QImage::Format_RGB32);
        plain.fill(Qt::darkGray);
        QVERIFY(eye->look(plain) < PlantEye::SurelyPlants);
        QVERIFY(std::isnan(eye->look({})));
        eye->rest();
        QVERIFY(eye->look(plain) < PlantEye::SurelyPlants);
    }

    void theValuesOfAPhotosTime() {
        QTemporaryDir dir;
        History history(dir.path(), {-2, Vpd::Veg});
        // Noon, so that all of it lies in one day whatever the time is.
        const qint64 now = QDateTime(QDate::currentDate(), QTime(12, 0)).toMSecsSinceEpoch(), minute = 60000;
        QVERIFY(history.at(double(now), double(now)).isEmpty());
        for (int i = 0; i < 3; ++i) {
            History::Sample s;
            s.temperature = 20 + i;
            s.humidity = 60;
            s.fans = {{1, i}, {2, 0}};
            QVERIFY(history.record(s, now - (120 - 10 * i) * minute));
        }
        QVariantMap m = history.at(double(now - 109 * minute), double(now));
        QCOMPARE(m.value("temperature").toDouble(), 21.0);
        QCOMPARE(m.value("light").toDouble(), 1.0);
        QVERIFY(m.contains("vpd") && !m.value("mean").toBool());
        // Nothing within half an hour: the day's means.
        m = history.at(double(now - 10 * minute), double(now));
        QCOMPARE(m.value("temperature").toDouble(), 21.0);
        QVERIFY(m.value("mean").toBool());
    }

    // F5 to F8: the window with photos of the last days.
    void theWindowShowsThePhotos() {
        QQuickStyle::setStyle("Material");
        Phone phone;
        const QDate now = QDate::currentDate();
        const auto day = [&](int ago, const char *time) { return now.addDays(-ago).toString("yyyy-MM-dd") + "T" + time; };
        phone.add(1, day(20, "12:00:00"), jpegOf(QColor(0, 220, 0), {}));
        phone.add(2, day(6, "09:00:00"), jpegOf(QColor(0, 230, 0), {}));
        phone.add(3, day(6, "21:00:00"), jpegOf(QColor(0, 240, 0), {}, true, {480, 640}));
        phone.add(4, day(2, "12:00:00"), jpegOf(QColor(0, 250, 0), {}));
        phone.add(5, day(3, "12:00:00"), jpegOf(QColor(0, 0, 200), {}));
        phone.add(6, day(1, "12:00:00"), jpegOf(QColor(0, 0, 210), {}));
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("lang"));
        QFile languageFile(dir.path() + "/lang/language");
        QVERIFY(languageFile.open(QIODevice::WriteOnly));
        const QByteArray language = qgetenv("CALMAG_TEST_LANGUAGE");
        languageFile.write(language.isEmpty() ? "en" : language);
        languageFile.close();
        Translator translator(languageFile.fileName(), ":/i18n");
        QVERIFY(QCoreApplication::installTranslator(&translator));
        const auto back = qScopeGuard([&] {
            QCoreApplication::removeTranslator(&translator);
            QLocale::setDefault(QLocale(QLocale::English));
        });
        if (const QString colors = qEnvironmentVariable("CALMAG_TEST_COLORS"); !colors.isEmpty()) {
            QVERIFY(QDir(dir.path()).mkpath("theme/theme"));
            QVERIFY(QFile::copy(colors, dir.path() + "/theme/theme/colors.toml"));
        }
        Theme theme(dir.path() + "/theme");
        Mixer mixer(dir.path() + "/s.json");
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        climate.setGrowStart(now.addDays(-38).toString(Qt::ISODate));
        Plan plan(&climate, &light, dir.path() + "/p.json", now);
        MemoryStore store;
        AcInfinity ac(&store, "http://127.0.0.1:1");
        Ecowitt eco(dir.path() + "/e.json");
        History history(dir.path(), {-2, Vpd::Veg});
        History::Sample sample;
        sample.temperature = 24.5;
        sample.humidity = 61;
        QVERIFY(history.record(sample, QDateTime::fromString(day(2, "12:01:00"), Qt::ISODate).toMSecsSinceEpoch()));
        Photos photos(phone.photos(), phone.command());
        photos.setJudge(byColour, 0.2, 0.8);
        photos.setSince(climate.growStartDate());
        LOOK(photos);
        QCOMPARE(photos.plants().size(), 4);
        QQmlApplicationEngine engine;
        QStringList problems;
        connect(&engine, &QQmlApplicationEngine::warnings, this, [&problems](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        const QList<QPair<const char *, QObject *>> objects{
            {"translator", &translator}, {"theme", &theme}, {"mixer", &mixer}, {"climate", &climate}, {"light", &light}, {"plan", &plan},
            {"acinfinity", &ac}, {"ecowitt", &eco}, {"history", &history}, {"photos", &photos}};
        for (const auto &[name, object] : objects)
            engine.rootContext()->setContextProperty(QLatin1String(name), object);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(problems.join('\n')));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        window->setHeight(3600);
        if (const int width = qEnvironmentVariableIntValue("CALMAG_TEST_WIDTH"); width > 0)
            window->setWidth(width);
        QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, 4));
        QVERIFY(QTest::qWaitForWindowExposed(window));
        const auto item = [&](const char *name) { return itemNamed(window->contentItem(), QLatin1String(name)); };
        const auto text = [&](const char *name) { return item(name)->property("text").toString(); };
        const auto click = [&](const char *name, double x = 0.5) {
            QQuickItem *where = item(name);
            QTest::mouseClick(window, Qt::LeftButton, {}, where->mapToScene({where->width() * x, where->height() / 2}).toPoint());
        };
        const auto shoot = [&](const char *name) {
            const QString folder = qEnvironmentVariable("CALMAG_TEST_SHOTS");
            if (folder.isEmpty())
                return;
            QTest::qWait(300);
            window->grabWindow().save(folder + '/' + name + ".png");
        };
        const auto dateText = [](const QDate &d) { return d.toString("d.M.yyyy"); };
        const auto mode = [&] { return window->property("photoMode").toInt(); };
        QTRY_VERIFY(item("photoCard") && item("photoNo:1") && item("photoCard")->height() > 100);
        QTest::qWait(100);

        // On the timeline: at their day in every view, and in the card
        {
            const auto view = [&](int which) { click("timelineView", (which + 0.5) / 5); QTest::qWait(60); };
            const auto photoAt = [&](int ago) { return itemNamed(window->contentItem(), "timelinePhoto:" + now.addDays(-ago).toString(Qt::ISODate)); };
            const auto xFor = [&](double x) {
                QVariant at;
                QMetaObject::invokeMethod(item("planTimeline"), "xFor", Q_RETURN_ARG(QVariant, at), Q_ARG(QVariant, x));
                return at.toDouble();
            };
            const int today = plan.todayAt();
            for (int which : {3, 4}) {
                view(which);
                // The year before has its own page.
                if (which == 3 || now.year() == now.addDays(-2).year())
                    QVERIFY(photoAt(2) && std::abs(photoAt(2)->x() + 20 - xFor(today - 2 + 0.5)) <= 21);
            }
            view(3);
            QVERIFY(photoAt(20));
            QVERIFY(std::abs(photoAt(20)->x() + 20 - xFor(today - 20 + 0.5)) < 1);
            shoot("photos-timeline-grow");
            QMetaObject::invokeMethod(item("planTimeline"), "choose", Q_ARG(QVariant, today - 6), Q_ARG(QVariant, 0.5));
            QCOMPARE(item("timelineCardPhotos")->property("list").toList().size(), 2);
            QVERIFY(item("timelineCardPhotos")->isVisible());
            view(1);
            QVERIFY(photoAt(6));
            QCOMPARE(photoAt(6)->property("count").toInt(), 2);
            QTRY_VERIFY(item("timelineCard")->isVisible());
            shoot("photos-timeline-week");
            view(2);
            QVERIFY(photoAt(6) || photoAt(2));   // on a narrow window one hides the other
            click("timelineOpenDay");
            QTest::qWait(60);
            QQuickItem *evening = photoAt(6);   // the later one comes first
            QVERIFY(evening && std::abs(evening->x() + 20 - xFor(today - 6 + 21.0 / 24)) < 1);
            QTest::mouseClick(window, Qt::LeftButton, {}, evening->mapToScene({20, 20}).toPoint());
            QCOMPARE(mode(), 0);
            QTRY_VERIFY(item("photoOneDay"));
            QVERIFY(text("photoOneDay").contains(dateText(now.addDays(-6)) + ", 21:00"));
            QMetaObject::invokeMethod(window, "closePhotos");
            QTest::qWait(60);
            click("timelineToday");
            view(1);
        }

        // All of them in the card, the newest first
        QCOMPARE(item("photosRow")->property("count").toInt(), 4);
        click("photosRow:1");
        QCOMPARE(mode(), 0);
        QTRY_VERIFY(item("photoOneDay"));
        QVERIFY(text("photoOneDay").contains(dateText(now.addDays(-6)) + ", 21:00"));
        QMetaObject::invokeMethod(window, "closePhotos");
        QTest::qWait(60);

        // The strip of those the computer could not tell
        QVERIFY(item("photosUnsure")->isVisible());
        shoot("photos-card");
        click("photoYes:0");
        QCOMPARE(photos.plants().size(), 5);
        QTRY_VERIFY(!itemNamed(window->contentItem(), "photoNo:1"));
        click("photoNo:0");
        QCOMPARE(photos.unsure().size(), 0);
        QTRY_VERIFY(!item("photosUnsure")->isVisible() && item("photosUndo")->isVisible());
        QTest::qWait(50);
        click("photosUndo");
        QTRY_COMPARE(photos.unsure().size(), 1);

        // The newest one large, with what was measured
        window->setHeight(860);
        QMetaObject::invokeMethod(window, "showPhotos", Q_ARG(QVariant, 0), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(item("photoOnePicture") && item("photoOnePicture")->property("status").toInt() == 1);
        QVERIFY(text("photoOneDay").contains(dateText(now.addDays(-2))));
        QVERIFY(text("photoOneValues").contains("24.5") || text("photoOneValues").contains("24,5"));
        shoot("photos-one");
        QTest::keyClick(window, Qt::Key_Left);
        QVERIFY(text("photoOneDay").contains(dateText(now.addDays(-3))));
        click("photoOneBack");
        QVERIFY(text("photoOneDay").contains(dateText(now.addDays(-6))));
        // Not one of mine: the next takes its place
        QTRY_VERIFY(item("photoNotMine")->isEnabled());
        click("photoNotMine");
        QCOMPARE(photos.plants().size(), 4);
        QVERIFY(text("photoOneDay").contains(dateText(now.addDays(-3))));
        photos.undo();
        QCOMPARE(photos.plants().size(), 5);

        // Two days: the first and the last, each turned by itself
        QMetaObject::invokeMethod(window, "closePhotos");
        QCOMPARE(mode(), -1);
        QTRY_VERIFY(!itemNamed(window->contentItem(), "photoView"));
        QMetaObject::invokeMethod(window, "showPhotos", Q_ARG(QVariant, 1), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(item("photoRightPicture") && item("photoRightPicture")->property("status").toInt() == 1);
        QVERIFY(text("photoLeftDay").contains(dateText(now.addDays(-20))) && text("photoRightDay").contains(dateText(now.addDays(-2))));
        QTest::qWait(100);
        shoot("photos-compare");
        click("photoRightBack");
        QVERIFY(text("photoLeftDay").contains(dateText(now.addDays(-20))) && text("photoRightDay").contains(dateText(now.addDays(-3))));
        click("photoLeftOn");
        QVERIFY(text("photoLeftDay").contains(dateText(now.addDays(-6))) && text("photoRightDay").contains(dateText(now.addDays(-3))));

        // The film: one photo a day, to the end, then it stands still
        QMetaObject::invokeMethod(window, "closePhotos");
        QTRY_VERIFY(!itemNamed(window->contentItem(), "photoView"));
        QMetaObject::invokeMethod(window, "showPhotos", Q_ARG(QVariant, 2), Q_ARG(QVariant, QVariant()));
        QTRY_VERIFY(item("photoView"));
        QQuickItem *view = item("photoView");
        QCOMPARE(view->property("daily").toList().size(), 4);   // two of one day count once
        QVERIFY(view->property("playing").toBool());
        QTRY_VERIFY(item("photoSpeed")->width() > 0);
        click("photoSpeed", 5.0 / 6);
        QCOMPARE(view->property("speed").toInt(), 2);
        QTRY_VERIFY_WITH_TIMEOUT(!view->property("playing").toBool(), 6000);
        QCOMPARE(view->property("frame").toInt(), 3);
        QVERIFY(text("photoFilmDay").contains(dateText(now.addDays(-2))));
        shoot("photos-film");
        click("photoPlay");
        QVERIFY(view->property("playing").toBool() && view->property("frame").toInt() == 0);
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!view->property("playing").toBool());
        // Escape closes the photos, not the program
        QSignalSpy quit(&engine, &QQmlEngine::quit);
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(mode(), -1);
        QCOMPARE(quit.count(), 0);
        QCOMPARE(problems, QStringList());
    }
};

QTEST_MAIN(PhotoTests)
#include "photo_tests.moc"
