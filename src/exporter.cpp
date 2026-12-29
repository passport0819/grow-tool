#include "exporter.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QLocale>
#include <QStandardPaths>
#include <cmath>

#include "climate.h"
#include "history.h"
#include "light.h"
#include "platform.h"

namespace {

// One line of the table.
class Row {
public:
    explicit Row(QChar decimal) : m_decimal(decimal) {}
    void text(const QString &value) { m_cells << value; }
    void number(double value, int decimals) {
        m_cells << (std::isfinite(value) ? QString::number(value, 'f', decimals).replace('.', m_decimal) : QString());
    }
    // Low, mean, high; three empty cells without readings.
    void span(const Days::Span &span, int decimals) {
        const bool known = span.count > 0;
        number(known ? span.low : qQNaN(), decimals);
        number(known ? span.mean : qQNaN(), decimals);
        number(known ? span.high : qQNaN(), decimals);
    }
    QString line() const { return m_cells.join(m_decimal == ',' ? ';' : ',') + "\r\n"; }

private:
    QChar m_decimal;
    QStringList m_cells;
};

}

Exporter::Exporter(History *history, Climate *climate, LightCalc *light, QObject *parent)
    : QObject(parent), m_history(history), m_climate(climate), m_light(light) {}

QString Exporter::readings(QChar decimal) const {
    const QVariantList soil = m_history->soilChannels(), ports = m_history->fanPorts();
    Row head(decimal);
    for (const char *name : {"time", "temperature_C", "humidity_pct", "leaf_vpd_kPa", "light_umol_m2_s",
                             "room_temperature_C", "room_humidity_pct"})
        head.text(name);
    for (const QVariant &channel : soil)
        head.text("soil_" + channel.toString() + "_pct");
    for (const QVariant &port : ports)
        head.text("port_" + port.toString() + "_level");
    QString out = head.line();
    for (const History::Sample &s : m_history->samples()) {
        Row row(decimal);
        row.text(QDateTime::fromMSecsSinceEpoch(s.time).toString("yyyy-MM-dd HH:mm:ss"));
        row.number(s.temperature, 2);
        row.number(s.humidity, 2);
        row.number(History::value(s, "vpd", m_climate->leafOffsets()), 3);
        row.number(m_light->ppfdOf(s), 0);
        row.number(s.roomTemperature, 2);
        row.number(s.roomHumidity, 2);
        for (const QVariant &channel : soil)
            row.number(s.soil.value(channel.toInt(), qQNaN()), 1);
        for (const QVariant &port : ports)
            row.number(s.fans.contains(port.toInt()) ? s.fans.value(port.toInt()) : qQNaN(), 0);
        out += row.line();
    }
    return out;
}

QString Exporter::daily(QChar decimal) const {
    const QList<Days::Day> days = m_history->daysSince(0);
    QStringList soil;
    for (const Days::Day &day : days)
        for (auto it = day.all.spans.cbegin(); it != day.all.spans.cend(); ++it)
            if (it.key().startsWith("soil:") && !soil.contains(it.key()))
                soil << it.key();
    soil.sort();
    Row head(decimal);
    head.text("date");
    head.text("grow_day");
    head.text("hours_recorded");
    const QStringList air{"temperature_C", "humidity_pct", "leaf_vpd_kPa"};
    for (const char *light : {"", "_lamps_on", "_lamps_off"})
        for (const QString &name : air)
            for (const char *kind : {"_low", "_mean", "_high"})
                head.text(name + light + kind);
    head.text("light_mol_m2_d");
    head.text("vpd_in_target_pct");
    head.text("temperature_in_target_pct");
    for (const QString &key : soil)
        for (const char *kind : {"_low", "_mean", "_high"})
            head.text("soil_" + key.mid(5) + "_pct" + kind);
    QString out = head.line();
    for (const Days::Day &day : days) {
        Row row(decimal);
        row.text(day.date.toString(Qt::ISODate));
        const int growDay = m_climate->growDay(double(Days::startOf(day.date)));
        row.number(growDay > 0 ? growDay : qQNaN(), 0);
        row.number(day.hours, 1);
        for (const Days::Group *group : {&day.all, &day.on, &day.off}) {
            row.span(group->spans.value("temperature"), 1);
            row.span(group->spans.value("humidity"), 1);
            row.span(group->spans.value("vpd"), 2);
        }
        row.number(m_light->dliOf(day), 1);
        row.number(day.all.vpdJudged ? 100.0 * day.all.vpdGood / day.all.vpdJudged : qQNaN(), 0);
        row.number(day.all.temperatureJudged ? 100.0 * day.all.temperatureGood / day.all.temperatureJudged : qQNaN(), 0);
        for (const QString &key : soil)
            row.span(day.all.spans.value(key), 1);
        out += row.line();
    }
    return out;
}

QVariantMap Exporter::save(const QString &folder) const {
    const QString dir = folder.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) : folder;
    QVariantMap out{{"ok", false}, {"folder", dir}, {"files", QStringList()}, {"error", QString()}};
    const QChar decimal = QLocale::system().decimalPoint() == "," ? ',' : '.';
    const QString today = QDate::currentDate().toString(Qt::ISODate);
    QStringList files, made;
    const QList<QPair<QString, QString>> tables{{"grow-readings-", readings(decimal)}, {"grow-days-", daily(decimal)}};
    if (!QDir().mkpath(dir)) {
        out["error"] = tr("Could not create %1").arg(dir);
        return out;
    }
    for (const auto &[name, table] : tables) {
        QFile file;
        for (int n = 1; n < 1000; ++n) {
            file.setFileName(dir + '/' + name + today + (n > 1 ? "-" + QString::number(n) : QString()) + ".csv");
            // NewOnly: a file that is there is never written over.
            if (file.open(QIODevice::WriteOnly | QIODevice::NewOnly) || !file.exists())
                break;
        }
        if (file.isOpen())
            made << file.fileName();
        const QByteArray bytes = table.toUtf8();
        if (!file.isOpen() || file.write(bytes) != bytes.size() || !file.flush()) {
            out["error"] = tr("Could not write %1: %2").arg(file.fileName(), file.errorString());
            file.close();
            // Part of a table would look like all of it.
            for (const QString &path : std::as_const(made))
                QFile::remove(path);
            return out;
        }
        files << file.fileName().section('/', -1);
    }
    out["ok"] = true;
    out["files"] = files;
    return out;
}
