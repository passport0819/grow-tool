#include "notices.h"

#include <algorithm>

#include "acinfinity.h"
#include "alerts.h"
#include "ecowitt.h"
#include "platform.h"
#include "tentcheck.h"

Notices::System Notices::System::ofThisDevice() {
    return {Platform::noticesAllowed, Platform::runsUnrestricted,
            [] { Platform::askForNotices(tr("Tent"), tr("Watering")); },
            Platform::openNoticeSettings, Platform::askToRunUnrestricted, Platform::lookInBackground};
}

Notices::Notices(Alerts &alerts, AcInfinity &ac, Ecowitt &ecowitt, const System &system, const QString &statePath, QObject *parent)
    : QObject(parent), m_alerts(alerts), m_ac(ac), m_ecowitt(ecowitt), m_system(system), m_statePath(statePath) {
    connect(&m_alerts, &Alerts::changed, this, &Notices::plan);
    connect(&m_ac, &AcInfinity::statusChanged, this, &Notices::plan);
    connect(&m_ecowitt, &Ecowitt::hostChanged, this, &Notices::plan);
    m_often.setInterval(30000);
    connect(&m_often, &QTimer::timeout, this, [this] {
        if (const QVariantMap lately = TentCheck::lately(m_statePath); lately != m_lately) {
            m_lately = lately;
            emit changed();
        }
    });
}

bool Notices::wanted() const {
    const QVariantMap watched = m_alerts.watched();
    return std::any_of(watched.cbegin(), watched.cend(), [](const QVariant &on) { return on.toBool(); });
}

void Notices::wake() {
    m_awake = true;
    m_allowed = m_system.allowed();
    m_unrestricted = m_system.unrestricted();
    m_lately = TentCheck::lately(m_statePath);
    m_ecowitt.setBarsHost(TentCheck::barsHost(m_statePath));
    m_often.start();
    m_looking = -1;   // Android may have dropped the looks meanwhile
    plan();
}

void Notices::plan() {
    // Only once the app is on screen: before, the login has not been read.
    if (m_awake) {
        const bool pots = m_alerts.watches("soil") && !m_alerts.soilBelow().isEmpty() && !m_ecowitt.host().isEmpty();
        const bool air = m_ac.hasLogin() && m_alerts.watchesAir();
        const bool look = air || pots;
        if (look && !m_asked) {   // not of someone who has only just opened the app
            m_asked = true;
            m_system.ask();
        }
        if (m_looking != int(look)) {
            m_refused = !m_system.look(look);
            m_looking = m_refused ? -1 : int(look);
        }
    }
    emit changed();
}
