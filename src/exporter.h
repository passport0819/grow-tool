#pragma once

#include <QObject>
#include <QStringList>
#include <QVariantMap>

class Climate;
class History;
class LightCalc;

// Saves the history as tables (CSV) for a spreadsheet: every reading kept,
// and the grow day by day. Numbers and separators as the system's own
// language writes them, so a double click opens them right.
class Exporter : public QObject {
    Q_OBJECT
public:
    Exporter(History *history, Climate *climate, LightCalc *light, QObject *parent = nullptr);

    // Writes both files into the folder (empty: the user's downloads) and
    // returns {ok, folder, files: [names], error}. Never replaces a file:
    // a second one on the same day gets a number.
    Q_INVOKABLE QVariantMap save(const QString &folder = {}) const;

    // The tables themselves, for tests. decimal: '.' or ','; with a comma
    // the columns are separated by semicolons.
    QString readings(QChar decimal) const;
    QString daily(QChar decimal) const;

private:
    History *m_history;
    Climate *m_climate;
    LightCalc *m_light;
};
