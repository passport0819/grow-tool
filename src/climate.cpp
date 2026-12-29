#include "climate.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QLocale>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <utility>

#include "vpd.h"

Climate::Climate(const QString &settingsPath, QObject *parent)
    : QObject(parent),
      m_file(settingsPath.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/calmag/vpd.json"
                 : settingsPath) {
    connect(&m_file, &SettingsFile::saveDue, this, &Climate::save);
    connect(&m_file, &SettingsFile::changedOutside, this, &Climate::apply);
    apply(m_file.read());
}

Climate::~Climate() {
    // The last chance: wait longer for another window that is just saving.
    if (m_file.pending())
        write(3000);
}

void Climate::set(const char *key, double &field, double value) {
    if (!std::isfinite(value) || field == value)
        return;
    field = value;
    m_file.touch(key);
    emit inputChanged();
}

void Climate::setAirTemperature(double value) { set("airTemperature", m_air, std::clamp(value, MinAir, MaxAir)); }
void Climate::setHumidity(double value) { set("humidity", m_humidity, std::clamp(value, 0.0, 100.0)); }
void Climate::setLeafOffset(double value) { set("leafOffset", m_offset, std::clamp(value, -MaxOffset, MaxOffset)); }

void Climate::setLeafOffsetDark(double value) {
    std::optional<double> offset;
    if (std::isfinite(value))
        offset = std::clamp(value, -MaxOffset, MaxOffset);
    if (m_offsetDark == offset)
        return;
    m_offsetDark = offset;
    m_file.touch("leafOffsetDark");
    emit inputChanged();
}

void Climate::setLampsOn(bool on) {
    if (on == m_lampsOn)
        return;
    m_lampsOn = on;
    emit inputChanged();
}

void Climate::setStage(int value) {
    value = std::clamp(value, 0, 2);
    if (value == m_stage)
        return;
    m_stage = value;
    m_file.touch("stage");
    emit inputChanged();
}

double Climate::dewPoint() const { return Vpd::dewPoint(m_air, m_humidity); }
int Climate::moldRisk() const { return Vpd::moldRisk(m_stage, m_air, m_humidity); }

void Climate::setFollowController(bool value) {
    if (value == m_follow)
        return;
    m_follow = value;
    m_file.touch("followController");
    emit followControllerChanged();
}

double Climate::leafVpd() const { return Vpd::leafVpd(m_air, m_humidity, leafOffsetNow()); }
double Climate::airVpd() const { return Vpd::airVpd(m_air, m_humidity); }
int Climate::zone() const { return Vpd::zone(leafVpd(), m_stage); }

QVariantList Climate::bands() const {
    const Vpd::StageBands b = Vpd::bands(m_stage);
    return {b.ideal.low, b.ideal.high, b.good.low, b.good.high, b.acceptable.low, b.acceptable.high};
}

QVariantList Climate::idealHumidity() const {
    double low = 0, high = 0;
    if (!Vpd::humidityFor(Vpd::bands(m_stage).ideal, m_air, leafOffsetNow(), low, high))
        return {};
    return {low, high};
}

QVariantMap Climate::toIdeal() const {
    const Vpd::Band ideal = Vpd::bands(m_stage).ideal;
    const double vpd = leafVpd();
    if (vpd >= ideal.low && vpd <= ideal.high)
        return {{"off", 0.0}};
    const bool dry = vpd > ideal.high;
    QVariantMap way{{"off", vpd - (dry ? ideal.high : ideal.low)}};
    double low = 0, high = 0;
    if (Vpd::humidityFor(ideal, m_air, leafOffsetNow(), low, high)) {
        // Up to the driest ideal air or down to the most humid.
        const double change = dry ? std::ceil(low - m_humidity) : std::floor(high - m_humidity);
        way.insert("humidity", change);
        way.insert("mold", dry && Vpd::moldRisk(m_stage, m_air, m_humidity + change) > Vpd::MoldLow);
    }
    return way;
}

double Climate::leafVpdAt(double airTemperature, double humidity, int light) const {
    return Vpd::leafVpd(airTemperature, humidity, leafOffsets().at(light));
}

int Climate::zoneAt(double airTemperature, double humidity, int light) const {
    return Vpd::zone(leafVpdAt(airTemperature, humidity, light), m_stage);
}

int Climate::vpdAlarm(double airTemperature, double humidity) const {
    if (!std::isfinite(airTemperature) || !std::isfinite(humidity))
        return -1;
    const int z = zoneAt(airTemperature, humidity);
    return z >= 2 ? 0 : z == 1 ? 1 : 2;
}

int Climate::humidityAlarm(double airTemperature, double humidity) const {
    if (!std::isfinite(airTemperature) || !std::isfinite(humidity))
        return -1;
    int level = Vpd::moldRisk(m_stage, airTemperature, humidity);
    double low = 0, high = 0;
    if (Vpd::humidityFor(Vpd::bands(m_stage).ideal, airTemperature, leafOffsetNow(), low, high) && (humidity < low || humidity > high))
        level = std::max(level, 1);
    return level;
}

namespace {
struct TempRange { double dayLow, dayHigh, nightLow, nightHigh; };
TempRange tempRange(int stage) {
    switch (stage) {
    case Vpd::Clone: return {24, 28, 17, 25};
    case Vpd::Veg: return {22, 28, 17, 25};
    default: return {22, 26, 17, 22};
    }
}
constexpr double FarCold = 15, FarHot = 30;
}

QPair<double, double> Climate::temperatureRangeFor(int stage, int light) {
    const TempRange r = tempRange(stage);
    if (light == 1)
        return {r.dayLow, r.dayHigh};
    if (light == 0)
        return {r.nightLow, r.nightHigh};
    return {std::min(r.dayLow, r.nightLow), std::max(r.dayHigh, r.nightHigh)};
}

QVariantList Climate::temperatureRange(int light) const {
    const QPair<double, double> r = temperatureRangeFor(m_stage, light);
    return {r.first, r.second};
}

QVariantMap Climate::dayNight(History *history, double hours, double from, double now) const {
    if (!history)
        return {};
    Days::Group all, on, off;
    if (hours > 0) {
        const qint64 to = now > 0 ? qint64(now) : QDateTime::currentMSecsSinceEpoch();
        const Days::Day day = History::summarize(history->samples(), to - qint64(hours * 3.6e6), to + 1, leafOffsets(), m_stage);
        all = day.all;
        on = day.on;
        off = day.off;
    } else {
        for (const Days::Day &day : history->daysSince(qint64(from), qint64(now))) {
            all.add(day.all);
            on.add(day.on);
            off.add(day.off);
        }
    }
    const auto map = [](const Days::Group &group) {
        QVariantMap out;
        for (const char *key : {"temperature", "humidity", "vpd"}) {
            const Days::Span span = group.spans.value(QLatin1String(key));
            if (span.count > 0)
                out.insert(QLatin1String(key), QVariantMap{{"min", span.low}, {"mean", span.mean}, {"max", span.high}});
        }
        if (group.vpdJudged > 0)
            out.insert("vpdIn", double(group.vpdGood) / group.vpdJudged);
        if (group.temperatureJudged > 0)
            out.insert("temperatureIn", double(group.temperatureGood) / group.temperatureJudged);
        return out;
    };
    return {{"all", map(all)}, {"on", map(on)}, {"off", map(off)}};
}

QString Climate::dateFrom(const QString &typed, bool ahead) {
    const QString text = typed.trimmed();
    QDate date = QDate::fromString(text, Qt::ISODate);
    for (const QString &format : {QStringLiteral("d.M.yyyy"), QLocale().dateFormat(QLocale::ShortFormat)})
        if (!date.isValid())
            date = QDate::fromString(text, format);
    // A short form with a two-digit year reads as 19xx.
    if (date.isValid() && date.year() < 2000)
        date = date.addYears(100);
    return date.isValid() && (ahead || date <= QDate::currentDate()) ? date.toString(Qt::ISODate) : QString();
}

void Climate::setGrowStart(const QString &isoDate) {
    const QDate date = QDate::fromString(dateFrom(isoDate), Qt::ISODate);
    if (date == m_growStart)
        return;
    m_growStart = date;
    m_file.touch("growStart");
    emit growStartChanged();
}

int Climate::dayOf(const QDate &first, double now) {
    if (!first.isValid())
        return 0;
    const QDate today = now > 0 ? QDateTime::fromMSecsSinceEpoch(qint64(now)).date() : QDate::currentDate();
    return std::max(0, int(first.daysTo(today)) + 1);
}

int Climate::growDay(double now) const { return dayOf(m_growStart, now); }

void Climate::setBloomStart(const QString &isoDate) {
    const QDate date = QDate::fromString(dateFrom(isoDate), Qt::ISODate);
    if (date == m_bloomStart)
        return;
    m_bloomStart = date;
    m_file.touch("bloomStart");
    emit bloomChanged();
}

QVariantList Climate::strains() const {
    QVariantList out;
    for (const Strain &strain : m_strains) {
        const auto day = [&](int days) {
            return m_bloomStart.isValid() && strain.last() > 0 ? m_bloomStart.addDays(days).toString(Qt::ISODate) : QString();
        };
        out << QVariantMap{{"name", strain.name}, {"minDays", strain.min}, {"maxDays", strain.max},
                           {"from", day(strain.first())}, {"to", day(strain.last())}, {"late", day(strain.last() + LateDays)}};
    }
    return out;
}

void Climate::setStrains(const QList<Strain> &strains) {
    if (strains == m_strains)
        return;
    m_strains = strains;
    m_file.touch("strains");
    emit bloomChanged();
}

void Climate::addStrain(const QString &name, int minDays, int maxDays) {
    if (m_strains.size() >= MaxStrains)
        return;
    QList<Strain> list = m_strains;
    list << Strain{name.trimmed(), std::clamp(minDays, 0, MaxBloomDays), std::clamp(maxDays, 0, MaxBloomDays)};
    setStrains(list);
}

void Climate::renameStrain(int index, const QString &name) {
    if (index < 0 || index >= m_strains.size())
        return;
    QList<Strain> list = m_strains;
    list[index].name = name.trimmed();
    setStrains(list);
}

void Climate::setStrainDays(int index, int minDays, int maxDays) {
    if (index < 0 || index >= m_strains.size())
        return;
    QList<Strain> list = m_strains;
    list[index].min = std::clamp(minDays, 0, MaxBloomDays);
    list[index].max = std::clamp(maxDays, 0, MaxBloomDays);
    setStrains(list);
}

void Climate::removeStrain(int index) {
    if (index < 0 || index >= m_strains.size())
        return;
    QList<Strain> list = m_strains;
    list.removeAt(index);
    setStrains(list);
}

int Climate::longestBloom() const {
    int longest = 0;
    for (const Strain &strain : m_strains)
        longest = std::max(longest, strain.last());
    return longest > 0 ? longest + LateDays : 0;
}

void Climate::setBloomInWeeks(bool value) {
    if (value == m_bloomInWeeks)
        return;
    m_bloomInWeeks = value;
    m_file.touch("bloomInWeeks");
    emit bloomChanged();
}

QString Climate::shortDaysSince(History *history, double now) {
    if (!history)
        return {};
    const QDate today = now > 0 ? QDateTime::fromMSecsSinceEpoch(qint64(now)).date() : QDate::currentDate();
    QList<Days::Day> days = history->daysSince(0, qint64(now));
    if (!days.isEmpty() && days.last().date >= today)
        days.removeLast();
    return Days::shortDaysSince(days).toString(Qt::ISODate);
}

int Climate::temperatureAlarm(double airTemperature, int light) const {
    if (!std::isfinite(airTemperature))
        return -1;
    if (airTemperature < FarCold || airTemperature > FarHot)
        return 2;
    const QVariantList range = temperatureRange(light);
    return airTemperature < range[0].toDouble() || airTemperature > range[1].toDouble() ? 1 : 0;
}

void Climate::apply(const QJsonObject &object) {
    const double air = m_air, humidity = m_humidity;
    const Vpd::LeafOffsets offsets = leafOffsets();
    const bool darkSet = leafOffsetDarkSet();
    const int stageBefore = m_stage;
    const bool follow = m_follow;
    const auto read = [&](const char *key, double &field, double low, double high) {
        const QJsonValue value = object.value(QLatin1String(key));
        if (!m_file.changedHere(key) && value.isDouble() && std::isfinite(value.toDouble()))
            field = std::clamp(value.toDouble(), low, high);
    };
    read("airTemperature", m_air, MinAir, MaxAir);
    read("humidity", m_humidity, 0, 100);
    read("leafOffset", m_offset, -MaxOffset, MaxOffset);
    if (!m_file.changedHere("leafOffsetDark")) {
        m_offsetDark.reset();
        if (const QJsonValue dark = object.value("leafOffsetDark"); dark.isDouble())
            m_offsetDark = std::clamp(dark.toDouble(), -MaxOffset, MaxOffset);
    }
    if (!m_file.changedHere("stage") && object.value("stage").isDouble())
        m_stage = std::clamp(object.value("stage").toInt(), 0, 2);
    if (!m_file.changedHere("followController"))
        m_follow = object.value("followController").toBool(m_follow);
    const QDate growBefore = m_growStart;
    if (!m_file.changedHere("growStart"))
        m_growStart = QDate::fromString(object.value("growStart").toString(), Qt::ISODate);
    if (growBefore != m_growStart)
        emit growStartChanged();
    const auto bloom = [this] { return std::make_pair(m_bloomStart, m_bloomInWeeks); };
    const auto bloomBefore = bloom();
    const QList<Strain> strainsBefore = m_strains;
    if (!m_file.changedHere("bloomStart"))
        m_bloomStart = QDate::fromString(object.value("bloomStart").toString(), Qt::ISODate);
    if (!m_file.changedHere("strains")) {
        const auto days = [](const QJsonObject &o, const char *key) {
            return std::clamp(o.value(QLatin1String(key)).toInt(), 0, MaxBloomDays);
        };
        m_strains.clear();
        for (const QJsonValue &entry : object.value("strains").toArray()) {
            const QJsonObject o = entry.toObject();
            if (m_strains.size() < MaxStrains)
                m_strains << Strain{o.value("name").toString().trimmed(), days(o, "minDays"), days(o, "maxDays")};
        }
        // Up to 0.9.1 there was one length, without a name.
        const Strain old{{}, days(object, "bloomMinDays"), days(object, "bloomMaxDays")};
        if (!object.contains("strains") && old.last() > 0)
            m_strains << old;
    }
    if (!m_file.changedHere("bloomInWeeks"))
        m_bloomInWeeks = object.value("bloomInWeeks").toBool(true);
    if (bloomBefore != bloom() || !(strainsBefore == m_strains))
        emit bloomChanged();
    if (air != m_air || humidity != m_humidity || offsets != leafOffsets() || darkSet != leafOffsetDarkSet() || stageBefore != m_stage)
        emit inputChanged();
    if (follow != m_follow)
        emit followControllerChanged();
}

bool Climate::save() { return write(200); }

void Climate::flush() {
    if (m_file.pending())
        save();
}

bool Climate::write(int waitMs) {
    const bool ok = m_file.save([this] {
        QJsonArray strains;
        for (const Strain &strain : std::as_const(m_strains))
            strains.append(QJsonObject{{"name", strain.name}, {"minDays", strain.min}, {"maxDays", strain.max}});
        return QJsonObject{{"airTemperature", m_air}, {"humidity", m_humidity},
                           {"leafOffset", m_offset}, {"stage", m_stage},
                           // null: as with the lamps on.
                           {"leafOffsetDark", m_offsetDark ? QJsonValue(*m_offsetDark) : QJsonValue()},
                           {"followController", m_follow}, {"growStart", growStart()},
                           {"bloomStart", bloomStart()}, {"strains", strains},
                           {"bloomInWeeks", m_bloomInWeeks}};
    }, waitMs);
    if (m_file.error() != m_saveError) {
        m_saveError = m_file.error();
        emit saveErrorChanged();
    }
    return ok;
}
