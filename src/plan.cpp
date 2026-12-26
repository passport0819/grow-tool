#include "plan.h"

#include <QJsonArray>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

#include "climate.h"
#include "light.h"
#include "vpd.h"

namespace GrowPlan {

const QStringList &keys() {
    static const QStringList list{"level", "hours", "temperatureOn", "temperatureOff",
                                  "humidityOn", "humidityOff", "vpdOn", "vpdOff"};
    return list;
}

// The controller takes whole degrees and percent and tenths of a kPa.
Range range(const QString &key) {
    if (key == "level")
        return {1, 10, 1, 0};
    if (key == "hours")
        return {0, 24, 0.5, 1};
    if (key.startsWith("temperature"))
        return {15, 35, 1, 0};
    if (key.startsWith("humidity"))
        return {30, 90, 1, 0};
    return {0, 2.4, 0.1, 1};
}

double valueAt(const Points &points, int day) {
    double value = points.isEmpty() ? qQNaN() : points.first().value;
    for (const Point &p : points)
        if (p.day <= day)
            value = p.value;
    return value;
}

namespace {

double snapped(const Range &r, double value) {
    if (!std::isfinite(value))
        return r.low;
    value = r.low + std::round((std::clamp(value, r.low, r.high) - r.low) / r.step) * r.step;
    // 0.1 is no exact step: keep 1.2 from becoming 1.2000000000000002.
    return std::clamp(std::round(value * 100) / 100, r.low, r.high);
}

// The highest level up to a light intensity, at least 1. The table may hold
// measured levels in any order, so all of them are looked at.
int highestLevel(const LightCalc &light, double ppfd) {
    int best = 1;
    for (int level = 1; level <= 10; ++level)
        if (light.ppfdAtLevel(level) <= ppfd)
            best = level;
    return best;
}

Curve levels(const LightCalc &light) {
    constexpr double PerDay = 50;   // µmol/m²/s, flowering (Fluence)
    Curve out;
    int level = highestLevel(light, Light::targetHigh(Light::Seedling));
    out.growth << Point{0, double(level)};
    const int growthTop = highestLevel(light, Light::targetHigh(Light::Vegetative));
    // From the first level in the band on, or the next one if already there.
    while (level < growthTop && light.ppfdAtLevel(level + 1) < Light::targetLow(Light::Vegetative))
        ++level;
    for (int day = SeedlingDays; level < growthTop; day += 7)
        out.growth << Point{day, double(++level)};

    const int top = std::max(level, highestLevel(light, Light::targetHigh(Light::Flowering) * 0.9));
    level = std::min(level + 1, top);
    out.bloom << Point{0, double(level)};
    for (int day = 0; level < top; ++level) {
        const double more = light.ppfdAtLevel(level + 1) - light.ppfdAtLevel(level);
        day += std::max(1, int(std::ceil(more / PerDay)));
        out.bloom << Point{day, double(level + 1)};
    }
    return out;
}

Points pointsFrom(const QJsonValue &value, const Range &r) {
    QMap<int, double> days;   // sorted, one value a day
    for (const QJsonValue &entry : value.toArray()) {
        const QJsonArray pair = entry.toArray();
        if (pair.size() != 2 || !pair[0].isDouble() || !pair[1].isDouble())
            continue;
        const double day = pair[0].toDouble();
        if (day >= 0 && day <= MaxDay)
            days.insert(int(day), snapped(r, pair[1].toDouble()));
    }
    Points out;
    for (auto it = days.cbegin(); it != days.cend(); ++it)
        out << Point{it.key(), it.value()};
    // A section has to say what holds on its first day.
    if (!out.isEmpty())
        out.first().day = 0;
    return out;
}

QJsonArray toJson(const Points &points) {
    QJsonArray out;
    for (const Point &p : points)
        out.append(QJsonArray{p.day, p.value});
    return out;
}

}

Curve suggestion(const QString &key, const LightCalc &light) {
    if (key == "level")
        return levels(light);
    if (key == "hours")
        return {{{0, 18}}, {{0, 12}}};
    if (key.startsWith("temperature")) {
        const int lit = key.endsWith("On") ? 1 : 0;
        const auto top = [lit](int stage) { return Climate::temperatureRangeFor(stage, lit).second; };
        // Late flowering: 20–24 °C with the lamps on, 16–20 °C with them off.
        return {{{0, top(Vpd::Clone)}, {SeedlingDays, top(Vpd::Veg)}},
                {{0, top(Vpd::Flower)}, {LateBloomDay, lit ? 24.0 : 20.0}}};
    }
    if (key.startsWith("humidity"))
        return {{{0, 80}, {SeedlingDays, 70}}, {{0, 50}}};
    return {{{0, Vpd::bands(Vpd::Clone).ideal.low}, {SeedlingDays, Vpd::bands(Vpd::Veg).ideal.low}},
            {{0, Vpd::bands(Vpd::Flower).ideal.low}}};
}

}

using namespace GrowPlan;

Plan::Plan(Climate *climate, LightCalc *light, const QString &settingsPath, QDate today, QObject *parent)
    : QObject(parent), m_climate(climate), m_light(light), m_today(today),
      m_file(settingsPath.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/calmag/plan.json"
                 : settingsPath) {
    connect(&m_file, &SettingsFile::saveDue, this, &Plan::save);
    connect(&m_file, &SettingsFile::changedOutside, this, &Plan::apply);
    connect(climate, &Climate::growStartChanged, this, &Plan::bump);
    connect(climate, &Climate::bloomChanged, this, &Plan::bump);
    connect(light, &LightCalc::changed, this, &Plan::bump);   // the suggested levels follow the level table
    // A new day moves today's line, and the expected start with it.
    m_seenDay = this->today();
    m_dayWatch.setInterval(60 * 1000);
    connect(&m_dayWatch, &QTimer::timeout, this, [this] {
        if (m_seenDay != this->today()) {
            m_seenDay = this->today();
            bump();
        }
    });
    m_dayWatch.start();
    apply(m_file.read());
}

Plan::~Plan() {
    // The last chance: wait longer for another window that is just saving.
    if (m_file.pending())
        write(3000);
}

void Plan::bump() {
    ++m_revision;
    emit changed();
}

void Plan::touched(const QString &key) {
    m_file.touch(key);
    bump();
}

bool Plan::growKnown() const { return m_climate->growStartDate().isValid(); }
bool Plan::flipped() const { return !m_climate->bloomStart().isEmpty(); }
bool Plan::canUnflip() const { return flipped() && bloomDate() == today(); }

QDate Plan::firstDay() const {
    QDate first = m_climate->growStartDate();
    const QDate bloom = QDate::fromString(m_climate->bloomStart(), Qt::ISODate);
    if (!first.isValid()) {
        const QDate by = bloom.isValid() ? bloom : m_flipFrom.isValid() ? std::min(m_flipFrom, today().addDays(GrowthDays)) : today();
        first = std::min(by.addDays(-GrowthDays), today());
    }
    return bloom.isValid() ? std::min(first, bloom) : first;
}

QDate Plan::windowStart() const {
    if (m_flipFrom.isValid())
        return m_flipFrom;
    const QDate first = m_climate->growStartDate();
    return first.isValid() ? first.addDays(GrowthDays) : today();
}

QDate Plan::bloomDate() const {
    const QDate bloom = QDate::fromString(m_climate->bloomStart(), Qt::ISODate);
    return bloom.isValid() ? bloom : std::max(windowStart(), today());
}

int Plan::days() const {
    const int longest = m_climate->longestBloom();   // with the last day itself
    return std::max(bloomAt() + (longest > 0 ? longest + 1 : BloomDays), todayAt() + 1);
}

void Plan::setFlipFrom(const QString &isoDate) {
    const QDate date = QDate::fromString(isoDate, Qt::ISODate);
    // Leaving the field with the assumed day in it does not enter that day.
    if (date == m_flipFrom || date == windowStart())
        return;
    m_flipFrom = date;
    touched("flipFrom");
}

void Plan::setFlipDays(int days) {
    days = std::clamp(days, 1, MaxFlipDays);
    if (days == m_flipDays)
        return;
    m_flipDays = days;
    touched("flipDays");
}

void Plan::setRule(const char *key, bool &field, bool value) {
    if (value == field)
        return;
    field = value;
    touched(QLatin1String(key));
}

void Plan::flipNow() {
    if (flipped())
        return;
    m_stageBefore = m_climate->stage();
    m_climate->setBloomStart(today().toString(Qt::ISODate));
    m_climate->setStage(Vpd::Flower);
}

void Plan::unflip() {
    if (!canUnflip())
        return;
    m_climate->setBloomStart({});
    // After a restart the stage from before is not known any more.
    m_climate->setStage(m_stageBefore >= 0 ? m_stageBefore : int(Vpd::Veg));
    m_stageBefore = -1;
}

QStringList Plan::shownKeys() const {
    QStringList out{"level", "hours"};
    if (!m_vpdOn)
        out << "temperatureOn";
    if (!m_vpdOff)
        out << "temperatureOff";
    if (!m_vpdOn)
        out << "humidityOn";
    if (!m_vpdOff)
        out << "humidityOff";
    if (m_vpdOn)
        out << "vpdOn";
    if (m_vpdOff)
        out << "vpdOff";
    return out;
}

std::optional<Curve> Plan::stored(const QString &key) const {
    const auto it = m_curves.constFind(key);
    return it == m_curves.cend() ? std::nullopt : std::optional<Curve>(*it);
}

Curve Plan::curve(const QString &key) const { return stored(key).value_or(suggestion(key, *m_light)); }

void Plan::setCurve(const QString &key, const std::optional<Curve> &curve) {
    if (curve == stored(key))
        return;
    if (curve)
        m_curves.insert(key, *curve);
    else
        m_curves.remove(key);
    touched(key);
}

QVariantList Plan::points(const QString &key) const {
    if (!keys().contains(key))
        return {};
    const Curve c = curve(key);
    const int bloom = bloomAt(), end = days();
    QVariantList out;
    for (int section : {Growth, Bloom}) {
        const int start = section == Bloom ? bloom : 0, limit = section == Bloom ? end : bloom;
        const Points &points = c.section(section);
        for (int i = 0; i < points.size(); ++i)
            if (start + points[i].day < limit)
                out << QVariantMap{{"section", section}, {"index", i}, {"day", points[i].day},
                                   {"x", start + points[i].day}, {"value", points[i].value}};
    }
    return out;
}

double Plan::valueAt(const QString &key, int x) const {
    if (!keys().contains(key))
        return qQNaN();
    const int bloom = bloomAt();
    const Curve c = curve(key);
    return x >= bloom ? GrowPlan::valueAt(c.bloom, x - bloom) : GrowPlan::valueAt(c.growth, x);
}

double Plan::valueToday(const QString &key) const {
    if (!keys().contains(key))
        return qQNaN();
    const Curve c = curve(key);
    return flipped() ? GrowPlan::valueAt(c.bloom, todayAt() - bloomAt()) : GrowPlan::valueAt(c.growth, todayAt());
}

void Plan::setSetting(const QString &key, int value) {
    for (const Setting &s : SettingList) {
        if (key != QLatin1String(s.key))
            continue;
        value = std::clamp(value, s.low, s.high);
        if (value == m_settings.value(key))
            return;
        m_settings.insert(key, value);
        m_file.touch(key);
        for (const char *lamps : {"On", "Off"}) {
            const QString high = QLatin1String("fanHigh") + lamps, low = QLatin1String("fanLow") + lamps;
            if ((key == high || key == low) && m_settings.value(low) > m_settings.value(high)) {
                const QString other = key == high ? low : high;
                m_settings.insert(other, value);
                m_file.touch(other);
            }
        }
        bump();
        return;
    }
}

QVariantMap Plan::range(const QString &key) const {
    const Range r = GrowPlan::range(key);
    return {{"low", r.low}, {"high", r.high}, {"step", r.step}, {"decimals", r.decimals}};
}

QVariantMap Plan::dayInfo(int x) const {
    const int bloom = bloomAt();
    const int day = x >= bloom ? x - bloom : x;
    return {{"bloom", x >= bloom}, {"day", day + 1}, {"week", day / 7 + 1},
            {"date", firstDay().addDays(x).toString(Qt::ISODate)}};
}

QVariantList Plan::nextChanges(int count) const {
    struct Change { int x; QString key; double from, to; };
    QList<Change> all;
    const int section = flipped() ? Bloom : Growth;
    const int start = section == Bloom ? bloomAt() : 0, now = todayAt();
    for (const QString &key : shownKeys()) {
        const Points points = curve(key).section(section);
        for (int i = 1; i < points.size(); ++i)
            if (start + points[i].day > now && points[i].value != points[i - 1].value)
                all << Change{start + points[i].day, key, points[i - 1].value, points[i].value};
    }
    std::stable_sort(all.begin(), all.end(), [](const Change &a, const Change &b) { return a.x < b.x; });
    QVariantList out;
    for (const Change &c : all.mid(0, count))
        out << QVariantMap{{"key", c.key}, {"date", firstDay().addDays(c.x).toString(Qt::ISODate)},
                           {"from", c.from}, {"to", c.to}};
    return out;
}

QVariantList Plan::changes(int from, int to) const {
    const int bloom = bloomAt();
    QMap<int, QVariantList> found;   // sorted by day, in the order of the keys
    for (const QString &key : shownKeys()) {
        const Curve c = curve(key);
        const auto at = [&c, bloom](int x) {
            return x >= bloom ? GrowPlan::valueAt(c.bloom, x - bloom) : GrowPlan::valueAt(c.growth, x);
        };
        for (int x = std::max(from, 1); x <= std::min(to, days() - 1); ++x)
            if (const double before = at(x - 1), after = at(x); before != after)
                found[x] << QVariantMap{{"x", x}, {"key", key}, {"from", before}, {"to", after}};
    }
    QVariantList out;
    for (const QVariantList &day : std::as_const(found))
        out << day;
    return out;
}

void Plan::remember(const QString &key) {
    if (!keys().contains(key) && !careOf(key))
        return;
    m_memory << Memory{key, stored(key), m_careDay.value(key)};
    if (m_memory.size() > 50)
        m_memory.removeFirst();
}

bool Plan::differs(const Memory &m) const {
    return careOf(m.key) ? m.day != m_careDay.value(m.key) : m.curve != stored(m.key);
}

const Care *Plan::careOf(const QString &key) {
    for (const Care &care : CareList)
        if (key == QLatin1String(care.key))
            return &care;
    return nullptr;
}

// What belongs before the change counts from the first day of the window: the
// change may come any day from then on. bloomAt would move with every day.
int Plan::careFrom(const Care &care) const { return care.high <= 0 && !flipped() ? windowAt() : bloomAt(); }

QVariantList Plan::care() const {
    QVariantList out;
    for (const Care &care : CareList) {
        const QString key = QLatin1String(care.key);
        const int day = m_careDay.value(key), x = careFrom(care) + day;
        // A tick from an earlier grow does not count for this one.
        const QDate done = m_careDone.value(key);
        out << QVariantMap{{"key", key}, {"day", day}, {"x", x}, {"date", firstDay().addDays(x).toString(Qt::ISODate)},
                           {"span", key == "topdress" ? 0 : CareSpan}, {"before", care.high <= 0},
                           {"done", done.isValid() && done >= firstDay() ? done.toString(Qt::ISODate) : QString()}};
    }
    return out;
}

void Plan::setCareDay(const QString &key, int day) {
    if (day == m_careDay.value(key))
        return;
    m_careDay.insert(key, day);
    touched("careDay");
}

void Plan::moveCare(const QString &key, int x) {
    if (const Care *care = careOf(key))
        setCareDay(key, std::clamp(x - careFrom(*care), care->low, care->high));
}

void Plan::setCareDone(const QString &key, bool done) {
    if (!careOf(key))
        return;
    if (done)
        m_careDone.insert(key, today());
    else
        m_careDone.remove(key);
    touched("careDone");
}

QList<Alerts::Reminder> Plan::reminders(QTime now) const {
    QList<Alerts::Reminder> out;
    if (now.hour() < 9)
        return out;
    for (const QVariant &entry : care()) {
        const QVariantMap c = entry.toMap();
        const int left = c.value("x").toInt() - todayAt();
        const bool before = c.value("before").toBool();
        // Before the change only what leads up to it, afterwards only the rest.
        if (before == flipped() || !c.value("done").toString().isEmpty() || left > CareAhead || left < -CareLate)
            continue;
        const QString key = c.value("key").toString();
        const QDate date = QDate::fromString(c.value("date").toString(), Qt::ISODate);
        const QString title = key == "topdress" ? tr("Top-dress the bloom fertiliser") : tr("Defoliate and lollipop");
        const QString why = before ? tr("The change to 12 hours is planned from %1 on.").arg(windowStart().toString("d.M."))
                                   : tr("Day %1 of flowering.").arg(c.value("day").toInt() + 1);
        const QString when = left > 0 ? tr("Planned for %1").arg(date.toString("d.M."))
                           : left == 0 ? tr("Planned for today.") : tr("Was planned for %1").arg(date.toString("d.M."));
        out << Alerts::Reminder{key + '/' + date.toString(Qt::ISODate) + (left > 0 ? "/ahead" : "/due"), title, when + ' ' + why};
    }
    return out;
}

// A drag that ended where it began left a memory that changes nothing.
bool Plan::canUndo() const {
    return std::any_of(m_memory.cbegin(), m_memory.cend(), [this](const Memory &m) { return differs(m); });
}

void Plan::undo() {
    while (!m_memory.isEmpty()) {
        const Memory last = m_memory.takeLast();
        if (!differs(last))
            continue;
        if (careOf(last.key))
            setCareDay(last.key, last.day);
        else
            setCurve(last.key, last.curve);
        return;
    }
}

void Plan::movePoint(const QString &key, int section, int index, int x, double value) {
    if (!keys().contains(key))
        return;
    Curve c = curve(key);
    Points &points = c.section(section);
    if (index < 0 || index >= points.size())
        return;
    if (index > 0) {
        const int start = section == Bloom ? bloomAt() : 0;
        int last = (section == Bloom ? days() : bloomAt()) - start - 1;
        if (index + 1 < points.size())
            last = std::min(last, points[index + 1].day - 1);
        const int first = points[index - 1].day + 1;
        if (last >= first)
            points[index].day = std::clamp(x - start, first, last);
    }
    points[index].value = snapped(GrowPlan::range(key), value);
    if (c != curve(key))
        setCurve(key, c);
}

QVariantMap Plan::addPoint(const QString &key, int x, double value) {
    if (!keys().contains(key))
        return {};
    x = std::clamp(x, 0, std::min(days() - 1, bloomAt() + MaxDay));
    const int section = x >= bloomAt() ? Bloom : Growth;
    const int day = section == Bloom ? x - bloomAt() : x;
    Curve c = curve(key);
    Points &points = c.section(section);
    int index = 0;
    while (index < points.size() && points[index].day < day)
        ++index;
    if (index == points.size() || points[index].day != day)
        points.insert(index, Point{day, 0});
    points[index].value = snapped(GrowPlan::range(key), value);
    if (c != curve(key)) {
        remember(key);
        setCurve(key, c);
    }
    return {{"section", section}, {"index", index}};
}

void Plan::removePoint(const QString &key, int section, int index) {
    if (!keys().contains(key))
        return;
    Curve c = curve(key);
    Points &points = c.section(section);
    if (index < 1 || index >= points.size())
        return;
    points.removeAt(index);
    remember(key);
    setCurve(key, c);
}

void Plan::reset(const QString &key) {
    if (!m_curves.contains(key))
        return;
    remember(key);
    setCurve(key, std::nullopt);
}

void Plan::apply(const QJsonObject &object) {
    if (!m_file.changedHere("flipFrom"))
        m_flipFrom = QDate::fromString(object.value("flipFrom").toString(), Qt::ISODate);
    if (!m_file.changedHere("flipDays"))
        m_flipDays = std::clamp(object.value("flipDays").toInt(DefaultFlipDays), 1, MaxFlipDays);
    if (!m_file.changedHere("vpdWhenOn"))
        m_vpdOn = object.value("vpdWhenOn").toBool(false);
    if (!m_file.changedHere("vpdWhenOff"))
        m_vpdOff = object.value("vpdWhenOff").toBool(true);
    for (const Setting &s : SettingList)
        if (const QString key = QLatin1String(s.key); !m_file.changedHere(key))
            m_settings.insert(key, std::clamp(object.value(key).toInt(s.value), s.low, s.high));
    const QJsonObject days = object.value("careDay").toObject(), done = object.value("careDone").toObject();
    if (!m_file.changedHere("careDay"))
        for (const Care &care : CareList)
            m_careDay.insert(QLatin1String(care.key),
                             std::clamp(days.value(QLatin1String(care.key)).toInt(care.day), care.low, care.high));
    if (!m_file.changedHere("careDone")) {
        m_careDone.clear();
        for (const Care &care : CareList)
            if (const QDate day = QDate::fromString(done.value(QLatin1String(care.key)).toString(), Qt::ISODate); day.isValid())
                m_careDone.insert(QLatin1String(care.key), day);
    }
    for (const QString &key : keys()) {
        if (m_file.changedHere(key))
            continue;
        const QJsonObject saved = object.value(key).toObject();
        const Range r = GrowPlan::range(key);
        const Curve c{pointsFrom(saved.value("growth"), r), pointsFrom(saved.value("bloom"), r)};
        // Half a curve cannot be used: the suggestion holds then.
        if (c.growth.isEmpty() || c.bloom.isEmpty())
            m_curves.remove(key);
        else
            m_curves.insert(key, c);
    }
    bump();
}

bool Plan::write(int waitMs) {
    const bool ok = m_file.save([this] {
        QJsonObject out{{"flipFrom", m_flipFrom.toString(Qt::ISODate)}, {"flipDays", m_flipDays},
                        {"vpdWhenOn", m_vpdOn}, {"vpdWhenOff", m_vpdOff}};
        for (auto it = m_settings.cbegin(); it != m_settings.cend(); ++it)
            out.insert(it.key(), it.value());
        QJsonObject days, done;
        for (auto it = m_careDay.cbegin(); it != m_careDay.cend(); ++it)
            days.insert(it.key(), it.value());
        for (auto it = m_careDone.cbegin(); it != m_careDone.cend(); ++it)
            done.insert(it.key(), it.value().toString(Qt::ISODate));
        out.insert("careDay", days);
        out.insert("careDone", done);
        for (const QString &key : keys()) {
            const auto it = m_curves.constFind(key);
            // null: a suggestion, also where the file still has a curve.
            out.insert(key, it == m_curves.cend() ? QJsonValue()
                : QJsonValue(QJsonObject{{"growth", toJson(it->growth)}, {"bloom", toJson(it->bloom)}}));
        }
        return out;
    }, waitMs);
    if (m_file.error() != m_saveError) {
        m_saveError = m_file.error();
        emit changed();
    }
    return ok;
}
