#pragma once

#include <QObject>
#include <QTimer>
#include <QVariantMap>
#include <functional>

class AcInfinity;
class Alerts;
class Ecowitt;

// For the phone's setup page: whether the phone looks at the tent in the
// background (tentcheck.h) and may tell of it. It has Android start the looks
// as long as there is something to look at and a notice is wanted.
class Notices : public QObject {
    Q_OBJECT
    // Whether Android lets notices of this app through.
    Q_PROPERTY(bool allowed READ allowed NOTIFY changed)
    // Whether Android lets the looks go on while the phone lies still.
    Q_PROPERTY(bool unrestricted READ unrestricted NOTIFY changed)
    // Whether any kind of notice is wanted at all.
    Q_PROPERTY(bool wanted READ wanted NOTIFY changed)
    // Whether the system looks; not without anything to look at.
    Q_PROPERTY(bool looking READ looking NOTIFY changed)
    // It should, and does not.
    Q_PROPERTY(bool refused READ refused NOTIFY changed)
    // TentCheck::lately().
    Q_PROPERTY(QVariantMap lately READ lately NOTIFY changed)

public:
    // What the phone's system does; tests take its place.
    struct System {
        std::function<bool()> allowed, unrestricted;
        std::function<void()> ask, openSettings, askUnrestricted;
        std::function<bool(bool on)> look;   // whether it does so
        static System ofThisDevice();
    };
    // statePath: as for TentCheck.
    Notices(Alerts &alerts, AcInfinity &ac, Ecowitt &ecowitt, const System &system = System::ofThisDevice(),
            const QString &statePath = {}, QObject *parent = nullptr);

    bool allowed() const { return m_allowed; }
    bool unrestricted() const { return m_unrestricted; }
    bool wanted() const;
    bool looking() const { return m_looking == 1; }
    bool refused() const { return m_refused; }
    QVariantMap lately() const { return m_lately; }
    // Asks the system anew; for when the app comes to the front, maybe back
    // from Android's settings.
    void wake();

    Q_INVOKABLE void openSettings() { m_system.openSettings(); }
    Q_INVOKABLE void askUnrestricted() { m_system.askUnrestricted(); }

signals:
    void changed();

private:
    void plan();

    Alerts &m_alerts;
    AcInfinity &m_ac;
    Ecowitt &m_ecowitt;
    System m_system;
    QString m_statePath;
    bool m_allowed = true, m_unrestricted = true;
    bool m_awake = false, m_asked = false;
    QTimer m_often{this};   // a look may come while the page is open
    int m_looking = -1;   // as the system last took it, -1 for not known
    bool m_refused = false;
    QVariantMap m_lately;
};
