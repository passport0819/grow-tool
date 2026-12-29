#pragma once

#include <QDateTime>
#include <QList>
#include <QLockFile>
#include <QMap>
#include <QObject>
#include <QSet>
#include <QPair>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <algorithm>
#include <functional>
#include <memory>

#include "days.h"
#include "vpd.h"

// The grow room's readings over time, kept on this computer only: one JSON
// line per sample in ~/.local/share/calmag/history.jsonl, one sample about
// every five minutes, kept for 30 days. What each calendar day was like stays
// for good, one line a day in days.jsonl (see days.h).
//
// Only one process writes: whoever holds history.lock. That is the
// background recorder when it runs (calmag --record), otherwise the open
// window. A window without the lock reads the file again now and then.
class History : public QObject {
    Q_OBJECT
    Q_PROPERTY(int count READ count NOTIFY changed)
    Q_PROPERTY(bool writer READ writer NOTIFY changed)
    // [channel numbers] of the soil sensors seen in the history.
    Q_PROPERTY(QVariantList soilChannels READ soilChannels NOTIFY changed)
    // [port numbers] whose fan speed is in the history.
    Q_PROPERTY(QVariantList fanPorts READ fanPorts NOTIFY changed)
    // Whether the gateway's own (room) readings are in the history.
    Q_PROPERTY(bool hasRoom READ hasRoom NOTIFY changed)
    // Whether there is a separate recorder to switch on (not on Android,
    // where the app itself records).
    Q_PROPERTY(bool canRecordInBackground READ canRecordInBackground CONSTANT)
    Q_PROPERTY(bool backgroundRecording READ backgroundRecording NOTIFY backgroundRecordingChanged)
    // How many days the grow's day lines cover, today not counted.
    Q_PROPERTY(int dayCount READ dayCount NOTIFY changed)
    // Why readings are not being kept right now, or empty.
    Q_PROPERTY(QString error READ error NOTIFY changed)

public:
    struct Sample {
        qint64 time = 0;               // ms since the epoch
        double temperature = qQNaN();  // °C
        double humidity = qQNaN();     // %
        QMap<int, double> soil;        // channel → moisture %
        QMap<int, int> fans;           // controller port → speed 0..10
        double roomTemperature = qQNaN();  // °C, the Ecowitt gateway's own sensor
        double roomHumidity = qQNaN();     // %

        bool isEmpty() const;
        // Whether it has a value of the tent's air.
        bool hasAir() const;
    };

    static constexpr qint64 KeepMs = 30LL * 24 * 3600 * 1000;
    static constexpr qint64 DayMs = 24LL * 3600 * 1000;
    static constexpr qint64 SpacingMs = 5LL * 60 * 1000;
    // Readings asked for every SpacingMs come in a little early now and then;
    // without this slack every such one was left out.
    static constexpr qint64 SlackMs = 10LL * 1000;
    // No clock that is right shows a time before this version was written
    // (2026-12-01 UTC).
    static constexpr qint64 EarliestMs = 1796083200000LL;
    // Readings further apart than this have a hole between them.
    static constexpr qint64 GapMs = 3600LL * 1000;

    // What a day's line is worked out with: the leaf offsets for its VPD, and
    // the stage (Vpd::Stage) its readings are held against, -1 for none.
    struct DayContext {
        Vpd::LeafOffsets leafOffsets;
        int stage = -1;
    };

    // dir: where history.jsonl lives; empty means ~/.local/share/calmag.
    explicit History(const QString &dir = {}, QObject *parent = nullptr);
    History(const QString &dir, const DayContext &context, QObject *parent = nullptr);
    // For the days to come; lines already written stay.
    void setDayContext(const DayContext &context);

    int count() const { return int(m_samples.size()); }
    bool writer() const { return m_lock && m_lock->isLocked(); }
    QVariantList soilChannels() const;
    QVariantList fanPorts() const;
    bool hasRoom() const;
    const QList<Sample> &samples() const { return m_samples; }
    QString path() const { return m_path; }
    QString error() const { return m_saveError.isEmpty() ? m_serviceError : m_saveError; }

    // Adds a sample unless the last one is less than SpacingMs (but for
    // SlackMs) old. Returns whether it was stored. now is for tests.
    // Samples from the future (the clock was ahead for a while) would block
    // the recording until then: they are moved to history-clock.jsonl.
    bool record(double temperature, double humidity, const QMap<int, double> &soil, qint64 now = 0);
    // The same with every reading; sample.time is ignored.
    bool record(const Sample &sample, qint64 now = 0);

    // Points [[time ms, value], ...] of the last `hours` hours. metric:
    // "temperature", "humidity", "vpd" (leaf VPD with the leaf
    // offset for the lamps at that time, see lit) or
    // "soil:<channel>", "fan:<port>", "roomTemperature" or "roomHumidity".
    // Thinned out to about 400 points (one more for every hole in the
    // recording). The first point after a hole of more than GapMs is
    // [time, value, true], so a chart can break its line there.
    Q_INVOKABLE QVariantList series(const QString &metric, double hours, const Vpd::LeafOffsets &leafOffsets = {}, qint64 now = 0) const;
    // {min, max, mean, count} over every stored reading of the last `hours`
    // hours (not the thinned-out points); count 0 when there are none.
    Q_INVOKABLE QVariantMap stats(const QString &metric, double hours, const Vpd::LeafOffsets &leafOffsets = {}, qint64 now = 0) const;
    // The same for any value worked out from a sample (NaN: no value).
    using ValueOf = std::function<double(const Sample &)>;
    QVariantList series(const ValueOf &valueOf, double hours, qint64 now = 0) const;
    QVariantMap stats(const ValueOf &valueOf, double hours, qint64 now = 0) const;
    // The value of one metric in a sample, NaN when it has none.
    static double value(const Sample &sample, const QString &metric, const Vpd::LeafOffsets &leafOffsets);

    // 1 when a lamp was on, 0 when all were off, -1 when no lamp port was read.
    static int lit(const Sample &sample);
    // The level of the brighter lamp, NaN when no lamp port was read.
    static double lampLevel(const Sample &sample);
    // What the samples say of [from, to). stage -1 leaves the judging out.
    static Days::Day summarize(const QList<Sample> &samples, qint64 from, qint64 to, const Vpd::LeafOffsets &leafOffsets, int stage);

    // The day lines, oldest first by date.
    const QMap<QDate, Days::Day> &days() const { return m_days; }
    int dayCount() const { return int(m_days.size()); }
    // What the kept day lines hold values of ("temperature", "soil:1", …),
    // also of what has left the readings since, and when the first of them
    // begins (ms, 0 without any). Without today, as daySeries.
    // from: as for daySeries.
    Q_INVOKABLE QStringList dayKeys(double from = 0) const;
    Q_INVOKABLE double firstDay() const;
    // The day lines since `from` (ms, 0 for all) and today so far.
    QList<Days::Day> daysSince(qint64 from, qint64 now = 0) const;
    // One metric day by day: [[noon ms, mean, after a missing day, low, high], ...]
    // and {min, max, mean, count} over the same days. Without today: half a
    // day's mean says nothing next to whole ones.
    Q_INVOKABLE QVariantList daySeries(const QString &metric, double from = 0, double now = 0) const;
    Q_INVOKABLE QVariantMap dayStats(const QString &metric, double from = 0, double now = 0) const;
    // What was measured on the calendar days from..to (yyyy-MM-dd), today so
    // far included, by date: {all, on, off (lamps): {temperature, humidity,
    // vpd: [low, mean, high]}, lit: hours the lamps ran, level: the one they
    // ran at the longest, hours: covered by readings, whole: at least MinDayHours of them}. What was not read is
    // left out, and so are days without readings.
    Q_INVOKABLE QVariantMap calendar(const QString &from, const QString &to, double now = 0) const;
    // The readings of the calendar days from..to (yyyy-MM-dd):
    // [[days since the start of `from`, value, after a hole], ...], where a
    // clock change stretches or squeezes no other day. metric as in series(),
    // with the leaf offset of the day lines, or "light": the lamps' level, of
    // which only the readings around a change are given, to be drawn as steps.
    // The others are thinned out like in series().
    Q_INVOKABLE QVariantList readings(const QString &metric, const QString &from, const QString &to) const;
    // What was measured at a time: {temperature, humidity, vpd, light (level),
    // mean}. From the reading next to it, at most half an hour away; where the
    // readings are gone, the means of that day (mean: true). What was not read
    // is left out.
    Q_INVOKABLE QVariantMap at(double time, double now = 0) const;
    // Where a time lies in days counted from the start of `first`. Days of 23
    // or 25 hours are as wide as the others and run forward only.
    static double dayPlace(qint64 time, const QDate &first);
    // The same for a time of day (minutes since 0:00) on a date, 0 to 1, and
    // the way back.
    Q_INVOKABLE static double placeOfClock(const QString &date, double minutes);
    Q_INVOKABLE static int clockAt(const QString &date, double place);
    // The way of the tent's air over the last `hours` hours, averaged over
    // quarters of an hour: [[°C, %, lamps (see lit), after a hole], ...].
    Q_INVOKABLE QVariantList trail(double hours, double now = 0) const;
    // Days since `start` whose readings are no longer kept and that have no
    // line, or one with less than MinDayHours of air readings; without those
    // the cloud has already answered for.
    QList<QDate> missingDays(const QDate &start, qint64 now = 0) const;
    // The cloud has answered for the day, whatever it knew. Kept in
    // days-asked.json, so a restart does not ask for all of them again.
    void setDayAsked(const QDate &date);
    void forgetAskedDays();
    // A day's line from the cloud's readings, where that knows more than the
    // line there is. Only the writer imports. Returns whether it was taken.
    bool importDay(const QDate &date, QList<Sample> samples);
    static constexpr double MinDayHours = 20;

    // Whether calmag-recorder.service is running (not only enabled): only
    // then does the window leave the writing to it.
    bool backgroundRecording() const { return m_background; }
    bool canRecordInBackground() const;
    // Turns the user service calmag-recorder.service on or off, without
    // blocking the window; a failure shows in error.
    Q_INVOKABLE void setBackgroundRecording(bool on);

    Q_INVOKABLE void reload();

    // Time spans (from, to in ms) of the last 30 days without readings of the
    // tent's air (soil and room readings alone do not count): before the first
    // one, between two an hour or more apart (see setHoleToFill), and after the last one when it
    // is older than ten minutes. All of them when there are none.
    QList<QPair<qint64, qint64>> gaps(qint64 now = 0) const;
    // Holes from this long on count as gaps between two readings; an hour
    // unless set. Where nothing records in the background (the phone), short
    // ones come with every pause. Not below three times SpacingMs: import()
    // may leave nearly two of them free.
    void setHoleToFill(qint64 ms) { m_holeToFill = std::max(ms, 3 * SpacingMs); }
    // Adds readings from elsewhere (the AC Infinity cloud) where the history
    // has none, five minutes apart as recorded ones, and saves. A sample
    // without air values (only soil or room) takes them from the closest
    // reading. Only the writer imports. Returns how many were added or filled.
    int import(QList<Sample> samples, qint64 now = 0);

    // Set in the background recorder: it writes even though the service is on.
    void setRecorder(bool on) { m_recorder = on; }

signals:
    void changed();
    void backgroundRecordingChanged();

private:
    // One point for several neighbours, a hole ends a group; `after` marks
    // the first point behind one.
    struct Mean { double time, value; bool after; };
    static QList<Mean> thinned(const QList<QPair<qint64, double>> &points);
    void load();
    bool rewrite();
    // Drops samples older than KeepMs before now, once their days have their
    // lines; returns whether any went. Unless strict, only when a whole day
    // of them has come together, so the file is written anew once a day and
    // not with every reading.
    bool prune(qint64 now, bool strict = false);
    // Whether the readings of the last day show that the clock did not jump.
    bool steady(qint64 now) const;
    // Writes the lines of the days that are over; false when that failed.
    bool updateDays(qint64 now);
    bool writeDays();
    void loadDays();
    void writeAskedDays();
    // Moves samples from the future out of the history; false when that failed.
    bool setAsideFuture(qint64 now);
    // Whether the file ends with a whole line (or is empty or missing).
    bool endsClean() const;
    void setSaveError(bool failed);
    bool tryLock();
    void readServiceState();

    QString m_dir;
    QString m_path;
    std::unique_ptr<QLockFile> m_lock;
    QList<Sample> m_samples;
    QTimer m_reload;
    DayContext m_context;
    QMap<QDate, Days::Day> m_days;
    QSet<QDate> m_askedDays;
    bool m_askedPending = false;   // not written yet
    // The day up to which the lines are up to date, and whether they could
    // not be written.
    QDate m_daysDone;
    bool m_daysPending = false;
    bool m_background = false;
    qint64 m_holeToFill = GapMs;
    bool m_recorder = false;
    // The real data folder: the service state is asked for (not in tests).
    bool m_followService = false;
    QString m_saveError;
    // Samples were dropped in memory but the file still has them.
    bool m_rewritePending = false;
    QString m_serviceError;
};
