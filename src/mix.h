#pragma once

// The mixing math, kept free of Qt objects so tests can check it against the
// reference numbers from the original web calculator.

struct MixInput {
    double targetEc = 400;      // µS/cm
    double ratio = 3;           // Ca:Mg by weight
    double volume = 10;         // litres
    double tapCa = 2.0;         // mmol/l; the tap water is an example
    double tapMg = 0.4;         // mmol/l
    double tapEc = 600;         // µS/cm
    double roEc = 10;           // µS/cm
    double epsomMgPercent = 9.65;
    double epsomEc = 730;       // µS/cm per g/l
    double stockGPerL = 100;    // epsom stock solution, g/l
};

struct MixResult {
    bool valid = false;         // false when the water or salt values make the math meaningless
    bool belowRo = false;       // target EC is below the RO water's EC
    bool aboveTap = false;      // target EC is out of reach even with tap water only
    bool gypsumUndissolved = false;

    double tapFraction = 0;
    double tapRatio = 0;        // Ca:Mg of the tap water; infinity without magnesium
    double tapLitres = 0, roLitres = 0;
    double epsomGrams = 0, epsomMgPerLitre = 0, stockMl = 0;
    double gypsumGrams = 0, gypsumMgPerLitre = 0;
    double calcium = 0, magnesium = 0, ecEstimate = 0;  // mg/l, mg/l, µS/cm

    double totalLitres = 0;
    double mixRatio = 0;        // Ca:Mg of the finished mix; infinity without magnesium
};

namespace Mix {
constexpr double CaMolarMass = 40.078;
constexpr double MgMolarMass = 24.305;
constexpr double GypsumCaPerGram = 232.8;   // mg Ca per g CaSO4·2H2O
constexpr double GypsumEcPerGram = 1150;    // µS/cm per g/l, estimated
constexpr double GypsumMaxGPerL = 2.0;      // rough solubility limit

constexpr double MinLitres = 0.1;
constexpr double MaxLitres = 25;            // the largest amount offered

// How far the rounded recipe may stray from the exact one. The amount may
// give more than the two values the plants notice.
constexpr double RoundVolumeTolerance = 0.20;
constexpr double RoundEcTolerance = 0.02;
constexpr double RoundRatioTolerance = 0.02;

MixResult compute(const MixInput &in);

// Looks near the exact recipe for one that is easy to measure: whole litres
// and grams if possible, then halves, then tenths. Returns an invalid result
// when nothing within the tolerances exists. Never more than MaxLitres.
MixResult roundAmounts(const MixInput &in, const MixResult &exact);
}
