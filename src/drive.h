#pragma once

#include <QJsonArray>
#include <QJsonObject>
#include <QList>
#include <QLockFile>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVariantMap>
#include <functional>
#include <memory>
#include <optional>

#include "settingsfile.h"

class AcInfinity;
class Plan;

// Sets the AC Infinity controller to what the plan says for today. It keeps
// two automation groups of its own there, one for the lamps and one for the
// exhaust fan; the user's groups for the same ports are switched off
// meanwhile, never changed or deleted.
//
// The controller knows no dates, only the time and the weekday, so the
// entries are changed on the day a value changes. When this computer is off
// then, the last values simply go on until it is back.
namespace Drive {

// Which ports: the lamps are Light::LampPorts.
constexpr int FanPort = 3;
// The only controller type the writing was tried with (69 Pro).
constexpr int KnownType = 11;
// The phone app allows so many groups for it.
constexpr int MaxGroups = 10;
// The lamps rise and fall over so many minutes, and the fan changes its rule
// so long after they go on and after they are off.
constexpr int RampMinutes = 60, FanAfterOn = 30, FanAfterOff = 15;

// What the plan says for one day.
struct Values {
    int level = 1;
    double hours = 12;
    int lampsOn = 0;   // minutes after midnight
    struct Fan {
        bool byVpd = false;
        int temperature = 0, humidity = 0;   // fast from here on
        double vpd = 0;                      // fast below this
        int high = 0, low = 0;               // speeds
        bool operator==(const Fan &o) const {
            return byVpd == o.byVpd && high == o.high && low == o.low
                && (byVpd ? qAbs(vpd - o.vpd) < 0.01 : temperature == o.temperature && humidity == o.humidity);
        }
    } on, off;         // with the lamps on and off
    bool operator==(const Values &o) const {
        return level == o.level && qAbs(hours - o.hours) < 0.01 && lampsOn == o.lampsOn && on == o.on && off == o.off;
    }
    bool operator!=(const Values &o) const { return !(*this == o); }
    QJsonObject toJson() const;
    static std::optional<Values> fromJson(const QJsonObject &object);
};
Values valuesOf(const Plan &plan);

// One rule on its ports for a part of every day.
struct Window {
    int ports = 0;            // bit 0 is port 1
    int begin = 0, end = 0;   // minutes after midnight; ignored for a whole day
    bool allDay = false;
    int mode = 0;             // AcInfinityApi::AutomationMode
    int high = 0, low = 0;
    int temperature = 0, humidity = 0;
    double vpd = 0;
};
struct Group {
    QString name;
    int ports = 0;
    QList<Window> windows;    // together they cover the whole day once
};
// The lamps' group and the fan's group.
QList<Group> goal(const Values &values);

// The names of our groups begin like this, in every language.
constexpr const char *OwnPrefix = "Grow Tool ";
bool isOwn(const QJsonObject &entry);

// The entry with its rule replaced by the window's; everything that says
// which entry it is stays.
QJsonObject withWindow(const QJsonObject &entry, const Window &window);
bool matches(const QJsonObject &entry, const Window &window);
// Whether two entries, both switched on, would run a port at the same time.
bool overlap(const QJsonObject &a, const QJsonObject &b);

// Keep: today's values into our groups, which stay as they are otherwise.
// Take: also switch the user's groups for these ports off and ours on.
// Back: the other way round.
enum Mode { Keep, Take, Back };

struct Step {
    enum Kind { Add, Update, Remove, SwitchOn, SwitchOff } kind;
    QJsonObject entry;   // as it is to be written
    bool operator==(const Step &o) const { return kind == o.kind && entry == o.entry; }
};
struct Next {
    std::optional<Step> step;   // none: everything is as it should be
    QStringList inTheWay;       // the user's groups that are on for our ports
    QStringList kept;           // Back: ours that stay on, as nothing would take their place
    QString error;              // it cannot be done
};
// The next single change on the way from the entries as they are to the goal.
// A group is only ever switched on when nothing on its ports is in its way,
// and what is in its way goes off right before that: the ports are without a
// rule for the few seconds between two writes.
// before: the user's groups to go back to. When one of them is gone, ours
// stay on for the ports that would be left without a rule. Take: those that
// are off for the plan already.
Next next(const QJsonArray &entries, const QList<Group> &goal, Mode mode, const QStringList &before = {});

// Whether the controller runs what is ours now (runState): an entry of the
// lamps and one of the fan.
bool running(const QJsonArray &entries);
// Of `before`, those that make sense next to `added`: not the groups that
// were off already and would run the same ports at the same time.
QStringList without(const QStringList &before, const QString &added, const QJsonArray &entries);

// What is different, a line for each: "Light: level 7 instead of 6".
QStringList differences(const Values &from, const Values &to);
QStringList describe(const Values &values);

}

// Runs the steps above. Only the process that records does this (writer);
// a window asks for it in the file they share.
class Driver : public QObject {
    Q_OBJECT
    // The plan sets the controller.
    Q_PROPERTY(bool on READ on NOTIFY changed)
    // See Drive::FanAfterOn.
    Q_PROPERTY(int fanAfterOn READ fanAfterOn CONSTANT)
    Q_PROPERTY(int fanAfterOff READ fanAfterOff CONSTANT)
    // Asked to begin or to go back, and not done yet.
    Q_PROPERTY(bool waiting READ waiting NOTIFY changed)
    // Begun, but the controller has not been seen running it yet. When that
    // does not come, everything goes back by itself.
    Q_PROPERTY(bool checking READ checking NOTIFY changed)
    // Something failed on the way, and the way back is not done yet either.
    Q_PROPERTY(bool unfinished READ unfinished NOTIFY changed)
    // The user's groups that were switched on again meanwhile; nothing is
    // changed on the controller then.
    Q_PROPERTY(QStringList inTheWay READ inTheWay NOTIFY changed)
    // The user's groups that were switched off for the plan.
    Q_PROPERTY(QStringList before READ before NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    // When something was last written, in ms; 0 for never.
    Q_PROPERTY(double writtenAt READ writtenAt NOTIFY changed)

public:
    // After a failure nothing is tried again for so long, except when a daily
    // look only found no connection: then the next one tries again.
    static constexpr qint64 RetryMs = 30LL * 60 * 1000;
    // The controller gets so many looks, a quarter of a minute apart, to run
    // it; it took a few seconds when it did.
    static constexpr int Checks = 8;

    // settingsPath: empty for ~/.config/calmag/drive.json. backupDir: where the
    // entries are kept as they were before each change; empty for
    // controller-backup in the data folder.
    Driver(AcInfinity *ac, Plan *plan, const QString &settingsPath = {}, const QString &backupDir = {}, QObject *parent = nullptr);
    ~Driver() override;

    int fanAfterOn() const { return Drive::FanAfterOn; }
    int fanAfterOff() const { return Drive::FanAfterOff; }
    bool on() const { return m_on; }
    bool waiting() const { return !m_request.isEmpty(); }
    bool checking() const { return m_on && !m_checked; }
    bool unfinished() const { return m_undo; }
    QStringList inTheWay() const { return m_inTheWay; }
    QStringList before() const { return m_before; }
    QString error() const { return m_error; }
    double writtenAt() const { return double(m_writtenAt); }

    // {ready, why, switchOff: [names], lines: [what is set]} of takeOver().
    Q_INVOKABLE QVariantMap preview() const;
    Q_INVOKABLE void takeOver() { request("take"); }
    Q_INVOKABLE void giveBack() { request("back"); }

    void setWriter(const std::function<bool()> &writer) { m_writer = writer; }
    using Notice = std::function<bool(const QString &title, const QString &body, bool urgent, const QString &key)>;
    void setNotice(const Notice &notice) { m_notice = notice; }
    // For tests: how long the plan must stay still before its change goes
    // out, how long the cloud gets before an entry is read back, and the time
    // between two looks whether the controller runs it, or two tries to go back.
    void setDelays(int planMs, int readBackMs, int checkMs)
    {
        m_due.setInterval(planMs);
        m_readBackMs = readBackMs;
        m_check.setInterval(checkMs);
        m_again.setInterval(checkMs);
        m_wait.setInterval(checkMs);
    }

    // Looks whether there is something to do; called every few minutes.
    void tick();
    Q_INVOKABLE bool save() { return write(200); }

signals:
    void changed();

private:
    struct Run {
        Drive::Mode mode;
        QString controller;
        Drive::Values values;
        QList<Drive::Group> goal;
        QJsonArray before;            // the entries at the start
        std::optional<Drive::Step> last;
        int tries = 0, writes = 0;
        int waits = 0;                // looks for a new entry that does not show yet
        QStringList missing;          // of the user's groups to go back to
        bool again = false;           // read once more, as groups were missing
        bool opened = false;          // something was switched off, or was found so
    };
    void request(const QString &what);
    void begin(Drive::Mode mode, const QString &controller);
    bool mine();
    void read();
    void readLater();
    void followNames(const QJsonArray &entries);
    void look(const QJsonArray &entries);
    void put(const Drive::Step &step);
    // No connection for a look that has changed nothing yet.
    void lost(const QString &error);
    // kept: see Drive::Next.
    void finish(const QString &error, const QStringList &inTheWay = {}, const QStringList &kept = {});
    bool backUp(const QJsonArray &entries) const;
    void apply(const QJsonObject &object);
    bool write(int waitMs);
    template <typename T> void set(const char *key, T &field, const T &value) {
        if (field == value)
            return;
        field = value;
        m_file.touch(QLatin1String(key));
        m_dirty = true;
    }
    void publish();
    void check();

    AcInfinity *m_ac;
    Plan *m_plan;
    QString m_backupDir;
    std::function<bool()> m_writer;
    Notice m_notice;
    QTimer m_due, m_watchdog, m_check, m_again;
    QTimer m_wait;             // the other process is still at it
    std::unique_ptr<QLockFile> m_lock;   // while a run lasts
    int m_checks = 0;
    int m_readBackMs = 3000;
    std::optional<Run> m_run;
    int m_turn = 0;            // tells an answer that came too late
    qint64 m_failedAt = 0;
    int m_lost = 0;            // looks in a row without a connection
    bool m_dirty = false;
    bool m_looked = false;     // since the start

    bool m_on = false, m_checked = true, m_undo = false;
    QString m_request, m_error, m_controller;
    QStringList m_before, m_inTheWay;
    QJsonObject m_beforeIds;   // name → ids of its entries
    QJsonObject m_asked;       // {controller, groups} as shown with the request to begin;
                               // {back} while going back as asked for is cut off
    QJsonObject m_values;      // as last set
    qint64 m_writtenAt = 0;
    SettingsFile m_file;
};
