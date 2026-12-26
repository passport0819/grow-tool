#include "vpd.h"

#include <algorithm>
#include <cmath>

namespace Vpd {

// The spreadsheet's chart uses 237.3 here; its single-value calculator tab
// uses 238.3, which gives about 0.005 kPa less. 237.3 is Tetens' constant.
double saturation(double temperature) {
    return 0.61078 * std::exp(17.2694 * temperature / (temperature + 237.3));
}

double airVpd(double airTemperature, double humidity) {
    return saturation(airTemperature) * (1 - humidity / 100);
}

double leafVpd(double airTemperature, double humidity, double leafOffset) {
    return saturation(airTemperature + leafOffset) - saturation(airTemperature) * humidity / 100;
}

StageBands bands(int stage) {
    switch (stage) {
    case Clone:  return {{0.6, 0.8}, {0.4, 1.0}, {0.2, 1.4}};
    case Flower: return {{1.2, 1.5}, {1.0, 1.7}, {0.7, 2.3}};
    default:     return {{0.9, 1.1}, {0.7, 1.3}, {0.45, 1.7}};
    }
}

Zone zone(double vpd, int stage) {
    const StageBands b = bands(stage);
    const auto in = [vpd](const Band &band) { return vpd >= band.low && vpd <= band.high; };
    return in(b.ideal) ? Ideal : in(b.good) ? Good : in(b.acceptable) ? Acceptable : Outside;
}

bool humidityFor(const Band &band, double airTemperature, double leafOffset, double &low, double &high) {
    const double leaf = saturation(airTemperature + leafOffset);
    const double air = saturation(airTemperature);
    // A higher VPD needs drier air, so the band's top gives the lower humidity.
    low = std::max(0.0, (leaf - band.high) / air * 100);
    high = std::min(100.0, (leaf - band.low) / air * 100);
    return low <= high;
}

double dewPoint(double airTemperature, double humidity) {
    if (!(humidity > 0))
        return std::nan("");
    const double gamma = std::log(std::min(humidity, 100.0) / 100) + 17.2694 * airTemperature / (airTemperature + 237.3);
    return 237.3 * gamma / (17.2694 - gamma);
}

MoldRisk moldRisk(int stage, double airTemperature, double humidity) {
    if (humidity >= 80 && airTemperature >= 10 && airTemperature <= 29.4)
        return MoldHigh;
    if (stage == Flower && humidity > 50)
        return MoldElevated;
    return MoldLow;
}

}
