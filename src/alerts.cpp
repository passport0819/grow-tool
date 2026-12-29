#include "alerts.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

#include "ecowitt.h"
#include "history.h"
#include "platform.h"

Alerts::Alerts(const QString &settingsPath, const QString &statePath, QObject *parent)
    : QObject(parent),
      m_statePath(statePath.isEmpty() ? Platform::dataDirectory() + "/alerts-sent.json" : statePath),
      m_file(settingsPath.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/calmag/alerts.json"
                 : settingsPath) {
    connect(&m_file, &SettingsFile::saveDue, this, &Alerts::save);
    connect(&m_file, &SettingsFile::changedOutside, this, &Alerts::apply);
    apply(m_file.read());
    syncSent();
}

Alerts::~Alerts() { flush(); }

void Alerts::flush() {
    if (m_file.pending())
        save();
}

namespace {
const QStringList AirKinds{"warm", "cold", "humid", "missing"};
}

bool Alerts::watches(const QString &kind) const {
    return !m_muted.contains(kind) && (m_enabled || !AirKinds.contains(kind));
}

bool Alerts::watchesAir() const {
    return std::any_of(AirKinds.cbegin(), AirKinds.cend(), [this](const QString &kind) { return watches(kind); });
}

QVariantMap Alerts::watched() const {
    QVariantMap out{{"soil", watches("soil")}};
    for (const QString &kind : AirKinds)
        out.insert(kind, watches(kind));
    return out;
}

void Alerts::setWatched(const QString &kind, bool on) {
    if (on == watches(kind) || (kind != "soil" && !AirKinds.contains(kind)))
        return;
    if (on && !m_enabled && AirKinds.contains(kind)) {
        m_enabled = true;
        m_muted.unite(QSet<QString>(AirKinds.cbegin(), AirKinds.cend()));
        m_file.touch("enabled");
    }
    if (on)
        m_muted.remove(kind);
    else
        m_muted.insert(kind);
    m_file.touch("muted");
    emit changed();
}

void Alerts::setEnabled(bool on) {
    if (on == m_enabled)
        return;
    m_enabled = on;
    m_file.touch("enabled");
    emit changed();
}

void Alerts::set(const char *key, double &field, double value, double low, double high) {
    if (!std::isfinite(value))
        return;
    value = std::clamp(value, low, high);
    if (value == field)
        return;
    field = value;
    m_file.touch(key);
    emit changed();
}

void Alerts::setTooWarm(double value) { set("tooWarm", m_warm, value, 0, 60); }
void Alerts::setTooCold(double value) { set("tooCold", m_cold, value, -20, 40); }
void Alerts::setTooHumid(double value) { set("tooHumid", m_humid, value, 0, 100); }

QVariantMap Alerts::soilBelow() const {
    QVariantMap out;
    for (auto it = m_soil.cbegin(); it != m_soil.cend(); ++it)
        out.insert(QString::number(it.key()), it.value());
    return out;
}

void Alerts::setSoilBelow(int channel, double percent) {
    if (!std::isfinite(percent) || channel <= 0)
        return;
    percent = std::clamp(percent, 0.0, 100.0);
    if (m_soil.value(channel, 0) == percent)
        return;
    if (percent > 0)
        m_soil.insert(channel, percent);
    else
        m_soil.remove(channel);
    m_file.touch("soilBelow");
    emit changed();
}

QStringList Alerts::current() const {
    QStringList keys;
    for (auto it = m_state.cbegin(); it != m_state.cend(); ++it)
        if (it->checks > 0 || it->sent > 0)
            keys << it.key();
    keys.sort();
    return keys;
}

void Alerts::see(const QString &key, bool on, bool over, int checks, qint64 now,
                 const QString &title, const QString &body, bool urgent, qint64 again) {
    const auto known = m_state.constFind(key);
    if (over) {
        if (!m_catchingUp || known == m_state.constEnd() || known->sent <= now)
            m_state.remove(key);
        return;
    }
    if (!on) {
        // Back, but only just: a notice already sent still counts, a count
        // that had only begun does not.
        if (known != m_state.constEnd() && known->sent == 0)
            m_state.remove(key);
        return;
    }
    State &state = m_state[key];
    ++state.checks;
    // A time ahead of now comes from a clock that was wrong.
    const bool sentLately = state.sent > 0 && state.sent <= now && now - state.sent < again;
    if (state.checks < checks || sentLately || m_catchingUp)
        return;
    if (m_sender && m_sender(title, body, urgent, key))
        state.sent = now;
}

void Alerts::catchUp(const QList<QPair<qint64, Reading>> &past, const Reading &reading, qint64 now) {
    m_catchingUp = true;
    for (const auto &[time, then] : past)
        check(then, time);
    m_catchingUp = false;
    check(reading, now);
}

void Alerts::forgetSoil() {
    syncSent();   // so that the next check does not bring them back from the file
    m_state.removeIf([](const auto &entry) { return entry.key().startsWith("soil") || entry.key().startsWith("battery:"); });
    if (sentOf(m_state) != m_onDisk)
        writeState();
}

bool Alerts::airIsOff(const Reading &r) const {
    // Comparisons with a missing value are false.
    return (watches("warm") && r.temperature > m_warm) || (watches("cold") && r.temperature < m_cold)
        || (watches("humid") && r.humidity > m_humid)
        || (watches("missing") && r.reached && r.expected && !std::isfinite(r.temperature));
}

void Alerts::check(const Reading &r, qint64 now) {
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    syncSent();
    // Checks in a row are only those that followed each other: after a pause
    // (asleep, or another process recorded) what had begun begins anew.
    if (now < m_lastCheck || now - m_lastCheck > 3 * History::SpacingMs)
        m_state.removeIf([](const auto &entry) { return entry.value().sent == 0; });
    m_lastCheck = now;
    const QLocale locale;
    const auto number = [&locale](double value, int decimals) { return locale.toString(value, 'f', decimals); };

    for (const QString &kind : AirKinds)
        if (!watches(kind))
            m_state.remove(kind);
    // Without a reading nothing is known about the air: the counts stay.
    if (std::isfinite(r.temperature)) {
        if (watches("warm"))
            see("warm", r.temperature > m_warm, r.temperature <= m_warm - 0.5, ChecksOff, now, tr("Too warm in the tent"),
                tr("%1 °C, above your %2 °C.").arg(number(r.temperature, 1), number(m_warm, 1)), true);
        if (watches("cold"))
            see("cold", r.temperature < m_cold, r.temperature >= m_cold + 0.5, ChecksOff, now, tr("Too cold in the tent"),
                tr("%1 °C, below your %2 °C.").arg(number(r.temperature, 1), number(m_cold, 1)), true);
    }
    if (std::isfinite(r.humidity) && watches("humid"))
        see("humid", r.humidity > m_humid, r.humidity <= m_humid - 2, ChecksOff, now, tr("Too humid in the tent"),
            tr("%1 % humidity, above your %2 %.").arg(number(r.humidity, 0), number(m_humid, 0)), true);
    if (r.reached && watches("missing")) {
        const bool missing = r.expected && !std::isfinite(r.temperature);
        see("missing", missing, !missing, ChecksMissing, now,
            r.offline ? tr("Tent controller offline") : tr("No readings from the tent"),
            r.offline ? tr("The AC Infinity cloud has not heard from the controller for about half an hour.")
                      : tr("For about half an hour nothing has come from the AC Infinity cloud."), true);
    }

    // Channels no longer watched forget their notices.
    m_state.removeIf([this](const auto &entry) {
        return entry.key().startsWith("soil") && (!watches("soil") || !m_soil.contains(entry.key().section(':', 1).toInt()));
    });
    for (auto it = m_soil.cbegin(); it != m_soil.cend() && watches("soil"); ++it) {
        const QString channel = QString::number(it.key());
        const QString name = r.soilNames.value(it.key()).isEmpty() ? tr("Channel %1").arg(channel) : r.soilNames.value(it.key());
        const double moisture = r.soil.value(it.key(), qQNaN());
        const bool silent = !std::isfinite(moisture);
        if (r.soilExpected)
            see("soilSilent:" + channel, silent, !silent, ChecksMissing, now, tr("No soil readings"),
                tr("%1 has sent nothing for about half an hour.").arg(name), false);
        if (!silent)
            see("soil:" + channel, moisture < it.value(), moisture >= it.value() + 3, ChecksOff, now, tr("Time to water"),
                tr("%1: %2 % soil moisture, below your %3 %.").arg(name, number(moisture, 0), number(it.value(), 0)), false);
    }

    // The batteries of the sensors: with the switch, or where the pot is
    // watched anyway. What is not known now, or neither good nor low, leaves
    // the count as it is.
    const auto told = [this](int channel) { return m_enabled || m_soil.contains(channel); };
    m_state.removeIf([&told](const auto &entry) {
        return entry.key().startsWith("battery:") && !told(entry.key().section(':', 1).toInt());
    });
    for (auto it = r.soilBattery.cbegin(); it != r.soilBattery.cend(); ++it) {
        if (!told(it.key()) || it.value() == EcowittApi::BatteryFair)
            continue;
        const QString channel = QString::number(it.key());
        const QString name = r.soilNames.value(it.key()).isEmpty() ? tr("Channel %1").arg(channel) : r.soilNames.value(it.key());
        see("battery:" + channel, it.value() == EcowittApi::BatteryLow, it.value() == EcowittApi::BatteryGood, ChecksMissing, now,
            tr("Soil sensor: battery low"), tr("%1: change the battery soon, or its readings will stop.").arg(name), false,
            BatteryAgainMs);
    }

    if (!m_catchingUp && sentOf(m_state) != m_onDisk)   // also what could not be written before
        writeState();
}

QMap<QString, qint64> Alerts::sentOf(const QHash<QString, State> &state) {
    QMap<QString, qint64> out;
    for (auto it = state.cbegin(); it != state.cend(); ++it)
        if (it->sent > 0)
            out.insert(it.key(), it->sent);
    return out;
}

void Alerts::remind(const QList<Reminder> &reminders, qint64 now) {
    if (now == 0)
        now = QDateTime::currentMSecsSinceEpoch();
    syncSent();
    QStringList keys;
    for (const Reminder &r : reminders) {
        const QString key = "care:" + r.key;
        keys << key;
        if (m_state.value(key).sent == 0 && m_sender && m_sender(r.title, r.body, false, key))
            m_state[key].sent = now;
    }
    // Forgotten only when others are due: an empty list is also what the
    // hours before nine give, and those must not repeat yesterday's notice.
    if (!keys.isEmpty())
        m_state.removeIf([&keys](const auto &entry) { return entry.key().startsWith("care:") && !keys.contains(entry.key()); });
    if (sentOf(m_state) != m_onDisk)   // also what could not be written before
        writeState();
}

// Nothing when the file is there but cannot be read or is damaged.
std::optional<QMap<QString, qint64>> Alerts::readSent() const {
    QMap<QString, qint64> sent;
    QFile file(m_statePath);
    if (!file.exists())
        return sent;
    if (!file.open(QIODevice::ReadOnly))
        return std::nullopt;
    const QJsonDocument document = QJsonDocument::fromJson(file.readAll());
    if (!document.isObject())
        return std::nullopt;
    const QJsonObject o = document.object();
    for (auto it = o.begin(); it != o.end(); ++it) {
        if (!it.value().isDouble())
            return std::nullopt;
        if (it.value().toDouble() > 0)
            sent.insert(it.key(), qint64(it.value().toDouble()));
    }
    return sent;
}

void Alerts::syncSent() {
    const std::optional<QMap<QString, qint64>> read = readSent();
    if (!read)
        return;   // says nothing about what was sent
    const QMap<QString, qint64> disk = *read;
    // Only what someone else changed: a file that could not be written here
    // must not make this process forget what it has sent.
    if (disk == m_onDisk)
        return;
    m_onDisk = disk;
    for (auto it = m_state.begin(); it != m_state.end(); ++it) {
        // Over, says the other one: what comes now begins anew.
        if (it->sent > 0 && !disk.contains(it.key()))
            it->checks = 0;
        it->sent = 0;
    }
    for (auto it = disk.cbegin(); it != disk.cend(); ++it)
        m_state[it.key()].sent = it.value();
    m_state.removeIf([](const auto &entry) { return entry.value().sent == 0 && entry.value().checks == 0; });
}

void Alerts::writeState() {
    QJsonObject o;
    QMap<QString, qint64> sent;
    for (auto it = m_state.cbegin(); it != m_state.cend(); ++it) {
        if (it->sent > 0) {
            o.insert(it.key(), it->sent);
            sent.insert(it.key(), it->sent);
        }
    }
    QDir().mkpath(QFileInfo(m_statePath).absolutePath());
    QSaveFile file(m_statePath);
    if (!file.open(QIODevice::WriteOnly) || file.write(QJsonDocument(o).toJson()) < 0 || !file.commit()) {
        qWarning("calmag: cannot write %s", qPrintable(m_statePath));
        return;
    }
    m_onDisk = sent;
}

void Alerts::apply(const QJsonObject &o) {
    const auto number = [&](const char *key, double &field, double low, double high) {
        const QJsonValue value = o.value(QLatin1String(key));
        if (!m_file.changedHere(key) && value.isDouble())
            field = std::clamp(value.toDouble(), low, high);
    };
    if (!m_file.changedHere("enabled"))
        m_enabled = o.value("enabled").toBool(m_enabled);
    if (!m_file.changedHere("muted") && o.value("muted").isArray()) {
        m_muted.clear();
        for (const QJsonValue &kind : o.value("muted").toArray())
            m_muted.insert(kind.toString());
    }
    number("tooWarm", m_warm, 0, 60);
    number("tooCold", m_cold, -20, 40);
    number("tooHumid", m_humid, 0, 100);
    if (!m_file.changedHere("soilBelow") && o.value("soilBelow").isObject()) {
        m_soil.clear();
        const QJsonObject soil = o.value("soilBelow").toObject();
        for (auto it = soil.begin(); it != soil.end(); ++it)
            if (it.key().toInt() > 0 && it.value().toDouble() > 0)
                m_soil.insert(it.key().toInt(), std::min(100.0, it.value().toDouble()));
    }
    emit changed();
}

bool Alerts::save() {
    const bool ok = m_file.save([this] {
        QStringList muted(m_muted.cbegin(), m_muted.cend());
        muted.sort();
        return QJsonObject{{"enabled", m_enabled}, {"muted", QJsonArray::fromStringList(muted)}, {"tooWarm", m_warm}, {"tooCold", m_cold}, {"tooHumid", m_humid},
                           {"soilBelow", QJsonObject::fromVariantMap(soilBelow())}};
    });
    emit changed();   // saveError
    return ok;
}
