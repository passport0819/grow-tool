#pragma once

#include <QHash>
#include <QMap>
#include <optional>
#include <QObject>
#include <QSet>
#include <QVariantList>
#include <functional>

#include "settingsfile.h"

// Tells the user when something in the tent needs a look: too warm, too cold
// or too humid, no readings any more, soil that is dry enough to water, or a
// soil sensor whose battery is low.
// check() is called every five minutes by the process that records.
class Alerts : public QObject {
    Q_OBJECT
    // Notices about the air, missing readings and sensor batteries; the soil
    // has its own values, and a pot with one also tells of its battery.
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(double tooWarm READ tooWarm WRITE setTooWarm NOTIFY changed)    // °C
    Q_PROPERTY(double tooCold READ tooCold WRITE setTooCold NOTIFY changed)    // °C
    Q_PROPERTY(double tooHumid READ tooHumid WRITE setTooHumid NOTIFY changed) // %
    // {"<channel>": %}: below this the soil wants water; channels without
    // an entry are not watched.
    Q_PROPERTY(QVariantMap soilBelow READ soilBelow NOTIFY changed)
    // Which kinds of notices are wanted: {warm, cold, humid, missing, soil}.
    // The desktop has one switch for the first four (enabled); the phone has
    // one for each.
    Q_PROPERTY(QVariantMap watched READ watched NOTIFY changed)
    Q_PROPERTY(QString saveError READ saveError NOTIFY changed)

public:
    // What one check looks at.
    struct Reading {
        // Whether there is a login to the cloud; without one nothing is
        // missing. With one, a controller that has gone from the account is.
        bool expected = false;
        bool offline = false;            // the cloud says the controller is offline
        double temperature = qQNaN();    // NaN: no fresh reading
        double humidity = qQNaN();
        QMap<int, double> soil;          // channel → %, only fresh readings
        QMap<int, QString> soilNames;
        // The cloud did not answer this device: that says nothing about the
        // controller, so nothing counts as missing, nor as back again.
        bool reached = true;
        // Whether a silent soil sensor is worth a notice; not on the phone,
        // which hears them at home only.
        bool soilExpected = true;
        QMap<int, int> soilBattery;      // channel → EcowittApi::Battery, only fresh and known
    };
    // Shows a notice; false when it could not be shown (tried again). key
    // names what it is about ("warm", "soil:1", …): two pots that are dry have
    // the same title but must not replace each other's notice.
    using Sender = std::function<bool(const QString &title, const QString &body, bool urgent, const QString &key)>;

    // Defaults: 15 and 30 °C are where Climate::temperatureAlarm says far off;
    // 80 % is where grey mould can infect (Vpd::moldRisk, University of
    // Kentucky PPFS-GEN-19).
    static constexpr double DefaultWarm = 30, DefaultCold = 15, DefaultHumid = 80;
    // So many checks in a row before a notice: a single odd reading, or the
    // door left open for a moment, is none.
    static constexpr int ChecksOff = 3;      // about a quarter of an hour
    static constexpr int ChecksMissing = 6;  // about half an hour
    // While it stays that way, once a day.
    static constexpr qint64 AgainMs = 24LL * 3600 * 1000;
    // A low battery lasts for weeks: once a week is enough.
    static constexpr qint64 BatteryAgainMs = 7 * AgainMs;

    // settingsPath: empty for ~/.config/calmag/alerts.json. statePath: the
    // notices sent, so a restart does not repeat them; empty for
    // alerts-sent.json in the data folder.
    explicit Alerts(const QString &settingsPath = {}, const QString &statePath = {}, QObject *parent = nullptr);
    ~Alerts() override;

    bool enabled() const { return m_enabled; }
    double tooWarm() const { return m_warm; }
    double tooCold() const { return m_cold; }
    double tooHumid() const { return m_humid; }
    QVariantMap soilBelow() const;
    QString saveError() const { return m_file.error(); }
    void setEnabled(bool on);
    void setTooWarm(double value);
    void setTooCold(double value);
    void setTooHumid(double value);
    // 0 stops watching the channel.
    Q_INVOKABLE void setSoilBelow(int channel, double percent);
    bool watches(const QString &kind) const;
    // Any kind that needs the cloud.
    bool watchesAir() const;
    QVariantMap watched() const;
    // Switching one of the air's on while enabled is off leaves the others off.
    Q_INVOKABLE void setWatched(const QString &kind, bool on);

    void setSender(const Sender &sender) { m_sender = sender; }
    // now is for tests.
    void check(const Reading &reading, qint64 now = 0);
    // The same for whoever does not look every five minutes but knows how it
    // was meanwhile: past are the readings before now, five minutes apart and
    // oldest first. They count as checks but bring no notice themselves, and
    // what they say of the time before a notice does not take it back.
    void catchUp(const QList<QPair<qint64, Reading>> &past, const Reading &reading, qint64 now);
    // Whether the air or the controller is not as it should be right now, so
    // that it matters since when.
    bool airIsOff(const Reading &reading) const;
    // Something planned that is due. key: what it is and for which day.
    struct Reminder { QString key, title, body; };
    // Shows each of them once, also over a restart. Those not in the list any
    // more are forgotten. now is for tests.
    void remind(const QList<Reminder> &reminders, qint64 now = 0);
    // Another gateway: its sensors have the same channels, but nothing that was
    // seen or told of the ones before is about them. The pots' limits stay.
    void forgetSoil();
    // The keys of what is wrong right now ("warm", "soil:1", …).
    QStringList current() const;

    Q_INVOKABLE bool save();
    // Writes at once what still waits to settle.
    void flush();

signals:
    void changed();

private:
    struct State {
        int checks = 0;      // in a row
        qint64 sent = 0;     // when the last notice went out, 0 for none
    };
    // One condition: on now, over (the value is safely back), or in between.
    void see(const QString &key, bool on, bool over, int checks, qint64 now,
             const QString &title, const QString &body, bool urgent, qint64 again = AgainMs);
    void apply(const QJsonObject &object);
    void set(const char *key, double &field, double value, double low, double high);
    // The notices sent, as the file has them: key → when.
    std::optional<QMap<QString, qint64>> readSent() const;
    // Takes over what another process that recorded meanwhile has sent.
    void syncSent();
    void writeState();
    static QMap<QString, qint64> sentOf(const QHash<QString, State> &state);

    bool m_enabled = true;
    QSet<QString> m_muted;     // kinds switched off one by one
    bool m_catchingUp = false;
    double m_warm = DefaultWarm, m_cold = DefaultCold, m_humid = DefaultHumid;
    QMap<int, double> m_soil;
    QHash<QString, State> m_state;
    QString m_statePath;
    qint64 m_lastCheck = 0;
    QMap<QString, qint64> m_onDisk;   // as last read or written
    Sender m_sender;
    SettingsFile m_file;
};
