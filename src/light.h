#pragma once

#include <QDateTime>
#include <QFileSystemWatcher>
#include <QList>
#include <QObject>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <array>

#include "history.h"

// Daily light integral: the light a plant gets in a day, from the light
// intensity at the canopy (PPFD) and the hours the lamp is on.
// DLI [mol/m²/d] = PPFD [µmol/m²/s] × hours × 3600 / 1 000 000
// (Virginia Tech extension SPES-720).
//
// The lamps of the example setup: two SANlight EVO 3-60 on ports 1 and 2 of the
// AC Infinity controller, dimmed through its 0–10 V output in levels 0..10.
//  - Level → share of full power: an ASSUMPTION, level N = N × 10 %. AC Infinity
//    publishes no voltage per level (dimming adapter AC-ADL7, acinfinity.com,
//    read 2026-12-10); the user can replace each level with a measured share.
//  - Share of power → PPFD: the lamp maker's support (not published) for
//    2 × EVO 3-60 on 1.2 × 0.6 m, 45 cm above the canopy:
//    on average 1120 µmol/m²/s at 100 %, and
//    proportionally less when dimmed (80 % = 896).
namespace Light {
double dli(double ppfd, double hours);
// The PPFD that gives a DLI in that many hours; 0 for no hours.
double ppfdFor(double dli, double hours);

constexpr double FullPpfd = 1120;      // µmol/m²/s, both lamps at 100 %
constexpr int LampPorts[] = {1, 2};
constexpr int LampCount = 2;
// The controller's sunrise and sunset: 55 to 60 minutes each, seen with
// a reading every five; and a while until it is really off.
constexpr int RampMinutes = 75;
constexpr int RampAfterEnd = 10;
// Readings further apart than this are not bridged when summing up a day.
constexpr qint64 MaxGapMs = 15LL * 60 * 1000;

// Growth stages as saved in light.json. 0–2 are those of versions before
// 0.5.0; seedling came later and is saved as 3, but shown first.
enum Stage { Cuttings = 0, Vegetative = 1, Flowering = 2, Seedling = 3 };
constexpr int StageCount = 4;
// Stages in the order they are shown.
constexpr int StageOrder[StageCount] = {Seedling, Cuttings, Vegetative, Flowering};

// The target band of a stage that the warning uses: the lamp maker's support
// table (not published) for cannabis, the open top of flowering closed at
// 1000, above which the lamp maker writes that light can harm without extra CO₂.
double targetLow(int stage);
double targetHigh(int stage);

// The light summed over [from, to): readings no further apart than MaxGapMs
// are joined, each holding until the next one.
struct DayLight {
    double dli = 0;          // mol/m²
    double coveredHours = 0; // hours with readings of both lamps
    double litHours = 0;     // of those, hours with a lamp on
};
}

// The light page's state, saved to ~/.config/calmag/light.json.
class LightCalc : public QObject {
    Q_OBJECT
    // The level both lamps are planned at, 0..10.
    Q_PROPERTY(int level READ level WRITE setLevel NOTIFY changed)
    // PPFD at the planned level.
    Q_PROPERTY(double ppfd READ ppfd NOTIFY changed)
    Q_PROPERTY(double hours READ hours WRITE setHours NOTIFY changed)
    // Light::Stage, as saved (3 = seedling).
    Q_PROPERTY(int stage READ stage WRITE setStage NOTIFY changed)
    // Where the stage is in the shown order (seedling first).
    Q_PROPERTY(int stageIndex READ stageIndex WRITE setStageIndex NOTIFY changed)
    Q_PROPERTY(double dli READ dli NOTIFY changed)
    Q_PROPERTY(double fullPpfd READ fullPpfd CONSTANT)
    Q_PROPERTY(double targetLow READ targetLow NOTIFY changed)
    Q_PROPERTY(double targetHigh READ targetHigh NOTIFY changed)
    // Share of full power per level 0..10, in %: measured where given, else
    // the assumption N × 10 %.
    Q_PROPERTY(QVariantList levelPercents READ levelPercents NOTIFY changed)
    // Per level 0..10: whether the share is a measured value.
    Q_PROPERTY(QVariantList measuredLevels READ measuredLevels NOTIFY changed)
    // Why the last change could not be written; empty when it was.
    Q_PROPERTY(QString saveError READ saveError NOTIFY changed)

public:
    explicit LightCalc(const QString &settingsPath = {}, QObject *parent = nullptr);
    ~LightCalc() override;

    QString saveError() const { return m_saveError; }
    int level() const { return m_level; }
    double ppfd() const { return ppfdAtLevel(m_level); }
    double hours() const { return m_hours; }
    int stage() const { return m_stage; }
    int stageIndex() const;
    double dli() const { return Light::dli(ppfd(), m_hours); }
    double fullPpfd() const { return Light::FullPpfd; }
    double targetLow() const { return Light::targetLow(m_stage); }
    double targetHigh() const { return Light::targetHigh(m_stage); }
    QVariantList levelPercents() const;
    QVariantList measuredLevels() const;
    void setLevel(int value);
    void setHours(double value);
    void setStage(int value);
    void setStageIndex(int index);

    // Share of full power at a level, in %.
    Q_INVOKABLE double levelPercent(int level) const;
    // A measured share for a level 1..10 (0..100 %), or NaN to go back to the assumption.
    Q_INVOKABLE void setMeasuredPercent(int level, double percent);
    // PPFD with both lamps at this level.
    Q_INVOKABLE double ppfdAtLevel(int level) const;
    // PPFD with each lamp at its own level: the full value times the mean share.
    double ppfdAtLevels(const QList<int> &levels) const;
    // The lowest level, with fractions between levels, that gives this PPFD;
    // 10 when even full power falls short.
    Q_INVOKABLE double levelFor(double ppfd) const;

    // The lamps now, from AcInfinity::controllers (the tent's controller,
    // AcInfinityApi::tentController): {known, on, levels: [port 1, port 2], ppfd,
    // low, high, tooLow, tooHigh}. known is false when the controller or a
    // lamp port is missing or offline; on when a lamp runs at level 1 or more.
    // tooLow and tooHigh only while on, and tooLow not while the lamps dim up
    // or down (Light::RampMinutes) towards the level of their automation or
    // away from it, nor before the automations are read. A lamp set by hand
    // does not dim. at: for tests.
    Q_INVOKABLE QVariantMap live(const QVariantList &controllers, const QDateTime &at = {}) const;

    // The light the lamps gave between from and to (ms), from the levels of
    // ports 1 and 2 in the history.
    Light::DayLight daylight(const QList<History::Sample> &samples, qint64 from, qint64 to) const;
    // {dli, coveredHours, litHours, dayHours} for a calendar day in local
    // time: daysAgo 0 is today up to now, 1 yesterday. now is for tests.
    Q_INVOKABLE QVariantMap measuredDli(History *history, int daysAgo, double now = 0) const;

    // The light at the canopy over the last `hours` hours, from the levels of
    // ports 1 and 2 in the history: points [[time ms, µmol/m²/s], ...] and
    // {min, max, mean, count}, as History::series and History::stats give
    // them. Readings without both lamp ports are left out. now is for tests.
    Q_INVOKABLE QVariantList ppfdSeries(History *history, double hours, double now = 0) const;
    Q_INVOKABLE QVariantMap ppfdStats(History *history, double hours, double now = 0) const;

    // PPFD of a history sample; NaN without the level of both lamp ports.
    double ppfdOf(const History::Sample &sample) const;
    // The day's light in mol/m² from the hours at each level; NaN when the
    // levels of both lamps are not known for most of it (History::MinDayHours).
    double dliOf(const Days::Day &day) const;
    // The days since `from` (ms) that have it, today left out as it is not
    // over: like History::daySeries and History::dayStats. now is for tests.
    Q_INVOKABLE QVariantList dliSeries(History *history, double from = 0, double now = 0) const;
    Q_INVOKABLE QVariantMap dliStats(History *history, double from = 0, double now = 0) const;

    Q_INVOKABLE double dliAt(double ppfd, double hours) const { return Light::dli(ppfd, hours); }
    Q_INVOKABLE double ppfdFor(double dli) const { return Light::ppfdFor(dli, m_hours); }
    // Writes what was changed here; whatever else the file holds by now
    // (from a second window or an editor) is taken over, not overwritten.
    Q_INVOKABLE bool save(int waitMs = 200);
    // Writes at once what still waits to settle.
    void flush();
    // Takes over what the file holds now, except what was changed here and
    // is not saved yet. Runs by itself when the file changes.
    Q_INVOKABLE void reload();

signals:
    void changed();

private:
    // What was changed here since the file was last read or written: one bit
    // per level's measured share (0..10), then these.
    enum Dirty : quint32 { DirtyLevel = 1u << 11, DirtyHours = 1u << 12, DirtyStage = 1u << 13 };

    // Reads the file into every value not changed here; returns whether a
    // value changed. first: at the start, when an old file's PPFD still counts.
    bool read(bool first);
    void touched(quint32 dirty);
    void watch();

    int m_level = 6;
    double m_hours = 18;
    int m_stage = Light::Vegetative;
    // Measured share per level 0..10 in %, NaN where none was given.
    std::array<double, 11> m_measured;
    QString m_path;
    QString m_saveError;
    QTimer m_saveTimer;
    quint32 m_dirty = 0;
    // The file as last read or written, to tell someone else's change from our own.
    QByteArray m_seen;
    QFileSystemWatcher m_watcher;
    QTimer m_watchDebounce;
};
