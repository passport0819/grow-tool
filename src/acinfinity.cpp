#include "acinfinity.h"
#include "light.h"

#include <memory>

#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <algorithm>
#include <cmath>

#include "net.h"
#include "secretstore.h"

namespace AcInfinityApi {

namespace {
// Every field the phone app sends with a port change ("DeviceControlKey" in
// the Home Assistant integration's const.py). Missing ones go out as 0.
const char *const controlKeys[] = {
    "devId", "externalPort", "modeSetid", "modeType", "masterPort", "surplus", "onSpead", "offSpead",
    "onSelfSpead", "atType", "powerState", "power", "loadState", "loadType", "speak", "abnormalState",
    "toward", "schedStartTime", "schedEndtTime", "acitveTimerOn", "acitveTimerOff", "activeCycleOn",
    "activeCycleOff", "activeHtVpd", "activeHtVpdNums", "activeLtVpd", "activeLtVpdNums", "vpdstatus",
    "vpdnums", "vpdSettingMode", "targetVpd", "targetVpdSwitch", "isUpdateVpdNums", "devHt", "activeHt",
    "devLt", "activeLt", "temperature", "targetTemp", "targetTSwitch", "insideTemp", "outsideTemp",
    "devHtf", "devLtf", "temperatureF", "targetTempF", "devHh", "activeHh", "devLh", "activeLh",
    "humidity", "targetHumi", "targetHumiSwitch", "photocellSwitch", "trend", "tTrend", "hTrend",
    "insideTrend", "outsideTrend", "unit", "ecOrTds", "ecUnit", "tdsUnit", "ecTdsSettingMode",
    "ecTdsAccuracy", "ecTdsTargetSwitch", "ecTdsTargetValueEcUs", "ecTdsTargetValueEcMs",
    "ecTdsTargetValueTdsPpm", "ecTdsTargetValueTdsPpt", "ecTdsHighSwitch", "ecTdsHighValueEcUs",
    "ecTdsHighValueEcMs", "ecTdsHighValueTdsPpm", "ecTdsHighValueTdsPpt", "ecTdsLowSwitchEc",
    "ecTdsLowSwitchTds", "ecTdsLowValueEcUs", "ecTdsLowValueEcMs", "ecTdsLowValueTdsPpm",
    "ecTdsLowValueTdsPpt", "phSettingMode", "phAccuracy", "phTargetSwitch", "phTargetValue",
    "phHighSwitch", "phHighValue", "phLowSwitch", "phLowValue", "co2SettingMode", "co2Accuracy",
    "co2TargetSwitch", "co2TargetValue", "co2HighSwitch", "co2HighValue", "co2LowSwitch", "co2LowValue",
    "co2FanSettingMode", "co2FanAccuracy", "co2FanTargetSwitch", "co2FanTargetValue", "co2FanHighSwitch",
    "co2FanHighValue", "co2FanLowSwitch", "co2FanLowValue", "moistureSettingMode", "moistureAccuracy",
    "moistureTargetSwitch", "moistureTargetValue", "moistureHighSwitch", "moistureHighValue",
    "moistureLowSwitch", "moistureLowValue", "waterLevelSettingMode", "waterLevelAccuracy",
    "waterLevelTargetSwitch", "waterLevelTargetValue", "waterLevelHighSwitch", "waterLevelHighValue",
    "waterLevelLowSwitch", "waterLevelLowValue", "waterTempSettingMode", "waterTempAccuracy",
    "waterTempTargetSwitch", "waterTempTargetValue", "waterTempHighSwitch", "waterTempHighValue",
    "waterTempLowSwitch", "waterTempLowValue", "waterTempTargetValueF", "waterTempHighValueF",
    "waterTempLowValueF", "isOpenAutomation", "settingMode", "onlyUpdateSpeed", "restore", "devSetting",
};

// As the integration's __transfer_values: null and missing become 0,
// objects and arrays JSON text, booleans "true"/"false".
QString fieldText(const QJsonValue &value) {
    switch (value.type()) {
    case QJsonValue::Bool: return value.toBool() ? "true" : "false";
    case QJsonValue::Double: {
        const double d = value.toDouble();
        if (std::floor(d) == d && std::abs(d) < 1e15)
            return QString::number(qint64(d));
        return QString::number(d, 'g', 15);
    }
    case QJsonValue::String: return value.toString();
    case QJsonValue::Array: return QString::fromUtf8(QJsonDocument(value.toArray()).toJson(QJsonDocument::Compact));
    case QJsonValue::Object: return QString::fromUtf8(QJsonDocument(value.toObject()).toJson(QJsonDocument::Compact));
    default: return "0";
    }
}

// A field of the controller entry, or of its deviceInfo when not on top.
QJsonValue controllerField(const QJsonObject &controller, const char *key) {
    if (controller.contains(key) && !controller.value(key).isNull())
        return controller.value(key);
    return controller.value("deviceInfo").toObject().value(key);
}

double hundredths(const QJsonValue &value) {
    if (value.isDouble())
        return value.toDouble() / 100;
    if (value.isString()) {
        bool ok = false;
        const double d = value.toString().toDouble(&ok);
        if (ok)
            return d / 100;
    }
    return qQNaN();
}

int toInt(const QJsonValue &value, int fallback = 0) {
    if (value.isDouble())
        return value.toInt(fallback);
    if (value.isString()) {
        bool ok = false;
        const int i = value.toString().toInt(&ok);
        return ok ? i : fallback;
    }
    return fallback;
}

QString idText(const QJsonValue &value) {
    return value.isString() ? value.toString() : fieldText(value);
}
}

QByteArray encode(const Fields &fields) {
    QByteArray out;
    for (const auto &[key, value] : fields) {
        if (!out.isEmpty())
            out += '&';
        out += QUrl::toPercentEncoding(key) + '=' + QUrl::toPercentEncoding(value);
    }
    return out;
}

QJsonValue redacted(const QJsonValue &value, const QStringList &keys) {
    if (value.isObject()) {
        QJsonObject o = value.toObject();
        for (auto it = o.begin(); it != o.end(); ++it)
            it.value() = keys.contains(it.key(), Qt::CaseInsensitive) ? QJsonValue(QStringLiteral("(removed)"))
                                                                      : redacted(it.value(), keys);
        return o;
    }
    if (value.isArray()) {
        QJsonArray a = value.toArray();
        for (auto it = a.begin(); it != a.end(); ++it)
            *it = redacted(*it, keys);
        return a;
    }
    return value;
}

QByteArray redactedDump(const QByteArray &raw, bool identity) {
    QStringList keys{"appId"};
    if (identity)
        keys << "devId" << "devCode" << "devMacAddr" << "devName" << "userId" << "appEmail" << "nickName" << "token";
    const QJsonDocument doc = QJsonDocument::fromJson(raw);
    if (doc.isObject())
        return QJsonDocument(redacted(doc.object(), keys).toObject()).toJson(QJsonDocument::Compact);
    if (doc.isArray())
        return QJsonDocument(redacted(doc.array(), keys).toArray()).toJson(QJsonDocument::Compact);
    return QByteArrayLiteral("(not JSON, left out)");
}

bool parseHistory(const QJsonObject &body, QList<HistoryRow> &out) {
    out.clear();
    const QJsonValue rows = body.value("data").toObject().value("rows");
    if (body.value("code").toInt() != 200 || !rows.isArray())
        return false;
    for (const QJsonValue &entry : rows.toArray()) {
        const QJsonObject o = entry.toObject();
        HistoryRow row;
        const qint64 seconds = qint64(o.value("createTime").toDouble());
        if (seconds <= 0)
            continue;
        row.time = seconds * 1000;
        row.temperature = hundredths(o.value("temperature"));
        row.humidity = hundredths(o.value("humidity"));
        row.vpd = hundredths(o.value("vpdNums"));
        // One hex digit a port, port 1 lowest: 0x352 is 2, 5, 3, 0.
        const qint64 speeds = qint64(o.value("portSpead").toDouble());
        for (int port = 1; port <= 8; ++port)
            row.fans.insert(port, int((speeds >> (4 * (port - 1))) & 0xF));
        out << row;
    }
    return true;
}

int tentController(const QVariantList &controllers) {
    int online = -1;
    for (int i = 0; i < controllers.size(); ++i) {
        const QVariantMap m = controllers[i].toMap();
        if (!m.value("online").toBool())
            continue;
        if (std::isfinite(m.value("temperature", qQNaN()).toDouble()))
            return i;
        if (online < 0)
            online = i;
    }
    return online >= 0 ? online : controllers.isEmpty() ? -1 : 0;
}

QString loginPassword(const QString &password) { return password.left(25); }

const QStringList &entryKeys() {
    static const QStringList keys = QStringLiteral(
        "advName autoHighHumi autoHighHumiSwitch autoHighTempC autoHighTempF autoHighTempSwitch autoLowHumi "
        "autoLowHumiSwitch autoLowTempC autoLowTempF autoLowTempSwitch beginTime buff currentMode cycleOff cycleOn "
        "devId devVersion dualZoneSwitch dynamicWindEn endTime fanLevel groupNums grouptDevType highVpd highVpdSwitch "
        "humidityBuff humidityTrans insidePort insideType isDel isExist isOn isOnMinMaxTime isOpenDoseTime lowVpd "
        "lowVpdSwitch minLevel offDoseTime offSpeed onDoseTime onMaxTime onMinTime onSpeed onTime onTimeSwitch "
        "outsidePort outsideType photocellSwitch portSetHex portState portStateHex portType runState sensorModeData "
        "sensorModeDataNum setSelect settingMode sortType subNumber subNumberSort switchHumidityBuff "
        "switchTemperatureFBuff switchTime switchVpdBuff targetHumi targetHumiSwitch targetSwitch targetTSwitch "
        "targetTemp targetTempF targetValue targetVpd targetVpdSwitch temperatureFBuff temperatureFTrans templateType "
        "timerOff trans triggerSwitch triggerValue vpdBuff vpdTrans").split(' ');
    return keys;
}

Fields entryQuery(const QJsonObject &entry) {
    Fields fields;
    for (const QString &key : entryKeys())
        if (const QJsonValue value = entry.value(key); !value.isNull() && !value.isUndefined())
            fields.append({key, fieldText(value)});
    return fields;
}

bool parseAutomations(const QJsonObject &body, QList<Automation> &out) {
    out.clear();
    const QJsonValue data = body.value("data");
    if (!data.isArray())
        return false;
    // A condition counts only when its switch is on.
    const auto when = [](const QJsonObject &o, const char *flag, const char *key, double scale = 1) {
        return toInt(o.value(flag)) == 1 ? toInt(o.value(key)) / scale : qQNaN();
    };
    for (const QJsonValue &entry : data.toArray()) {
        const QJsonObject o = entry.toObject();
        if (o.contains("isExist") && toInt(o.value("isExist")) != 1)
            continue;
        Automation a;
        a.group = o.value("advName").toString();
        a.groupOn = toInt(o.value("isOn")) == 1;
        a.ports = toInt(o.value("grouptDevType"));
        a.begin = toInt(o.value("beginTime"));
        a.end = toInt(o.value("endTime"));
        const int days = toInt(o.value("switchTime"));
        a.allDay = days & 0x80;
        a.days = days & 0x7f;
        a.everyDay = a.days == 0x7f;
        a.mode = toInt(o.value("currentMode"));
        if (a.mode == AutomationAuto && toInt(o.value("settingMode")) == 1)
            a.mode = AutomationTarget;
        a.running = a.groupOn && toInt(o.value("runState")) == 1;
        a.onSpeed = toInt(o.value("onSpeed"));
        a.offSpeed = toInt(o.value("offSpeed"));
        if (a.mode == AutomationTarget) {
            a.targetTemp = when(o, "targetTSwitch", "targetTemp");
            a.targetHumidity = when(o, "targetHumiSwitch", "targetHumi");
        } else if (a.mode == AutomationAuto) {
            a.tempAbove = when(o, "autoHighTempSwitch", "autoHighTempC");
            a.tempBelow = when(o, "autoLowTempSwitch", "autoLowTempC");
            a.humidityAbove = when(o, "autoHighHumiSwitch", "autoHighHumi");
            a.humidityBelow = when(o, "autoLowHumiSwitch", "autoLowHumi");
        } else if (a.mode == AutomationVpd) {
            a.vpdAbove = when(o, "highVpdSwitch", "highVpd", 10);
            a.vpdBelow = when(o, "lowVpdSwitch", "lowVpd", 10);
        }
        out << a;
    }
    return true;
}

SpeedDrop nextSpeedDrop(const QList<Automation> &list, int port, const QDateTime &now, int lastSpeed) {
    if (port < 1 || port > 30 || !now.isValid())
        return {};
    QList<Automation> on;
    bool byWeekday = false;
    for (const Automation &a : list)
        if (a.groupOn && a.mode == AutomationOn && (a.ports & (1 << (port - 1)))) {
            on << a;
            byWeekday = byWeekday || !a.everyDay;
        }
    if (!byWeekday)
        return {};
    // The controller goes by the weekday of the moment: the hours after
    // midnight of a window that began the evening before are the new day's
    // (seen with a 69 Pro).
    const auto levelAt = [&on](const QDateTime &at) {
        const int minute = at.time().hour() * 60 + at.time().minute();
        int level = 0;
        for (const Automation &a : on) {
            if (!(a.days & (1 << (at.date().dayOfWeek() - 1))))
                continue;
            const bool within = a.allDay || a.begin == a.end
                || (a.begin < a.end ? minute >= a.begin && minute < a.end : minute >= a.begin || minute < a.end);
            if (within)
                level = std::max(level, a.onSpeed);
        }
        return level;
    };
    // Every moment the level can change, up to a week and a day ahead.
    QMap<QDateTime, int> changes;
    for (int day = 0; day <= 8; ++day) {
        const QDate date = now.date().addDays(day);
        QList<int> minutes{0};
        for (const Automation &a : std::as_const(on))
            minutes << qBound(0, a.begin, 1439) << qBound(0, a.end, 1439);
        for (int minute : std::as_const(minutes)) {
            const QDateTime at(date, QTime(0, 0).addSecs(minute * 60));
            changes.insert(at, levelAt(at));
        }
    }
    // While the plan has the lamp on, that is the level to compare with. With
    // the lamp off the plan's past is no guide (another plan may have run
    // then): the next window compares with the speed the lamp really ran at.
    const int planned = levelAt(now);
    int previous = planned > 0 ? planned : lastSpeed;
    for (auto it = changes.cbegin(); it != changes.cend(); ++it) {
        if (it.key() <= now || it.value() == 0)
            continue;
        if (previous >= 0 && it.value() < previous)
            return {it.key(), previous, it.value()};
        previous = it.value();
    }
    return {};
}

int dropReminder(const QDateTime &at, const QDateTime &now) {
    if (!at.isValid() || !now.isValid() || at <= now)
        return 0;
    const qint64 seconds = now.secsTo(at);
    return seconds <= 24 * 3600 ? 2 : seconds <= 48 * 3600 ? 1 : 0;
}

bool parseDevices(const QJsonObject &body, QList<Controller> &out, QString &error) {
    out.clear();
    const QJsonValue data = body.value("data");
    if (!data.isArray()) {
        error = QStringLiteral("no device list in the answer");
        return false;
    }
    for (const QJsonValue &entry : data.toArray()) {
        const QJsonObject c = entry.toObject();
        Controller controller;
        controller.id = idText(c.value("devId"));
        if (controller.id.isEmpty() || controller.id == "0")
            continue;
        controller.name = c.value("devName").toString();
        controller.type = toInt(c.value("devType"));
        controller.online = toInt(controllerField(c, "online")) == 1;
        controller.temperature = hundredths(controllerField(c, "temperature"));
        controller.humidity = hundredths(controllerField(c, "humidity"));
        controller.vpd = hundredths(controllerField(c, "vpdnums"));
        for (const QJsonValue &p : c.value("deviceInfo").toObject().value("ports").toArray()) {
            const QJsonObject o = p.toObject();
            Port port;
            port.port = toInt(o.value("port"));
            if (port.port <= 0)
                continue;
            port.name = o.value("portName").toString();
            port.speed = toInt(o.value("speak"));
            port.online = toInt(o.value("online")) == 1;
            port.state = toInt(o.value("loadState"));
            port.automation = toInt(o.value("isOpenAutomation")) == 1;
            controller.ports << port;
        }
        out << controller;
    }
    return true;
}

bool onlyReads(const QString &path) {
    static const QSet<QString> reading{"/api/user/appUserLogin", "/api/user/devInfoListAll", "/api/version=2.0/dev/getGroups",
                                       "/api/dev/getdevModeSettingList", "/api/log/dataPage"};
    return reading.contains(path);
}

Fields modeQuery(const QJsonObject &settings, const QString &controllerId, int port, int mode, int onSpeed) {
    Fields fields;
    for (const char *key : controlKeys) {
        QString value = settings.contains(key) ? fieldText(settings.value(key)) : QStringLiteral("0");
        const QLatin1String k(key);
        if (k == QLatin1String("devId"))
            value = controllerId;
        else if (k == QLatin1String("externalPort"))
            value = QString::number(port);
        else if (k == QLatin1String("atType"))
            value = QString::number(mode);
        else if (k == QLatin1String("onSpead") && onSpeed >= 0)
            value = QString::number(onSpeed);
        fields.append({QString::fromLatin1(key), value});
    }
    return fields;
}

}

using namespace AcInfinityApi;

namespace {
const char *const KeyEmail = "acinfinity-email";
const char *const KeyPassword = "acinfinity-password";
const char *const KeyToken = "acinfinity-token";

// Whether an answer of getdevModeSettingList holds a port's settings at all.
bool hasSettings(const QJsonObject &settings) {
    for (const char *key : {"atType", "onSpead", "offSpead"})
        if (settings.value(QLatin1String(key)).isNull() || settings.value(QLatin1String(key)).isUndefined())
            return false;
    return true;
}
}

AcInfinity::AcInfinity(SecretStore *secrets, const QString &host, QObject *parent)
    : QObject(parent), m_secrets(secrets), m_host(host) {
    m_poll.setInterval(30000);
    connect(&m_poll, &QTimer::timeout, this, &AcInfinity::refresh);
}

void AcInfinity::setPollInterval(int msec) {
    if (msec <= 0) {
        m_poll.stop();
        m_poll.setInterval(0);
        return;
    }
    m_poll.setInterval(msec);
}

void AcInfinity::setStatus(Status status, const QString &message) {
    if (status == m_status && message == m_message)
        return;
    m_status = status;
    m_message = message;
    // Polling goes on after a failure while a token is there, so the
    // readings come back by themselves when the network does.
    if ((status == Connected || (status == Failed && !m_token.isEmpty())) && m_poll.interval() > 0)
        m_poll.start();
    else
        m_poll.stop();
    emit statusChanged();
}

void AcInfinity::post(const QString &path, const Fields &form, const Fields &query, bool withToken,
                      const Handler &handler, const Fields &headers) {
    if (m_readOnly && !onlyReads(path)) {
        handler({}, tr("This app only reads; nothing was sent to the controller."));
        return;
    }
    QUrl url(m_host + path);
    if (!query.isEmpty())
        url.setQuery(QString::fromLatin1(encode(query)), QUrl::StrictMode);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-www-form-urlencoded");
    request.setRawHeader("User-Agent", "okhttp/4.12.0");
    if (withToken)
        request.setRawHeader("token", m_token.toUtf8());
    for (const auto &[key, value] : headers)
        request.setRawHeader(key.toUtf8(), value.toUtf8());
    request.setTransferTimeout(15000);
    // The login and the token go to this server only, wherever it points.
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);

    if (m_pending++ == 0)
        emit busyChanged();
    QNetworkReply *reply = m_network.post(request, encode(form));
    Net::limit(reply, 32 * 1024 * 1024, 60000);
    const int session = m_session;
    connect(reply, &QNetworkReply::finished, this, [this, reply, handler, session] {
        reply->deleteLater();
        if (--m_pending == 0)
            emit busyChanged();
        if (session != m_session)   // signed out meanwhile
            return;
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || http != 200) {
            handler({}, tr("No connection to the AC Infinity cloud (%1).").arg(Net::reason(reply)));
            return;
        }
        const QByteArray raw = reply->readAll();
        // Opt-in diagnostics: CALMAG_ACI_DUMP=<file> appends the answers of
        // the device calls. The sign-in answer is never written; the token and
        // what names the account or the controller are blanked out. Look
        // through such a file before you give it to anyone.
        const QByteArray dump = qgetenv("CALMAG_ACI_DUMP");
        if (!dump.isEmpty() && !reply->url().path().contains(QLatin1String("login"), Qt::CaseInsensitive)) {
            QFile f(QString::fromLocal8Bit(dump));
            if (f.open(QIODevice::Append)) {
                f.setPermissions(QFile::ReadOwner | QFile::WriteOwner);
                f.write(reply->url().path().toUtf8() + '\n' + redactedDump(raw, true) + '\n');
            }
        }
        const QJsonObject body = QJsonDocument::fromJson(raw).object();
        handler(body, {});
    });
}

void AcInfinity::loadHistory(qint64 from, qint64 to, const HistoryHandler &handler) {
    QString id;
    QSet<int> ports;   // with a device, as the live recording keeps them
    const int tent = tentDevice();
    if (tent >= 0 && (m_airOnly || (m_devices[tent].online && std::isfinite(m_devices[tent].temperature)))) {
        id = m_devices[tent].id;
        for (const Port &p : std::as_const(m_devices[tent].ports))
            if (p.online)
                ports.insert(p.port);
    }
    if (id.isEmpty() || m_token.isEmpty()) {
        handler({}, tr("No controller to read the history from."));
        return;
    }
    // The phone app asks newest first, at most 1000 readings a page, with
    // times in seconds: "time" the newest end, "endTime" the oldest.
    struct Paging {
        QList<HistoryRow> rows;
        int pages = 0;
    };
    auto paging = std::make_shared<Paging>();
    // The function holds itself only weakly, each request holds it: it goes
    // with the last one, also when a sign-out drops the answer.
    auto page = std::make_shared<std::function<void(qint64)>>();
    const std::weak_ptr<std::function<void(qint64)>> weak = page;
    const qint64 fromSeconds = from / 1000;
    *page = [this, id, ports, fromSeconds, handler, paging, weak](qint64 newest) {
        const auto page = weak.lock();
        const Fields query{{"appId", m_token}, {"devId", id}, {"time", QString::number(newest)},
                           {"endTime", QString::number(fromSeconds)}, {"pageSize", "1000"},
                           {"orderDirection", "1"}};
        post("/api/log/dataPage", {}, query, true, [=](const QJsonObject &body, const QString &error) {
            QList<HistoryRow> rows;
            const auto finish = [&](const QString &message) {
                std::sort(paging->rows.begin(), paging->rows.end(),
                          [](const HistoryRow &a, const HistoryRow &b) { return a.time < b.time; });
                handler(paging->rows, message);
            };
            if (!error.isEmpty() || !parseHistory(body, rows)) {
                finish(error.isEmpty() ? tr("The AC Infinity cloud gave no history.") : error);
                return;
            }
            qint64 oldest = newest;
            for (HistoryRow r : std::as_const(rows))
                if (r.time / 1000 >= fromSeconds) {
                    for (auto it = r.fans.begin(); it != r.fans.end();)
                        it = ports.contains(it.key()) ? std::next(it) : r.fans.erase(it);
                    paging->rows << r;
                    oldest = qMin(oldest, r.time / 1000);
                }
            // A full page may have more behind it; at most 60 pages (a month
            // of readings every minute is about 44).
            if (rows.size() >= 1000 && oldest > fromSeconds && oldest < newest && ++paging->pages < 60)
                (*page)(oldest - 1);
            else
                finish({});
        });
    };
    (*page)(to / 1000);
}

void AcInfinity::readEntries(const QString &controllerId, const EntriesHandler &handler) {
    post("/api/version=2.0/dev/getGroups", {}, {{"devId", controllerId}}, true,
         [this, handler](const QJsonObject &body, const QString &error) {
        const QJsonValue data = body.value("data");
        if (!error.isEmpty())
            handler({}, error, true);
        else if (body.value("code").toInt() != 200 || !data.isArray())
            handler({}, refusal(body), false);
        else
            handler(data.toArray(), {}, false);
    }, {{"minversion", "3.5"}});
}

void AcInfinity::writeEntry(const QString &controllerId, EntryChange change, const QJsonObject &entry,
                            const std::function<void(const QString &error)> &handler) {
    const auto device = std::find_if(m_devices.cbegin(), m_devices.cend(),
                                     [&](const Controller &c) { return c.id == controllerId; });
    if (m_token.isEmpty() || device == m_devices.cend()) {
        handler(tr("No controller to set."));
        return;
    }
    const QString id = fieldText(entry.value("advId"));
    Fields query;
    QString path = "/api/version=2.0/dev/";
    if (change == DeleteEntry) {
        path += "delByid";
        query = {{"advId", id}, {"isDel", "true"}, {"isflag", "false"}};
    } else {
        QJsonObject sent = entry;
        sent.insert("devId", controllerId);
        query = entryQuery(sent);
        if (change == AddEntry) {
            path += "addGroups";
            // Only the first entry of a group goes out with true.
            query << QPair<QString, QString>{"isFlag", toInt(entry.value("subNumber")) == 0 ? "true" : "false"}
                  << QPair<QString, QString>{"returnData", "true"};
        } else {
            path += "updateGroupsById";
            query << QPair<QString, QString>{"advId", id} << QPair<QString, QString>{"isFlag", "false"};
        }
    }
    post(path, {}, query, true, [this, handler](const QJsonObject &body, const QString &error) {
        handler(!error.isEmpty() ? error : body.value("code").toInt() == 200 ? QString() : refusal(body));
    }, {{"minversion", QString::number(device->type) + '|'}});
}

QString AcInfinity::refusal(const QJsonObject &body) const {
    return tr("AC Infinity refused the request (%1). Sign in again.").arg(body.value("msg").toString().left(200));
}

void AcInfinity::start() {
    m_account = m_secrets->read(KeyEmail);
    m_token = m_secrets->read(KeyToken);
    m_keyringKept = !m_token.isEmpty();
    const QString password = m_secrets->read(KeyPassword);
    if (!m_token.isEmpty()) {
        setStatus(SigningIn, tr("Connecting …"));
        refresh();
    } else if (!m_account.isEmpty() && !password.isEmpty()) {
        login(m_account, password, false);
    } else {
        setStatus(SignedOut, {});
    }
}

void AcInfinity::signIn(const QString &email, const QString &password) {
    const QString e = email.trimmed();
    if (e.isEmpty() || password.isEmpty()) {
        setStatus(Failed, tr("Enter your AC Infinity e-mail and password."));
        return;
    }
    m_retriedLogin = false;
    // What is still under way belongs to the login before this one, also an
    // earlier try: its answer is dropped.
    ++m_session;
    m_portBusy.clear();
    m_portQueued.clear();
    login(e, password, true);
}

void AcInfinity::login(const QString &email, const QString &password, bool remember) {
    setStatus(SigningIn, tr("Signing in …"));
    const Fields form{{"appEmail", email}, {"appPasswordl", loginPassword(password)}};
    post("/api/user/appUserLogin", form, {}, false, [=](const QJsonObject &body, const QString &error) {
        if (!error.isEmpty()) {
            setStatus(Failed, error);
            return;
        }
        const QString token = idText(body.value("data").toObject().value("appId"));
        if (body.value("code").toInt() != 200 || token.isEmpty() || token == "0") {
            // Only the answer's code, never what was sent.
            const QString why = body.value("msg").toString().left(200);
            qWarning("calmag: AC Infinity sign-in refused (code %d)", body.value("code").toInt());
            setStatus(Failed, why.isEmpty() ? tr("AC Infinity did not accept the e-mail or password.")
                                            : tr("AC Infinity did not accept the e-mail or password: %1").arg(why));
            return;
        }
        // Signed out meanwhile in another process that shares the keyring:
        // renewing the stored login must not bring it back.
        if (!remember && m_secrets->read(KeyEmail) != email) {
            signOutHere();
            return;
        }
        if (remember) {
            // What was asked for with the login before is dropped, and of
            // another account nothing stays, also when no answer comes now.
            ++m_session;
            m_portBusy.clear();
            m_portQueued.clear();
            if (email != m_account)
                forgetDevices();
        }
        m_token = token;
        m_account = email;
        // m_retriedLogin stays set until a refresh succeeds: a token that is
        // refused again right after a fresh sign-in must not start a loop.
        // The account goes first: a renewal of the one before, under way in
        // another process, then sees that it has changed.
        bool kept = true;
        if (remember) {
            kept = m_secrets->write(KeyEmail, email);
            kept = m_secrets->write(KeyPassword, password) && kept;
        }
        bool saved = m_secrets->write(KeyToken, token);
        m_keyringKept = saved;
        saved = saved && kept;
        if (!remember && m_secrets->read(KeyEmail) != email) {   // just now, between the look and the write
            m_secrets->remove(KeyToken);
            signOutHere();
            return;
        }
        setStatus(Connected, saved ? QString()
                                   : tr("Signed in, but the keyring did not keep the login; next start asks again."));
        refresh();
    });
}

void AcInfinity::signOut() {
    // The e-mail first: without it another process does not renew the login.
    bool removed = m_secrets->remove(KeyEmail);
    removed = m_secrets->remove(KeyPassword) && removed;
    removed = m_secrets->remove(KeyToken) && removed;
    signOutHere(removed ? QString() : tr("Signed out here, but the keyring did not delete the login."));
}

void AcInfinity::signOutHere(const QString &message) {
    ++m_session;
    m_token.clear();
    m_account.clear();
    m_keyringKept = false;
    m_retriedLogin = false;
    m_portBusy.clear();
    m_portQueued.clear();
    forgetDevices();
    setStatus(SignedOut, message);
}

void AcInfinity::forgetDevices() {
    m_devices.clear();
    m_automations.clear();
    m_portSettings.clear();
    publish();
}

void AcInfinity::refresh() {
    if (m_keyringKept) {
        // The window and the background recorder share the keyring.
        const QString stored = m_secrets->read(KeyToken);
        if (stored.isEmpty()) {
            // Signing out takes the e-mail away first. Where that is still
            // there only the token is gone: another process renewed the login
            // just as it changed. Sign in anew, once.
            const QString email = m_secrets->read(KeyEmail), password = m_secrets->read(KeyPassword);
            if (!m_retriedLogin && !email.isEmpty() && !password.isEmpty()) {
                m_retriedLogin = true;
                ++m_session;
                m_portBusy.clear();
                m_portQueued.clear();
                if (email != m_account)
                    forgetDevices();
                login(email, password, false);
                return;
            }
            if (m_retriedLogin && m_pending > 0)   // that one is on its way
                return;
            signOutHere();
            return;
        }
        if (stored != m_token) {
            // Signed in again elsewhere, maybe with another account: answers
            // to requests with the old token are dropped.
            ++m_session;
            m_portBusy.clear();
            m_portQueued.clear();
            m_token = stored;
            const QString email = m_secrets->read(KeyEmail);
            if (!email.isEmpty() && email != m_account) {
                forgetDevices();
                m_account = email;
                emit statusChanged();
            }
        }
    }
    if (m_token.isEmpty())
        return;
    post("/api/user/devInfoListAll", {{"userId", m_token}}, {}, true,
         [this](const QJsonObject &body, const QString &error) {
        if (!error.isEmpty()) {
            setStatus(Failed, error);
            return;
        }
        if (body.value("code").toInt() != 200) {
            // Most likely the token ran out: sign in again once with the
            // stored login, then give up with a message.
            const QString email = m_secrets->read(KeyEmail), password = m_secrets->read(KeyPassword);
            if (!m_retriedLogin && !email.isEmpty() && !password.isEmpty()) {
                m_retriedLogin = true;
                login(email, password, false);
            } else {
                setStatus(Failed, tr("AC Infinity refused the request (%1). Sign in again.")
                                      .arg(body.value("msg").toString()));
            }
            return;
        }
        QList<Controller> devices;
        QString parseError;
        if (!parseDevices(body, devices, parseError)) {
            setStatus(Failed, tr("Unexpected answer from AC Infinity: %1").arg(parseError));
            return;
        }
        m_retriedLogin = false;
        m_devices = devices;
        m_updated = QDateTime::currentDateTime();
        setStatus(Connected, m_status == Connected ? m_message : QString());
        publish();
        if (!m_airOnly)
            loadPortSettings();
    });
}

void AcInfinity::loadPortSettings() {
    for (const Controller &c : std::as_const(m_devices)) {
        const QString controllerId = c.id;
        post("/api/version=2.0/dev/getGroups", {}, {{"devId", controllerId}}, true,
             [this, controllerId](const QJsonObject &body, const QString &error) {
            QList<Automation> list;
            if (error.isEmpty() && body.value("code").toInt() == 200 && parseAutomations(body, list))
                applyAutomations(controllerId, list);
        }, {{"minversion", "3.5"}});
        for (const Port &p : c.ports) {
            const QString id = c.id;
            const int port = p.port;
            post("/api/dev/getdevModeSettingList", {{"devId", id}, {"port", QString::number(port)}}, {}, true,
                 [this, id, port](const QJsonObject &body, const QString &error) {
                const QJsonObject settings = body.value("data").toObject();
                if (error.isEmpty() && body.value("code").toInt() == 200 && hasSettings(settings))
                    applyPortSettings(id, port, settings);
            });
        }
    }
}

void AcInfinity::applyPortSettings(const QString &controllerId, int port, const QJsonObject &settings) {
    const QPair<int, int> value{toInt(settings.value("atType")), toInt(settings.value("onSpead"), -1)};
    const QString key = controllerId + '/' + QString::number(port);
    if (m_portSettings.value(key, {-1, -1}) == value)
        return;
    m_portSettings.insert(key, value);
    publish();
}

void AcInfinity::applyAutomations(const QString &controllerId, const QList<Automation> &list) {
    m_automations.insert(controllerId, list);
    publish();
}

void AcInfinity::setPort(const QString &controllerId, int port, int mode, int onSpeed) {
    if (m_token.isEmpty() || (mode != Off && mode != On && mode != Auto) || onSpeed > 10 || onSpeed < -1)
        return;
    const QString key = controllerId + '/' + QString::number(port);
    if (m_portBusy.contains(key)) {
        m_portQueued.insert(key, {mode, onSpeed});
        return;
    }
    m_portBusy.insert(key);
    // Ends this change and sends the newest waiting one for the same port.
    const auto done = [=](bool ok, const QString &message) {
        m_portBusy.remove(key);
        emit portChanged(ok, message);
        if (m_portQueued.contains(key)) {
            const QPair<int, int> next = m_portQueued.take(key);
            setPort(controllerId, port, next.first, next.second);
        }
    };
    post("/api/dev/getdevModeSettingList", {{"devId", controllerId}, {"port", QString::number(port)}}, {}, true,
         [=](const QJsonObject &body, const QString &error) {
        if (!error.isEmpty() || body.value("code").toInt() != 200) {
            done(false, error.isEmpty() ? tr("AC Infinity refused the request (%1). Sign in again.")
                                              .arg(body.value("msg").toString())
                                        : error);
            return;
        }
        const QJsonObject settings = body.value("data").toObject();
        // Every field goes back with the change; from an empty answer they
        // would all go back as 0 and wipe the port's settings.
        if (!hasSettings(settings)) {
            done(false, tr("AC Infinity sent no settings for this port; nothing was changed."));
            return;
        }
        post("/api/dev/addDevMode", {}, modeQuery(settings, controllerId, port, mode, onSpeed), true,
             [=](const QJsonObject &answer, const QString &sendError) {
            const bool ok = sendError.isEmpty() && answer.value("code").toInt() == 200;
            if (ok) {
                QJsonObject next = settings;
                next.insert("atType", mode);
                if (onSpeed >= 0)
                    next.insert("onSpead", onSpeed);
                applyPortSettings(controllerId, port, next);
                // The controller reports the new speed a moment later.
                QTimer::singleShot(3000, this, &AcInfinity::refresh);
            }
            done(ok, ok ? QString()
                        : !sendError.isEmpty() ? sendError
                        : tr("AC Infinity refused the request (%1). Sign in again.")
                              .arg(answer.value("msg").toString()));
        });
    });
}

int AcInfinity::tentDevice() const {
    QVariantList list;
    for (const Controller &c : m_devices)
        list << QVariantMap{{"online", c.online}, {"temperature", c.temperature}};
    return tentController(list);
}

void AcInfinity::setPastRuns(const QMap<int, LastRun> &runs) {
    // Only a run of another speed can change the warning; its time alone
    // moves on with every sample.
    bool changed = runs.size() != m_pastRuns.size();
    for (auto it = runs.cbegin(); !changed && it != runs.cend(); ++it)
        changed = m_pastRuns.value(it.key()).speed != it->speed;
    m_pastRuns = runs;
    if (changed && !m_devices.isEmpty())
        publish();
}

void AcInfinity::publish() {
    QVariantList list;
    const QDateTime now = QDateTime::currentDateTime();
    m_lightDrop.clear();
    const auto newRun = [](const LastRun &before, const QDateTime &at) {
        return !before.seen.isValid() || before.seen.secsTo(at) >= NewRunSecs;
    };
    const int tent = tentDevice();
    for (const Controller &c : std::as_const(m_devices)) {
        QVariantList ports;
        for (const Port &p : c.ports) {
            // The highest speed of the port's latest run (a gap of two hours
            // starts a new run), what a lamp ran at last night.
            const QString key = c.id + '/' + QString::number(p.port);
            if (p.online && p.speed > 0) {
                LastRun &run = m_lastRun[key];
                if (newRun(run, now))
                    run = {p.speed, now, now};
                run.speed = std::max(run.speed, p.speed);
                run.seen = now;
            }
            LastRun run = m_lastRun.value(key);
            // What the history knows from before this process started: a later
            // run, or an earlier part of the same one.
            if (tent >= 0 && c.id == m_devices[tent].id && m_pastRuns.contains(p.port)) {
                const LastRun past = m_pastRuns.value(p.port);
                if (!run.seen.isValid() || past.seen.secsTo(run.start) < NewRunSecs) {
                    const bool same = run.seen.isValid() && run.seen.secsTo(past.start) < NewRunSecs;
                    run.speed = same ? std::max(run.speed, past.speed) : past.speed;
                    run.seen = same ? std::max(run.seen, past.seen) : past.seen;
                }
            }
            const int lastSpeed = run.seen.isValid() && run.seen.secsTo(now) < 20 * 3600 ? run.speed : -1;
            // Only the tent's lamps: a fan may well have a slower weekend.
            const bool lamp = tent >= 0 && c.id == m_devices[tent].id
                && std::find(std::begin(Light::LampPorts), std::end(Light::LampPorts), p.port) != std::end(Light::LampPorts);
            const SpeedDrop drop = lamp ? nextSpeedDrop(m_automations.value(c.id), p.port, now, lastSpeed) : SpeedDrop{};
            if (drop.at.isValid() && (m_lightDrop.isEmpty() || drop.at < m_lightDrop.value("at").toDateTime()))
                m_lightDrop = {{"at", drop.at}, {"from", drop.from}, {"to", drop.to}, {"port", p.port},
                               {"controller", c.id}};
            const QPair<int, int> s = m_portSettings.value(c.id + '/' + QString::number(p.port), {-1, -1});
            QVariantList automations;
            for (const Automation &a : m_automations.value(c.id)) {
                if (!a.groupOn || p.port < 1 || p.port > 30 || !(a.ports & (1 << (p.port - 1))))
                    continue;
                automations << QVariantMap{
                    {"group", a.group}, {"begin", a.begin}, {"end", a.end}, {"allDay", a.allDay},
                    {"everyDay", a.everyDay}, {"days", a.days}, {"mode", a.mode}, {"running", a.running},
                    {"onSpeed", a.onSpeed}, {"offSpeed", a.offSpeed},
                    {"targetTemp", a.targetTemp}, {"targetHumidity", a.targetHumidity},
                    {"tempAbove", a.tempAbove}, {"tempBelow", a.tempBelow},
                    {"humidityAbove", a.humidityAbove}, {"humidityBelow", a.humidityBelow},
                    {"vpdAbove", a.vpdAbove}, {"vpdBelow", a.vpdBelow}};
            }
            ports << QVariantMap{{"port", p.port}, {"name", p.name}, {"speed", p.speed}, {"online", p.online},
                                 {"state", p.state}, {"automation", p.automation}, {"automations", automations},
                                 {"mode", s.first}, {"onSpeed", s.second}};
        }
        list << QVariantMap{{"id", c.id}, {"name", c.name}, {"type", c.type}, {"online", c.online},
                            {"automationsKnown", m_automations.contains(c.id)},
                            {"temperature", c.temperature}, {"humidity", c.humidity}, {"vpd", c.vpd},
                            {"ports", ports}};
    }
    m_controllers = list;
    emit controllersChanged();
}
