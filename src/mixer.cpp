#include "mixer.h"

#include <QClipboard>
#include <QGuiApplication>
#include <QJsonObject>
#include <QStandardPaths>
#include <algorithm>
#include <cmath>

namespace {
// One list for loading and saving, so a new input cannot be forgotten in one of them.
struct Field { const char *key; double MixInput::*member; };
const Field fields[] = {
    {"targetEc", &MixInput::targetEc},     {"ratio", &MixInput::ratio},
    {"volume", &MixInput::volume},         {"tapCa", &MixInput::tapCa},
    {"tapMg", &MixInput::tapMg},           {"tapEc", &MixInput::tapEc},
    {"roEc", &MixInput::roEc},             {"epsomMgPercent", &MixInput::epsomMgPercent},
    {"epsomEc", &MixInput::epsomEc},       {"stockGPerL", &MixInput::stockGPerL},
};
// The water and salts, which "Reset to defaults" is about.
const QStringList &waterKeys() {
    static const QStringList keys{"tapCa", "tapMg", "tapEc", "roEc", "epsomMgPercent", "epsomEc", "stockGPerL"};
    return keys;
}
}

Mixer::Mixer(const QString &settingsPath, QObject *parent)
    : QObject(parent),
      m_file(settingsPath.isEmpty()
                 ? QStandardPaths::writableLocation(QStandardPaths::GenericConfigLocation) + "/calmag/settings.json"
                 : settingsPath) {
    connect(&m_file, &SettingsFile::saveDue, this, &Mixer::save);
    connect(&m_file, &SettingsFile::changedOutside, this, &Mixer::apply);
    apply(m_file.read());
    recompute();
}

Mixer::~Mixer() {
    // The last chance: wait longer for another window that is just saving.
    if (m_file.pending())
        write(3000);
}

void Mixer::flush() {
    if (m_file.pending())
        save();
}

void Mixer::setMassUnits(bool value) {
    if (value == m_massUnits)
        return;
    m_massUnits = value;
    emit massUnitsChanged();
    m_file.touch("massUnits");
}

void Mixer::setRoundAmounts(bool value) {
    if (value == m_roundAmounts)
        return;
    m_roundAmounts = value;
    recompute();
    m_file.touch("roundAmounts");
}

bool Mixer::tapRatioFinite() const { return std::isfinite(m_result.tapRatio); }

void Mixer::setInput(const char *key, double &field, double value) {
    if (!std::isfinite(value) || field == value)
        return;
    field = value;
    if (waterKeys().contains(QLatin1String(key)))
        m_beforeReset.reset();
    m_file.touch(key);
    emit inputChanged();
    recompute();
}

void Mixer::set_volume(double value) {
    if (std::isfinite(value))
        setInput("volume", m_in.volume, std::clamp(value, Mix::MinLitres, Mix::MaxLitres));
}

void Mixer::recompute() {
    m_result = Mix::compute(m_in);
    m_exactEc = m_result.ecEstimate;
    m_rounded = false;
    if (m_roundAmounts) {
        const MixResult easy = Mix::roundAmounts(m_in, m_result);
        if (easy.valid) {
            m_result = easy;
            m_rounded = true;
        }
    }
    emit resultChanged();
}

void Mixer::resetWater() {
    const MixInput defaults;
    const MixInput before = m_in;
    for (const auto &f : fields)
        if (waterKeys().contains(QLatin1String(f.key)))
            m_in.*(f.member) = defaults.*(f.member);
    if (std::all_of(std::begin(fields), std::end(fields), [&](const Field &f) { return m_in.*(f.member) == before.*(f.member); }))
        return;   // nothing to reset, and an earlier reset can still be undone
    m_beforeReset = before;
    m_file.touch(waterKeys());
    emit inputChanged();
    recompute();
}

void Mixer::undoResetWater() {
    if (!m_beforeReset)
        return;
    for (const auto &f : fields)
        if (waterKeys().contains(QLatin1String(f.key)))
            m_in.*(f.member) = (*m_beforeReset).*(f.member);
    m_beforeReset.reset();
    m_file.touch(waterKeys());
    emit inputChanged();
    recompute();
}

void Mixer::copyToClipboard(const QString &text) {
    if (auto *clipboard = QGuiApplication::clipboard())
        clipboard->setText(text);
}

void Mixer::apply(const QJsonObject &object) {
    const MixInput before = m_in;
    const bool mass = m_massUnits, round = m_roundAmounts;
    for (const auto &f : fields) {
        const QJsonValue value = object.value(QLatin1String(f.key));
        if (!m_file.changedHere(f.key) && value.isDouble() && std::isfinite(value.toDouble()))
            m_in.*(f.member) = value.toDouble();
    }
    m_in.volume = std::clamp(m_in.volume, Mix::MinLitres, Mix::MaxLitres);
    if (!m_file.changedHere("massUnits"))
        m_massUnits = object.value("massUnits").toBool(m_massUnits);
    if (!m_file.changedHere("roundAmounts"))
        m_roundAmounts = object.value("roundAmounts").toBool(m_roundAmounts);

    bool changed = false, water = false;
    for (const auto &f : fields)
        if (m_in.*(f.member) != before.*(f.member)) {
            changed = true;
            water = water || waterKeys().contains(QLatin1String(f.key));
        }
    if (water)
        m_beforeReset.reset();
    if (changed)
        emit inputChanged();
    if (changed || round != m_roundAmounts)
        recompute();
    if (mass != m_massUnits)
        emit massUnitsChanged();
}

bool Mixer::save() { return write(200); }

bool Mixer::write(int waitMs) {
    const bool ok = m_file.save([this] {
        QJsonObject object;
        for (const auto &f : fields)
            object.insert(QLatin1String(f.key), m_in.*(f.member));
        object.insert("massUnits", m_massUnits);
        object.insert("roundAmounts", m_roundAmounts);
        return object;
    }, waitMs);
    if (m_file.error() != m_saveError) {
        m_saveError = m_file.error();
        emit saveErrorChanged();
    }
    return ok;
}
