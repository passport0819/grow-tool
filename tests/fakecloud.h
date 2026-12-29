#pragma once

#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSet>
#include <QUrlQuery>

#include "acinfinity.h"
#include "drive.h"
#include "fakeserver.h"

// The AC Infinity cloud with the automations of one controller, behaving as
// the real one does for a 69 Pro. Values are made up.
namespace FakeCloud {

using namespace AcInfinityApi;

inline int num(const QJsonValue &e, const char *key) { return e.toObject().value(QLatin1String(key)).toInt(); }
inline QString nameOf(const QJsonValue &e) { return e.toObject().value("advName").toString(); }

inline Drive::Window window(int ports, int begin, int end, int mode, int high = 0) {
    Drive::Window w;
    w.ports = ports;
    w.begin = begin;
    w.end = end;
    w.allDay = begin == end;
    w.mode = mode;
    w.high = high;
    w.temperature = 25;
    w.humidity = 50;
    w.vpd = 1.3;
    return w;
}

// The cloud's list of entries with its own ways.
struct Cloud {
    FakeServer server;
    QJsonArray entries;
    int nextId = 100;
    int type = 11;
    int speed = 0;   // what every port runs at
    bool online = true;
    bool runs = true;                          // the controller carries out what is on
    QStringList writes;                        // "add name", "on name", …
    // Called before each write; returning an answer takes the write's place.
    std::function<QByteArray(const QString &what, QJsonArray &entries)> onWrite;
    // Every state the entries were in, to look back at.
    QList<QJsonArray> states;

    Cloud() { server.handler = [this](const FakeServer::Request &r) { return answer(r); }; }

    void put(const QString &name, int group, int sub, bool on, const Drive::Window &w, int days = 0x7f) {
        QJsonObject e = Drive::withWindow({}, w);
        e.insert("advId", ++nextId);
        e.insert("advName", name);
        e.insert("groupNums", group);
        e.insert("sortType", group);
        e.insert("subNumber", sub);
        e.insert("subNumberSort", sub);
        e.insert("isOn", on ? 1 : 0);
        e.insert("runState", 0);
        e.insert("switchTime", (e.value("switchTime").toInt() & 0x80) | days);
        e.insert("devVersion", QJsonValue());
        e.insert("devId", 77);
        entries.append(e);
    }
    // A flowering tent as set up by hand, and an old group that is off.
    void furnish() {
        put("my light", 0, 0, true, window(3, 480, 1200, AutomationOff));
        put("my light", 0, 3, true, window(3, 1200, 480, AutomationOn, 7));
        put("my air", 1, 0, true, window(4, 1230, 495, AutomationAuto, 6));
        put("my air", 1, 1, true, window(8, 0, 0, AutomationOff));
        put("my air", 1, 2, true, window(4, 495, 1230, AutomationVpd, 5));
        put("old", 3, 0, false, window(3, 960, 600, AutomationOn, 4));
        live = {"my light", "my air"};
    }
    bool overlapping(const QJsonObject &e, int except) const {
        for (const QJsonValue &o : entries)
            if (num(o, "advId") != except && num(o, "isOn") == 1 && nameOf(o) != e.value("advName").toString()
                && Drive::overlap(o.toObject(), e))
                return true;
        return false;
    }
    // What the controller was told to run. A group gets there only when it is
    // switched on while no other that runs is in its way; saying "on" again
    // later does not help (seen with a real one).
    QSet<QString> live;
    void switched(const QString &name, bool on) {
        live.remove(name);
        if (!on)
            return;
        for (const QJsonValue &mine : std::as_const(entries))
            for (const QJsonValue &other : std::as_const(entries))
                if (nameOf(mine) == name && nameOf(other) != name && live.contains(nameOf(other))
                    && Drive::overlap(mine.toObject(), other.toObject()))
                    return;
        live.insert(name);
    }
    QJsonArray withRunState() const {
        const QTime time = QTime::currentTime();
        const int minute = time.hour() * 60 + time.minute();
        QJsonArray out = entries;
        for (int i = 0; i < out.size(); ++i) {
            QJsonObject e = out[i].toObject();
            const QJsonObject moment = Drive::withWindow({}, window(num(e, "grouptDevType"), minute, minute + 1, AutomationOn));
            e.insert("runState", runs && live.contains(nameOf(e)) && Drive::overlap(e, moment) ? 1 : 0);
            out[i] = e;
        }
        return out;
    }
    QByteArray answer(const FakeServer::Request &r) {
        if (r.path == "/api/user/devInfoListAll") {
            QJsonArray ports;
            for (int port = 1; port <= 4; ++port)
                ports.append(QJsonObject{{"port", port}, {"online", 1}, {"speak", speed}, {"isOpenAutomation", 1}});
            return QJsonDocument(QJsonObject{{"code", 200}, {"data", QJsonArray{QJsonObject{
                {"devId", "77"}, {"devName", "Tent"}, {"devType", type}, {"online", online ? 1 : 0}, {"temperature", 2400},
                {"humidity", 5500}, {"deviceInfo", QJsonObject{{"ports", ports}}}}}}}).toJson();
        }
        if (r.path.endsWith("/getGroups"))
            return QJsonDocument(QJsonObject{{"code", 200}, {"data", withRunState()}}).toJson();
        const QUrlQuery query(QString::fromLatin1(r.query));
        const auto field = [&](const char *key) { return query.queryItemValue(QLatin1String(key), QUrl::FullyDecoded); };
        QJsonObject sent;
        for (const auto &[key, value] : query.queryItems(QUrl::FullyDecoded)) {
            bool number = false;
            const int n = value.toInt(&number);
            sent.insert(key, number ? QJsonValue(n) : value == "true" || value == "false" ? QJsonValue(value == "true") : QJsonValue(value));
        }
        const QByteArray ok = R"({"code":200,"msg":"success."})", refused = R"({"code":500,"msg":"Adv exist!"})";
        if (r.path.endsWith("/addGroups")) {
            if (const QByteArray other = before("add " + field("advName")); !other.isEmpty())
                return other;
            for (const QJsonValue &e : std::as_const(entries))
                if (nameOf(e) == field("advName") && num(e, "subNumber") == field("subNumber").toInt())
                    return refused;
            if ((field("isFlag") == "true") != (field("subNumber") == "0") || r.headers.value("minversion") != "11|")
                return refused;
            sent.remove("isFlag");
            sent.remove("returnData");
            sent.insert("advId", ++nextId);
            if (overlapping(sent, 0))
                sent.insert("isOn", 0);
            entries.append(sent);
        } else if (r.path.endsWith("/updateGroupsById")) {
            QString was;
            int at = -1;
            for (int i = 0; i < entries.size(); ++i)
                if (num(entries[i], "advId") == field("advId").toInt())
                    at = i;
            if (at < 0)
                return refused;
            const bool switches = num(entries[at], "isOn") != field("isOn").toInt();
            const QString what = switches ? (field("isOn") == "1" ? "on " : "off ") : "update ";
            if (const QByteArray other = before(what + field("advName")); !other.isEmpty())
                return other;
            for (int i = 0; i < entries.size(); ++i) {
                QJsonObject e = entries[i].toObject();
                if (i == at)
                    for (auto it = sent.begin(); it != sent.end(); ++it)
                        if (it.key() != "isFlag")
                            e.insert(it.key(), it.value());
                if (nameOf(e) == field("advName"))
                    e.insert("isOn", field("isOn").toInt());
                entries[i] = e;
            }
            if (switches)
                switched(field("advName"), field("isOn") == "1");
        } else if (r.path.endsWith("/delByid")) {
            for (int i = 0; i < entries.size(); ++i)
                if (num(entries[i], "advId") == field("advId").toInt()) {
                    if (const QByteArray other = before("remove " + nameOf(entries[i])); !other.isEmpty())
                        return other;
                    entries.removeAt(i);
                    break;
                }
        } else {
            return R"({"code":200,"data":{}})";
        }
        states << entries;
        return ok;
    }
    QByteArray before(const QString &what) {
        writes << what;
        return onWrite ? onWrite(what, entries) : QByteArray();
    }
    // As if done in the phone app.
    void change(const QString &name, const char *key, const QJsonValue &value) {
        for (int i = 0; i < entries.size(); ++i)
            if (QJsonObject e = entries[i].toObject(); nameOf(e) == name) {
                e.insert(QLatin1String(key), value);
                entries[i] = e;
            }
    }
    void drop(const QString &name) {
        for (int i = entries.size() - 1; i >= 0; --i)
            if (nameOf(entries[i]) == name)
                entries.removeAt(i);
    }
    QList<QJsonObject> of(const QString &name) const {
        QList<QJsonObject> out;
        for (const QJsonValue &e : entries)
            if (nameOf(e) == name)
                out << e.toObject();
        return out;
    }
    bool on(const QString &name) const {
        const QList<QJsonObject> list = of(name);
        return !list.isEmpty() && std::all_of(list.cbegin(), list.cend(), [](const QJsonObject &e) { return num(e, "isOn") == 1; });
    }
};

}
