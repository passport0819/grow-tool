#pragma once

// Vapour pressure deficit, as in the Pulse Grow "VPD Chart Maker and
// Calculator" spreadsheet: Tetens' formula for the saturation pressure and
// the leaf VPD from leaf and air temperature. Temperatures in °C, pressures
// in kPa, humidity in percent.
namespace Vpd {

enum Stage { Clone = 0, Veg = 1, Flower = 2 };

// Zones from best to worst, matching the spreadsheet's four colours.
enum Zone { Outside = 0, Acceptable = 1, Good = 2, Ideal = 3 };

struct Band { double low, high; };
struct StageBands { Band ideal, good, acceptable; };

// How much warmer or colder the leaves are than the air, in °C. With the lamps
// off they lie closer to it than most enter for the light: greenhouse crops
// were some tenths of a degree cooler at night, 1 °C and more only below a cold
// roof (Wageningen report WPR-1259, edepot.wur.nl/641817); with the lamps on
// it depends on light, water and moving air, from cooler to warmer than the
// air (Nelson and Bugbee 2015, PMC4598144). None of it was measured on
// cannabis in a tent, so both are for the user to measure.
struct LeafOffsets {
    double lit = 0, dark = 0;
    constexpr LeafOffsets(double both = 0) : lit(both), dark(both) {}
    constexpr LeafOffsets(double lampsOn, double lampsOff) : lit(lampsOn), dark(lampsOff) {}
    // light: 1 lamps on, 0 off, -1 not known, which counts as on.
    constexpr double at(int light) const { return light == 0 ? dark : lit; }
    bool operator==(const LeafOffsets &o) const { return lit == o.lit && dark == o.dark; }
    bool operator!=(const LeafOffsets &o) const { return !(*this == o); }
};

double saturation(double temperature);
double airVpd(double airTemperature, double humidity);
double leafVpd(double airTemperature, double humidity, double leafOffset);

// The bands are the spreadsheet's. No study found tested which VPD suits
// cannabis best, but the ideal bands lie where studies grew it. The VPD of
// the air there, stated or worked out here from temperature and humidity:
//  cuttings   0.6 and 0.7 (Sae-Tang et al. 2024, Scientia Hort. 325:112614)
//  growth     0.9 (Collado et al. 2024, PMC11190854), 1.0 by day and 1.3 by
//             night (Ahrens et al. 2024, PMC10857075), 1.4 (Chandra et al.
//             2011, PMC3550580)
//  flowering  1.2 to 1.4, stated (Westmoreland et al. 2021, PMC7987162), 1.3
//             and 1.5 (Rodriguez-Morrison et al. 2021, PMC8144505), 2.0 and
//             1.4 (Llewellyn et al. 2022, PMC9551646)
// Too low is bad: at 0.05 to 0.6 kPa plants gave 71 % less flower than at 0.9
// to 1.9 (Corredor-Perilla et al. 2025, PMC12666426). All read 22.12.2026.
StageBands bands(int stage);
Zone zone(double vpd, int stage);

// The humidity range that puts the leaf VPD into a band at this air
// temperature, clamped to 0..100 %. Returns false when no humidity reaches it.
bool humidityFor(const Band &band, double airTemperature, double leafOffset, double &low, double &high);

// Dew point in °C for an air temperature and humidity: the Magnus form of the
// same saturation formula, so a leaf at this temperature has a leaf VPD of 0.
// Humidity at or below 0 % has no dew point; returns NaN then.
double dewPoint(double airTemperature, double humidity);

// Grey mould (Botrytis) risk from the air alone, after extension sources:
// High from 80 % humidity between 10 and 29.4 °C (University of Kentucky
// PPFS-GEN-19: infection from 80 % on wounded tissue, optimum 90 %, none
// above 85 °F; Oregon State PNW handbook: 50–80 °F); Elevated in flowering
// above 50 % (Oregon State and Utah State advise below 50 % for hemp).
enum MoldRisk { MoldLow = 0, MoldElevated = 1, MoldHigh = 2 };
MoldRisk moldRisk(int stage, double airTemperature, double humidity);

}
