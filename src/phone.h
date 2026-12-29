#pragma once

#include "acinfinity.h"
#include "alerts.h"
#include "climate.h"
#include "ecowitt.h"
#include "history.h"
#include "light.h"
#include "mixer.h"
#include "notices.h"
#include "recording.h"

// The Grow Tool on a phone (phone.cpp, Phone.qml): the tent's readings, their
// history, leaf VPD and watering water, from the same code as the desktop's pages. It only reads
// from the controller. While it is not on screen nothing of it runs but a short
// look at the tent every now and then, for the notices (TentCheck); what
// it missed it gets from the AC Infinity cloud when it is opened.
namespace Phone {

// The colours, as an Omarchy theme.
constexpr const char *Look = ":/phone";
constexpr int Radius = 12;
// Pauses from this long on are filled from the cloud.
constexpr qint64 HoleMs = 15LL * 60 * 1000;
// A request cut off by leaving the app fails; do not wait ten minutes then.
constexpr qint64 RetryMs = 60LL * 1000;

inline void setUp(AcInfinity &ac, Ecowitt &ecowitt, History &history, Climate &climate) {
    ac.setReadOnly(true);
    history.setHoleToFill(HoleMs);
    recordReadings(history, ac, ecowitt, &climate, RetryMs);
    followAir(climate, ac);
}

// The app goes behind others, where Android stops it and may end it at any
// time: what was typed is taken over, and nothing waits to be saved.
inline void rest(QObject *window, Climate &climate, LightCalc &light, Mixer &mixer, Alerts &alerts) {
    QMetaObject::invokeMethod(window, "endTyping");
    climate.flush();
    light.flush();
    mixer.flush();
    alerts.flush();
}

// Fresh readings when the app comes to the front.
inline void wake(AcInfinity &ac, Ecowitt &ecowitt, Notices &notices) {
    if (ac.status() == AcInfinity::SignedOut || ac.status() == AcInfinity::Failed)
        ac.start();
    else if (ac.status() == AcInfinity::Connected)
        ac.refresh();
    notices.wake();   // before the gateway answers: it knows what the looks have learned of it
    ecowitt.refresh();
}

}
