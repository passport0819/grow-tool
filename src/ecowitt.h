#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QTimer>
#include <QVariantList>

// Ecowitt soil moisture sensors (WH51) through their gateway on the home
// network. The gateway answers plain HTTP on port 80; nothing goes to the
// Ecowitt cloud. Field names follow the open-source Home Assistant
// integration github.com/alexlenk/ecowitt_local (MIT), read on 2026-12-08:
// GET /get_livedata_info has "ch_soil": [{"channel": "1", "name": "...",
// "battery": "5", "humidity": "38%"}].
namespace EcowittApi {

struct Soil {
    int channel = 0;
    QString name;
    double moisture = qQNaN();   // %
    QString battery;             // as the gateway reports it
};

bool parseSoil(const QJsonObject &live, QList<Soil> &out);

// How a WH51's battery stands. Gateways count in two ways: a flag (0 normal,
// 1 low), as Ecowitt describes it, or bars from 0 to 5, as newer firmware
// does (ecowitt_local, issues 174 and 290, read on 2026-12-29). So 1 is low
// either way. 0 is taken as normal until the gateway is known to count bars
// (bars), then as empty. Two bars are neither good nor low: such a sensor was
// seen going back and forth between one and two.
enum Battery { BatteryUnknown = 0, BatteryLow = 1, BatteryFair = 2, BatteryGood = 3 };
Battery batteryState(const QString &reported, bool bars = false);

// The gateway's own temperature (°C, converted from °F when reported so) and
// humidity (%), from "wh25": [{"intemp": "22.5", "unit": "C", "inhumi": "52%"}].
// NaN for what is missing.
void parseRoom(const QJsonObject &live, double &temperature, double &humidity);

// True when an answer of /get_livedata_info looks like a gateway's.
bool looksLikeGateway(const QJsonObject &live);

}

class Ecowitt : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString host READ host WRITE setHost NOTIFY hostChanged)
    Q_PROPERTY(int status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString message READ message NOTIFY statusChanged)
    Q_PROPERTY(bool searching READ searching NOTIFY searchingChanged)
    // [{channel, name, moisture, battery, batteryState (EcowittApi::Battery)}]
    Q_PROPERTY(QVariantList channels READ channels NOTIFY channelsChanged)
    Q_PROPERTY(QDateTime updated READ updated NOTIFY channelsChanged)
    // The gateway's own sensor, where it stands (room air), NaN when unknown.
    Q_PROPERTY(double roomTemperature READ roomTemperature NOTIFY channelsChanged)
    Q_PROPERTY(double roomHumidity READ roomHumidity NOTIFY channelsChanged)

public:
    enum Status { NotSet = 0, Connecting = 1, Connected = 2, Failed = 3 };
    Q_ENUM(Status)

    // settingsPath: where the gateway address is kept; empty means
    // ~/.config/calmag/sensors.json.
    explicit Ecowitt(const QString &settingsPath = {}, QObject *parent = nullptr);

    QString host() const { return m_host; }
    void setHost(const QString &host);
    int status() const { return m_status; }
    QString message() const { return m_message; }
    bool searching() const { return m_searching > 0; }
    QVariantList channels() const { return m_channels; }
    QDateTime updated() const { return m_updated; }
    double roomTemperature() const { return m_roomTemperature; }
    double roomHumidity() const { return m_roomHumidity; }

    void setPollInterval(int msec);
    // Does not write the settings file, for a look from the background.
    void setReadOnly(bool on) { m_readOnly = on; }
    // The gateway that was seen counting batteries in bars, empty without any.
    // One look alone cannot always tell; what an earlier one saw is handed in.
    QString barsHost() const { return m_barsHost; }
    void setBarsHost(const QString &host);

    Q_INVOKABLE void refresh();
    // Takes an address the search found; the one already set is asked anew.
    void useFound(const QString &host);
    // Whether a network interface may lead to the home network: not a VPN, nor
    // the inner networks of containers and virtual machines.
    static bool homeNetwork(const QString &name, bool pointToPoint);
    // Asks every address of the local /24 networks for live data and takes
    // the first gateway that answers.
    Q_INVOKABLE void search();

signals:
    void hostChanged();
    void statusChanged();
    void searchingChanged();
    void channelsChanged();

private:
    void setStatus(Status status, const QString &message);
    void save();
    // Drops the readings of a gateway that is no longer asked.
    void forgetReadings();
    // quiet: without "Asking …" while a failed gateway is tried again.
    void fetch(bool quiet);
    // Reads the address, and whose bars are known, from the settings file;
    // with onlyIfChanged, only when the file changed since the last read or
    // write (another process, the window or the background recorder, saved a
    // new address).
    void readSettings(bool onlyIfChanged);

    QString m_path;
    QString m_host;
    QNetworkAccessManager m_network;
    QTimer m_poll;
    Status m_status = NotSet;
    QString m_message;
    int m_searching = 0;
    bool m_found = false;
    QVariantList m_channels;
    QDateTime m_updated;
    double m_roomTemperature = qQNaN();
    double m_roomHumidity = qQNaN();
    QString m_barsHost;   // see barsHost()
    bool m_readOnly = false;
    QDateTime m_fileTime;
    qint64 m_fileSize = -1;
};
