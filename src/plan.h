#pragma once

#include <QDate>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QObject>
#include <QStringList>
#include <QTime>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <optional>

#include "alerts.h"
#include "settingsfile.h"

class Climate;
class LightCalc;

// The grow planned ahead: how strong and how long the lamps run, and from
// which temperature, humidity or VPD the exhaust fan runs fast. Every curve is
// a list of points; a value holds from its point's day until the next one.
//
// The points belong to one of two sections, each counted from its own first
// day (0): growth from the day the grow began, flowering from the day of the
// change to 12 hours. That day is not known in advance: there is a window in
// which it is decided by the look of the plants (flipFrom, flipDays), and the
// button that decides it (flipNow) sets Climate::bloomStart. Until then the
// flowering is drawn where it would begin at the earliest, and all of its
// points move along with it.
//
// The plan itself reaches no controller; what sets one by it is Driver
// (drive.h), once the user has switched that on.
namespace GrowPlan {
enum Section { Growth = 0, Bloom = 1 };

struct Point {
    int day = 0;
    double value = 0;
    bool operator==(const Point &o) const { return day == o.day && value == o.value; }
    bool operator!=(const Point &o) const { return !(*this == o); }
};
using Points = QList<Point>;

struct Curve {
    Points growth, bloom;   // each begins with day 0
    Points &section(int s) { return s == Bloom ? bloom : growth; }
    const Points &section(int s) const { return s == Bloom ? bloom : growth; }
    bool operator==(const Curve &o) const { return growth == o.growth && bloom == o.bloom; }
    bool operator!=(const Curve &o) const { return !(*this == o); }
};

struct Range { double low, high, step; int decimals; };

// What the curves do not say, as whole numbers: when the lamps go on in each
// section (minutes after midnight), and how fast the exhaust fan runs beyond
// its limits and otherwise, with the lamps on and off. The defaults are a
// starting point.
struct Setting { const char *key; int value, low, high; };
constexpr Setting SettingList[] = {{"lampsOnGrowth", 16 * 60, 0, 1439}, {"lampsOnBloom", 20 * 60, 0, 1439},
                                   {"fanHighOn", 6, 0, 10}, {"fanLowOn", 1, 0, 10},
                                   {"fanHighOff", 5, 0, 10}, {"fanLowOff", 1, 0, 10}};

// "level", "hours", and for the lamps on and off: "temperatureOn",
// "temperatureOff", "humidityOn", "humidityOff", "vpdOn", "vpdOff".
const QStringList &keys();
Range range(const QString &key);

double valueAt(const Points &points, int day);

// The suggested curve. Where the numbers come from:
//  level       The lamp maker's bands (see light.h): seedlings up to 300, growth
//              300 to 600, flowering up to 1000 µmol/m²/s. One level a week in
//              growth (ASSUMPTION; slower than the 25 µmol/m²/s a day that
//              Fluence gives, fluence-led.com/?p=991, read 22.12.2026). In
//              flowering one level each time 50 µmol/m²/s a day allow it
//              (Fluence), ending 10 % below the 1000 (ASSUMPTION, as the upper
//              levels are not measured).
//  hours       18, then 12 (Rodriguez-Morrison et al. 2021, PMC8144505).
//  temperature The top of the ranges in Climate::temperatureAlarm, which
//              names the studies.
//  humidity    Cuttings: 80 %, as rooting rooms are kept (Sae-Tang et al.
//              2024: 79 and 84 %; Ohio State ANR-99: 95, then 80, then 60).
//              Growth: 70 % with the lamps on (Ahrens et al. 2024,
//              PMC10857075; Collado et al. 2024, PMC11190854, had 73).
//              Flowering: 50 % (Oregon State and Utah State extension, see
//              vpd.h).
//  vpd         The low end of the ideal band of the VPD page. No study found
//              tested which VPD is best; those bands (Pulse Grow) lie where
//              studies grew, see vpd.h.
// Late flowering 2 °C cooler is an ASSUMPTION: cool ends can raise the
// cannabinoids in some strains (Westmoreland 2024, thesis, Utah State,
// abstract without temperatures).
// How long a seedling is one (14 days) and when late flowering begins (day 43)
// are ASSUMPTIONS.
Curve suggestion(const QString &key, const LightCalc &light);
constexpr int SeedlingDays = 14, LateBloomDay = 42;
// ASSUMPTIONS for drawing, while nothing is entered.
constexpr int GrowthDays = 42, BloomDays = 70;
constexpr int MaxDay = 365;

// Work on the plants that belongs to the change to 12 hours. day counts from
// it: -7 is a week before, 20 the 21st day of flowering. This is what growers
// do, not what studies have shown:
//  stripBefore  Defoliating and lollipopping about a week before (growers'
//               forums, with 3 to 5 days to recover; growweedeasy.com/?p=8253
//               does it on the day itself).
//  stripBloom   Once more about three weeks after the change
//               (growweedeasy.com/?p=8253 and ?p=52692), then no more.
//  topdress     The fertiliser for flowering about a week before, as it breaks
//               down slowly (growers' forums; BuildASoil says before flowering,
//               without a number of days).
// The one study found on it (Danziger and Bernstein 2021, PMC8468686) took the
// lower third off on the day of the change and leaves three weeks before
// harvest; neither gave more yield. All read 22.12.2026.
struct Care { const char *key; int day, low, high; };
constexpr Care CareList[] = {{"stripBefore", -7, -30, 0}, {"topdress", -7, -30, 0}, {"stripBloom", 20, 0, 60}};
// Defoliating is drawn as a span of so many days before and after its day.
constexpr int CareSpan = 2;
// Reminded of so many days ahead, on the day, and until so many days late.
constexpr int CareAhead = 2, CareLate = 3;
}

class Plan : public QObject {
    Q_OBJECT
    // Counts up with every change, for bindings on the functions below.
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    // Days on the axis count from the first day of the grow (0).
    Q_PROPERTY(int days READ days NOTIFY changed)
    Q_PROPERTY(int bloomAt READ bloomAt NOTIFY changed)
    Q_PROPERTY(int todayAt READ todayAt NOTIFY changed)
    Q_PROPERTY(int windowAt READ windowAt NOTIFY changed)
    // Whether the first day of the grow is entered; else one is assumed.
    Q_PROPERTY(bool growKnown READ growKnown NOTIFY changed)
    // Whether flowering has begun, and whether that can be taken back: only
    // on the day itself.
    Q_PROPERTY(bool flipped READ flipped NOTIFY changed)
    Q_PROPERTY(bool canUnflip READ canUnflip NOTIFY changed)
    // The window for the change to 12 hours: its first day (yyyy-MM-dd), the
    // day after GrowthDays of growth when none is set, and its length in days.
    Q_PROPERTY(QString flipFrom READ flipFrom WRITE setFlipFrom NOTIFY changed)
    Q_PROPERTY(QString flipTo READ flipTo NOTIFY changed)
    Q_PROPERTY(bool flipFromSet READ flipFromSet NOTIFY changed)
    Q_PROPERTY(int flipDays READ flipDays WRITE setFlipDays NOTIFY changed)
    // What drives the exhaust fan with the lamps on and off: the VPD, or
    // temperature and humidity. The controller runs one of them at a time.
    Q_PROPERTY(bool vpdWhenOn READ vpdWhenOn WRITE setVpdWhenOn NOTIFY changed)
    Q_PROPERTY(bool vpdWhenOff READ vpdWhenOff WRITE setVpdWhenOff NOTIFY changed)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY changed)
    Q_PROPERTY(QString saveError READ saveError NOTIFY changed)

public:
    static constexpr int DefaultFlipDays = 10, MaxFlipDays = 60;

    // today: for tests; the current day when not given.
    Plan(Climate *climate, LightCalc *light, const QString &settingsPath = {}, QDate today = {}, QObject *parent = nullptr);
    ~Plan() override;

    int revision() const { return m_revision; }
    int days() const;
    int bloomAt() const { return int(std::max<qint64>(0, firstDay().daysTo(bloomDate()))); }
    int todayAt() const { return int(firstDay().daysTo(today())); }
    int windowAt() const { return int(firstDay().daysTo(windowStart())); }
    bool growKnown() const;
    bool flipped() const;
    bool canUnflip() const;
    QString flipFrom() const { return windowStart().toString(Qt::ISODate); }
    QString flipTo() const { return windowStart().addDays(m_flipDays - 1).toString(Qt::ISODate); }
    bool flipFromSet() const { return m_flipFrom.isValid(); }
    // Anything that is not a date goes back to the assumed one.
    void setFlipFrom(const QString &isoDate);
    int flipDays() const { return m_flipDays; }
    void setFlipDays(int days);
    bool vpdWhenOn() const { return m_vpdOn; }
    bool vpdWhenOff() const { return m_vpdOff; }
    void setVpdWhenOn(bool value) { setRule("vpdWhenOn", m_vpdOn, value); }
    void setVpdWhenOff(bool value) { setRule("vpdWhenOff", m_vpdOff, value); }
    bool canUndo() const;
    QString saveError() const { return m_saveError; }

    // The change to 12 hours is today: flowering begins and is the stage for
    // every page. Does nothing when it has begun already.
    Q_INVOKABLE void flipNow();
    // Takes that back on the same day, with the stage from before.
    Q_INVOKABLE void unflip();

    // The curves that count, by what drives the fan.
    Q_INVOKABLE QStringList shownKeys() const;
    // [{section, index, day (in the section), x (on the axis), value}] of the
    // points that lie in the drawn part of their section.
    Q_INVOKABLE QVariantList points(const QString &key) const;
    Q_INVOKABLE double valueAt(const QString &key, int x) const;
    // What holds today. While the window for the change is open, valueAt says
    // what flowering would begin with; until the button is pressed that does
    // not count.
    Q_INVOKABLE double valueToday(const QString &key) const;
    // One of GrowPlan::SettingList; -1 when there is none of that name. The
    // slow speed never lies above the fast one: the other one gives way.
    Q_INVOKABLE int setting(const QString &key) const { return m_settings.value(key, -1); }
    Q_INVOKABLE void setSetting(const QString &key, int value);
    // {low, high, step, decimals}
    Q_INVOKABLE QVariantMap range(const QString &key) const;
    // {bloom, day (from 1), week (from 1), date (yyyy-MM-dd)} of an axis day.
    Q_INVOKABLE QVariantMap dayInfo(int x) const;
    // The next changes after today that have a fixed day, at most `count`:
    // [{key, date, from, to}]. While flowering has not begun, those of growth.
    Q_INVOKABLE QVariantList nextChanges(int count) const;
    // Every change on the axis days from..to: [{x, key, from, to}], by day.
    // On the day of the change to 12 hours it is what differs from the last
    // day of growth.
    Q_INVOKABLE QVariantList changes(int from, int to) const;
    Q_INVOKABLE bool isSuggestion(const QString &key) const { return !m_curves.contains(key); }

    // Remembers a curve for undo(), before a drag begins.
    Q_INVOKABLE void remember(const QString &key);
    // Moves a point; it stays between its neighbours, and the first point of a
    // section stays on its day.
    Q_INVOKABLE void movePoint(const QString &key, int section, int index, int x, double value);
    // Puts a point on an axis day, or moves the one there. Returns {section, index}.
    Q_INVOKABLE QVariantMap addPoint(const QString &key, int x, double value);
    // The first point of a section cannot go.
    Q_INVOKABLE void removePoint(const QString &key, int section, int index);
    // Back to the suggestion.
    Q_INVOKABLE void reset(const QString &key);
    Q_INVOKABLE void undo();

    // [{key, day (from the change), x (on the axis), date, span, done (the day
    // it was done, or empty), before (belongs before the change)}]
    Q_INVOKABLE QVariantList care() const;
    // To another day of the axis; remember() takes a care key too.
    Q_INVOKABLE void moveCare(const QString &key, int x);
    Q_INVOKABLE void setCareDone(const QString &key, bool done);
    // What to remind of today, from nine o'clock on.
    QList<Alerts::Reminder> reminders(QTime now) const;

    GrowPlan::Curve curve(const QString &key) const;
    Q_INVOKABLE bool save() { return write(200); }

signals:
    void changed();

private:
    // Before a change: the curve, or the day of a care key.
    struct Memory { QString key; std::optional<GrowPlan::Curve> curve; int day = 0; };
    bool differs(const Memory &memory) const;
    static const GrowPlan::Care *careOf(const QString &key);
    // The axis day the care key counts from.
    int careFrom(const GrowPlan::Care &care) const;
    void setCareDay(const QString &key, int day);

    QDate today() const { return m_today.isValid() ? m_today : QDate::currentDate(); }
    QDate firstDay() const;
    QDate windowStart() const;
    // The day flowering began, or would begin at the earliest.
    QDate bloomDate() const;
    std::optional<GrowPlan::Curve> stored(const QString &key) const;
    void setCurve(const QString &key, const std::optional<GrowPlan::Curve> &curve);
    void setRule(const char *key, bool &field, bool value);
    void touched(const QString &key);
    void bump();
    void apply(const QJsonObject &object);
    bool write(int waitMs);

    Climate *m_climate;
    LightCalc *m_light;
    QDate m_today;
    QDate m_seenDay;
    QDate m_flipFrom;
    int m_flipDays = DefaultFlipDays;
    bool m_vpdOn = false, m_vpdOff = true;
    int m_stageBefore = -1;
    // Only curves that were changed by hand; the others are suggestions.
    QMap<QString, GrowPlan::Curve> m_curves;
    QMap<QString, int> m_settings;
    QMap<QString, int> m_careDay;
    QMap<QString, QDate> m_careDone;
    QList<Memory> m_memory;
    int m_revision = 0;
    QString m_saveError;
    QTimer m_dayWatch;
    SettingsFile m_file;
};
