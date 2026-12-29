#pragma once

#include <QMap>
#include <QObject>
#include <QTimer>
#include <functional>

#include "acinfinity.h"
#include "alerts.h"
#include "ecowitt.h"

// One look at the tent for the notices, from a process that starts for it and
// ends right after: on the phone Android starts it about every quarter of an
// hour (CheckJob.java), more seldom when it wants to save power. Whether
// something has lasted long enough is not counted from look to look but read
// from the cloud, which has a reading for every minute; Alerts then judges as
// on the desktop. The soil and its sensors' batteries have no such history and,
// like the air when the cloud gives none or gives it late, must be found so
// in two looks. It only reads: nothing is
// sent to the controller and nothing written to the history.
class TentCheck : public QObject {
    Q_OBJECT
public:
    // A value of the look before that is older than this says nothing any more.
    // Soil dries slowly, and Android may leave a day between two looks.
    static constexpr qint64 AirKeptMs = 3600LL * 1000, SoilKeptMs = 48 * AirKeptMs;
    // A reading counts for the ten minutes after it, as everywhere.
    static constexpr qint64 FreshMs = 600LL * 1000;
    // Found gone for this long, a controller has been so for about half an hour.
    static constexpr qint64 GoneMs = 20LL * 60 * 1000;
    // The looks are kept this long, to say how often there are any.
    static constexpr qint64 KeepMs = 7 * 24LL * 3600 * 1000;
    // By then a look is over, with whatever has come.
    static constexpr int LongestMs = 50 * 1000;

    // statePath: what the next look has to know; empty for check.json in the data folder.
    TentCheck(AcInfinity &ac, Ecowitt &ecowitt, Alerts &alerts, const QString &statePath = {}, QObject *parent = nullptr);

    // done is called once, never before this returns.
    void start(const std::function<void()> &done);

    static QString defaultStatePath();
    // Ecowitt::barsHost() as the looks have seen it; they do not write its file.
    static QString barsHost(const QString &statePath = {});
    // How often there was a look lately, for the setup page: {last: ms, count:
    // in the last 24 hours, longest: minutes between two of them, reached:
    // false when the cloud did not answer the last one}. Empty without any.
    static QVariantMap lately(const QString &statePath = {}, qint64 now = 0);

private:
    // Unasked: nothing is off, so it does not matter how it was before.
    enum Part { Waiting, There, Lost, Unasked };
    void look();
    void finish();

    AcInfinity &m_ac;
    Ecowitt &m_ecowitt;
    Alerts &m_alerts;
    QString m_statePath;
    std::function<void()> m_done;
    QTimer m_limit;
    qint64 m_started = 0;
    Part m_cloud = Waiting, m_past = Waiting, m_soil = Waiting;
    bool m_asked = false;
    QList<AcInfinityApi::HistoryRow> m_rows;
};
