#pragma once

#include <QObject>
#include <optional>

#include "mix.h"
#include "settingsfile.h"

// The calculator's state for QML: every input as a writable property, every
// result as a read-only one. Inputs are saved to a small JSON file so the
// next start opens where the user left off.
class Mixer : public QObject {
    Q_OBJECT

#define CALMAG_INPUT(name) \
    Q_PROPERTY(double name READ name WRITE set_##name NOTIFY inputChanged) \
public: \
    double name() const { return m_in.name; } \
    void set_##name(double value) { setInput(#name, m_in.name, value); } \
private:

    CALMAG_INPUT(targetEc)
    CALMAG_INPUT(ratio)
    CALMAG_INPUT(tapCa)
    CALMAG_INPUT(tapMg)
    CALMAG_INPUT(tapEc)
    CALMAG_INPUT(roEc)
    CALMAG_INPUT(epsomMgPercent)
    CALMAG_INPUT(epsomEc)
    CALMAG_INPUT(stockGPerL)
#undef CALMAG_INPUT

    // Kept between a tenth of a litre and the largest amount.
    Q_PROPERTY(double volume READ volume WRITE set_volume NOTIFY inputChanged)
    Q_PROPERTY(double maxVolume READ maxVolume CONSTANT)
public:
    double volume() const { return m_in.volume; }
    void set_volume(double value);
    static double maxVolume() { return Mix::MaxLitres; }

#define CALMAG_OUTPUT(type, name) \
    Q_PROPERTY(type name READ name NOTIFY resultChanged) \
public: \
    type name() const { return m_result.name; } \
private:

    CALMAG_OUTPUT(bool, valid)
    CALMAG_OUTPUT(bool, belowRo)
    CALMAG_OUTPUT(bool, aboveTap)
    CALMAG_OUTPUT(bool, gypsumUndissolved)
    CALMAG_OUTPUT(double, tapRatio)
    CALMAG_OUTPUT(double, tapLitres)
    CALMAG_OUTPUT(double, roLitres)
    CALMAG_OUTPUT(double, epsomGrams)
    CALMAG_OUTPUT(double, epsomMgPerLitre)
    CALMAG_OUTPUT(double, stockMl)
    CALMAG_OUTPUT(double, gypsumGrams)
    CALMAG_OUTPUT(double, gypsumMgPerLitre)
    CALMAG_OUTPUT(double, calcium)
    CALMAG_OUTPUT(double, magnesium)
    CALMAG_OUTPUT(double, ecEstimate)
    CALMAG_OUTPUT(double, totalLitres)
    CALMAG_OUTPUT(double, mixRatio)
#undef CALMAG_OUTPUT

    Q_PROPERTY(bool tapRatioFinite READ tapRatioFinite NOTIFY resultChanged)
    // Shows and takes the tap water's calcium and magnesium in mg/l instead of
    // mmol/l. Only the display changes; the settings keep mmol/l.
    Q_PROPERTY(bool massUnits READ massUnits WRITE setMassUnits NOTIFY massUnitsChanged)
    // Shows amounts that are easy to measure instead of the exact ones. The
    // targets stay as set; rounded is false when no such recipe is close enough.
    Q_PROPERTY(bool roundAmounts READ roundAmounts WRITE setRoundAmounts NOTIFY resultChanged)
    Q_PROPERTY(bool rounded READ rounded NOTIFY resultChanged)
    Q_PROPERTY(double exactEc READ exactEc NOTIFY resultChanged)
    Q_PROPERTY(double caMolarMass READ caMolarMass CONSTANT)
    Q_PROPERTY(double mgMolarMass READ mgMolarMass CONSTANT)
    Q_PROPERTY(bool canUndoReset READ canUndoReset NOTIFY inputChanged)
    Q_PROPERTY(QString saveError READ saveError NOTIFY saveErrorChanged)

public:
    // An empty path means ~/.config/calmag/settings.json.
    explicit Mixer(const QString &settingsPath = {}, QObject *parent = nullptr);
    ~Mixer() override;

    bool tapRatioFinite() const;
    bool massUnits() const { return m_massUnits; }
    void setMassUnits(bool value);
    bool roundAmounts() const { return m_roundAmounts; }
    void setRoundAmounts(bool value);
    bool rounded() const { return m_rounded; }
    double exactEc() const { return m_exactEc; }
    static double caMolarMass() { return Mix::CaMolarMass; }
    static double mgMolarMass() { return Mix::MgMolarMass; }
    QString saveError() const { return m_saveError; }
    QString settingsPath() const { return m_file.path(); }

    // Puts the water and salt values back to the defaults; the targets stay.
    // Until one of them is changed again, undoResetWater() brings them back.
    Q_INVOKABLE void resetWater();
    Q_INVOKABLE void undoResetWater();
    bool canUndoReset() const { return m_beforeReset.has_value(); }
    Q_INVOKABLE void copyToClipboard(const QString &text);
    Q_INVOKABLE bool save();
    // Saves now what waits to be saved.
    void flush();

signals:
    void inputChanged();
    void resultChanged();
    void saveErrorChanged();
    void massUnitsChanged();

private:
    void setInput(const char *key, double &field, double value);
    // Takes over the file's values, except those changed here and not saved yet.
    void apply(const QJsonObject &object);
    bool write(int waitMs);
    void recompute();

    MixInput m_in;
    MixResult m_result;
    bool m_massUnits = false;
    bool m_roundAmounts = false;
    bool m_rounded = false;
    double m_exactEc = 0;
    // The water and salt values before the last reset, while it can be undone.
    std::optional<MixInput> m_beforeReset;
    QString m_saveError;
    SettingsFile m_file;
};
