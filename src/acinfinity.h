#pragma once

#include <QDateTime>
#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QMap>
#include <QNetworkAccessManager>
#include <QObject>
#include <QSet>
#include <QPointer>
#include <QTimer>
#include <QPair>
#include <QVariantList>
#include <functional>

class QNetworkReply;
class SecretStore;

// The AC Infinity cloud ("UIS"), as its phone app uses it. There is no public
// API; requests and field names follow the open-source Home Assistant
// integration github.com/dalinicus/homeassistant-acinfinity (MIT), read on
// 2026-12-08. Written for the UIS Controller 69 Pro+ (device type 18), which
// is not an "AI" controller there; a 69 Pro reports type 11. The automation list (getGroups) is not in that integration: its
// path and fields were read from the phone app's code and checked against
// what the phone app shows.
namespace AcInfinityApi {

constexpr const char *DefaultHost = "https://www.acinfinityserver.com";

// Port modes ("atType"). The controller has more (timers, cycle, schedule,
// VPD); those show as Other and are left alone unless the user picks one of
// these three.
enum Mode { Off = 1, On = 2, Auto = 3 };

// Form or query fields in the order they are sent.
using Fields = QList<QPair<QString, QString>>;
// application/x-www-form-urlencoded, with every reserved character
// (including "+") percent-encoded.
QByteArray encode(const Fields &fields);

struct Port {
    int port = 0;
    QString name;
    int speed = 0;        // what the device runs at now, 0..10
    bool online = false;
    int state = 0;        // loadState: 1 while the device is powered
    bool automation = false;  // isOpenAutomation: the port is set to ADVANCE (automations) in the AC Infinity app
};

struct Controller {
    QString id;
    QString name;
    int type = 0;
    bool online = false;
    double temperature = qQNaN();   // °C
    double humidity = qQNaN();      // %
    double vpd = qQNaN();           // kPa, as the controller computes it
    QList<Port> ports;
};

// Reads the answer of /api/user/devInfoListAll. Returns false and sets error
// when the answer is not the expected shape.
bool parseDevices(const QJsonObject &body, QList<Controller> &out, QString &error);

// The query for /api/dev/addDevMode: every control field of the port's
// current settings carried over unchanged (as the phone app sends them all),
// with only the mode and, when given, the "on" speed replaced.
Fields modeQuery(const QJsonObject &settings, const QString &controllerId, int port, int mode, int onSpeed);

// One entry of an automation group ("ADVANCE" in the phone app): a time
// window in which the group's ports run one mode.
struct Automation {
    QString group;          // advName
    bool groupOn = false;   // isOn: the group is switched on
    int ports = 0;          // grouptDevType: bit 0 = port 1, bit 1 = port 2, …
    int begin = 0;          // beginTime, minutes after midnight
    int end = 0;            // endTime
    bool allDay = false;    // switchTime bit 7: "Continuous"
    int days = 0x7f;        // switchTime bits 0..6: Monday .. Sunday (as the phone app has them)
    bool everyDay = true;   // all seven set
    int mode = 0;           // AutomationMode
    bool running = false;   // runState: this entry drives the ports now
    int onSpeed = 0;        // highest speed
    int offSpeed = 0;       // lowest speed
    // Conditions, NaN when not switched on. Temperatures °C, humidity %, VPD kPa.
    double targetTemp = qQNaN(), targetHumidity = qQNaN();
    double tempAbove = qQNaN(), tempBelow = qQNaN();
    double humidityAbove = qQNaN(), humidityBelow = qQNaN();
    double vpdAbove = qQNaN(), vpdBelow = qQNaN();
};

// Modes of an automation entry ("currentMode"); not the same numbers as Mode.
// Target is Auto with settingMode 1. Others show as a program.
enum AutomationMode { AutomationOn = 1, AutomationOff = 2, AutomationAuto = 4, AutomationVpd = 6,
                      AutomationTarget = 100 };

// Reads the answer of /api/version=2.0/dev/getGroups.
bool parseAutomations(const QJsonObject &body, QList<Automation> &out);

// Every field of an entry that the phone app sends when it writes one, read
// from its code and tried with a 69 Pro (type 11). The cloud gives back all of them.
const QStringList &entryKeys();
// The query for writing an entry: its entryKeys(), without those that are null.
Fields entryQuery(const QJsonObject &entry);

// A lamp step-up set up as "On" entries limited to weekdays: the same time
// window with a lower speed on the first days and a higher one later. Such a
// plan repeats every week, so it must be set to every day once the step-up
// is done. at: the next moment after now at which the lamp runs at a lower
// speed than before (there the step-up would begin again), with the speeds
// before and after. That is midnight when a night's window reaches into a
// weekday of a lower speed, else the start of a window. lastSpeed: the speed
// the lamp ran at in its latest window, which the next window is compared
// with while the plan has the lamp off; -1 when not known, then the next
// window is taken as it is. Invalid when the port has no "On" entry limited
// to weekdays, or the speed never drops.
struct SpeedDrop {
    QDateTime at;
    int from = 0;
    int to = 0;
};
SpeedDrop nextSpeedDrop(const QList<Automation> &list, int port, const QDateTime &now, int lastSpeed = -1);

// How urgently to remind of a drop: 0 not yet (or past), 1 within two days,
// 2 within one day.
int dropReminder(const QDateTime &at, const QDateTime &now);

// One reading of the controller's history in the cloud, as the phone app's
// charts load it: POST /api/log/dataPage (read from the phone app's code on
// see recording.h).
struct HistoryRow {
    qint64 time = 0;                // ms since the epoch
    double temperature = qQNaN();   // °C
    double humidity = qQNaN();      // %
    double vpd = qQNaN();           // kPa
    QMap<int, int> fans;            // port → speed 0..10
};

// Reads an answer of /api/log/dataPage; rows come newest first.
bool parseHistory(const QJsonObject &body, QList<HistoryRow> &out);

// An answer for the diagnostics file: every "appId" (the access token) blanked out.
QByteArray redactedDump(const QByteArray &raw, bool identity = false);

// Which of the controllers (as AcInfinity::controllers gives them) stands for
// the tent wherever only one can: the first online one that reports a
// temperature, else the first online one, else the first; -1 for none. Air,
// lamps, history and the pages all take the same.
int tentController(const QVariantList &controllers);

// Whether a request to this path leaves the controller as it is: signing in
// and reading. Whatever is not known to do so counts as writing.
bool onlyReads(const QString &path);

// The phone app sends at most 25 characters of the password.
QString loginPassword(const QString &password);

}

// Signs in to the AC Infinity cloud, polls the controllers and switches the
// ports' mode and speed. The e-mail, password and access token live in the
// desktop keyring only.
class AcInfinity : public QObject {
    Q_OBJECT
    Q_PROPERTY(int status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString message READ message NOTIFY statusChanged)
    Q_PROPERTY(QString account READ account NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // [{id, name, type, online, automationsKnown, temperature, humidity, vpd, ports: [{port, name, speed, online, state,
    //   automation, automations: [{group, begin, end, allDay, everyDay, days, mode, running, onSpeed,
    //   offSpeed, targetTemp, …}], mode, onSpeed}]}]
    // automations: the entries of switched-on groups that include the port;
    // they come a moment later than the rest, then automationsKnown is true.
    Q_PROPERTY(QVariantList controllers READ controllers NOTIFY controllersChanged)
    Q_PROPERTY(QDateTime updated READ updated NOTIFY controllersChanged)
    // The controller the pages show (AcInfinityApi::tentController).
    Q_PROPERTY(int tentIndex READ tentIndex NOTIFY controllersChanged)
    // Whether a login is there to sign out of, also while the cloud does not answer.
    Q_PROPERTY(bool hasLogin READ hasLogin NOTIFY statusChanged)
    // The earliest lamp step-up restart of all ports (nextSpeedDrop):
    // {at, from, to, port, controller}, empty when there is none.
    Q_PROPERTY(QVariantMap lightDrop READ lightDrop NOTIFY controllersChanged)

public:
    enum Status { SignedOut = 0, SigningIn = 1, Connected = 2, Failed = 3 };
    Q_ENUM(Status)

    // A port's latest run: its highest speed, and when it was first and last
    // seen running. After NewRunSecs without it a new run begins.
    struct LastRun {
        int speed = 0;
        QDateTime seen, start;
    };
    static constexpr int NewRunSecs = 2 * 3600;

    // host: the API's base URL; tests pass a local server.
    AcInfinity(SecretStore *secrets, const QString &host = AcInfinityApi::DefaultHost,
               QObject *parent = nullptr);

    int status() const { return m_status; }
    QString message() const { return m_message; }
    QString account() const { return m_account; }
    bool busy() const { return m_pending > 0; }
    QVariantList controllers() const { return m_controllers; }
    QDateTime updated() const { return m_updated; }
    QVariantMap lightDrop() const { return m_lightDrop; }
    int tentIndex() const { return AcInfinityApi::tentController(m_controllers); }
    bool hasLogin() const { return !m_token.isEmpty() || !m_account.isEmpty(); }
    // Raised on every sign-out and change of login: requests sent before get
    // no answer any more.
    int session() const { return m_session; }
    // The latest runs of the tent controller's ports from the history, for
    // what this process did not see itself (it started later).
    void setPastRuns(const QMap<int, LastRun> &runs);

    // Lets nothing out that is not known to only read (AcInfinityApi::onlyReads);
    // whoever asks to change something gets an error. For the phone, which
    // must not get into the way of the computer that carries out the plan.
    void setReadOnly(bool on) { m_readOnly = on; }

    // Asks for the controllers and their air only, not for each port's
    // settings and automations: for a short look in the background. Then the
    // history can be loaded of a controller that is offline, too.
    void setAirOnly(bool on) { m_airOnly = on; }

    // Polls this often while signed in; 0 stops polling (tests).
    void setPollInterval(int msec);

    // Uses the login stored in the keyring, if there is one.
    Q_INVOKABLE void start();
    Q_INVOKABLE void signIn(const QString &email, const QString &password);
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void refresh();
    // Loads the cloud's readings of the controller whose air is recorded
    // (the first online one with a temperature) between from and to (ms),
    // page by page, and hands them over oldest first. An error leaves rows
    // with what came before it.
    using HistoryHandler = std::function<void(const QList<AcInfinityApi::HistoryRow> &rows, const QString &error)>;
    void loadHistory(qint64 from, qint64 to, const HistoryHandler &handler);

    // The automation entries as the cloud has them, for writing them back.
    // noConnection: the error is that the cloud was not reached, not that it refused.
    using EntriesHandler = std::function<void(const QJsonArray &entries, const QString &error, bool noConnection)>;
    void readEntries(const QString &controllerId, const EntriesHandler &handler);
    // AddEntry: entry with advName, groupNums and a subNumber that is free in
    // its group (0 begins a group). UpdateEntry: an entry as it was read, with
    // changes; its isOn counts for the whole group. DeleteEntry: this one only.
    // An error is empty when the cloud took it. That is no proof: it also
    // takes entries that overlap others, and then leaves a new one switched
    // off. Read them back.
    enum EntryChange { AddEntry, UpdateEntry, DeleteEntry };
    void writeEntry(const QString &controllerId, EntryChange change, const QJsonObject &entry,
                    const std::function<void(const QString &error)> &handler);

    // mode: AcInfinityApi::Mode; onSpeed 1..10, or -1 to keep it.
    Q_INVOKABLE void setPort(const QString &controllerId, int port, int mode, int onSpeed);

signals:
    void statusChanged();
    void busyChanged();
    void controllersChanged();
    // A port change went through (true) or failed (false), for a short notice.
    void portChanged(bool ok, const QString &message);

private:
    using Handler = std::function<void(const QJsonObject &body, const QString &error)>;
    // form goes in the body; query, when not empty, in the URL (as the phone
    // app sends port changes).
    void post(const QString &path, const AcInfinityApi::Fields &form, const AcInfinityApi::Fields &query,
              bool withToken, const Handler &handler, const AcInfinityApi::Fields &headers = {});
    QString refusal(const QJsonObject &body) const;
    void login(const QString &email, const QString &password, bool remember);
    void setStatus(Status status, const QString &message);
    void loadPortSettings();
    void applyPortSettings(const QString &controllerId, int port, const QJsonObject &settings);
    void applyAutomations(const QString &controllerId, const QList<AcInfinityApi::Automation> &list);
    void publish();
    // AcInfinityApi::tentController for m_devices.
    int tentDevice() const;
    void forgetDevices();
    // Forgets the login in this process only (another one signed out).
    void signOutHere(const QString &message = {});

    SecretStore *m_secrets;
    QString m_host;
    QNetworkAccessManager m_network;
    QTimer m_poll;
    Status m_status = SignedOut;
    QString m_message;
    QString m_account;
    QString m_token;
    int m_pending = 0;
    bool m_readOnly = false;
    bool m_airOnly = false;
    bool m_retriedLogin = false;
    // See session().
    int m_session = 0;
    // The token came from or went into the keyring, so the keyring is the
    // truth: when another process (window or recorder) signs out or in,
    // this one follows at its next refresh.
    bool m_keyringKept = false;
    // Port changes run one at a time per "controllerId/port"; a newer wish
    // waits (and replaces an older waiting one), so they go out in order.
    QSet<QString> m_portBusy;
    QHash<QString, QPair<int, int>> m_portQueued;
    QList<AcInfinityApi::Controller> m_devices;
    // Mode and "on" speed per "controllerId/port", from the port settings.
    QHash<QString, QPair<int, int>> m_portSettings;
    // Automation entries per controller id.
    QHash<QString, QList<AcInfinityApi::Automation>> m_automations;
    QVariantList m_controllers;
    QVariantMap m_lightDrop;
    // Per "controllerId/port", as seen by this process.
    QHash<QString, LastRun> m_lastRun;
    // Per port of the tent's controller, from the history.
    QMap<int, LastRun> m_pastRuns;
    QDateTime m_updated;
};
