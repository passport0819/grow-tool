#include "drive.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QLocale>
#include <QMap>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>
#include <tuple>

#include "acinfinity.h"
#include "light.h"
#include "plan.h"
#include "platform.h"

using namespace AcInfinityApi;

namespace Drive {

namespace {
QString tr(const char *text) { return QCoreApplication::translate("Drive", text); }

int number(const QJsonObject &entry, const char *key) {
    const QJsonValue value = entry.value(QLatin1String(key));
    return value.isString() ? value.toString().toInt() : value.isBool() ? int(value.toBool()) : value.toInt();
}
bool isOn(const QJsonObject &entry) { return number(entry, "isOn") == 1; }
// The cloud keeps some deleted entries in its answer.
bool exists(const QJsonObject &entry) { return !entry.contains("isExist") || number(entry, "isExist") == 1; }
QString nameOf(const QJsonObject &entry) { return entry.value("advName").toString(); }

int lampPorts() {
    int ports = 0;
    for (int port : Light::LampPorts)
        ports |= 1 << (port - 1);
    return ports;
}
constexpr int FanPorts = 1 << (FanPort - 1);

int wrapped(int minutes) { return ((minutes % 1440) + 1440) % 1440; }

QJsonObject switched(QJsonObject entry, bool on) {
    entry.insert("isOn", on ? 1 : 0);
    return entry;
}

// The rule of an entry: what withWindow writes, and all that matters of it.
const char *const ruleKeys[] = {
    "beginTime", "endTime", "switchTime", "currentMode", "settingMode", "onSpeed", "offSpeed", "onTime", "onTimeSwitch",
    "autoHighTempC", "autoHighTempSwitch", "autoLowTempC", "autoLowTempSwitch", "autoHighHumi", "autoHighHumiSwitch",
    "autoLowHumi", "autoLowHumiSwitch", "highVpd", "highVpdSwitch", "lowVpd", "lowVpdSwitch", "targetTemp",
    "targetTSwitch", "targetHumi", "targetHumiSwitch", "targetVpd", "targetVpdSwitch", "cycleOn", "cycleOff"};
bool sameRule(const QJsonObject &a, const QJsonObject &b) {
    return number(a, "grouptDevType") == number(b, "grouptDevType")
        && std::all_of(std::begin(ruleKeys), std::end(ruleKeys), [&](const char *key) { return number(a, key) == number(b, key); });
}
}

QJsonObject Values::toJson() const {
    const auto fan = [](const Fan &f) {
        return QJsonObject{{"byVpd", f.byVpd}, {"temperature", f.temperature}, {"humidity", f.humidity},
                           {"vpd", f.vpd}, {"high", f.high}, {"low", f.low}};
    };
    return {{"level", level}, {"hours", hours}, {"lampsOn", lampsOn}, {"on", fan(on)}, {"off", fan(off)}};
}

std::optional<Values> Values::fromJson(const QJsonObject &o) {
    if (!o.value("level").isDouble())
        return std::nullopt;
    const auto fan = [](const QJsonObject &f) {
        return Fan{f.value("byVpd").toBool(), f.value("temperature").toInt(), f.value("humidity").toInt(),
                   f.value("vpd").toDouble(), f.value("high").toInt(), f.value("low").toInt()};
    };
    return Values{o.value("level").toInt(), o.value("hours").toDouble(), o.value("lampsOn").toInt(),
                  fan(o.value("on").toObject()), fan(o.value("off").toObject())};
}

Values valuesOf(const Plan &plan) {
    const auto fan = [&plan](const QString &lamps, bool byVpd) {
        return Values::Fan{byVpd, qRound(plan.valueToday("temperature" + lamps)), qRound(plan.valueToday("humidity" + lamps)),
                           plan.valueToday("vpd" + lamps), plan.setting("fanHigh" + lamps), plan.setting("fanLow" + lamps)};
    };
    return {qRound(plan.valueToday("level")), plan.valueToday("hours"),
            plan.setting(plan.flipped() ? "lampsOnBloom" : "lampsOnGrowth"),
            fan("On", plan.vpdWhenOn()), fan("Off", plan.vpdWhenOff())};
}

QList<Group> goal(const Values &v) {
    const int lit = std::clamp(qRound(v.hours * 60), 0, 1440);
    Window on{lampPorts(), v.lampsOn, wrapped(v.lampsOn + lit), false, AutomationOn, v.level, 0, 0, 0, 0};
    Window off{lampPorts(), on.end, on.begin, false, AutomationOff, 0, 0, 0, 0, 0};
    const auto rule = [](const Values::Fan &f) {
        return Window{FanPorts, 0, 0, false, f.byVpd ? AutomationVpd : AutomationAuto, f.high, f.low,
                      f.byVpd ? 0 : f.temperature, f.byVpd ? 0 : f.humidity, f.byVpd ? f.vpd : 0};
    };
    Window fanOn = rule(v.on), fanOff = rule(v.off);
    Group lamps{tr("Grow Tool light"), lampPorts(), {}}, fan{tr("Grow Tool climate"), FanPorts, {}};
    if (lit == 0 || lit == 1440) {
        Window &all = lit > 0 ? on : off, &air = lit > 0 ? fanOn : fanOff;
        all.allDay = air.allDay = true;
        all.begin = air.begin = 0;
        all.end = air.end = 0;
        lamps.windows << all;
        fan.windows << air;
        return {lamps, fan};
    }
    lamps.windows << on << off;
    // Later than the lamps on both sides, as long as something is left of both.
    const int light = lit - FanAfterOn + FanAfterOff;
    const bool shifted = light > 0 && light < 1440;
    fanOn.begin = fanOff.end = shifted ? wrapped(on.begin + FanAfterOn) : on.begin;
    fanOn.end = fanOff.begin = shifted ? wrapped(on.end + FanAfterOff) : on.end;
    fan.windows << fanOn << fanOff;
    return {lamps, fan};
}

bool isOwn(const QJsonObject &entry) { return nameOf(entry).startsWith(QLatin1String(OwnPrefix)); }

QJsonObject withWindow(const QJsonObject &entry, const Window &w) {
    // What says which entry it is, and what it is doing.
    static const QSet<QString> kept{"advName", "devId", "devVersion", "groupNums", "isDel", "isExist", "isOn", "portSetHex",
                                    "portStateHex", "runState", "sensorModeData", "sortType", "subNumber", "subNumberSort"};
    QJsonObject out = entry;
    for (const QString &key : entryKeys())
        if (!kept.contains(key))
            out.insert(key, key.endsWith("TempF") ? 32 : 0);   // 32 °F is 0 °C
    out.insert("isExist", 1);
    out.insert("isDel", false);
    out.insert("grouptDevType", w.ports);
    out.insert("beginTime", w.begin);
    out.insert("endTime", w.end);
    out.insert("switchTime", 0x7f | (w.allDay ? 0x80 : 0));
    out.insert("currentMode", w.mode);
    out.insert("onSpeed", w.high);
    out.insert("offSpeed", w.low);
    const int length = w.allDay ? 1440 : wrapped(w.end - w.begin);
    // The fields each mode sets, as the phone app sends them.
    if (w.mode == AutomationOn && !w.allDay && length >= 2 * RampMinutes) {
        out.insert("onTime", RampMinutes);
        out.insert("onTimeSwitch", 1);
    } else if (w.mode == AutomationAuto) {
        out.insert("autoHighTempC", w.temperature);
        out.insert("autoHighTempF", qRound(w.temperature * 1.8 + 32));
        out.insert("autoHighTempSwitch", 1);
        out.insert("autoHighHumi", w.humidity);
        out.insert("autoHighHumiSwitch", 1);
        out.insert("targetTSwitch", 1);
        out.insert("targetHumiSwitch", 1);
        out.insert("temperatureFTrans", 2);
        out.insert("humidityTrans", 1);
        out.insert("vpdTrans", 1);
    } else if (w.mode == AutomationVpd) {
        out.insert("lowVpd", qRound(w.vpd * 10));
        out.insert("lowVpdSwitch", 1);
        out.insert("highVpd", 99);
        out.insert("targetVpdSwitch", 1);
        out.insert("vpdTrans", 1);
    }
    return out;
}

bool matches(const QJsonObject &entry, const Window &window) { return sameRule(entry, withWindow(entry, window)); }

bool overlap(const QJsonObject &a, const QJsonObject &b) {
    if (!(number(a, "grouptDevType") & number(b, "grouptDevType")) || !(number(a, "switchTime") & number(b, "switchTime") & 0x7f))
        return false;
    // The parts of a day, counted by the weekday of the moment (see acinfinity.h).
    const auto parts = [](const QJsonObject &e) {
        const int begin = number(e, "beginTime"), end = number(e, "endTime");
        if ((number(e, "switchTime") & 0x80) || begin == end)
            return QList<QPair<int, int>>{{0, 1440}};
        return begin < end ? QList<QPair<int, int>>{{begin, end}} : QList<QPair<int, int>>{{0, end}, {begin, 1440}};
    };
    for (const auto &p : parts(a))
        for (const auto &q : parts(b))
            if (p.first < q.second && q.first < p.second)
                return true;
    return false;
}

namespace {
// Whether switched-on entries run the port at every moment of the week. A few
// minutes between two of them do not count.
bool covered(const QList<QJsonObject> &entries, int port) {
    for (int day = 0; day < 7; ++day) {
        QList<QPair<int, int>> parts;
        for (const QJsonObject &e : entries) {
            if (!isOn(e) || !(number(e, "grouptDevType") & port) || !(number(e, "switchTime") & (1 << day)))
                continue;
            const int begin = number(e, "beginTime"), end = number(e, "endTime");
            if ((number(e, "switchTime") & 0x80) || begin == end)
                parts << qMakePair(0, 1440);
            else if (begin < end)
                parts << qMakePair(begin, end);
            else
                parts << qMakePair(0, end) << qMakePair(begin, 1440);
        }
        std::sort(parts.begin(), parts.end());
        int until = 0;
        for (const auto &part : std::as_const(parts))
            if (part.first <= until + 5)
                until = std::max(until, part.second);
        if (until < 1435)
            return false;
    }
    return true;
}
}

namespace {
// Whether switched-on entries run the ports of a rule whenever it would.
bool runWithout(const QList<QJsonObject> &entries, const QJsonObject &rule) {
    for (int port = 1; port < 256; port <<= 1)
        for (int day = 1; day < 128; day <<= 1)
            for (int minute = 0; minute < 1440; minute += 5) {
                const QJsonObject moment{{"grouptDevType", port}, {"switchTime", day}, {"beginTime", minute}, {"endTime", minute + 5}};
                if (overlap(rule, moment)
                    && std::none_of(entries.cbegin(), entries.cend(), [&](const QJsonObject &e) { return isOn(e) && overlap(e, moment); }))
                    return false;
            }
    return true;
}
}

bool running(const QJsonArray &entries) {
    int ports = 0;
    for (const QJsonValue &value : entries)
        if (const QJsonObject e = value.toObject(); exists(e) && isOwn(e) && isOn(e) && number(e, "runState") == 1)
            ports |= number(e, "grouptDevType");
    return (ports & lampPorts()) == lampPorts() && (ports & FanPorts);
}

QStringList without(const QStringList &before, const QString &added, const QJsonArray &entries) {
    QStringList out;
    for (const QString &name : before) {
        bool drop = false;
        for (const QJsonValue &a : entries)
            for (const QJsonValue &b : entries)
                if (const QJsonObject old = a.toObject(), now = b.toObject(); nameOf(old) == name && nameOf(now) == added && name != added)
                    drop = drop || (!isOn(old) && overlap(old, now));
        if (!drop)
            out << name;
    }
    return out;
}

Next next(const QJsonArray &all, const QList<Group> &goal, Mode mode, const QStringList &before) {
    QList<QJsonObject> own, theirs;
    QSet<int> numbers;
    int sort = -1;
    for (const QJsonValue &value : all) {
        const QJsonObject entry = value.toObject();
        if (!exists(entry))
            continue;
        numbers.insert(number(entry, "groupNums"));
        sort = std::max(sort, number(entry, "sortType"));
        (isOwn(entry) ? own : theirs) << entry;
    }
    // Groups are told apart by their names, also when they are switched.
    const auto twice = [&theirs](const QStringList &names) {
        for (const QJsonObject &a : theirs)
            for (const QJsonObject &b : theirs)
                if (names.contains(nameOf(a)) && nameOf(a) == nameOf(b) && number(a, "groupNums") != number(b, "groupNums"))
                    return tr("Two of your groups are called “%1”. Rename one in the AC Infinity app first.").arg(nameOf(a));
        return QString();
    };
    const auto firstOf = [](const QList<QJsonObject> &list, const QString &name) {
        const auto it = std::find_if(list.cbegin(), list.cend(), [&](const QJsonObject &e) { return nameOf(e) == name; });
        return it == list.cend() ? QJsonObject() : *it;
    };

    // Whether two groups would run a port at the same time.
    const auto clash = [](const QList<QJsonObject> &a, const QString &first, const QList<QJsonObject> &b, const QString &second) {
        for (const QJsonObject &x : a)
            for (const QJsonObject &y : b)
                if (nameOf(x) == first && nameOf(y) == second && overlap(x, y))
                    return true;
        return false;
    };

    if (mode == Back) {
        if (const QString error = twice(before); !error.isEmpty())
            return {{}, {}, {}, error};
        bool gone = false;
        for (const QString &name : before) {
            const QJsonObject entry = firstOf(theirs, name);
            gone = gone || entry.isEmpty();
            if (entry.isEmpty() || isOn(entry))
                continue;
            // Ours goes off first: with it in the way the controller would
            // not be told of theirs.
            for (const QJsonObject &mine : own)
                if (isOn(mine) && clash(own, nameOf(mine), theirs, name))
                    return {Step{Step::SwitchOff, switched(mine, false)}, {}, {}, {}};
            return {Step{Step::SwitchOn, switched(entry, true)}, {}, {}, {}};
        }
        QStringList kept;
        for (const QJsonObject &entry : own) {
            if (!isOn(entry) || kept.contains(nameOf(entry)))
                continue;
            // With all of the user's groups back it is as it was before. Else
            // no port may be left without a rule.
            bool needed = false;
            for (const QJsonObject &mine : own)
                for (int port = 1; gone && nameOf(mine) == nameOf(entry) && port < 256; port <<= 1)
                    needed = needed || ((number(mine, "grouptDevType") & port) && !covered(theirs, port));
            if (!needed)
                return {Step{Step::SwitchOff, switched(entry, false)}, {}, {}, {}};
            kept << nameOf(entry);
        }
        return {{}, {}, kept, {}};
    }

    int ours = 0;   // the ports the plan sets
    for (const Group &group : goal)
        ours |= group.ports;
    QStringList inTheWay;
    QList<QJsonObject> carried;   // their rules for other ports, which would go off with the group
    for (const QJsonObject &entry : theirs) {
        if (!isOn(entry) || inTheWay.contains(nameOf(entry)))
            continue;
        const bool hit = std::any_of(goal.cbegin(), goal.cend(), [&](const Group &group) {
            return std::any_of(group.windows.cbegin(), group.windows.cend(),
                               [&](const Window &w) { return overlap(entry, withWindow({}, w)); });
        });
        if (hit)
            inTheWay << nameOf(entry);
    }
    if (mode == Keep && !inTheWay.isEmpty())
        return {{}, inTheWay, {}, {}};
    if (const QString error = twice(inTheWay); !error.isEmpty())
        return {{}, inTheWay, {}, error};
    for (const QJsonObject &entry : theirs)
        if (inTheWay.contains(nameOf(entry)) && (number(entry, "grouptDevType") & ~ours)) {
            QJsonObject copy = entry;
            copy.insert("grouptDevType", number(entry, "grouptDevType") & ~ours);
            carried << copy;
        }
    // And those of the groups that are off for the plan already. Such a rule
    // gives way to a group of the user's that runs its port by now; one that
    // does so for only a part of its time leaves no good choice. Of a group
    // that is not there any more nothing is known, so its rules stay.
    bool gone = false;
    const auto runsAlready = [&theirs](const QJsonObject &rule) {
        return std::any_of(theirs.cbegin(), theirs.cend(), [&](const QJsonObject &e) { return isOn(e) && overlap(e, rule); });
    };
    for (const QString &name : mode == Take ? before : QStringList()) {
        gone = gone || firstOf(theirs, name).isEmpty();
        for (const QJsonObject &entry : theirs) {
            QJsonObject copy = entry;
            copy.insert("grouptDevType", number(entry, "grouptDevType") & ~ours);
            if (nameOf(entry) != name || isOn(entry) || !number(copy, "grouptDevType"))
                continue;
            if (!runsAlready(copy))
                carried << copy;
            else if (!runWithout(theirs, copy))
                return {{}, inTheWay, {}, tr("Your group “%1” runs another port for only a part of the time that “%2” ran it. Change one of them in the AC Infinity app first.")
                                              .arg(nameOf(*std::find_if(theirs.cbegin(), theirs.cend(), [&](const QJsonObject &e) { return isOn(e) && overlap(e, copy); })), name)};
        }
    }

    for (const Group &group : goal) {
        // Our group is known by its ports, whatever language named it.
        QList<QJsonObject> mine;
        QString name;
        for (const QJsonObject &entry : own)
            if (number(entry, "grouptDevType") & group.ports)
                name = nameOf(entry);
        if (name.isEmpty())
            name = group.name;
        for (const QJsonObject &entry : own)
            if (nameOf(entry) == name)
                mine << entry;

        const auto added = [&](QJsonObject entry) -> Next {
            int free = 0, sub = 0;
            if (mine.isEmpty()) {
                while (numbers.contains(free))
                    ++free;
                if (numbers.size() >= MaxGroups)
                    return {{}, inTheWay, {}, tr("The controller has no room for another group. Delete one in the AC Infinity app.")};
                ++sort;
            } else {
                free = number(mine.first(), "groupNums");
                sort = number(mine.first(), "sortType");
                for (const QJsonObject &e : std::as_const(mine))
                    sub = std::max(sub, number(e, "subNumber") + 1);
            }
            entry.remove("advId");
            entry.insert("advName", name);
            entry.insert("groupNums", free);
            entry.insert("sortType", sort);
            entry.insert("subNumber", sub);
            entry.insert("subNumberSort", sub);
            entry.insert("isOn", !mine.isEmpty() && isOn(mine.first()) ? 1 : 0);
            entry.insert("runState", 0);
            return {Step{Step::Add, entry}, inTheWay, {}, {}};
        };

        // Other times, or another number of windows: the group is off while
        // that is done, as windows in each other's way would not be run.
        const auto offFirst = [&](Next change) -> Next {
            if (!mine.isEmpty() && isOn(mine.first()))
                return {Step{Step::SwitchOff, switched(mine.first(), false)}, inTheWay, {}, {}};
            return change;
        };

        QList<Window> open = group.windows;
        QList<QJsonObject> wrong;
        for (const QJsonObject &entry : std::as_const(mine)) {
            if (!(number(entry, "grouptDevType") & group.ports))
                continue;   // carried over from the user's group
            const auto it = std::find_if(open.begin(), open.end(), [&](const Window &w) { return matches(entry, w); });
            if (it == open.end())
                wrong << entry;
            else
                open.erase(it);
        }
        if (!open.isEmpty() && !wrong.isEmpty()) {
            // The entry of the same kind changes, so an On stays an On.
            const auto it = std::find_if(wrong.cbegin(), wrong.cend(),
                                         [&](const QJsonObject &e) { return number(e, "currentMode") == open.first().mode; });
            const QJsonObject was = it == wrong.cend() ? wrong.first() : *it, entry = withWindow(was, open.first());
            const Next change{Step{Step::Update, entry}, inTheWay, {}, {}};
            const bool sameTimes = number(was, "beginTime") == number(entry, "beginTime") && number(was, "endTime") == number(entry, "endTime")
                && number(was, "switchTime") == number(entry, "switchTime");
            return sameTimes ? change : offFirst(change);
        }
        if (!open.isEmpty())
            return offFirst(added(withWindow({}, open.first())));
        if (!wrong.isEmpty())
            return offFirst({Step{Step::Remove, wrong.first()}, inTheWay, {}, {}});

        // While the plan runs, a group is on again before the next one is
        // looked at. A take-over builds both first: a group of the user's may
        // hold rules for all of the ports.
        if (mode == Keep && !mine.isEmpty() && !isOn(mine.first()))
            return {Step{Step::SwitchOn, switched(mine.first(), true)}, inTheWay, {}, {}};

        // The user's rules for other ports go into the fan's group.
        if (group.ports != FanPorts || mode != Take)
            continue;
        QList<QJsonObject> missing = carried;
        for (const QJsonObject &entry : std::as_const(mine)) {
            if (number(entry, "grouptDevType") & group.ports)
                continue;
            const auto it = std::find_if(missing.begin(), missing.end(), [&](const QJsonObject &e) { return sameRule(e, entry); });
            if (it != missing.end())
                missing.erase(it);
            else if (!gone || runsAlready(entry) || std::any_of(carried.cbegin(), carried.cend(), [&](const QJsonObject &e) { return overlap(e, entry); }))
                return offFirst({Step{Step::Remove, entry}, inTheWay, {}, {}});   // from an earlier time
        }
        if (!missing.isEmpty())
            return offFirst(added(missing.first()));
    }

    // One kind after the other: theirs off, ours on right after it. The other
    // way round the cloud says that ours is on, but does not tell the
    // controller, not even when theirs is off later (seen with a 69 Pro).
    for (const Group &group : goal) {
        QJsonObject mine;
        for (const QJsonObject &entry : own)
            if (number(entry, "grouptDevType") & group.ports)
                mine = entry;
        for (const QString &name : std::as_const(inTheWay))
            if (clash(own, nameOf(mine), theirs, name))
                return {Step{Step::SwitchOff, switched(isOn(mine) ? mine : firstOf(theirs, name), false)}, inTheWay, {}, {}};
        if (!isOn(mine))
            return {Step{Step::SwitchOn, switched(mine, true)}, inTheWay, {}, {}};
    }
    return {};
}

namespace {
QString clock(int minutes) {
    return QStringLiteral("%1:%2").arg(wrapped(minutes) / 60).arg(wrapped(minutes) % 60, 2, 10, QLatin1Char('0'));
}
QString plain(double value) { return QLocale().toString(value, 'f', std::floor(value) == value ? 0 : 1); }
QString lampText(const Values &v) {
    const int lit = std::clamp(qRound(v.hours * 60), 0, 1440);
    return lit == 0 ? tr("off all day") : lit == 1440 ? tr("on all day")
        : tr("%1 to %2 o'clock").arg(clock(v.lampsOn), clock(v.lampsOn + lit));
}
QString fanText(const Values::Fan &f) {
    const QString speeds = tr("level %1, otherwise %2").arg(f.high).arg(f.low);
    return f.byVpd ? tr("below %1 kPa VPD: %2").arg(plain(f.vpd), speeds)
                   : tr("from %1 °C or %2 %: %3").arg(QString::number(f.temperature), QString::number(f.humidity), speeds);
}
}

QStringList describe(const Values &v) {
    return {tr("Light: level %1, %2").arg(QString::number(v.level), lampText(v)),
            tr("Exhaust, lamps on: %1").arg(fanText(v.on)), tr("Exhaust, lamps off: %1").arg(fanText(v.off))};
}

QStringList differences(const Values &from, const Values &to) {
    QStringList out;
    if (from.level != to.level)
        out << tr("Light: level %1 instead of %2").arg(to.level).arg(from.level);
    if (lampText(from) != lampText(to))
        out << tr("Light: %1 instead of %2").arg(lampText(to), lampText(from));
    if (!(from.on == to.on))
        out << tr("Exhaust, lamps on: %1").arg(fanText(to.on));
    if (!(from.off == to.off))
        out << tr("Exhaust, lamps off: %1").arg(fanText(to.off));
    return out;
}

}

using namespace Drive;

Driver::Driver(AcInfinity *ac, Plan *plan, const QString &settingsPath, const QString &backupDir, QObject *parent)
    : QObject(parent), m_ac(ac), m_plan(plan),
      m_backupDir(backupDir.isEmpty() ? Platform::dataDirectory() + "/controller-backup" : backupDir),
      m_file(settingsPath.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/calmag/drive.json"
                 : settingsPath) {
    connect(&m_file, &SettingsFile::saveDue, this, &Driver::save);
    connect(&m_file, &SettingsFile::changedOutside, this, [this](const QJsonObject &object) {
        const QString before = m_request;
        apply(object);
        emit changed();
        // Asked for in another window.
        if (!m_request.isEmpty() && m_request != before)
            QTimer::singleShot(0, this, &Driver::tick);
    });
    // A change by hand goes out once the hand is still for a minute.
    m_due.setSingleShot(true);
    m_due.setInterval(60 * 1000);
    connect(&m_due, &QTimer::timeout, this, &Driver::tick);
    connect(plan, &Plan::changed, &m_due, qOverload<>(&QTimer::start));
    m_watchdog.setSingleShot(true);
    m_watchdog.setInterval(60 * 1000);
    connect(&m_watchdog, &QTimer::timeout, this, [this] { finish(tr("The AC Infinity cloud did not answer.")); });
    m_check.setSingleShot(true);
    m_check.setInterval(15 * 1000);
    m_again.setSingleShot(true);
    m_again.setInterval(60 * 1000);
    connect(&m_again, &QTimer::timeout, this, [this] {
        m_failedAt = 0;
        tick();
        if (m_undo && !m_run)   // no connection just now
            m_again.start();
    });
    m_wait.setSingleShot(true);
    m_wait.setInterval(5 * 1000);
    connect(&m_wait, &QTimer::timeout, this, &Driver::tick);
    connect(&m_check, &QTimer::timeout, this, &Driver::check);
    connect(ac, &AcInfinity::controllersChanged, this, [this] {
        emit changed();   // for preview()
        // The first look after the start, or what was asked for without a connection.
        if (!m_looked || !m_request.isEmpty())
            tick();
    });
    apply(m_file.read());
}

Driver::~Driver() {
    if (m_file.pending())
        write(3000);
}

void Driver::publish() {
    if (!m_dirty)
        return;
    m_dirty = false;
    emit changed();
}

void Driver::request(const QString &what) {
    // For the journal: who began it was not to be found out later.
    qInfo("calmag: asked in the window: %s", qPrintable(what));
    m_failedAt = 0;
    set("error", m_error, QString());
    set("request", m_request, what);
    // What the user was shown is what may be done: the groups of the preview,
    // and those the plan has stopped for.
    QJsonObject asked;
    if (const QVariantMap controller = m_ac->controllers().value(m_ac->tentIndex()).toMap();
        what == "take" && controller.value("automationsKnown").toBool())
        asked = {{"controller", controller.value("id").toString()},
                 {"groups", QJsonArray::fromStringList(preview().value("switchOff").toStringList() + m_inTheWay)}};
    set("asked", m_asked, asked);
    save();   // at once: another process may be the one to do it
    publish();
    QTimer::singleShot(0, this, &Driver::tick);
}

QVariantMap Driver::preview() const {
    const QVariantMap controller = m_ac->controllers().value(m_ac->tentIndex()).toMap();
    QString why;
    if (!controller.value("automationsKnown").toBool() || m_ac->status() != AcInfinity::Connected)
        why = tr("No connection to the controller right now.");
    else if (controller.value("type").toInt() != KnownType)
        why = tr("This was only tried with the Controller 69 Pro.");
    else if (!controller.value("online").toBool())
        why = tr("The controller is offline.");
    else if (!m_plan->growKnown() && !m_plan->flipped())
        why = tr("Enter the first day of the grow on the Setup page first.");
    QStringList off;
    for (const QVariant &p : controller.value("ports").toList()) {
        const QVariantMap port = p.toMap();
        const int bit = 1 << (port.value("port").toInt() - 1);
        if (!(bit & (lampPorts() | FanPorts)))
            continue;
        for (const QVariant &a : port.value("automations").toList()) {
            const QString name = a.toMap().value("group").toString();
            if (!name.startsWith(QLatin1String(OwnPrefix)) && !off.contains(name))
                off << name;
        }
    }
    return {{"ready", why.isEmpty()}, {"why", why}, {"switchOff", off}, {"lines", describe(valuesOf(*m_plan))}};
}

void Driver::tick() {
    if (m_run || (m_writer && !m_writer()) || m_ac->status() != AcInfinity::Connected)
        return;
    const Drive::Mode mode = m_request == "take" ? Take : m_request == "back" || m_undo ? Back : Keep;
    if (m_request.isEmpty()) {
        if (!m_on && !m_undo)
            return;
        // A clock that was set back since does not count.
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (m_failedAt > 0 && m_failedAt <= now && now - m_failedAt < RetryMs)
            return;
        if (mode == Keep && m_due.isActive())
            return;   // a value is just being changed by hand
    }
    // The one that was shown or taken over, whichever stands for the tent now.
    const QString known = mode == Take ? m_asked.value("controller").toString() : m_controller;
    QVariantMap controller;
    for (const QVariant &c : m_ac->controllers())
        if (mode == Take && known.isEmpty() ? c == m_ac->controllers().value(m_ac->tentIndex()) : c.toMap().value("id").toString() == known)
            controller = c.toMap();
    if (m_ac->controllers().isEmpty())
        return;   // connected, but the answer is still to come
    m_looked = true;
    if (controller.isEmpty()) {
        if (mode == Back || (mode == Take && !known.isEmpty()))
            finish(tr("The controller that the plan sets is not in your account any more."));
        return;
    }
    if (m_on && !m_checked && !m_check.isActive())
        m_check.start();   // since a restart
    if (controller.value("type").toInt() != KnownType) {
        if (mode != Keep)
            finish(tr("This was only tried with the Controller 69 Pro."));
        return;
    }
    if (!controller.value("online").toBool()) {
        if (!m_request.isEmpty())
            finish(tr("The controller is offline."));
        return;
    }
    if (mode != Back && !m_plan->growKnown() && !m_plan->flipped()) {
        finish(tr("Enter the first day of the grow on the Setup page first."));
        return;
    }
    if (mine())
        begin(mode, controller.value("id").toString());
}

// Whether this process may set the controller now. The other one may still be
// at it, also when it does not record any more: it ends what it began.
bool Driver::mine() {
    const QString path = m_file.path() + ".run";
    m_lock = std::make_unique<QLockFile>(path);
    m_lock->setStaleLockTime(0);
    if (!m_lock->tryLock(0)) {
        const bool other = m_lock->error() == QLockFile::LockFailedError;
        m_lock.reset();
        if (other)
            m_wait.start();
        else
            finish(tr("Could not create %1").arg(path));
        return false;
    }
    // What the other one did last may not have been told here yet.
    const auto state = [this] { return std::make_tuple(m_request, m_asked, m_on, m_undo, m_controller, m_before); };
    const auto before = state();
    if (const QJsonObject object = m_file.read(); !object.isEmpty())
        apply(object);
    if (state() == before)
        return true;
    m_lock.reset();
    emit changed();
    QTimer::singleShot(0, this, &Driver::tick);
    return false;
}

void Driver::begin(Drive::Mode mode, const QString &controller) {
    Run run;
    run.mode = mode;
    run.controller = controller;
    run.values = valuesOf(*m_plan);
    run.goal = goal(run.values);
    m_run = run;
    read();
}

void Driver::read() {
    m_watchdog.start();
    const int turn = ++m_turn;
    m_ac->readEntries(m_run->controller, [this, turn](const QJsonArray &entries, const QString &error, bool noConnection) {
        if (!m_run || turn != m_turn)
            return;
        if (noConnection && m_run->mode == Keep && m_run->writes == 0) {
            lost(error);
            return;
        }
        m_lost = 0;
        if (!error.isEmpty())
            finish(error);
        else
            look(entries);
    });
}

void Driver::readLater() {
    const int turn = m_turn;
    QTimer::singleShot(m_readBackMs, this, [this, turn] {
        if (m_run && turn == m_turn)
            read();
    });
}

// When the computer wakes up, the first look may come before the network is
// back. So once is not worth a word, and the next look tries again.
void Driver::lost(const QString &error) {
    if (++m_lost > 1) {
        if (m_lost > 2)   // told already, though the reason may read differently now
            set("error", m_error, error);
        finish(error);
    } else {
        m_watchdog.stop();
        ++m_turn;
        m_run.reset();
        m_lock.reset();
        if (!m_request.isEmpty())   // asked for meanwhile
            QTimer::singleShot(0, this, &Driver::tick);
    }
    m_failedAt = 0;
}

// One look at the entries as they are now: what comes next.
void Driver::look(const QJsonArray &entries) {
    Run &run = *m_run;
    const auto there = [&entries](const QString &name) {
        return std::any_of(entries.begin(), entries.end(), [&](const QJsonValue &value) {
            const QJsonObject entry = value.toObject();
            return exists(entry) && (name.isEmpty() || (!isOwn(entry) && nameOf(entry) == name));
        });
    };
    if (run.writes == 0)
        followNames(entries);
    run.missing = m_before;
    run.missing.removeIf(there);
    // Groups that ought to be there and are not: believed only the second time.
    if (!run.again && (!there({}) || (run.mode == Back && !run.missing.isEmpty()))) {
        run.again = true;
        readLater();
        return;
    }
    if (run.writes == 0) {
        run.before = entries;
    } else {
        // The user's own entries are only ever switched. Anything else means
        // that somebody is at it in the phone app right now.
        const auto theirs = [](const QJsonArray &list) {
            QMap<QString, QJsonObject> out;
            for (const QJsonValue &value : list)
                if (const QJsonObject entry = value.toObject(); exists(entry) && !isOwn(entry))
                    out.insert(entry.value("advId").toVariant().toString(), entry);
            return out;
        };
        const QMap<QString, QJsonObject> was = theirs(run.before), now = theirs(entries);
        const bool same = was.keys() == now.keys() && std::all_of(was.keyBegin(), was.keyEnd(), [&](const QString &id) {
            return nameOf(was[id]) == nameOf(now[id]) && sameRule(was[id], now[id]);
        });
        if (!same) {
            finish(tr("The automations were changed elsewhere meanwhile. The rest was not set."));
            return;
        }
    }
    const Next todo = next(entries, run.goal, run.mode, m_before);
    if (!todo.error.isEmpty()) {
        finish(todo.error);
        return;
    }
    if (run.mode == Take && m_asked.contains("groups")) {
        QStringList others = todo.inTheWay;
        others.removeIf([shown = m_asked.value("groups").toArray()](const QString &name) { return shown.contains(name); });
        if (!others.isEmpty()) {
            finish(run.writes > 0 ? tr("The automations were changed elsewhere meanwhile. The rest was not set.")
                                  : tr("Your group “%1” is switched on for the same ports by now. Nothing was changed; look at what is switched off and start again.").arg(others.join(", ")));
            return;
        }
    }
    if (run.mode == Keep && !todo.inTheWay.isEmpty()) {
        finish({}, todo.inTheWay);
        return;
    }
    if (!todo.step) {
        finish({}, {}, todo.kept);
        return;
    }
    // The same step again: the write did not do it.
    if (run.last && *run.last == *todo.step) {
        // Something new may only show late; asked for again it might be there twice.
        if (todo.step->kind == Step::Add && run.waits < 2) {
            ++run.waits;
            readLater();
            return;
        }
        if (++run.tries > 1) {
            finish(tr("The controller did not take a change. The cloud still shows the old value."));
            return;
        }
    } else {
        run.tries = run.waits = 0;
    }
    if (run.writes >= 40) {
        finish(tr("The controller did not take a change. The cloud still shows the old value."));
        return;
    }
    if (run.writes == 0 && !backUp(entries)) {
        finish(tr("The automations could not be backed up to %1, so nothing was changed.").arg(m_backupDir));
        return;
    }
    // Written down before it is done: it must be known after a crash, too.
    if (run.mode == Take) {
        const auto was = std::make_tuple(m_controller, m_undo, m_before, m_beforeIds);
        set("controller", m_controller, run.controller);
        set("undo", m_undo, true);
        if (const QString name = nameOf(todo.step->entry); todo.step->kind == Step::SwitchOff && !isOwn(todo.step->entry) && !m_before.contains(name))
            set("before", m_before, without(m_before, name, run.before) << name);
        followNames(entries);
        if (m_file.pending() && !write(1000)) {
            if (run.writes == 0)
                std::tie(m_controller, m_undo, m_before, m_beforeIds) = was;
            finish(tr("What is needed for the way back could not be saved, so the plan was not switched on."));
            return;
        }
    }
    // Ours may also be off from a run that was cut off.
    const bool off = run.mode == Keep && std::any_of(entries.begin(), entries.end(), [](const QJsonValue &value) {
        const QJsonObject entry = value.toObject();
        return exists(entry) && isOwn(entry) && !isOn(entry) && (number(entry, "grouptDevType") & (lampPorts() | FanPorts));
    });
    if (off || todo.step->kind == Step::SwitchOff)
        run.opened = true;
    run.last = todo.step;
    put(*todo.step);
}

void Driver::put(const Step &step) {
    m_watchdog.start();
    ++m_run->writes;
    const int turn = ++m_turn;
    const AcInfinity::EntryChange change = step.kind == Step::Add ? AcInfinity::AddEntry
        : step.kind == Step::Remove ? AcInfinity::DeleteEntry : AcInfinity::UpdateEntry;
    m_ac->writeEntry(m_run->controller, change, step.entry, [this, turn](const QString &error) {
        if (!m_run || turn != m_turn)
            return;
        // Refused or not: what counts is what stands there afterwards. An
        // answer that got lost may well have been carried out.
        if (!error.isEmpty())
            qWarning("calmag: writing an automation: %s", qPrintable(error));
        readLater();
    });
}

// The user's groups are known by their names, and found again by the ids of
// their entries when they got another name meanwhile.
void Driver::followNames(const QJsonArray &entries) {
    QStringList names;
    QJsonObject ids;
    for (const QString &name : std::as_const(m_before)) {
        const QJsonArray known = m_beforeIds.value(name).toArray();
        QString is = name;
        for (const QJsonValue &value : entries)
            if (const QJsonObject entry = value.toObject(); exists(entry) && !isOwn(entry) && known.contains(entry.value("advId").toVariant().toString()))
                is = nameOf(entry);
        if (!names.contains(is))
            names << is;
        QJsonArray list;
        for (const QJsonValue &value : entries)
            if (const QJsonObject entry = value.toObject(); exists(entry) && !isOwn(entry) && nameOf(entry) == is)
                list.append(entry.value("advId").toVariant().toString());
        ids.insert(is, list.isEmpty() ? known : list);
    }
    set("before", m_before, names);
    set("beforeIds", m_beforeIds, ids);
}

void Driver::finish(const QString &error, const QStringList &inTheWay, const QStringList &kept) {
    m_watchdog.stop();
    ++m_turn;
    const std::optional<Run> run = m_run;
    m_run.reset();
    const Drive::Mode asked = m_request == "take" ? Take : m_request == "back" ? Back : Keep;
    const Drive::Mode mode = run ? run->mode : asked;
    // Asked for, now or before it was cut off halfway.
    const bool wished = asked == Back || m_asked.value("back").toBool();
    const bool newError = !error.isEmpty() && error != m_error;
    const bool newBlock = !inTheWay.isEmpty() && inTheWay != m_inTheWay;
    m_failedAt = error.isEmpty() ? 0 : QDateTime::currentMSecsSinceEpoch();
    // What went wrong stays to be read after the way back has worked.
    if (!error.isEmpty() || !(mode == Back && !wished))
        set("error", m_error, error);
    set("inTheWay", m_inTheWay, inTheWay);
    if (mode == asked) {   // else something was asked for meanwhile
        set("request", m_request, QString());
        set("asked", m_asked, QJsonObject());
    }
    const auto notice = [this](const QString &title, const QString &body, bool urgent) {
        if (m_notice)
            m_notice(title, body, urgent, "drive");
    };
    if (run && run->writes > 0)
        set("writtenAt", m_writtenAt, QDateTime::currentMSecsSinceEpoch());
    if (run && error.isEmpty() && inTheWay.isEmpty()) {
        set("undo", m_undo, false);
        if (mode == Back) {
            set("on", m_on, false);
            set("checked", m_checked, true);
            if (m_request.isEmpty())   // else it is what a new request was shown
                set("asked", m_asked, QJsonObject());
            set("before", m_before, QStringList());
            set("beforeIds", m_beforeIds, QJsonObject());
            set("values", m_values, QJsonObject());
            m_check.stop();
            if (!kept.isEmpty())
                set("error", m_error, tr("One of your groups is not on the controller any more. The plan has stopped, but “%1” stays on with its last values, as nothing else would run there.")
                                          .arg(kept.join(", ")));
            else if (!run->missing.isEmpty())
                set("error", m_error, tr("The plan is off, but your group “%1” was not found on the controller. Look at the automations in the AC Infinity app.")
                                          .arg(run->missing.join(", ")));
            // Never without a word, whatever began it.
            qInfo("calmag: the plan is off (%s)", wished ? "asked for" : "went back by itself");
            notice(tr("The plan is off"), m_error.isEmpty() ? tr("Your own groups set the controller again.") : m_error, false);
        } else {
            const std::optional<Values> old = Values::fromJson(m_values);
            set("on", m_on, true);
            set("values", m_values, run->values.toJson());
            if (run->writes > 0) {
                set("checked", m_checked, false);
                m_checks = 0;
                m_check.start();
            }
            if (mode == Take) {
                // Also when everything already stood there and nothing was written.
                set("controller", m_controller, run->controller);
                notice(tr("The plan sets the controller now"), describe(run->values).join('\n'), false);
            } else if (run->writes > 0) {
                const QStringList lines = old ? differences(*old, run->values) : describe(run->values);
                notice(tr("Controller set by the plan"),
                       lines.isEmpty() ? tr("Something had been changed there; it is as planned again.") : lines.join('\n'), false);
            }
        }
    } else if (run && ((mode == Take && run->writes > 0) || (mode == Keep && run->opened))) {
        // Halfway is no place to stay: back at once.
        m_failedAt = 0;
        set("undo", m_undo, true);
        set("on", m_on, false);
        if (mode == Keep)
            notice(tr("The plan could not set the controller"), error, true);
        QTimer::singleShot(0, this, &Driver::tick);
    } else if (run && mode == Back && run->writes > 0 && !m_undo) {
        // Asked for, and cut off halfway: the plan is not to come back by
        // itself, and the rest of the way is tried until it is done.
        set("undo", m_undo, true);
        set("on", m_on, false);
        if (m_request.isEmpty())   // else it is what a new request was shown
            set("asked", m_asked, QJsonObject{{"back", true}});
        m_again.start();
    } else if (m_undo) {
        m_again.start();   // ports may be without a rule: soon
    } else if (newBlock) {
        notice(tr("The plan has stopped"),
               tr("Your group “%1” is switched on for the same ports. The plan changes nothing until you switch it on again.").arg(inTheWay.join(", ")), false);
    } else if (newError && mode == Keep) {
        notice(tr("The plan could not set the controller"), error, true);
    }
    save();
    m_lock.reset();
    publish();
    // What was asked for or changed meanwhile.
    if (!m_request.isEmpty())
        QTimer::singleShot(0, this, &Driver::tick);
    else if (run && error.isEmpty() && m_on && valuesOf(*m_plan) != run->values)
        m_due.start();
}

// Whether the controller runs our groups, after they were switched on.
void Driver::check() {
    if (!m_on || m_checked || (m_writer && !m_writer()))
        return;
    m_check.start();   // the next look, also when no answer comes
    if (m_run || m_ac->status() != AcInfinity::Connected)
        return;
    m_ac->readEntries(m_controller, [this](const QJsonArray &entries, const QString &error, bool) {
        if (!error.isEmpty() || !m_on || m_checked || m_run)
            return;
        if (running(entries)) {
            m_check.stop();
            set("checked", m_checked, true);
        } else if (++m_checks >= Checks) {
            m_check.stop();
            const QString text = tr("The controller did not run the groups of the plan, so your own groups are switched on again.");
            set("error", m_error, text);
            set("undo", m_undo, true);
            set("on", m_on, false);
            if (m_notice)
                m_notice(tr("The plan could not set the controller"), text, true, "drive");
            QTimer::singleShot(0, this, &Driver::tick);
        }
        save();
        publish();
    });
}

bool Driver::backUp(const QJsonArray &entries) const {
    if (!QDir().mkpath(m_backupDir))
        return false;
    QSaveFile file(m_backupDir + "/automations-" + QDateTime::currentDateTime().toString("yyyyMMdd-HHmmsszzz") + ".json");
    return file.open(QIODevice::WriteOnly)
        && file.write(redactedDump(QJsonDocument(entries).toJson(QJsonDocument::Compact))) > 0 && file.commit();
}

void Driver::apply(const QJsonObject &o) {
    const auto strings = [&o](const char *key) { return o.value(QLatin1String(key)).toVariant().toStringList(); };
    if (!m_file.changedHere("on"))
        m_on = o.value("on").toBool();
    if (!m_file.changedHere("checked"))
        m_checked = o.value("checked").toBool(true);
    if (!m_file.changedHere("undo"))
        m_undo = o.value("undo").toBool();
    if (!m_file.changedHere("controller"))
        m_controller = o.value("controller").toString();
    if (!m_file.changedHere("request"))
        m_request = o.value("request").toString();
    if (!m_file.changedHere("error"))
        m_error = o.value("error").toString();
    if (!m_file.changedHere("before"))
        m_before = strings("before");
    if (!m_file.changedHere("beforeIds"))
        m_beforeIds = o.value("beforeIds").toObject();
    if (!m_file.changedHere("asked"))
        m_asked = o.value("asked").toObject();
    if (!m_file.changedHere("inTheWay"))
        m_inTheWay = strings("inTheWay");
    if (!m_file.changedHere("values"))
        m_values = o.value("values").toObject();
    if (!m_file.changedHere("writtenAt"))
        m_writtenAt = qint64(o.value("writtenAt").toDouble());
}

bool Driver::write(int waitMs) {
    return m_file.save([this] {
        return QJsonObject{{"on", m_on}, {"checked", m_checked}, {"undo", m_undo}, {"controller", m_controller}, {"request", m_request}, {"asked", m_asked}, {"error", m_error},
                           {"before", QJsonArray::fromStringList(m_before)}, {"beforeIds", m_beforeIds}, {"inTheWay", QJsonArray::fromStringList(m_inTheWay)},
                           {"values", m_values}, {"writtenAt", double(m_writtenAt)}};
    }, waitMs);
}
