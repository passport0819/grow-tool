#pragma once

#include <QObject>
#include <QVariantList>
#include <algorithm>
#include <optional>

#include "history.h"
#include "settingsfile.h"
#include "vpd.h"

// The VPD page's state for QML. Inputs are saved to their own small JSON file
// (~/.config/calmag/vpd.json), so the mixer's settings stay as they were.
class Climate : public QObject {
    Q_OBJECT
    Q_PROPERTY(double airTemperature READ airTemperature WRITE setAirTemperature NOTIFY inputChanged)
    Q_PROPERTY(double humidity READ humidity WRITE setHumidity NOTIFY inputChanged)
    // The leaf's difference to the air with the lamps on, and with them off:
    // the same until one is entered for that (leafOffsetDarkSet).
    Q_PROPERTY(double leafOffset READ leafOffset WRITE setLeafOffset NOTIFY inputChanged)
    Q_PROPERTY(double leafOffsetDark READ leafOffsetDark WRITE setLeafOffsetDark NOTIFY inputChanged)
    Q_PROPERTY(bool leafOffsetDarkSet READ leafOffsetDarkSet NOTIFY inputChanged)
    // Both, for the history's functions.
    Q_PROPERTY(Vpd::LeafOffsets leafOffsets READ leafOffsets NOTIFY inputChanged)
    // Which of them counts for the values below and the chart. Follows the
    // lamps with the controller; not saved.
    Q_PROPERTY(bool lampsOn READ lampsOn WRITE setLampsOn NOTIFY inputChanged)
    Q_PROPERTY(double leafOffsetNow READ leafOffsetNow NOTIFY inputChanged)
    Q_PROPERTY(int stage READ stage WRITE setStage NOTIFY inputChanged)

    Q_PROPERTY(double leafVpd READ leafVpd NOTIFY inputChanged)
    Q_PROPERTY(double airVpd READ airVpd NOTIFY inputChanged)
    Q_PROPERTY(int zone READ zone NOTIFY inputChanged)
    // [idealLow, idealHigh, goodLow, goodHigh, acceptableLow, acceptableHigh] in kPa.
    Q_PROPERTY(QVariantList bands READ bands NOTIFY inputChanged)
    // Humidity range for the ideal band at the current temperature: [low, high],
    // or empty when no humidity reaches it.
    Q_PROPERTY(QVariantList idealHumidity READ idealHumidity NOTIFY inputChanged)
    // From the leaf VPD to the ideal band: {off: kPa above (+) or below (-) it,
    // 0 inside; humidity: by how many whole % the humidity would have to
    // change, left out when none reaches the band; mold: more
    // humidity would lead to where grey mould threatens}.
    Q_PROPERTY(QVariantMap toIdeal READ toIdeal NOTIFY inputChanged)
    // The day the grow began, as yyyy-MM-dd, or empty.
    Q_PROPERTY(QString growStart READ growStart WRITE setGrowStart NOTIFY growStartChanged)
    Q_PROPERTY(double growStartMs READ growStartMs NOTIFY growStartChanged)
    // The day the flowering began, as yyyy-MM-dd, or empty. Whether the
    // lengths below are shown in weeks is only a matter of typing them.
    Q_PROPERTY(QString bloomStart READ bloomStart WRITE setBloomStart NOTIFY bloomChanged)
    Q_PROPERTY(bool bloomInWeeks READ bloomInWeeks WRITE setBloomInWeeks NOTIFY bloomChanged)
    // The strains in the tent, each with how long it flowers at least and at
    // most by its breeder, in days (0: not known):
    // [{name, minDays, maxDays, from, to, late}]. from and to are the harvest
    // window that follows from it, late is LateDays after its end; all three
    // as yyyy-MM-dd, empty without a start or a length.
    Q_PROPERTY(QVariantList strains READ strains NOTIFY bloomChanged)
    Q_PROPERTY(int lateDays READ lateDays CONSTANT)
    Q_PROPERTY(QString saveError READ saveError NOTIFY saveErrorChanged)
    // Dew point of the air in °C (NaN at 0 % humidity) and the grey mould risk
    // (Vpd::MoldRisk: 0 low, 1 elevated, 2 high).
    Q_PROPERTY(double dewPoint READ dewPoint NOTIFY inputChanged)
    Q_PROPERTY(int moldRisk READ moldRisk NOTIFY inputChanged)
    // Takes air temperature and humidity from the AC Infinity controller.
    Q_PROPERTY(bool followController READ followController WRITE setFollowController NOTIFY followControllerChanged)

public:
    // Wider than the slider (10-45 °C), so typed or saved values far outside
    // still give finite numbers instead of an overflow.
    static constexpr double MinAir = -20, MaxAir = 60, MaxOffset = 10;
    static constexpr int MaxBloomDays = 365, MaxStrains = 20;
    // Breeders often give too short a time, so the harvest may well come this
    // much later (an assumption; no study found that measured it).
    static constexpr int LateDays = 10;

    explicit Climate(const QString &settingsPath = {}, QObject *parent = nullptr);
    ~Climate() override;

    double airTemperature() const { return m_air; }
    double humidity() const { return m_humidity; }
    double leafOffset() const { return m_offset; }
    double leafOffsetDark() const { return m_offsetDark.value_or(m_offset); }
    bool leafOffsetDarkSet() const { return m_offsetDark.has_value(); }
    Vpd::LeafOffsets leafOffsets() const { return {m_offset, leafOffsetDark()}; }
    bool lampsOn() const { return m_lampsOn; }
    double leafOffsetNow() const { return leafOffsets().at(m_lampsOn); }
    int stage() const { return m_stage; }
    void setAirTemperature(double value);
    void setHumidity(double value);
    void setLeafOffset(double value);
    // NaN goes back to the one for the lamps on.
    void setLeafOffsetDark(double value);
    void setLampsOn(bool on);
    void setStage(int value);

    double leafVpd() const;
    double airVpd() const;
    int zone() const;
    QVariantList bands() const;
    QVariantList idealHumidity() const;
    QVariantMap toIdeal() const;
    QString saveError() const { return m_saveError; }
    double dewPoint() const;
    int moldRisk() const;
    bool followController() const { return m_follow; }
    void setFollowController(bool value);

    QString growStart() const { return m_growStart.toString(Qt::ISODate); }
    QDate growStartDate() const { return m_growStart; }
    // The start of that day in ms, 0 when not known.
    double growStartMs() const { return m_growStart.isValid() ? double(Days::startOf(m_growStart)) : 0; }
    // Anything that is not a date up to today clears it.
    void setGrowStart(const QString &isoDate);
    // Reads a date as typed (1.3.2026, 2026-03-01 or the language's short
    // form); empty when it is none, or lies ahead and must not.
    Q_INVOKABLE static QString dateFrom(const QString &typed, bool ahead = false);
    // Which day of the grow it is, the first one being 1; 0 when not known.
    Q_INVOKABLE int growDay(double now = 0) const;

    QString bloomStart() const { return m_bloomStart.toString(Qt::ISODate); }
    void setBloomStart(const QString &isoDate);
    int lateDays() const { return LateDays; }
    QVariantList strains() const;
    Q_INVOKABLE void addStrain(const QString &name = {}, int minDays = 0, int maxDays = 0);
    Q_INVOKABLE void renameStrain(int index, const QString &name);
    // One length alone counts for both; the wrong way round is fine.
    Q_INVOKABLE void setStrainDays(int index, int minDays, int maxDays);
    Q_INVOKABLE void removeStrain(int index);
    // Days until the last strain is ripe, LateDays included; 0 when not known.
    int longestBloom() const;
    bool bloomInWeeks() const { return m_bloomInWeeks; }
    void setBloomInWeeks(bool value);
    // Which day of the flowering it is, the first one being 1; 0 when not known.
    Q_INVOKABLE int bloomDay(double now = 0) const { return dayOf(m_bloomStart, now); }
    // Since when the lamps have run short days (Days::shortDaysSince), as
    // yyyy-MM-dd; empty when that does not show.
    // Only from days that are over: the lamps' hours of today are not known
    // yet. now: for tests.
    Q_INVOKABLE static QString shortDaysSince(History *history, double now = 0);

    // With the lamps as on this page, or with light as in temperatureAlarm.
    Q_INVOKABLE double leafVpdAt(double airTemperature, double humidity) const { return leafVpdAt(airTemperature, humidity, m_lampsOn); }
    Q_INVOKABLE double leafVpdAt(double airTemperature, double humidity, int light) const;
    Q_INVOKABLE int zoneAt(double airTemperature, double humidity) const { return zoneAt(airTemperature, humidity, m_lampsOn); }
    Q_INVOKABLE int zoneAt(double airTemperature, double humidity, int light) const;
    Q_INVOKABLE bool save();
    // Writes at once what still waits to settle.
    void flush();

    // How far a live reading is from this stage's targets, for colouring it:
    // 0 fine, 1 off (orange), 2 far off (red), -1 no reading.
    // Leaf VPD: ideal or good band fine, acceptable band off, outside far off.
    Q_INVOKABLE int vpdAlarm(double airTemperature, double humidity) const;
    // Humidity: the grey mould risk (elevated off, high far off), and off
    // whenever it lies outside the humidity that gives the ideal VPD.
    Q_INVOKABLE int humidityAlarm(double airTemperature, double humidity) const;
    // Air temperature against the stage's range with the lights on (light 1),
    // off (0) or not known (-1: either range counts). No study found tested a
    // range per stage; these are the temperatures studies grew at (read
    // 22.12.2026):
    //  cuttings, on   24–28: 25.0 and 27.8 °C (Sae-Tang et al. 2024, Scientia
    //                 Hort. 325:112614), 23.9 °C (Ohio State, ANR-99)
    //  growth, on     22–28: 25 ± 3 °C (Chandra et al. 2011, PMC3550580)
    //  flowering, on  22–26: 21.6 to 26.5 °C (Westmoreland et al. 2021,
    //                 PMC7987162), 26 (Llewellyn et al. 2022, PMC9551646); 31
    //                 gave less cannabinoids than 25 (Holweg et al. 2025,
    //                 sciencedirect.com S0098847225000024, abstract only)
    //  flowering, off 17–22: 17.1 to 25.6, and 22 (the same two)
    //  before, off    17–25: ASSUMPTION, from that coolest night to the 25 °C
    //                 kept day and night (Ahrens et al. 2024, PMC10857075)
    // Far off below 15 °C (growweedeasy.com/temperature: growth
    // upset) or above 30 °C (Chandra et al. 2008, PMC3550641: "Temperature
    // above 30 °C had an adverse effect"). Early flower's range for flowering.
    Q_INVOKABLE int temperatureAlarm(double airTemperature, int light) const;
    // {low, high} of that range, for showing it.
    Q_INVOKABLE QVariantList temperatureRange(int light) const;
    static QPair<double, double> temperatureRangeFor(int stage, int light);

    // The air with the lamps on, off and altogether over the last `hours`
    // hours, or over the day lines since `from` (ms) when hours is 0:
    // {on, off, all}, each {temperature, humidity, vpd: {min, mean, max},
    // vpdIn, temperatureIn: share of the readings in the target, 0..1}.
    // Leaf VPD counts as in the target when it is good or ideal for the
    // stage, the temperature when it is in temperatureRange. Values without
    // readings are left out. now is for tests.
    Q_INVOKABLE QVariantMap dayNight(History *history, double hours, double from = 0, double now = 0) const;

signals:
    void inputChanged();
    void saveErrorChanged();
    void followControllerChanged();
    void growStartChanged();
    void bloomChanged();

private:
    void set(const char *key, double &field, double value);
    struct Strain {
        QString name;
        int min = 0, max = 0;
        int first() const { return min > 0 && max > 0 ? std::min(min, max) : std::max(min, max); }
        int last() const { return std::max(min, max); }
        bool operator==(const Strain &o) const { return name == o.name && min == o.min && max == o.max; }
    };
    void setStrains(const QList<Strain> &strains);
    static int dayOf(const QDate &first, double now);
    // Takes over the file's values, except those changed here and not saved yet.
    void apply(const QJsonObject &object);
    bool write(int waitMs);

    double m_air = 25.5;
    double m_humidity = 68;
    double m_offset = -0.5;
    std::optional<double> m_offsetDark;
    bool m_lampsOn = true;
    int m_stage = 1;
    bool m_follow = false;
    QDate m_growStart;
    QDate m_bloomStart;
    QList<Strain> m_strains;
    bool m_bloomInWeeks = true;
    QString m_saveError;
    SettingsFile m_file;
};
