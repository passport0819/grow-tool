#include "mix.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Mix {

namespace {
// Everything that follows from the tap share and the salts in g/l.
void fill(MixResult &r, const MixInput &in, double litres, double f, double epsom, double gypsum) {
    r.valid = true;
    r.tapFraction = f;
    r.totalLitres = litres;
    r.tapLitres = f * litres;
    r.roLitres = (1 - f) * litres;
    r.epsomGrams = epsom * litres;
    r.epsomMgPerLitre = epsom * 1000;
    r.stockMl = in.stockGPerL > 0 ? epsom * litres / in.stockGPerL * 1000 : 0;
    r.gypsumGrams = gypsum * litres;
    r.gypsumMgPerLitre = gypsum * 1000;
    r.gypsumUndissolved = gypsum > GypsumMaxGPerL;
    r.calcium = f * in.tapCa * CaMolarMass + gypsum * GypsumCaPerGram;
    r.magnesium = f * in.tapMg * MgMolarMass + epsom * in.epsomMgPercent * 10;
    r.mixRatio = r.magnesium > 0 ? r.calcium / r.magnesium : std::numeric_limits<double>::infinity();
    r.ecEstimate = f * in.tapEc + (1 - f) * in.roEc + epsom * in.epsomEc + gypsum * GypsumEcPerGram;
}

constexpr double MaxSaltSteps = 5000;

// The best recipe on one grid of water and salt steps, or an invalid result.
MixResult bestOnGrid(const MixInput &in, const MixResult &exact, double waterStep, double saltStep) {
    constexpr double slack = 1e-9;
    const bool gypsum = exact.gypsumGrams > 0;
    const double exactSalt = gypsum ? exact.gypsumGrams : exact.epsomGrams;
    // Tap water and salt hardly move further than the tolerances allow
    // together; the checks below decide, this only bounds the search.
    constexpr double reach = 0.3;
    const auto low = [](double value, double step) { return std::floor(value * (1 - reach) / step); };
    const auto high = [](double value, double step) { return std::ceil(value * (1 + reach) / step); };
    const double minTotal = exact.totalLitres * (1 - RoundVolumeTolerance);
    const double maxTotal = std::min(MaxLitres, exact.totalLitres * (1 + RoundVolumeTolerance));
    const double maxSalt = exactSalt > 0 ? high(exactSalt, saltStep) : 0;
    // Absurd inputs can ask for tonnes of salt; that many steps would freeze
    // the window. The largest amount never needs more than some 80 g.
    if (!(maxSalt - low(exactSalt, saltStep) <= MaxSaltSteps))
        return {};

    MixResult best;
    double bestScore = std::numeric_limits<double>::infinity();
    for (double t = std::max(1.0, low(exact.tapLitres, waterStep)); t <= high(exact.tapLitres, waterStep); ++t) {
        const double tap = t * waterStep;
        for (double o = std::max(0.0, std::ceil((minTotal - tap) / waterStep - slack));
             tap + o * waterStep <= maxTotal + slack; ++o) {
            const double total = tap + o * waterStep;
            for (double s = low(exactSalt, saltStep); s <= maxSalt; ++s) {
                const double salt = s * saltStep / total;
                MixResult r = exact;  // keeps the warnings and the tap's own ratio
                fill(r, in, total, tap / total, gypsum ? 0 : salt, gypsum ? salt : 0);
                const double volumeOff = (total / exact.totalLitres - 1) / RoundVolumeTolerance;
                const double ecOff = (r.ecEstimate / exact.ecEstimate - 1) / RoundEcTolerance;
                const double ratioOff = (r.mixRatio / exact.mixRatio - 1) / RoundRatioTolerance;
                if (!(std::abs(volumeOff) <= 1 + slack && std::abs(ecOff) <= 1 + slack
                      && std::abs(ratioOff) <= 1 + slack))
                    continue;
                // EC and Ca:Mg decide; the amount only breaks near ties, and
                // of two equally good amounts the smaller one stays.
                const double score = ecOff * ecOff + ratioOff * ratioOff + 0.01 * volumeOff * volumeOff;
                if (score < bestScore - slack) {
                    bestScore = score;
                    best = r;
                }
            }
        }
    }
    return best;
}
}

// Tap water brings calcium and magnesium in a fixed ratio. Epsom salt adds
// magnesium when the target ratio is lower than the tap's, gypsum adds calcium
// when it is higher. Both scale with the tap share, so the EC is linear in the
// tap fraction f and the target EC gives f directly. Same math as the web
// calculator this app replaces.
MixResult compute(const MixInput &in) {
    MixResult r;
    const double tapCa = in.tapCa * CaMolarMass;
    const double tapMg = in.tapMg * MgMolarMass;
    const double mgPerGramEpsom = in.epsomMgPercent * 10;
    r.tapRatio = tapMg > 0 ? tapCa / tapMg : std::numeric_limits<double>::infinity();

    // Without calcium and magnesium in the tap water no ratio can be reached.
    if (in.ratio <= 0 || !(tapCa >= 0) || !(tapMg >= 0) || !(tapCa + tapMg > 0)
        || (in.ratio <= r.tapRatio && mgPerGramEpsom <= 0))
        return r;

    double epsomPerTap = 0, gypsumPerTap = 0;
    if (in.ratio <= r.tapRatio)
        epsomPerTap = (tapCa / in.ratio - tapMg) / mgPerGramEpsom;
    else
        gypsumPerTap = (in.ratio * tapMg - tapCa) / GypsumCaPerGram;

    const double slope = in.tapEc - in.roEc + in.epsomEc * epsomPerTap + GypsumEcPerGram * gypsumPerTap;
    if (!(slope > 0) || !std::isfinite(slope))
        return r;

    double f = (in.targetEc - in.roEc) / slope;
    if (!(f > 0)) {
        r.belowRo = true;
        f = 0;
    }
    if (f > 1) {
        r.aboveTap = true;
        f = 1;
    }

    fill(r, in, in.volume, f, epsomPerTap * f, gypsumPerTap * f);
    return r;
}

MixResult roundAmounts(const MixInput &in, const MixResult &exact) {
    if (!exact.valid || exact.belowRo || !(exact.totalLitres > 0) || !(exact.totalLitres <= MaxLitres)
        || !(exact.ecEstimate > 0) || !(exact.tapLitres > 0))
        return {};
    // Easiest to measure first: litres of water, grams of salt.
    static constexpr double steps[][2] = {{1, 1}, {1, 0.5}, {0.5, 0.5}, {1, 0.1}, {0.5, 0.1}, {0.1, 0.1}, {0.1, 0.01}};
    for (const auto &step : steps) {
        const MixResult r = bestOnGrid(in, exact, step[0], step[1]);
        if (r.valid)
            return r;
    }
    return {};
}

}
