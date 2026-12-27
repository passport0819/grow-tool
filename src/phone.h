#pragma once

#include "acinfinity.h"
#include "climate.h"
#include "ecowitt.h"
#include "history.h"
#include "light.h"
#include "mixer.h"
#include "recording.h"

// The Grow Tool on a phone (phone.cpp, Phone.qml): the tent's readings, their
// history, leaf VPD and watering water, from the same code as the desktop's pages. It only reads
// from the controller, and nothing of it runs while it is not on screen; what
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
inline void rest(QObject *window, Climate &climate, LightCalc &light, Mixer &mixer) {
    QMetaObject::invokeMethod(window, "endTyping");
    climate.flush();
    light.flush();
    mixer.flush();
}

// Fresh readings when the app comes to the front.
inline void wake(AcInfinity &ac, Ecowitt &ecowitt) {
    if (ac.status() == AcInfinity::SignedOut || ac.status() == AcInfinity::Failed)
        ac.start();
    else if (ac.status() == AcInfinity::Connected)
        ac.refresh();
    ecowitt.refresh();
}

}
