#include "ecowitt.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUrl>
#include <algorithm>

#include "net.h"

// More than a gateway ever answers.
static constexpr qint64 MostBytes = 1024 * 1024;

namespace EcowittApi {

namespace {
QString text(const QJsonValue &value) {
    if (value.isString())
        return value.toString();
    if (value.isDouble())
        return QString::number(value.toDouble());
    return {};
}
}

bool parseSoil(const QJsonObject &live, QList<Soil> &out) {
    out.clear();
    const QJsonValue soil = live.value("ch_soil");
    if (!soil.isArray())
        return live.contains("common_list");   // a gateway without soil sensors
    for (const QJsonValue &entry : soil.toArray()) {
        const QJsonObject o = entry.toObject();
        Soil s;
        bool ok = false;
        s.channel = text(o.value("channel")).toInt(&ok);
        if (!ok || s.channel <= 0)
            continue;
        s.name = o.value("name").toString();
        QString humidity = text(o.value("humidity")).trimmed();
        humidity.remove('%');
        const double moisture = humidity.trimmed().toDouble(&ok);
        if (ok && moisture >= 0 && moisture <= 100)
            s.moisture = moisture;
        s.battery = text(o.value("battery"));
        out << s;
    }
    std::sort(out.begin(), out.end(), [](const Soil &a, const Soil &b) { return a.channel < b.channel; });
    return true;
}

Battery batteryState(const QString &reported, bool bars) {
    bool ok = false;
    const int value = reported.trimmed().toInt(&ok);
    if (!ok || value < 0 || value > 5)
        return BatteryUnknown;
    return value == 1 || (value == 0 && bars) ? BatteryLow : value == 2 ? BatteryFair : BatteryGood;
}

void parseRoom(const QJsonObject &live, double &temperature, double &humidity) {
    temperature = qQNaN();
    humidity = qQNaN();
    const QJsonObject o = live.value("wh25").toArray().first().toObject();
    bool ok = false;
    const double t = text(o.value("intemp")).trimmed().toDouble(&ok);
    if (ok) {
        const QString unit = o.value("unit").toString().trimmed().toUpper();
        temperature = unit.startsWith("F") || unit.endsWith("F") ? (t - 32) * 5 / 9 : t;
    }
    QString h = text(o.value("inhumi")).trimmed();
    h.remove('%');
    const double rh = h.trimmed().toDouble(&ok);
    if (ok && rh >= 0 && rh <= 100)
        humidity = rh;
}

bool looksLikeGateway(const QJsonObject &live) {
    return live.contains("common_list") || live.contains("ch_soil") || live.contains("wh25");
}

}

using namespace EcowittApi;

Ecowitt::Ecowitt(const QString &settingsPath, QObject *parent)
    : QObject(parent),
      m_path(settingsPath.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/calmag/sensors.json"
                 : settingsPath) {
    m_poll.setInterval(60000);
    connect(&m_poll, &QTimer::timeout, this, [this] {
        if (!searching())   // a failure would end the search's message
            fetch(true);
    });
    readSettings(false);
}

void Ecowitt::readSettings(bool onlyIfChanged) {
    const QFileInfo info(m_path);
    const QDateTime time = info.exists() ? info.lastModified() : QDateTime();
    const qint64 size = info.exists() ? info.size() : -1;
    if (onlyIfChanged && time == m_fileTime && size == m_fileSize)
        return;
    m_fileTime = time;
    m_fileSize = size;
    QJsonObject saved;
    QFile file(m_path);
    if (file.open(QIODevice::ReadOnly))
        saved = QJsonDocument::fromJson(file.readAll()).object();
    const QString host = saved.value("ecowittHost").toString().trimmed();
    const bool same = host == m_host;
    m_host = host;
    setBarsHost(saved.value("ecowittBars").toString());
    if (same)
        return;
    if (onlyIfChanged) {
        emit hostChanged();
        forgetReadings();
    }
}

void Ecowitt::setPollInterval(int msec) {
    m_poll.stop();
    m_poll.setInterval(qMax(0, msec));
}

void Ecowitt::setStatus(Status status, const QString &message) {
    // Goes on after a failure, so the readings come back by themselves.
    if ((status == Connected || (status == Failed && !m_host.isEmpty())) && m_poll.interval() > 0 && !m_poll.isActive())
        m_poll.start();
    if (status == NotSet)
        m_poll.stop();
    if (status == m_status && message == m_message)
        return;
    m_status = status;
    m_message = message;
    emit statusChanged();
}

void Ecowitt::setHost(const QString &host) {
    // Also as copied from a browser: "http://…/".
    QString h = host.trimmed();
    if (h.startsWith("http://", Qt::CaseInsensitive))
        h.remove(0, 7);
    while (h.endsWith('/'))
        h.chop(1);
    if (h == m_host)
        return;
    m_host = h;
    emit hostChanged();
    save();
    forgetReadings();
    if (m_host.isEmpty())
        setStatus(NotSet, {});
    else
        refresh();
}

void Ecowitt::setBarsHost(const QString &host) {
    if (!host.isEmpty() && m_barsHost != m_host)   // what is known of this one stays
        m_barsHost = host;
}

void Ecowitt::useFound(const QString &host) {
    if (host.trimmed() == m_host)
        refresh();
    else
        setHost(host);
}

void Ecowitt::forgetReadings() {
    m_channels.clear();
    m_roomTemperature = m_roomHumidity = qQNaN();
    m_updated = QDateTime();
    emit channelsChanged();
}

void Ecowitt::save() {
    if (m_readOnly)
        return;
    QJsonObject object;
    QFile file(m_path);
    if (file.open(QIODevice::ReadOnly))
        object = QJsonDocument::fromJson(file.readAll()).object();
    file.close();
    setBarsHost(object.value("ecowittBars").toString());   // another process may know more
    object.insert("ecowittHost", m_host);
    if (!m_barsHost.isEmpty())
        object.insert("ecowittBars", m_barsHost);
    QDir().mkpath(QFileInfo(m_path).absolutePath());
    QSaveFile out(m_path);
    if (out.open(QIODevice::WriteOnly)) {
        out.write(QJsonDocument(object).toJson());
        // The next refresh reads the file back: another process may have
        // saved right after this one, and its address then wins.
        if (out.commit()) {
            m_fileTime = QDateTime();
            m_fileSize = -1;
        }
    }
}

void Ecowitt::refresh() { fetch(false); }

void Ecowitt::fetch(bool quiet) {
    readSettings(true);
    if (m_host.isEmpty()) {
        setStatus(NotSet, {});
        return;
    }
    // A name or an address, maybe with a port; nothing that leads elsewhere.
    static const QRegularExpression plain("^[A-Za-z0-9]([A-Za-z0-9.-]*[A-Za-z0-9])?(:[0-9]{1,5})?$");
    if (!plain.match(m_host).hasMatch()) {
        setStatus(Failed, tr("%1 is not the address of a gateway.").arg(m_host));
        return;
    }
    if (m_status != Connected && !(quiet && m_status == Failed))
        setStatus(Connecting, tr("Asking the gateway …"));
    QNetworkRequest request(QUrl("http://" + m_host + "/get_livedata_info"));
    request.setTransferTimeout(8000);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    QNetworkReply *reply = m_network.get(request);
    Net::limit(reply, MostBytes, 15000);
    const QString asked = m_host;
    connect(reply, &QNetworkReply::finished, this, [this, reply, asked] {
        reply->deleteLater();
        if (asked != m_host)
            return;
        if (reply->error() != QNetworkReply::NoError) {
            setStatus(Failed, tr("The gateway at %1 does not answer (%2).").arg(m_host, Net::reason(reply)));
            return;
        }
        const QJsonObject live = QJsonDocument::fromJson(reply->readAll()).object();
        QList<Soil> soil;
        if (!looksLikeGateway(live) || !parseSoil(live, soil)) {
            setStatus(Failed, tr("%1 answers, but not like an Ecowitt gateway.").arg(m_host));
            return;
        }
        // A flag is never more than 1. Kept, as later answers may not show it.
        if (m_barsHost != m_host
            && std::any_of(soil.cbegin(), soil.cend(), [](const Soil &s) { return s.battery.trimmed().toInt() > 1; })) {
            readSettings(true);
            if (asked != m_host)   // another process has just saved another gateway
                return;
            m_barsHost = m_host;
            save();
        }
        QVariantList list;
        for (const Soil &s : soil)
            list << QVariantMap{{"channel", s.channel}, {"name", s.name}, {"moisture", s.moisture},
                                {"battery", s.battery}, {"batteryState", int(batteryState(s.battery, m_barsHost == m_host))}};
        m_channels = list;
        parseRoom(live, m_roomTemperature, m_roomHumidity);
        m_updated = QDateTime::currentDateTime();
        emit channelsChanged();
        setStatus(Connected, soil.isEmpty() ? tr("Gateway found, but it reports no soil sensors.") : QString());
    });
}

bool Ecowitt::homeNetwork(const QString &name, bool pointToPoint) {
    static const QRegularExpression inner("^(docker|br-[0-9a-f]{12}$|veth|virbr|vmnet|vboxnet|podman|cni|lxcbr|lxdbr|incusbr|waydroid|tap|tun|wg|tailscale|zt)");
    return !pointToPoint && !inner.match(name).hasMatch();
}

void Ecowitt::search() {
    if (m_searching > 0)
        return;
    m_found = false;
    QList<QHostAddress> targets;
    for (const QNetworkInterface &iface : QNetworkInterface::allInterfaces()) {
        if (!(iface.flags() & QNetworkInterface::IsUp) || (iface.flags() & QNetworkInterface::IsLoopBack)
            || !homeNetwork(iface.name(), iface.flags() & QNetworkInterface::IsPointToPoint))
            continue;
        for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || !ip.isPrivateUse())
                continue;
            // Only the own /24, even in larger networks: 254 short requests.
            const quint32 base = ip.toIPv4Address() & 0xFFFFFF00u;
            for (quint32 i = 1; i < 255; ++i)
                if (base + i != ip.toIPv4Address())
                    targets << QHostAddress(base + i);
        }
    }
    if (targets.isEmpty()) {
        setStatus(Failed, tr("No home network found to search."));
        return;
    }
    setStatus(Connecting, tr("Searching the home network …"));
    m_searching = int(targets.size());
    emit searchingChanged();
    for (const QHostAddress &address : std::as_const(targets)) {
        QNetworkRequest request(QUrl("http://" + address.toString() + "/get_livedata_info"));
        request.setTransferTimeout(2500);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
        QNetworkReply *reply = m_network.get(request);
        Net::limit(reply, MostBytes, 5000);
        const QString host = address.toString();
        connect(reply, &QNetworkReply::finished, this, [this, reply, host] {
            reply->deleteLater();
            if (!m_found && reply->error() == QNetworkReply::NoError
                && looksLikeGateway(QJsonDocument::fromJson(reply->readAll()).object())) {
                m_found = true;
                useFound(host);
            }
            if (--m_searching == 0) {
                emit searchingChanged();
                if (!m_found)
                    setStatus(Failed, tr("No Ecowitt gateway found on the home network. Enter its address."));
            }
        });
    }
}
