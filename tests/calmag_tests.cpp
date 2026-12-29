#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QProcess>
#include <QRegularExpression>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QtTest>
#include <cmath>

#include "mix.h"
#include "mixer.h"
#include "theme.h"
#include "translator.h"
#include "vpd.h"
#include "climate.h"
#include "acinfinity.h"
#include "ecowitt.h"
#include "history.h"
#include "light.h"
#include "platform.h"
#include "secretstore.h"
#include "fakeserver.h"
#include "recording.h"
#include <QBuffer>

#include <QUrlQuery>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQmlExpression>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QQmlComponent>
#include <QQuickItem>
#include <memory>
#include <thread>
#include <chrono>

// Shape of /api/version=2.0/dev/getGroups as the cloud answers
// (values made up). grouptDevType is a port mask.
static const QByteArray groupsJson = R"({"code":200,"msg":"success.","data":[
 {"advName":"light","isOn":1,"isExist":1,"grouptDevType":3,"beginTime":960,"endTime":600,"switchTime":61,
  "currentMode":1,"runState":0,"onSpeed":4,"offSpeed":0},
 {"advName":"light","isOn":1,"isExist":1,"grouptDevType":3,"beginTime":600,"endTime":960,"switchTime":127,
  "currentMode":2,"runState":1,"onSpeed":10},
 {"advName":"climate","isOn":1,"isExist":1,"grouptDevType":4,"beginTime":960,"endTime":600,"switchTime":127,
  "currentMode":4,"settingMode":1,"targetTSwitch":1,"targetTemp":25,"targetHumiSwitch":1,"targetHumi":55,
  "autoHighTempSwitch":1,"autoHighTempC":28,"onSpeed":3,"offSpeed":0},
 {"advName":"climate","isOn":1,"isExist":1,"grouptDevType":8,"beginTime":540,"endTime":1020,"switchTime":255,
  "currentMode":6,"runState":1,"highVpdSwitch":1,"highVpd":11,"lowVpdSwitch":0,"lowVpd":9,"onSpeed":10},
 {"advName":"dry","isOn":0,"isExist":1,"grouptDevType":4,"beginTime":481,"endTime":480,"switchTime":5,
  "currentMode":4,"settingMode":0,"autoHighHumiSwitch":1,"autoHighHumi":61,"autoLowTempSwitch":"1",
  "autoLowTempC":"18","runState":1,"onSpeed":4,"offSpeed":1},
 {"advName":"gone","isOn":1,"isExist":0,"grouptDevType":1,"currentMode":1}
]})";

static const QByteArray devicesJson = R"({"code":200,"msg":"OK","data":[
 {"devId":"1000000000000001","devName":"Tent","devType":18,"online":1,"temperature":2456,"humidity":6123,"vpdnums":118,
  "deviceInfo":{"ports":[{"port":1,"portName":"Exhaust","speak":5,"online":1,"loadState":1,"isOpenAutomation":1},
                         {"port":2,"portName":"","speak":0,"online":0,"loadState":0},
                         {"port":0,"portName":"controller itself"}]}},
 {"devId":77,"devName":"Second","devType":11,"deviceInfo":{"online":0,"temperature":"2000","humidity":5000,"ports":null}}
]})";

static const QByteArray portSettingsJson = R"({"code":200,"data":{"devId":"1000000000000001","externalPort":1,
 "atType":3,"onSpead":7,"offSpead":0,"devSetting":{"a":1},"isOpenAutomation":false,"surplus":null,"targetVpd":1.25,
 "unknownField":42}})";

// Small windows around one QML part, for the review tests (F-009, F-011).
static const QByteArray numberFieldHost = R"(import QtQuick
import QtQuick.Window
Window {
    id: win
    width: 400; height: 120; visible: true
    property int edits: 0
    function endTyping() {}
    NumberField { width: 380; value: 0.2145; decimals: 2; onEdited: win.edits++ }
})";

static const QByteArray vpdChartHost = R"(import QtQuick
import QtQuick.Window
Window {
    id: win
    width: 600; height: 500; visible: true
    property bool pick: false
    function endTyping() {}
    function fmt(v, d) { return Number(v).toFixed(d) }
    function zone(z) { return "#888888" }
    VpdChart { objectName: "chart"; width: 560; zoneColor: win.zone; pickable: win.pick }
})";

// Expected numbers were produced by running the mix() and render() math of the
// original web calculator (giesswasser-mischer.html, 2026-12-03) in Node with
// the same inputs. The app must give the same recipe for the same inputs.
struct Reference {
    const char *name;
    MixInput in;
    double tap, ro, epsom, stockMl, gypsum, ca, mg, ec;
    bool belowRo, aboveTap;
};

static MixInput input(double ec, double ratio, double volume = 10) {
    MixInput in;
    in.targetEc = ec;
    in.ratio = ratio;
    in.volume = volume;
    return in;
}

class CalmagTests : public QObject {
    Q_OBJECT

private slots:
    void matchesTheWebCalculator_data() {
        QTest::addColumn<int>("index");
        for (int i = 0; i < 6; ++i)
            QTest::newRow(references()[i].name) << i;
    }

    void matchesTheWebCalculator() {
        QFETCH(int, index);
        const Reference &ref = references()[index];
        const MixResult r = Mix::compute(ref.in);
        QVERIFY(r.valid);
        auto near = [](double a, double b) { return std::abs(a - b) < 1e-9; };
        QVERIFY2(near(r.tapLitres, ref.tap), qPrintable(QString::number(r.tapLitres, 'g', 15)));
        QVERIFY(near(r.roLitres, ref.ro));
        QVERIFY(near(r.epsomGrams, ref.epsom));
        QVERIFY(near(r.stockMl, ref.stockMl));
        QVERIFY(near(r.gypsumGrams, ref.gypsum));
        QVERIFY(near(r.calcium, ref.ca));
        QVERIFY(near(r.magnesium, ref.mg));
        QVERIFY(near(r.ecEstimate, ref.ec));
        QCOMPARE(r.belowRo, ref.belowRo);
        QCOMPARE(r.aboveTap, ref.aboveTap);
        QVERIFY(near(r.tapRatio, 2.0 * 40.078 / (0.4 * 24.305)));
    }

    void gypsumOverTheSolubilityLimitWarns() {
        // Gypsum adds about 1150 µS/cm per g/l, so the slider's 800 µS/cm can
        // never need 2 g/l; only a much higher target EC gets there.
        MixInput in = input(3500, 12);
        in.tapCa = 0.1;  // soft water needs a lot of calcium from gypsum
        in.tapMg = 2;
        const MixResult r = Mix::compute(in);
        QVERIFY(r.valid);
        QVERIFY(r.gypsumUndissolved);
    }

    void nonsenseWaterValuesAreInvalidNotNaN() {
        MixInput in = input(400, 3);
        in.tapEc = 5;
        in.roEc = 10;  // RO saltier than tap: no way to reach anything
        in.epsomEc = 0;
        in.tapCa = in.tapMg = 0;
        const MixResult r = Mix::compute(in);
        QVERIFY(!r.valid);

        MixInput noMg = input(400, 3);
        noMg.epsomMgPercent = 0;
        QVERIFY(!Mix::compute(noMg).valid);

        // Neither calcium nor magnesium: there is no ratio to reach.
        MixInput bare = input(400, 3);
        bare.tapCa = bare.tapMg = 0;
        QVERIFY(!Mix::compute(bare).valid);
        MixInput negative = input(400, 3);
        negative.tapCa = -2;
        QVERIFY(!Mix::compute(negative).valid);
        // The EC of the RO water itself leaves no room for anything.
        MixInput same = input(400, 3);
        same.targetEc = same.roEc;
        QVERIFY(Mix::compute(same).belowRo);
    }

    void tapWithoutMagnesiumHasNoRatio() {
        MixInput in = input(400, 3);
        in.tapMg = 0;
        const MixResult r = Mix::compute(in);
        QVERIFY(std::isinf(r.tapRatio));
        QVERIFY(r.valid);
        QVERIFY(r.epsomGrams > 0);
    }

    void roundingFindsWholeLitresAndGrams() {
        // 18 l at 320 µS/cm and 2.4 : 1: 8 l, 12 l and 2 g keep the water values.
        const MixInput in = input(320, 2.4, 18);
        const MixResult r = Mix::roundAmounts(in, Mix::compute(in));
        QVERIFY(r.valid);
        QVERIFY(std::abs(r.tapLitres - 8) < 1e-9);
        QVERIFY(std::abs(r.roLitres - 12) < 1e-9);
        QVERIFY(std::abs(r.epsomGrams - 2) < 1e-9);
        QVERIFY(std::abs(r.totalLitres - 20) < 1e-9);
        // By hand: (8 * 600 + 12 * 10 + 2 * 730) / 20, and Ca over Mg.
        QVERIFY(std::abs(r.ecEstimate - 6380.0 / 20) < 1e-9);
        QVERIFY(std::abs(r.mixRatio - 8 * 2.0 * 40.078 / (8 * 0.4 * 24.305 + 2 * 96.5)) < 1e-9);
    }

    void roundingPutsTheWaterValuesBeforeTheAmount() {
        // No other allowed whole recipe near 20 l may match EC and Ca:Mg clearly better.
        const auto off = [](const MixInput &in, double tap, double ro, double salt) {
            const double ec = (tap * in.tapEc + ro * in.roEc + salt * in.epsomEc) / (tap + ro);
            const double ratio = tap * in.tapCa * Mix::CaMolarMass
                               / (tap * in.tapMg * Mix::MgMolarMass + salt * in.epsomMgPercent * 10);
            const double ecOff = std::abs(ec / in.targetEc - 1) / Mix::RoundEcTolerance;
            const double ratioOff = std::abs(ratio / in.ratio - 1) / Mix::RoundRatioTolerance;
            // Outside either limit it is no alternative at all.
            return ecOff > 1 || ratioOff > 1 ? 1e9 : ecOff * ecOff + ratioOff * ratioOff;
        };
        int checked = 0;
        for (int ec = 200; ec <= 400; ec += 10) {
            for (int tenth = 20; tenth <= 35; ++tenth) {
                const MixInput in = input(ec, tenth / 10.0, 20);
                const MixResult r = Mix::roundAmounts(in, Mix::compute(in));
                const auto whole = [](double v) { return std::abs(v - std::round(v)) < 1e-6; };
                if (!r.valid || !whole(r.tapLitres) || !whole(r.roLitres) || !whole(r.epsomGrams))
                    continue;
                ++checked;
                const double got = off(in, r.tapLitres, r.roLitres, r.epsomGrams);
                for (int tap = 1; tap <= 24; ++tap)
                    for (int ro = std::max(0, 16 - tap); ro <= 24 - tap; ++ro)
                        for (int salt = 0; salt <= 10; ++salt)
                            QVERIFY(off(in, tap, ro, salt) > got - 0.011);
            }
        }
        QVERIFY(checked > 10);
    }

    void roundingStaysWithinTheTolerances() {
        const auto onTenths = [](double v) { return std::abs(v * 10 - std::round(v * 10)) < 1e-6; };
        int whole = 0, found = 0, all = 0;
        for (double volume : {1.0, 2.0, 5.0, 8.0, 10.0, 15.0, 20.0, 22.5, 24.0, 25.0}) {
            for (int ec = 100; ec <= 800; ec += 50) {
                for (double ratio : {1.0, 2.0, 2.5, 3.0, 3.5, 5.0, 10.0, 12.0}) {
                    const MixInput in = input(ec, ratio, volume);
                    const MixResult exact = Mix::compute(in);
                    const MixResult r = Mix::roundAmounts(in, exact);
                    ++all;
                    if (!r.valid)
                        continue;
                    ++found;
                    QVERIFY(onTenths(r.tapLitres) && onTenths(r.roLitres));
                    QVERIFY(r.roLitres > -1e-9);
                    QVERIFY(r.totalLitres <= Mix::MaxLitres + 1e-6);
                    QVERIFY(std::abs(r.totalLitres / volume - 1) <= Mix::RoundVolumeTolerance + 1e-6);
                    QVERIFY(std::abs(r.ecEstimate / exact.ecEstimate - 1) <= Mix::RoundEcTolerance + 1e-6);
                    QVERIFY(std::abs(r.mixRatio / ratio - 1) <= Mix::RoundRatioTolerance + 1e-6);
                    QCOMPARE(r.aboveTap, exact.aboveTap);
                    const double salt = r.epsomGrams + r.gypsumGrams;
                    whole += std::abs(salt - std::round(salt)) < 1e-6
                          && std::abs(r.tapLitres - std::round(r.tapLitres)) < 1e-6
                          && std::abs(r.roLitres - std::round(r.roLitres)) < 1e-6;
                }
            }
        }
        qInfo("rounded %d of %d, %d of them to whole litres and grams", found, all, whole);
        QVERIFY(found > all * 9 / 10);
    }

    void roundingGivesUpOnUnusableInput() {
        MixInput in = input(400, 3);
        in.volume = 0;
        QVERIFY(!Mix::roundAmounts(in, Mix::compute(in)).valid);
        in = input(5, 3);   // below the RO water's EC
        QVERIFY(!Mix::roundAmounts(in, Mix::compute(in)).valid);
        in = input(400, 3);
        in.epsomMgPercent = 0;
        QVERIFY(!Mix::roundAmounts(in, Mix::compute(in)).valid);
        in = input(400, 3, 26);   // more than the tank holds
        QVERIFY(!Mix::roundAmounts(in, Mix::compute(in)).valid);
    }

    void mixerKeepsTheAmountWithinTheTank() {
        QTemporaryDir dir;
        const QString path = dir.filePath("settings.json");
        write(path, "{\"volume\": 60}");
        Mixer mixer(path);
        QCOMPARE(mixer.volume(), 25.0);
        mixer.set_volume(8);
        mixer.set_volume(1000);
        QCOMPARE(mixer.volume(), 25.0);
        mixer.set_volume(0);
        QCOMPARE(mixer.volume(), 0.1);
    }

    void mixerRoundsOnRequest() {
        QTemporaryDir dir;
        const QString path = dir.filePath("settings.json");
        {
            Mixer mixer(path);
            mixer.set_targetEc(320);
            mixer.set_ratio(2.4);
            mixer.set_volume(18);
            QVERIFY(!mixer.roundAmounts());
            const double exactTap = mixer.tapLitres();
            mixer.setRoundAmounts(true);
            QVERIFY(mixer.rounded());
            QCOMPARE(mixer.tapLitres(), 8.0);
            QCOMPARE(mixer.totalLitres(), 20.0);
            QCOMPARE(mixer.volume(), 18.0);   // the wish stays
            QCOMPARE(qRound(mixer.exactEc()), 320);
            mixer.setRoundAmounts(false);
            QVERIFY(!mixer.rounded());
            QCOMPARE(mixer.tapLitres(), exactTap);
            mixer.setRoundAmounts(true);
            mixer.set_targetEc(5);   // nothing to round: the exact recipe shows
            QVERIFY(!mixer.rounded());
            QVERIFY(mixer.belowRo());
            mixer.set_targetEc(320);
        }
        Mixer again(path);
        QVERIFY(again.roundAmounts());
        QVERIFY(again.rounded());
    }

    void mixerSavesAndRestores() {
        QTemporaryDir dir;
        const QString path = dir.filePath("sub/settings.json");
        {
            Mixer mixer(path);
            QCOMPARE(mixer.targetEc(), 400.0);
            mixer.set_targetEc(250);
            mixer.set_tapCa(1.5);
            QVERIFY(mixer.save());
            QVERIFY(mixer.saveError().isEmpty());
        }
        Mixer again(path);
        QCOMPARE(again.targetEc(), 250.0);
        QCOMPARE(again.tapCa(), 1.5);
        QCOMPARE(again.ratio(), 3.0);
    }

    void mixerSavesOnItsOwn() {
        QTemporaryDir dir;
        const QString path = dir.filePath("settings.json");
        Mixer mixer(path);
        mixer.set_volume(7.5);
        QTRY_VERIFY(QFile::exists(path));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object().value("volume").toDouble(), 7.5);
    }

    void mixerIgnoresBrokenSettings() {
        QTemporaryDir dir;
        const QString path = dir.filePath("settings.json");
        write(path, "{\"targetEc\": \"loud\", \"ratio\": 2.5, garbage");
        Mixer broken(path);
        QCOMPARE(broken.targetEc(), 400.0);
        write(path, "{\"targetEc\": \"loud\", \"ratio\": 2.5}");
        Mixer partly(path);
        QCOMPARE(partly.targetEc(), 400.0);
        QCOMPARE(partly.ratio(), 2.5);
    }

    void mixerRecomputesAndResetsWater() {
        QTemporaryDir dir;
        Mixer mixer(dir.filePath("settings.json"));
        QSignalSpy spy(&mixer, &Mixer::resultChanged);
        mixer.set_ratio(12);
        QCOMPARE(spy.count(), 1);
        QVERIFY(mixer.gypsumGrams() > 0);
        QCOMPARE(mixer.epsomGrams(), 0.0);
        mixer.set_tapEc(900);
        mixer.resetWater();
        QCOMPARE(mixer.tapEc(), 600.0);
        QCOMPARE(mixer.ratio(), 12.0);
    }

    void mixerReportsUnwritableSettings() {
        QTemporaryDir dir;
        write(dir.filePath("blocker"), "a file where a folder should be");
        Mixer mixer(dir.filePath("blocker/settings.json"));
        QVERIFY(!mixer.save());
        QVERIFY(!mixer.saveError().isEmpty());
    }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QString("black"));
        QVERIFY(theme.dark());
    }

    void themeReadsColorsAndMode() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        write(dir.path() + "/theme/colors.toml",
              "mode = \"light\"\naccent = \"#112233\"\nbackground = \"#fafafa\"\nforeground = \"#101010\"\n");
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QString("#112233"));
        QCOMPARE(theme.accentForeground(), QString("white"));
        QCOMPARE(theme.background(), QString("#fafafa"));
        QCOMPARE(theme.foreground(), QString("#101010"));
        QVERIFY(!theme.dark());
    }

    void themeFollowsAThemeSwitch() {
        QTemporaryDir dir;
        QDir(dir.path()).mkpath("theme");
        write(dir.path() + "/theme/colors.toml", "accent = \"#112233\"\n");
        Theme theme(dir.path());
        QFile::remove(dir.path() + "/theme/colors.toml");
        write(dir.path() + "/theme/colors.toml", "accent = \"#445566\"\nbackground = \"#ffffff\"\n");
        QTRY_COMPARE_WITH_TIMEOUT(theme.accent(), QString("#445566"), 20000);   // a busy computer
        QVERIFY(!theme.dark());
    }

    // Hyprland says when its settings were read anew; nothing is asked before.
    void themeFollowsHyprlandRounding() {
        // The theme's folder and the one above are watched: nothing else may
        // write there.
        QTemporaryDir dir;
        QVERIFY(QDir().mkpath(dir.filePath("omarchy/current")));
        const QString response = dir.filePath("response.json"), command = dir.filePath("hyprctl"), asked = dir.filePath("asked");
        write(command, "#!/bin/sh\necho x >> '" + asked.toUtf8() + "'\ncat '" + response.toUtf8() + "'\n");
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner));
        write(response, "{\"int\":3}");
        QLocalServer hyprland;
        if (!hyprland.listen(dir.filePath("events")))
            QSKIP("no local sockets here (a sandbox)");
        Theme theme(dir.filePath("omarchy/current"), nullptr, command, dir.filePath("events"));
        QTRY_COMPARE(theme.radius(), 3);
        const auto times = [&] { return QFileInfo(asked).size() / 2; };
        const qint64 before = times();
        // Longer than the second after which it was asked again until 0.14.2.
        QTest::qWait(1500);
        QCOMPARE(times(), before);
        QTRY_VERIFY(hyprland.hasPendingConnections());
        QLocalSocket *events = hyprland.nextPendingConnection();
        write(response, "{\"int\":6}");
        events->write("activewindow>>kitty,configreloaded>>\nworkspace>>2\n");
        events->flush();
        QTest::qWait(200);
        QCOMPARE(times(), before);
        events->write("configrel");   // a line may come in pieces
        events->flush();
        events->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 6);
        QCOMPARE(times(), before + 1);
    }

    // Leaf VPD values copied from the chart tab of the Pulse Grow "VPD Chart
    // Maker and Calculator" spreadsheet (Celsius, leaf temperature -2 °C).
    void vpdMatchesTheSpreadsheetChart_data() {
        QTest::addColumn<double>("air");
        QTest::addColumn<double>("humidity");
        QTest::addColumn<double>("expected");
        QTest::newRow("G8 10 °C 100 %") << 10.0 << 100.0 << -0.1551799112;
        QTest::newRow("BE8 10 °C 0 %") << 10.0 << 0.0 << 1.072712708;
        QTest::newRow("AK15 17 °C 40 %") << 17.0 << 40.0 << 0.9301942888;
        QTest::newRow("AA23 25 °C 60 %") << 25.0 << 60.0 << 0.9087009852;
        QTest::newRow("W23 25 °C 68 %") << 25.0 << 68.0 << 0.6553015573;
        QTest::newRow("Q30 32 °C 80 %") << 32.0 << 80.0 << 0.4392158283;
        QTest::newRow("G43 45 °C 100 %") << 45.0 << 100.0 << -0.9427478702;
        QTest::newRow("BE43 45 °C 0 %") << 45.0 << 0.0 << 8.638504681;
    }

    void vpdMatchesTheSpreadsheetChart() {
        QFETCH(double, air);
        QFETCH(double, humidity);
        QFETCH(double, expected);
        QVERIFY2(std::abs(Vpd::leafVpd(air, humidity, -2) - expected) < 1e-8,
                 qPrintable(QString::number(Vpd::leafVpd(air, humidity, -2), 'g', 12)));
    }

    void vpdAirValueAndZones() {
        // Air VPD without leaf offset equals the leaf VPD at offset 0.
        QVERIFY(std::abs(Vpd::airVpd(25.5, 68) - Vpd::leafVpd(25.5, 68, 0)) < 1e-12);
        // Band edges count as inside, as in the spreadsheet's colour rules.
        QCOMPARE(Vpd::zone(0.9, Vpd::Veg), Vpd::Ideal);
        QCOMPARE(Vpd::zone(1.1, Vpd::Veg), Vpd::Ideal);
        QCOMPARE(Vpd::zone(1.2, Vpd::Veg), Vpd::Good);
        QCOMPARE(Vpd::zone(1.6, Vpd::Veg), Vpd::Acceptable);
        QCOMPARE(Vpd::zone(1.8, Vpd::Veg), Vpd::Outside);
        QCOMPARE(Vpd::zone(0.7, Vpd::Clone), Vpd::Ideal);
        QCOMPARE(Vpd::zone(2.3, Vpd::Flower), Vpd::Acceptable);
        QCOMPARE(Vpd::zone(-0.1, Vpd::Flower), Vpd::Outside);
    }

    void vpdHumidityRangeHitsTheBand() {
        double low = 0, high = 0;
        const Vpd::Band ideal = Vpd::bands(Vpd::Veg).ideal;
        QVERIFY(Vpd::humidityFor(ideal, 25.5, -0.5, low, high));
        QVERIFY(low < high);
        QVERIFY(std::abs(Vpd::leafVpd(25.5, low, -0.5) - ideal.high) < 1e-9);
        QVERIFY(std::abs(Vpd::leafVpd(25.5, high, -0.5) - ideal.low) < 1e-9);
        // At 10 °C even bone-dry air stays below the flower band.
        QVERIFY(!Vpd::humidityFor(Vpd::bands(Vpd::Flower).ideal, 10, -2, low, high));
    }

    void climateSavesAndRestoresApartFromTheMixer() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/vpd.json";
        {
            Climate climate(path);
            QCOMPARE(climate.stage(), 1);
            climate.setAirTemperature(27);
            climate.setHumidity(140);
            climate.setStage(7);
            climate.setLeafOffset(-1.5);
            QVERIFY(climate.save());
        }
        Climate again(path);
        QCOMPARE(again.airTemperature(), 27.0);
        QCOMPARE(again.humidity(), 100.0);
        QCOMPARE(again.stage(), 2);
        QCOMPARE(again.leafOffset(), -1.5);
        QCOMPARE(again.zone(), int(Vpd::zone(again.leafVpd(), 2)));
        QCOMPARE(again.bands().first().toDouble(), 1.2);
    }

    void climateKeepsValuesFinite() {
        // A typo like -263 °C leaf offset, or a hand-edited file, must not
        // overflow the saturation formula into "inf kPa" (review F-004/F-009).
        QTemporaryDir dir;
        const QString path = dir.path() + "/vpd.json";
        {
            Climate climate(path);
            climate.setLeafOffset(-263);
            QCOMPARE(climate.leafOffset(), -Climate::MaxOffset);
            climate.setAirTemperature(-500);
            QCOMPARE(climate.airTemperature(), Climate::MinAir);
            QVERIFY(std::isfinite(climate.leafVpd()));
        }
        write(path, R"({"airTemperature": 900, "leafOffset": -263, "humidity": 50})");
        Climate loaded(path);
        QCOMPARE(loaded.airTemperature(), Climate::MaxAir);
        QCOMPARE(loaded.leafOffset(), -Climate::MaxOffset);
        QVERIFY(std::isfinite(loaded.leafVpd()));
    }

    void climateWritesAtExitOnlyWhatIsPending() {
        // Closing a window without changes must not overwrite a newer file
        // (review F-007).
        QTemporaryDir dir;
        const QString path = dir.path() + "/vpd.json";
        {
            Climate first(path);
            write(path, R"({"airTemperature": 30})");
        }
        Climate again(path);
        QCOMPARE(again.airTemperature(), 30.0);
    }

    void parseAcInfinityAutomations() {
        QList<AcInfinityApi::Automation> list;
        QVERIFY(AcInfinityApi::parseAutomations(QJsonDocument::fromJson(groupsJson).object(), list));
        QCOMPARE(list.size(), 5);   // the deleted entry is left out
        QCOMPARE(list[0].group, QString("light"));
        QVERIFY(list[0].groupOn);
        QCOMPARE(list[0].ports, 3);
        QCOMPARE(list[0].begin, 960);
        QCOMPARE(list[0].end, 600);
        // 61 as the phone app saved "M, W, Th, F, Sa".
        QVERIFY(!list[0].everyDay);
        QCOMPARE(list[0].days, 61);
        QVERIFY(!list[0].allDay);
        QCOMPARE(list[0].mode, int(AcInfinityApi::AutomationOn));
        QVERIFY(!list[0].running);
        QCOMPARE(list[0].onSpeed, 4);
        QCOMPARE(list[1].mode, int(AcInfinityApi::AutomationOff));
        QVERIFY(list[1].running);
        // Auto with settingMode 1 is the target mode; only its own conditions count.
        QCOMPARE(list[2].mode, int(AcInfinityApi::AutomationTarget));
        QCOMPARE(list[2].targetTemp, 25.0);
        QCOMPARE(list[2].targetHumidity, 55.0);
        QVERIFY(std::isnan(list[2].tempAbove));
        // VPD in tenths of a kPa; a condition with its switch off is NaN.
        QCOMPARE(list[3].mode, int(AcInfinityApi::AutomationVpd));
        QVERIFY(list[3].allDay);
        QVERIFY(list[3].everyDay);
        QCOMPARE(list[3].vpdAbove, 1.1);
        QVERIFY(std::isnan(list[3].vpdBelow));
        // A switched-off group never runs; numbers may come as text.
        QCOMPARE(list[4].mode, int(AcInfinityApi::AutomationAuto));
        QVERIFY(!list[4].groupOn);
        QVERIFY(!list[4].running);
        QVERIFY(!list[4].everyDay);
        QCOMPARE(list[4].days, 5);   // Monday and Wednesday
        QCOMPARE(list[4].humidityAbove, 61.0);
        QCOMPARE(list[4].tempBelow, 18.0);
        QVERIFY(std::isnan(list[4].humidityBelow));

        QVERIFY(!AcInfinityApi::parseAutomations(QJsonObject{{"code", 200}}, list));
    }

    // A lamp step-up as weekday automations: level 5 Thu+Fri, 6 Sat+Sun,
    // 7 Mon–Wed, each 20:00–08:00. The next drop is from 7 to 5 on Thursday.
    static QList<AcInfinityApi::Automation> stepUp() {
        QList<AcInfinityApi::Automation> list;
        const auto on = [](int days, int speed) {
            AcInfinityApi::Automation a;
            a.group = "Bloom lights";
            a.groupOn = true;
            a.ports = 3;
            a.begin = 1200;
            a.end = 480;
            a.days = days;
            a.everyDay = days == 0x7f;
            a.mode = AcInfinityApi::AutomationOn;
            a.onSpeed = speed;
            return a;
        };
        // Bit 0 = Monday … bit 6 = Sunday.
        list << on(0x08 | 0x10, 5) << on(0x20 | 0x40, 6) << on(0x01 | 0x02 | 0x04, 7);
        AcInfinityApi::Automation off = on(0x7f, 0);
        off.begin = 480;
        off.end = 1200;
        off.mode = AcInfinityApi::AutomationOff;
        list << off;
        return list;
    }

    void lightDropFindsTheRestartOfAStepUp() {
        const QList<AcInfinityApi::Automation> list = stepUp();
        // Thursday noon, before the first level-5 night; after a night at 4
        // tonight is no drop.
        const QDateTime thu(QDate(2026, 3, 12), QTime(12, 0));
        QCOMPARE(thu.date().dayOfWeek(), 4);
        AcInfinityApi::SpeedDrop drop = AcInfinityApi::nextSpeedDrop(list, 1, thu, 4);
        QVERIFY(drop.at.isValid());
        // Mon–Wed at 7, then on Thursday back to 5: at midnight, in the
        // middle of the night's light, as the controller goes by the weekday
        // of the moment, not of the window's start.
        QCOMPARE(drop.at, QDateTime(QDate(2026, 3, 19), QTime(0, 0)));
        QCOMPARE(drop.from, 7);
        QCOMPARE(drop.to, 5);
        // Unknown last speed: the next window is not taken for a drop.
        QCOMPARE(AcInfinityApi::nextSpeedDrop(list, 1, thu).at, QDateTime(QDate(2026, 3, 19), QTime(0, 0)));
        // In the middle of the step-up the same drop is next.
        drop = AcInfinityApi::nextSpeedDrop(list, 2, QDateTime(QDate(2026, 3, 15), QTime(23, 0)), 6);
        QCOMPARE(drop.at, QDateTime(QDate(2026, 3, 19), QTime(0, 0)));
        // Before midnight the lamp is at 7 and the drop is an hour away.
        drop = AcInfinityApi::nextSpeedDrop(list, 1, QDateTime(QDate(2026, 3, 18), QTime(23, 0)), 7);
        QCOMPARE(drop.at, QDateTime(QDate(2026, 3, 19), QTime(0, 0)));
        QCOMPARE(drop.from, 7);
        QCOMPARE(drop.to, 5);
        // Just after it, the lamp already runs at 5: nothing more to come tonight.
        drop = AcInfinityApi::nextSpeedDrop(list, 1, QDateTime(QDate(2026, 3, 19), QTime(1, 0)), 7);
        QCOMPARE(drop.at, QDateTime(QDate(2026, 3, 26), QTime(0, 0)));
        // With the lamps off, the night that begins lower than the last one
        // reached is still told.
        drop = AcInfinityApi::nextSpeedDrop(list, 1, QDateTime(QDate(2026, 3, 19), QTime(12, 0)), 7);
        QCOMPARE(drop.at, QDateTime(QDate(2026, 3, 19), QTime(20, 0)));
        QCOMPARE(drop.from, 7);
        // Forgotten: after the drop the next one is a week later.
        drop = AcInfinityApi::nextSpeedDrop(list, 1, QDateTime(QDate(2026, 3, 19), QTime(21, 0)));
        QCOMPARE(drop.at, QDateTime(QDate(2026, 3, 26), QTime(0, 0)));
        // A port without these entries has none.
        QVERIFY(!AcInfinityApi::nextSpeedDrop(list, 3, thu).at.isValid());
    }

    void lightDropIgnoresPlainSchedules() {
        QList<AcInfinityApi::Automation> list = stepUp();
        // Cleaned up: level 7 every day, the others gone.
        list.removeFirst();
        list.removeFirst();
        list[0].days = 0x7f;
        list[0].everyDay = true;
        const QDateTime now(QDate(2026, 3, 20), QTime(9, 0));
        QVERIFY(!AcInfinityApi::nextSpeedDrop(list, 1, now).at.isValid());
        // One weekday entry with one speed (e.g. light only on some days) never drops.
        list[0].days = 61;
        list[0].everyDay = false;
        QVERIFY(!AcInfinityApi::nextSpeedDrop(list, 1, now).at.isValid());
        // A switched-off group does not count.
        list = stepUp();
        for (AcInfinityApi::Automation &a : list)
            a.groupOn = false;
        QVERIFY(!AcInfinityApi::nextSpeedDrop(list, 1, now).at.isValid());
    }

    void lightDropReminderLevels() {
        const QDateTime at(QDate(2026, 3, 19), QTime(20, 0));
        QCOMPARE(AcInfinityApi::dropReminder(at, at.addDays(-3)), 0);
        QCOMPARE(AcInfinityApi::dropReminder(at, at.addSecs(-47 * 3600)), 1);
        QCOMPARE(AcInfinityApi::dropReminder(at, at.addSecs(-23 * 3600)), 2);
        QCOMPARE(AcInfinityApi::dropReminder(at, at.addSecs(60)), 0);
        QCOMPARE(AcInfinityApi::dropReminder(QDateTime(), at), 0);
    }

    void lightDropNoticeIsSentTwice() {
        const QVariantMap drop{{"at", QDateTime(QDate(2026, 3, 19), QTime(20, 0))}, {"from", 7}, {"to", 5}};
        QVERIFY(lightDropNotice(drop, QDateTime(QDate(2026, 3, 16), QTime(12, 0))).isEmpty());
        const QVariantMap early = lightDropNotice(drop, QDateTime(QDate(2026, 3, 18), QTime(12, 0)));
        const QVariantMap late = lightDropNotice(drop, QDateTime(QDate(2026, 3, 19), QTime(12, 0)));
        QCOMPARE(early.value("urgency").toString(), QString("normal"));
        QCOMPARE(late.value("urgency").toString(), QString("critical"));
        QVERIFY(early.value("mark") != late.value("mark"));
        QVERIFY(late.value("body").toString().contains("19.3."));
        QVERIFY(late.value("body").toString().contains("20:00"));
        QVERIFY(lightDropNotice(drop, QDateTime(QDate(2026, 3, 19), QTime(21, 0))).isEmpty());
        // The notice's own words are in the German catalog.
        QTemporaryDir dir;
        write(dir.path() + "/language", "de\n");
        Translator translator(dir.path() + "/language", ":/i18n");
        QVERIFY(!translator.translate("Main", "Light step-up starts again").isNull());
    }

    void lightDropIsPublished() {
        // Light on some weekdays at one speed (the port now runs at 5): no drop.
        FakeServer server;
        QByteArray groups = R"({"code":200,"data":[
 {"advName":"light","isOn":1,"grouptDevType":1,"beginTime":1200,"endTime":480,"switchTime":61,
  "currentMode":1,"onSpeed":6,"isExist":1}]})";
        server.handler = [&groups](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return devicesJson;
            if (r.path == "/api/dev/getdevModeSettingList")
                return portSettingsJson;
            if (r.path == "/api/version=2.0/dev/getGroups")
                return groups;
            return R"({"code":404})";
        };
        MemoryStore store;
        store.write("acinfinity-token", "tok123");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_VERIFY(!ac.controllers().isEmpty());
        QTest::qWait(200);
        QVERIFY(ac.lightDrop().isEmpty());

        // Two entries for port 1 with different speeds on different days.
        groups = R"({"code":200,"data":[
 {"advName":"Bloom lights","isOn":1,"grouptDevType":1,"beginTime":1200,"endTime":480,"switchTime":15,
  "currentMode":1,"onSpeed":5,"isExist":1},
 {"advName":"Bloom lights","isOn":1,"grouptDevType":1,"beginTime":1200,"endTime":480,"switchTime":112,
  "currentMode":1,"onSpeed":7,"isExist":1}]})";
        ac.refresh();
        QTRY_VERIFY(!ac.lightDrop().isEmpty());
        const QVariantMap drop = ac.lightDrop();
        QCOMPARE(drop.value("from").toInt(), 7);
        QCOMPARE(drop.value("to").toInt(), 5);
        QCOMPARE(drop.value("port").toInt(), 1);
        const QDateTime at = drop.value("at").toDateTime();
        QVERIFY(at > QDateTime::currentDateTime());
        QCOMPARE(at.date().dayOfWeek(), 1);   // back to 5 on Monday
        QCOMPARE(at.time(), QTime(0, 0));      // in the night's light, not at its start
    }

    void parseAcInfinityDevices() {
        QList<AcInfinityApi::Controller> devices;
        QString error;
        QVERIFY(AcInfinityApi::parseDevices(QJsonDocument::fromJson(devicesJson).object(), devices, error));
        QCOMPARE(devices.size(), 2);
        const auto &tent = devices[0];
        QCOMPARE(tent.id, QString("1000000000000001"));
        QCOMPARE(tent.name, QString("Tent"));
        QCOMPARE(tent.type, 18);
        QVERIFY(tent.online);
        QCOMPARE(tent.temperature, 24.56);
        QCOMPARE(tent.humidity, 61.23);
        QCOMPARE(tent.vpd, 1.18);
        QCOMPARE(tent.ports.size(), 2);   // port 0 is the controller, not a device
        QCOMPARE(tent.ports[0].name, QString("Exhaust"));
        QCOMPARE(tent.ports[0].speed, 5);
        QVERIFY(tent.ports[0].online);
        QCOMPARE(tent.ports[0].state, 1);
        // An automation from the AC Infinity app drives the port; atType then stays at its old value.
        QVERIFY(tent.ports[0].automation);
        QVERIFY(!tent.ports[1].automation);
        QVERIFY(!tent.ports[1].online);
        // Values only inside deviceInfo, numbers as text, ids as numbers.
        QCOMPARE(devices[1].id, QString("77"));
        QVERIFY(!devices[1].online);
        QCOMPARE(devices[1].temperature, 20.0);
        QVERIFY(std::isnan(devices[1].vpd));
        QVERIFY(devices[1].ports.isEmpty());

        QVERIFY(!AcInfinityApi::parseDevices(QJsonObject{{"code", 200}}, devices, error));
        QVERIFY(!error.isEmpty());
    }

    void buildAcInfinityModeQuery() {
        const QJsonObject settings = QJsonDocument::fromJson(portSettingsJson).object().value("data").toObject();
        const AcInfinityApi::Fields fields = AcInfinityApi::modeQuery(settings, "1000000000000001", 1, AcInfinityApi::On, 4);
        QHash<QString, QString> map;
        for (const auto &[k, v] : fields)
            map.insert(k, v);
        QCOMPARE(fields.size(), 137);          // every control field of the reference, once
        QCOMPARE(map.size(), 137);
        QCOMPARE(map.value("devId"), QString("1000000000000001"));
        QCOMPARE(map.value("externalPort"), QString("1"));
        QCOMPARE(map.value("atType"), QString("2"));
        QCOMPARE(map.value("onSpead"), QString("4"));
        QCOMPARE(map.value("offSpead"), QString("0"));
        QCOMPARE(map.value("devSetting"), QString(R"({"a":1})"));
        QCOMPARE(map.value("isOpenAutomation"), QString("false"));
        QCOMPARE(map.value("surplus"), QString("0"));       // null
        QCOMPARE(map.value("targetVpd"), QString("1.25"));
        QCOMPARE(map.value("co2HighValue"), QString("0"));  // missing
        QVERIFY(!map.contains("unknownField"));
        // -1 keeps the speed.
        const auto keep = AcInfinityApi::modeQuery(settings, "x", 1, AcInfinityApi::Off, -1);
        for (const auto &[k, v] : keep)
            if (k == "onSpead")
                QCOMPARE(v, QString("7"));
        // Reserved characters are percent-encoded, "+" included.
        QCOMPARE(AcInfinityApi::encode({{"a b", "x+y&z={}"}}), QByteArray("a%20b=x%2By%26z%3D%7B%7D"));
        QCOMPARE(AcInfinityApi::loginPassword(QString(30, 'p')).size(), 25);
    }

    void acInfinitySignInRefreshAndControl() {
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/appUserLogin")
                return R"({"code":200,"data":{"appId":"tok123"}})";
            if (r.path == "/api/user/devInfoListAll")
                return devicesJson;
            if (r.path == "/api/dev/getdevModeSettingList")
                return portSettingsJson;
            if (r.path == "/api/version=2.0/dev/getGroups")
                return groupsJson;
            if (r.path == "/api/dev/addDevMode")
                return R"({"code":200,"msg":"OK"})";
            return R"({"code":404})";
        };
        MemoryStore store;
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        QSignalSpy changed(&ac, &AcInfinity::controllersChanged);
        ac.signIn(" grower@example.org ", "pa+ss&word");
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_VERIFY(!ac.busy());

        const auto &login = server.requests.first();
        QCOMPARE(login.path, QByteArray("/api/user/appUserLogin"));
        QCOMPARE(login.headers.value("user-agent"), QByteArray("okhttp/4.12.0"));
        QVERIFY(!login.headers.contains("token"));
        const QUrlQuery form(QString::fromUtf8(login.body));
        QCOMPARE(form.queryItemValue("appEmail", QUrl::FullyDecoded), QString("grower@example.org"));
        QCOMPARE(form.queryItemValue("appPasswordl", QUrl::FullyDecoded), QString("pa+ss&word"));

        // The login lives in the store, nowhere else.
        QCOMPARE(store.m_values.value("acinfinity-token"), QString("tok123"));
        QCOMPARE(store.m_values.value("acinfinity-password"), QString("pa+ss&word"));
        QCOMPARE(ac.account(), QString("grower@example.org"));

        QCOMPARE(ac.controllers().size(), 2);
        const QVariantMap tent = ac.controllers().first().toMap();
        QCOMPARE(tent.value("temperature").toDouble(), 24.56);
        const QVariantMap exhaust = tent.value("ports").toList().first().toMap();
        QCOMPARE(exhaust.value("mode").toInt(), 3);
        QCOMPARE(exhaust.value("onSpeed").toInt(), 7);
        // Port 1 gets the switched-on groups whose mask holds bit 0.
        QTRY_COMPARE(ac.controllers().first().toMap().value("ports").toList().first().toMap()
                         .value("automations").toList().size(), 2);
        const QVariantList autos = ac.controllers().first().toMap().value("ports").toList().first().toMap()
                                       .value("automations").toList();
        QCOMPARE(autos[1].toMap().value("group").toString(), QString("light"));
        QVERIFY(autos[1].toMap().value("running").toBool());
        QCOMPARE(autos[1].toMap().value("mode").toInt(), int(AcInfinityApi::AutomationOff));
        const auto groups = std::find_if(server.requests.begin(), server.requests.end(),
                                         [](const auto &r) { return r.path == "/api/version=2.0/dev/getGroups"; });
        QVERIFY(groups != server.requests.end());
        QCOMPARE(groups->headers.value("minversion"), QByteArray("3.5"));
        QCOMPARE(groups->headers.value("token"), QByteArray("tok123"));
        QCOMPARE(QUrlQuery(QString::fromUtf8(groups->query)).queryItemValue("devId"), QString("1000000000000001"));
        const auto list = std::find_if(server.requests.begin(), server.requests.end(),
                                       [](const auto &r) { return r.path == "/api/user/devInfoListAll"; });
        QVERIFY(list != server.requests.end());
        QCOMPARE(list->headers.value("token"), QByteArray("tok123"));
        QCOMPARE(list->body, QByteArray("userId=tok123"));

        QSignalSpy sent(&ac, &AcInfinity::portChanged);
        ac.setPort("1000000000000001", 1, AcInfinityApi::On, 9);
        QTRY_COMPARE(sent.size(), 1);
        QVERIFY(sent.first().at(0).toBool());
        const FakeServer::Request &mode = server.requests.last();
        QCOMPARE(mode.path, QByteArray("/api/dev/addDevMode"));
        QCOMPARE(mode.method, QByteArray("POST"));
        const QUrlQuery query(QString::fromUtf8(mode.query));
        QCOMPARE(query.queryItemValue("atType"), QString("2"));
        QCOMPARE(query.queryItemValue("onSpead"), QString("9"));
        QCOMPARE(query.queryItemValue("devId"), QString("1000000000000001"));
        // Shown at once, before the next poll.
        const QVariantMap after = ac.controllers().first().toMap().value("ports").toList().first().toMap();
        QCOMPARE(after.value("mode").toInt(), 2);
        QCOMPARE(after.value("onSpeed").toInt(), 9);

        // Out-of-range requests are not sent.
        const qsizetype before = server.requests.size();
        ac.setPort("1000000000000001", 1, 7, 3);
        ac.setPort("1000000000000001", 1, AcInfinityApi::On, 11);
        QTest::qWait(50);
        QCOMPARE(server.requests.size(), before);

        ac.signOut();
        QCOMPARE(ac.status(), int(AcInfinity::SignedOut));
        QVERIFY(store.m_values.isEmpty());
        QVERIFY(ac.controllers().isEmpty());
    }

    void acInfinityRelogsOnRefusedToken() {
        FakeServer server;
        int logins = 0;
        server.handler = [&logins](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/appUserLogin") {
                ++logins;
                return R"({"code":200,"data":{"appId":"fresh"}})";
            }
            if (r.path == "/api/user/devInfoListAll")
                return r.headers.value("token") == "fresh" ? devicesJson : QByteArray(R"({"code":10001,"msg":"token invalid"})");
            return R"({"code":200,"data":{}})";
        };
        MemoryStore store;
        store.write("acinfinity-email", "grower@example.org");
        store.write("acinfinity-password", "secret");
        store.write("acinfinity-token", "old");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_COMPARE(ac.controllers().size(), 2);
        QCOMPARE(logins, 1);
        QCOMPARE(store.m_values.value("acinfinity-token"), QString("fresh"));
    }

    void acInfinityWrongPassword() {
        FakeServer server;
        server.handler = [](const FakeServer::Request &) -> QByteArray { return R"({"code":10002,"msg":"bad"})"; };
        MemoryStore store;
        AcInfinity ac(&store, server.url());
        ac.signIn("grower@example.org", "wrong");
        QTRY_COMPARE(ac.status(), int(AcInfinity::Failed));
        QVERIFY(!ac.message().isEmpty());
        QVERIFY(store.m_values.isEmpty());

        // No server at all.
        AcInfinity offline(&store, "http://127.0.0.1:1");
        offline.signIn("grower@example.org", "pw");
        QTRY_COMPARE(offline.status(), int(AcInfinity::Failed));
        QVERIFY(offline.message().contains("AC Infinity"));

        ac.signIn("", "pw");
        QCOMPARE(ac.status(), int(AcInfinity::Failed));
    }

    void parseEcowittSoil() {
        const QByteArray live = R"({"common_list":[{"id":"0x02","val":"22.5","unit":"C"}],
            "ch_soil":[{"channel":"2","name":"Soil moisture CH2","battery":"4","humidity":"38%"},
                       {"channel":"1","name":"Soil moisture CH1","battery":"5","humidity":"51 %"},
                       {"channel":"x","humidity":"10%"},
                       {"channel":3,"name":"","battery":"","humidity":"--"}]})";
        QList<EcowittApi::Soil> soil;
        const QJsonObject o = QJsonDocument::fromJson(live).object();
        QVERIFY(EcowittApi::looksLikeGateway(o));
        QVERIFY(EcowittApi::parseSoil(o, soil));
        QCOMPARE(soil.size(), 3);
        QCOMPARE(soil[0].channel, 1);
        QCOMPARE(soil[0].moisture, 51.0);
        QCOMPARE(soil[0].battery, QString("5"));
        QCOMPARE(soil[1].channel, 2);
        QCOMPARE(soil[1].name, QString("Soil moisture CH2"));
        QCOMPARE(soil[1].moisture, 38.0);
        QVERIFY(std::isnan(soil[2].moisture));
        // A gateway without soil sensors, and something else entirely.
        QVERIFY(EcowittApi::parseSoil(QJsonObject{{"common_list", QJsonArray()}}, soil));
        QVERIFY(soil.isEmpty());
        QVERIFY(!EcowittApi::looksLikeGateway(QJsonObject{{"hello", 1}}));
    }

    void ecowittReadsTheGateway() {
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/get_livedata_info")
                return R"({"common_list":[],"ch_soil":[{"channel":"1","name":"Pot","battery":"5","humidity":"42%"}]})";
            return "{}";
        };
        QTemporaryDir dir;
        {
            Ecowitt e(dir.path() + "/sensors.json");
            e.setPollInterval(0);
            QCOMPARE(e.status(), int(Ecowitt::NotSet));
            e.setHost(server.host());
            QTRY_COMPARE(e.status(), int(Ecowitt::Connected));
            QCOMPARE(e.channels().size(), 1);
            QCOMPARE(e.channels().first().toMap().value("moisture").toDouble(), 42.0);
            QVERIFY(e.updated().isValid());
        }
        Ecowitt again(dir.path() + "/sensors.json");
        QCOMPARE(again.host(), server.host());

        Ecowitt wrong(dir.path() + "/other.json");
        wrong.setPollInterval(0);
        wrong.setHost("127.0.0.1:1");
        QTRY_COMPARE(wrong.status(), int(Ecowitt::Failed));
    }

    // That a gateway counts batteries in bars, so that 0 is empty, is kept with
    // its address: for the next start, and not for another gateway.
    void theBarsBelongToTheirGateway() {
        const auto gateway = [](FakeServer &server, const char *first, const char *second) {
            server.handler = [=](const FakeServer::Request &) {
                return QJsonDocument(QJsonObject{{"ch_soil", QJsonArray{
                    QJsonObject{{"channel", "1"}, {"name", "Left"}, {"battery", first}, {"humidity", "41%"}},
                    QJsonObject{{"channel", "2"}, {"name", "Right"}, {"battery", second}, {"humidity", "30%"}}}}}).toJson();
            };
        };
        const auto left = [](const Ecowitt &e) { return e.channels().value(0).toMap().value("batteryState").toInt(); };
        FakeServer bars, flags;
        gateway(bars, "0", "5");
        gateway(flags, "0", "0");
        QTemporaryDir dir;
        const QString path = dir.path() + "/sensors.json";
        Ecowitt recorder(path);
        recorder.setPollInterval(0);
        recorder.setHost(bars.host());
        QTRY_COMPARE(left(recorder), int(EcowittApi::BatteryLow));

        gateway(bars, "0", "1");   // nothing tells the bars any more
        Ecowitt window(path);
        window.setPollInterval(0);
        window.refresh();
        QTRY_COMPARE(left(window), int(EcowittApi::BatteryLow));

        // One that has not read the file since does not undo what is known of
        // the gateway it changes to.
        Ecowitt late(dir.path() + "/late.json");
        late.setPollInterval(0);
        late.setHost(flags.host());
        late.setBarsHost("127.0.0.1:1");
        QVERIFY(QFile::remove(dir.path() + "/late.json") && QFile::copy(path, dir.path() + "/late.json"));
        late.setHost(bars.host());
        QTRY_COMPARE(left(late), int(EcowittApi::BatteryLow));

        window.setHost(flags.host());
        recorder.refresh();
        QCOMPARE(recorder.host(), flags.host());
        QTRY_COMPARE(left(recorder), int(EcowittApi::BatteryGood));
        QTRY_COMPARE(left(window), int(EcowittApi::BatteryGood));
    }

    void historyRoundTrip() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        {
            History h(dir.path());
            QVERIFY(h.writer());
            QVERIFY(h.record(24.5, 60, {{1, 40.0}}, now - 2 * History::SpacingMs));
            QVERIFY(!h.record(25, 61, {}, now - 2 * History::SpacingMs + 1000));   // too soon
            QVERIFY(h.record(25.5, qQNaN(), {{1, 38.0}, {2, 55.0}}, now));
            QVERIFY(!h.record(qQNaN(), qQNaN(), {}, now + History::SpacingMs));     // nothing to store
            QCOMPARE(h.count(), 2);
        }
        // An old sample in the file is dropped on the next start.
        QFile file(dir.path() + "/history.jsonl");
        QVERIFY(file.open(QIODevice::Append));
        file.write(QByteArray(R"({"t":)") + QByteArray::number(now - History::KeepMs - 1000) + R"(,"temp":10})" "\nnot json\n");
        file.close();

        History again(dir.path());
        QCOMPARE(again.count(), 2);
        QCOMPARE(again.samples()[0].temperature, 24.5);
        QCOMPARE(again.samples()[1].soil.value(2), 55.0);
        QVERIFY(std::isnan(again.samples()[1].humidity));
        QCOMPARE(again.soilChannels(), QVariantList({1, 2}));
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().count('\n'), 2);   // rewritten without the old line
    }

    void historySeriesAndSingleWriter() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        History h(dir.path());
        for (int i = 0; i < 1000; ++i)
            h.record(20 + i % 10, 50, {{3, 30.0}}, now - (1000 - i) * History::SpacingMs);
        QCOMPARE(h.count(), 1000);
        const QVariantList day = h.series("temperature", 24, 0, now);
        QCOMPARE(day.size(), 288);   // 24 h every five minutes
        const QVariantList month = h.series("temperature", 720, 0, now);
        QVERIFY(month.size() <= 400 && month.size() > 300);
        const QVariantList vpd = h.series("vpd", 24, -1, now);
        QCOMPARE(vpd.first().toList().at(1).toDouble(),
                 Vpd::leafVpd(day.first().toList().at(1).toDouble(), 50, -1));
        QCOMPARE(h.series("soil:3", 1, 0, now).size(), 12);
        QVERIFY(h.series("soil:9", 24, 0, now).isEmpty());

        // A second instance only reads.
        History reader(dir.path());
        QVERIFY(!reader.writer());
        QVERIFY(!reader.record(30, 40, {}, now + History::SpacingMs));
        QCOMPARE(reader.count(), 1000);
    }

    void parseEcowittRoom() {
        double t = 0, h = 0;
        // The shape a gateway answers with; the values are made up.
        EcowittApi::parseRoom(QJsonDocument::fromJson(R"({"common_list":[],"wh25":[{"intemp":"22.5","unit":"C",
            "inhumi":"52%","abs":"1000.0 hPa","rel":"1000.0 hPa"}],"ch_soil":[]})").object(), t, h);
        QCOMPARE(t, 22.5);
        QCOMPARE(h, 52.0);
        EcowittApi::parseRoom(QJsonDocument::fromJson(R"({"wh25":[{"intemp":"77.0","unit":"F","inhumi":"50 %"}]})").object(), t, h);
        QVERIFY(qAbs(t - 25.0) < 1e-9);
        QCOMPARE(h, 50.0);
        EcowittApi::parseRoom(QJsonDocument::fromJson(R"({"common_list":[]})").object(), t, h);
        QVERIFY(std::isnan(t) && std::isnan(h));
        EcowittApi::parseRoom(QJsonDocument::fromJson(R"({"wh25":[{"intemp":"--","inhumi":"--"}]})").object(), t, h);
        QVERIFY(std::isnan(t) && std::isnan(h));
    }

    void historyRecordsFansAndRoom() {
        // Fan speeds come from the controller whose air is recorded, only for
        // ports with a device.
        const QVariantList controllers{
            QVariantMap{{"online", false}, {"temperature", 30.0},
                        {"ports", QVariantList{QVariantMap{{"port", 1}, {"speed", 9}, {"online", true}}}}},
            QVariantMap{{"online", true}, {"temperature", 22.0}, {"humidity", 55.0},
                        {"ports", QVariantList{QVariantMap{{"port", 1}, {"speed", 4}, {"online", true}},
                                               QVariantMap{{"port", 2}, {"speed", 0}, {"online", true}},
                                               QVariantMap{{"port", 3}, {"speed", 7}, {"online", false}}}}}};
        const QMap<int, int> fans = liveFans(controllers);
        QCOMPARE(fans, (QMap<int, int>{{1, 4}, {2, 0}}));
        QVERIFY(liveFans(QVariantList{controllers.first()}).isEmpty());

        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        {
            History h(dir.path());
            QVERIFY(!h.hasRoom());
            History::Sample s;
            s.fans = fans;
            s.roomTemperature = 22.5;
            s.roomHumidity = 52;
            QVERIFY(h.record(s, now - History::SpacingMs));   // fans and room alone are worth a sample
            s.fans = {{1, 6}};
            s.roomTemperature = qQNaN();
            QVERIFY(h.record(s, now));
        }
        History again(dir.path());
        QCOMPARE(again.count(), 2);
        QCOMPARE(again.fanPorts(), QVariantList({1, 2}));
        QVERIFY(again.hasRoom());
        QCOMPARE(again.samples()[0].fans.value(2), 0);
        QCOMPARE(again.samples()[0].roomTemperature, 22.5);
        QVERIFY(std::isnan(again.samples()[1].roomTemperature));
        QCOMPARE(again.samples()[1].roomHumidity, 52.0);
        const QVariantList fan1 = again.series("fan:1", 1, 0, now);
        QCOMPARE(fan1.size(), 2);
        QCOMPARE(fan1.at(1).toList().at(1).toDouble(), 6.0);
        QCOMPARE(again.series("fan:2", 1, 0, now).size(), 1);   // a speed of 0 is a reading
        QCOMPARE(again.series("roomTemperature", 1, 0, now).size(), 1);
        QCOMPARE(again.series("roomHumidity", 1, 0, now).size(), 2);
        QVERIFY(again.series("fan:x", 1, 0, now).isEmpty());
    }

    // A hole in the recording stays a hole after thinning out: no averaged
    // point lies inside it, and the first point after it says so.
    void historySeriesMarksGaps() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 hour = 3600LL * 1000;
        History h(dir.path());
        // 20 days every five minutes, without the three hours that ended ten days ago.
        const qint64 holeEnd = now - 240 * hour, holeStart = holeEnd - 3 * hour;
        for (qint64 t = now - 480 * hour; t <= now; t += History::SpacingMs)
            if (t <= holeStart || t >= holeEnd)
                QVERIFY(h.record(20, 50, {}, t));
        for (const double hours : {720.0, 300.0}) {
            const QVariantList points = h.series("temperature", hours, 0, now);
            QVERIFY(points.size() <= 402 && points.size() > 300);
            int marked = 0;
            for (int i = 0; i < points.size(); ++i) {
                const QVariantList p = points[i].toList();
                const double t = p[0].toDouble();
                QVERIFY2(t <= double(holeStart) || t >= double(holeEnd), "a point inside the hole");
                if (p.size() > 2 && p[2].toBool()) {
                    ++marked;
                    QVERIFY(i > 0);
                    QVERIFY(points[i - 1].toList()[0].toDouble() <= double(holeStart));
                    QVERIFY(t >= double(holeEnd));
                }
            }
            QCOMPARE(marked, 1);
        }
        // An hour without readings is no hole yet, a bit more is.
        History edge(dir.path() + "/edge");
        QVERIFY(edge.record(20, 50, {}, now - 3 * hour));
        QVERIFY(edge.record(20, 50, {}, now - 2 * hour));
        QVERIFY(edge.record(20, 50, {}, now - 2 * hour + hour + 1));
        const QVariantList three = edge.series("temperature", 24, 0, now);
        QCOMPARE(three.size(), 3);
        QCOMPARE(three[0].toList().size(), 2);
        QCOMPARE(three[1].toList().size(), 2);
        QVERIFY(three[2].toList().value(2).toBool());
    }

    void historyStats() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        History h(dir.path());
        // 600 samples: more than the 400 points of a thinned-out series.
        for (int i = 0; i < 600; ++i)
            h.record(20 + i % 7, 50, {}, now - (599 - i) * History::SpacingMs);
        double sum = 0;
        for (int i = 0; i < 600; ++i)
            sum += 20 + i % 7;
        const QVariantMap all = h.stats("temperature", 72, 0, now);
        QCOMPARE(all.value("count").toInt(), 600);
        QCOMPARE(all.value("min").toDouble(), 20.0);
        QCOMPARE(all.value("max").toDouble(), 26.0);
        QVERIFY(qAbs(all.value("mean").toDouble() - sum / 600) < 1e-9);
        // Only the time asked for: the last hour holds 13 samples, from now
        // back to exactly 60 minutes before (both ends count).
        QCOMPARE(h.stats("temperature", 1, 0, now).value("count").toInt(), 13);
        const QVariantMap none = h.stats("soil:1", 24, 0, now);
        QCOMPARE(none.value("count").toInt(), 0);
        QVERIFY(!none.contains("mean"));
        QVERIFY(h.stats("vpd", 1, 0, now).value("mean").toDouble() > 0);
    }

    void parseAcInfinityHistory() {
        // The shape of a /api/log/dataPage answer; the values are made up and
        // most of the many unused fields left out.
        const QByteArray body = R"({"code":200,"msg":"OK","data":{"total":3,"validFrom":0,"rows":[
            {"temperature":2512,"humidity":6034,"createTime":1800000060,"vpdNums":95,"portSpead":850,
             "allSpead":0,"appId":123,"fTemperature":7722},
            {"temperature":2500,"humidity":6000,"createTime":1800000000,"vpdNums":95,"portSpead":338},
            {"temperature":2400,"humidity":5800,"vpdNums":88,"portSpead":0}]}})";
        QList<AcInfinityApi::HistoryRow> rows;
        QVERIFY(AcInfinityApi::parseHistory(QJsonDocument::fromJson(body).object(), rows));
        QCOMPARE(rows.size(), 2);   // the row without a time is left out
        QCOMPARE(rows[0].time, 1800000060000LL);
        QCOMPARE(rows[0].temperature, 25.12);
        QCOMPARE(rows[0].humidity, 60.34);
        QCOMPARE(rows[0].vpd, 0.95);
        // 0x352: port 1 = 2, port 2 = 5, port 3 = 3, the rest 0.
        QCOMPARE(rows[0].fans.value(1), 2);
        QCOMPARE(rows[0].fans.value(2), 5);
        QCOMPARE(rows[0].fans.value(3), 3);
        QCOMPARE(rows[0].fans.value(4), 0);
        QCOMPARE(rows[1].fans.value(3), 1);   // 0x152
        QVERIFY(!AcInfinityApi::parseHistory(QJsonObject{{"code", 401}}, rows));
    }

    void acInfinityDumpLeavesOutTheToken() {
        const QByteArray dumped = AcInfinityApi::redactedDump(
            R"({"code":200,"data":{"appId":"999888","rows":[{"appId":999888,"temperature":1},{"AppId":"x"}]}})");
        QVERIFY2(!dumped.contains("999888") && !dumped.contains("\"x\""), dumped.constData());
        QVERIFY(dumped.contains("\"temperature\":1"));
        QCOMPARE(AcInfinityApi::redactedDump("token=abc"), QByteArray("(not JSON, left out)"));
    }

    void acInfinityLoadsHistoryPages() {
        // The phone app's paging: newest first, 1000 a page, times in seconds.
        const qint64 now = 1800000060;   // seconds
        FakeServer server;
        server.handler = [now](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return devicesJson;
            if (r.path == "/api/log/dataPage") {
                const QUrlQuery q(QString::fromUtf8(r.query));
                const qint64 newest = q.queryItemValue("time").toLongLong();
                QJsonArray rows;
                const int count = newest == now ? 1000 : 3;
                for (int i = 0; i < count; ++i)
                    rows << QJsonObject{{"createTime", double(newest - 60 * i)}, {"temperature", 2400},
                                        {"humidity", 6000}, {"vpdNums", 100}, {"portSpead", 0x35}};
                return QJsonDocument(QJsonObject{{"code", 200},
                                                 {"data", QJsonObject{{"rows", rows}, {"total", count}}}}).toJson();
            }
            return R"({"code":200,"data":[]})";
        };
        MemoryStore store;
        store.write("acinfinity-token", "tok123");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_VERIFY(!ac.busy());

        QList<AcInfinityApi::HistoryRow> got;
        bool done = false;
        const qint64 from = (now - 1010 * 60) * 1000;
        ac.loadHistory(from, now * 1000, [&](const QList<AcInfinityApi::HistoryRow> &rows, const QString &error) {
            QVERIFY2(error.isEmpty(), qPrintable(error));
            got = rows;
            done = true;
        });
        QTRY_VERIFY(done);
        QList<FakeServer::Request> pages;
        for (const auto &r : std::as_const(server.requests))
            if (r.path == "/api/log/dataPage")
                pages << r;
        QCOMPARE(pages.size(), 2);
        const QUrlQuery first(QString::fromUtf8(pages[0].query));
        QCOMPARE(first.queryItemValue("appId"), QString("tok123"));
        QCOMPARE(first.queryItemValue("devId"), QString("1000000000000001"));   // the online controller
        QCOMPARE(first.queryItemValue("time"), QString::number(now));
        QCOMPARE(first.queryItemValue("endTime"), QString::number(from / 1000));
        QCOMPARE(first.queryItemValue("pageSize"), QString("1000"));
        QCOMPARE(first.queryItemValue("orderDirection"), QString("1"));
        QCOMPARE(pages[0].headers.value("token"), QByteArray("tok123"));
        // The next page starts just before the oldest reading of the first.
        QCOMPARE(QUrlQuery(QString::fromUtf8(pages[1].query)).queryItemValue("time"),
                 QString::number(now - 999 * 60 - 1));
        QCOMPARE(got.size(), 1003);
        QVERIFY(got.first().time < got.last().time);   // oldest first
        QCOMPARE(got.last().time, now * 1000);
        // Only the port with a device (port 1 of the fake controller) is kept.
        QCOMPARE(got.last().fans, (QMap<int, int>{{1, 5}}));
    }

    void historyFindsGapsAndImports() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const qint64 minute = 60 * 1000, hour = 60 * minute;
        History h(dir.path());
        QCOMPARE(h.gaps(now), (QList<QPair<qint64, qint64>>{{now - History::KeepMs, now}}));
        // Recorded: two hours ago and from 30 minutes ago on.
        QVERIFY(h.record(20, 50, {}, now - 2 * hour));
        for (qint64 t = now - 30 * minute; t <= now; t += History::SpacingMs)
            QVERIFY(h.record(21, 51, {}, t));
        const QList<QPair<qint64, qint64>> gaps = h.gaps(now);
        QCOMPARE(gaps.size(), 2);
        QCOMPARE(gaps[0], (QPair<qint64, qint64>{now - History::KeepMs, now - 2 * hour}));
        QCOMPARE(gaps[1], (QPair<qint64, qint64>{now - 2 * hour, now - 30 * minute}));
        QVERIFY(h.gaps(now + 5 * minute).size() == 2);           // not yet a gap at the end
        QCOMPARE(h.gaps(now + 11 * minute).last().second, now + 11 * minute);

        // The cloud's readings a minute apart, over the last three hours.
        QList<History::Sample> cloud;
        for (qint64 t = now - 3 * hour; t <= now; t += minute) {
            History::Sample s;
            s.time = t;
            s.temperature = 30;
            s.fans = {{1, 4}};
            cloud << s;
        }
        History::Sample future;
        future.time = now + hour;
        future.temperature = 99;
        cloud << future;
        const int before = h.count();
        const int added = h.import(cloud, now);
        QVERIFY(added > 0);
        QCOMPARE(h.count(), before + added);
        // Five minutes apart at least, nothing in the future, recorded ones kept.
        const QList<History::Sample> &all = h.samples();
        for (int i = 1; i < all.size(); ++i)
            QVERIFY2(all[i].time - all[i - 1].time >= History::SpacingMs, qPrintable(QString::number(i)));
        QCOMPARE(all.last().time, now);
        QCOMPARE(all.last().temperature, 21.0);
        // Every five minutes between the recorded ones: 180..125 minutes ago
        // (12), then 115..35 minutes ago (17).
        QCOMPARE(added, 29);
        QCOMPARE(h.import(cloud, now), 0);   // nothing new the second time
        History again(dir.path());           // saved
        QCOMPARE(again.count(), h.count());
        QVERIFY(!again.writer());
        QCOMPARE(again.import(cloud, now), 0);   // only the writer imports
    }

    // How far the leaf VPD is from the ideal band, and the humidity that
    // leads there. Carried out, that change must give an ideal VPD.
    void theWayToTheIdealVpd() {
        QTemporaryDir dir;
        Climate c(dir.path() + "/vpd.json");
        for (const int stage : {int(Vpd::Clone), int(Vpd::Veg), int(Vpd::Flower)}) {
            c.setStage(stage);
            const double low = c.bands()[0].toDouble(), high = c.bands()[1].toDouble();
            for (const double offset : {0.0, -2.0}) {
                c.setLeafOffset(offset);
                for (double air = 18; air <= 32; air += 0.5) {
                    for (double humidity = 5; humidity <= 95; humidity += 1) {
                        c.setAirTemperature(air);
                        c.setHumidity(humidity);
                        const QVariantMap way = c.toIdeal();
                        const double off = way.value("off").toDouble(), vpd = c.leafVpd();
                        QCOMPARE(off == 0, c.zone() == Vpd::Ideal);
                        if (off == 0) {
                            QVERIFY(!way.contains("humidity"));
                            continue;
                        }
                        QVERIFY(qAbs(off - (vpd > high ? vpd - high : vpd - low)) < 1e-9);
                        QCOMPARE(way.contains("humidity"), c.idealHumidity().size() == 2);
                        if (!way.contains("humidity"))
                            continue;
                        const double change = way.value("humidity").toDouble();
                        QCOMPARE(change > 0, off > 0);   // too dry: more humidity
                        QCOMPARE(change, std::round(change));
                        c.setHumidity(humidity + change);
                        QVERIFY2(c.zone() == Vpd::Ideal || c.zone() == Vpd::Good,
                                 qPrintable(QString("%1 °C %2 % %3").arg(air).arg(humidity).arg(change)));
                    }
                }
            }
        }
        // 26 °C, leaf 2 °C cooler, flowering: 41 % is the driest ideal one.
        c.setStage(Vpd::Flower);
        c.setLeafOffset(-2);
        c.setAirTemperature(26);
        c.setHumidity(38);
        QCOMPARE(c.toIdeal().value("humidity").toDouble(), std::ceil(c.idealHumidity()[0].toDouble()) - 38);
        QVERIFY(!c.toIdeal().value("mold").toBool());
        // In the heat the way up leads over 50 % humidity, where buds rot.
        c.setAirTemperature(32);
        c.setHumidity(45);
        QVERIFY(c.idealHumidity()[0].toDouble() > 50);
        QVERIFY(c.toIdeal().value("mold").toBool());
        // Nor is more advised where it is too humid for them already.
        c.setAirTemperature(29);
        c.setLeafOffset(-0.5);
        c.setHumidity(51);
        QVERIFY(c.toIdeal().value("off").toDouble() > 0 && c.moldRisk() > Vpd::MoldLow);
        QVERIFY(c.toIdeal().value("mold").toBool());
        // Too humid is never mended by more of it.
        c.setHumidity(80);
        QVERIFY(c.toIdeal().value("off").toDouble() < 0);
        QVERIFY(!c.toIdeal().value("mold").toBool());

        // With the lamps off the way is worked out with that offset.
        c.setStage(1);
        c.setAirTemperature(25);
        c.setHumidity(38);
        c.setLeafOffset(-2);
        c.setLeafOffsetDark(0);
        c.setLampsOn(false);
        QCOMPARE(c.toIdeal().value("humidity").toDouble(), std::ceil(c.idealHumidity()[0].toDouble()) - 38);
    }

    void dewPoint() {
        // Magnus with 17.27 / 237.3 (AZMET) gives 16.69 °C at 25 °C and 60 %.
        QVERIFY(std::abs(Vpd::dewPoint(25, 60) - 16.69) < 0.02);
        QVERIFY(std::abs(Vpd::dewPoint(20, 100) - 20) < 1e-9);
        QVERIFY(std::isnan(Vpd::dewPoint(20, 0)));
        // A leaf at the dew point has a leaf VPD of zero.
        const double td = Vpd::dewPoint(26, 70);
        QVERIFY(std::abs(Vpd::leafVpd(26, 70, td - 26)) < 1e-9);

        QCOMPARE(Vpd::moldRisk(Vpd::Veg, 24, 85), Vpd::MoldHigh);
        QCOMPARE(Vpd::moldRisk(Vpd::Veg, 31, 85), Vpd::MoldLow);
        QCOMPARE(Vpd::moldRisk(Vpd::Veg, 24, 70), Vpd::MoldLow);
        QCOMPARE(Vpd::moldRisk(Vpd::Flower, 24, 55), Vpd::MoldElevated);
        QCOMPARE(Vpd::moldRisk(Vpd::Flower, 24, 50), Vpd::MoldLow);

        QTemporaryDir dir;
        Climate c(dir.path() + "/vpd.json");
        c.setStage(2);
        c.setAirTemperature(22);
        c.setHumidity(82);
        QCOMPARE(c.moldRisk(), 2);
        QVERIFY(std::abs(c.dewPoint() - Vpd::dewPoint(22, 82)) < 1e-12);
        c.setFollowController(true);
        QVERIFY(c.save());
        Climate again(dir.path() + "/vpd.json");
        QVERIFY(again.followController());
    }

    void dli() {
        QCOMPARE(Light::dli(600, 18), 38.88);
        QCOMPARE(Light::dli(425, 18), 27.54);      // Rodriguez-Morrison 2021: DLI 27.5
        QVERIFY(std::abs(Light::ppfdFor(38.88, 18) - 600) < 1e-9);
        QCOMPARE(Light::ppfdFor(10, 0), 0.0);

        QTemporaryDir dir;
        {
            LightCalc l(dir.path() + "/light.json");
            l.setLevel(8);
            l.setHours(12);
            l.setStage(2);
            l.setHours(99);   // clamped
            QCOMPARE(l.hours(), 24.0);
            l.setHours(12);
            QVERIFY(std::abs(l.dli() - Light::dli(896, 12)) < 1e-9);
        }
        LightCalc again(dir.path() + "/light.json");
        QCOMPARE(again.level(), 8);
        QCOMPARE(again.hours(), 12.0);
        QCOMPARE(again.stage(), 2);
    }

    // G40: level → share of power (assumption N × 10 % or measured) → PPFD
    // (1120 µmol/m²/s at 100 %, proportional, the lamp maker's support).
    void lightLevelToPpfd() {
        QTemporaryDir dir;
        LightCalc l(dir.path() + "/light.json");
        QCOMPARE(l.fullPpfd(), 1120.0);
        QCOMPARE(l.levelPercent(0), 0.0);
        QCOMPARE(l.levelPercent(5), 50.0);
        QCOMPARE(l.levelPercent(10), 100.0);
        QCOMPARE(l.ppfdAtLevel(10), 1120.0);
        QCOMPARE(l.ppfdAtLevel(8), 896.0);          // 80 % = 896
        QCOMPARE(l.ppfdAtLevel(0), 0.0);
        QCOMPARE(l.ppfdAtLevels({10, 0}), 560.0);   // mean of both lamps
        QCOMPARE(l.ppfdAtLevels({6, 4}), 560.0);
        QVERIFY(std::abs(l.levelFor(560) - 5) < 1e-9);
        QVERIFY(std::abs(l.levelFor(616) - 5.5) < 1e-9);
        QCOMPARE(l.levelFor(5000), 10.0);
        QCOMPARE(l.levelFor(0), 0.0);
        QVERIFY(!l.measuredLevels()[5].toBool());

        // A measured share replaces the assumption for that level only, and is kept.
        l.setMeasuredPercent(5, 38);
        l.setMeasuredPercent(11, 50);     // no such level
        l.setMeasuredPercent(3, 140);     // clamped
        QCOMPARE(l.levelPercent(5), 38.0);
        QCOMPARE(l.levelPercent(3), 100.0);
        QCOMPARE(l.levelPercent(6), 60.0);
        QVERIFY(std::abs(l.ppfdAtLevel(5) - 425.6) < 1e-9);
        QVERIFY(l.measuredLevels()[5].toBool());
        QCOMPARE(l.levelPercents()[5].toDouble(), 38.0);
        QVERIFY(l.save());
        LightCalc again(dir.path() + "/light.json");
        QCOMPARE(again.levelPercent(5), 38.0);
        again.setMeasuredPercent(5, qQNaN());   // back to the assumption
        QCOMPARE(again.levelPercent(5), 50.0);
        QVERIFY(!again.measuredLevels()[5].toBool());
    }

    // G47: what someone else wrote to light.json since this window read it
    // (a second window, an editor) is kept; only what was changed here is written.
    void lightKeepsOutsideChanges() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/light.json";
        const auto saved = [&path] {
            QFile file(path);
            return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
        };
        LightCalc window(path);
        window.setLevel(4);
        QVERIFY(window.save());
        {
            LightCalc other(path);
            other.setMeasuredPercent(5, 60);
            other.setHours(12);
            QVERIFY(other.save());
        }
        // The save itself merges, whether or not the file watcher was quicker.
        window.setStage(Light::Flowering);
        QVERIFY(window.save());
        QJsonObject o = saved();
        QCOMPARE(o.value("level").toInt(), 4);
        QCOMPARE(o.value("hours").toDouble(), 12.0);
        QCOMPARE(o.value("stage").toInt(), int(Light::Flowering));
        QCOMPARE(o.value("measuredPercent").toArray().at(5).toDouble(), 60.0);
        QCOMPARE(window.levelPercent(5), 60.0);
        QCOMPARE(window.hours(), 12.0);

        // Changed on both sides: this window's own change wins, the rest
        // follows the file, also a share taken back there.
        write(path, R"({"level": 9, "hours": 20, "stage": 0, "measuredPercent": [null, 23, null, null, null, null]})");
        window.setLevel(2);
        QVERIFY(window.save());
        o = saved();
        QCOMPARE(o.value("level").toInt(), 2);
        QCOMPARE(o.value("hours").toDouble(), 20.0);
        QCOMPARE(o.value("stage").toInt(), 0);
        QCOMPARE(o.value("measuredPercent").toArray().at(1).toDouble(), 23.0);
        QVERIFY(o.value("measuredPercent").toArray().at(5).isNull());
        QCOMPARE(window.levelPercent(5), 50.0);

        // A hand-written file with only some keys leaves the others alone.
        write(path, R"({"measuredPercent": [null, 30]})");
        QSignalSpy spy(&window, &LightCalc::changed);
        window.reload();
        QCOMPARE(spy.size(), 1);
        QCOMPARE(window.level(), 2);
        QCOMPARE(window.hours(), 20.0);
        QCOMPARE(window.levelPercent(1), 30.0);
        window.reload();   // nothing new: no signal
        QCOMPARE(spy.size(), 1);
        // Half-written or broken: ignored.
        write(path, R"({"measuredPercent": [null, 9)");
        window.reload();
        QCOMPARE(window.levelPercent(1), 30.0);
    }

    // Two windows saving at the same moment take turns: while the other one
    // holds the lock nothing is written and the change is kept for later.
    void lightSaveWaitsForTheLock() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/light.json";
        LightCalc window(path);
        window.setHours(12);
        {
            QLockFile other(path + ".lock");
            QVERIFY(other.tryLock(0));
            QVERIFY(!window.save());
            QVERIFY(!QFile::exists(path));
            // Meanwhile the other one writes its own change.
            write(path, R"({"level": 3, "hours": 18, "stage": 1, "measuredPercent": [null, 23]})");
        }
        QVERIFY(window.save());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject o = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(o.value("hours").toDouble(), 12.0);   // kept through the failed save
        QCOMPARE(o.value("level").toInt(), 3);
        QCOMPARE(o.value("measuredPercent").toArray().at(1).toDouble(), 23.0);
    }

    // Closing the window while another one is just saving: the last change
    // waits for the lock instead of being dropped.
    void lightSaveOnCloseWaitsForTheLock() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/light.json";
        QLockFile other(path + ".lock");
        std::thread release;
        {
            LightCalc window(path);
            window.setHours(12);
            QVERIFY(other.tryLock(0));
            QVERIFY(!window.save());   // an ordinary save gives up and tries again later
            release = std::thread([&other] {
                std::this_thread::sleep_for(std::chrono::milliseconds(500));
                other.unlock();
            });
        }
        release.join();
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object().value("hours").toDouble(), 12.0);
    }

    // On a fresh setup the settings folder is not there yet when the window opens.
    void lightWatchesAFolderMadeLater() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/calmag/light.json";
        LightCalc window(path);
        {
            LightCalc other(path);
            other.setMeasuredPercent(1, 23);
            QVERIFY(other.save());
        }
        QTRY_COMPARE(window.levelPercent(1), 23.0);
    }

    // The light page's numbers follow a share changed elsewhere.
    void lightPageFollowsShares() {
        QQuickStyle::setStyle("Material");
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", ":/i18n");
        Theme theme(dir.path() + "/theme");
        Mixer mixer(dir.path() + "/s.json");
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        MemoryStore store;
        AcInfinity ac(&store, "http://127.0.0.1:1");
        Ecowitt eco(dir.path() + "/e.json");
        History history(dir.path());
        QQmlApplicationEngine engine;
        QQmlContext *ctx = engine.rootContext();
        ctx->setContextProperty("translator", &translator);
        ctx->setContextProperty("theme", &theme);
        ctx->setContextProperty("mixer", &mixer);
        ctx->setContextProperty("climate", &climate);
        ctx->setContextProperty("light", &light);
        ctx->setContextProperty("acinfinity", &ac);
        ctx->setContextProperty("ecowitt", &eco);
        ctx->setContextProperty("history", &history);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, 2));
        QQmlExpression open(qmlContext(window), window, "pageList[2].tableOpen = true");
        open.evaluate();
        // Through the visual tree: a Repeater's items are not QObject children.
        std::function<bool(QQuickItem *, const QString &)> has = [&has](QQuickItem *item, const QString &part) {
            if (!item->isVisible())
                return false;
            if (item->property("text").toString().contains(part))
                return true;
            for (QQuickItem *child : item->childItems())
                if (has(child, part))
                    return true;
            return false;
        };
        const auto shows = [&](const QString &part) { return has(window->contentItem(), part); };
        QTRY_VERIFY(shows("= 112 µmol"));   // level 1 at the assumed 10 %
        light.setMeasuredPercent(1, 23);
        QTRY_VERIFY(shows("= 258 µmol"));
        QVERIFY(!shows("= 112 µmol"));
    }

    // G47: an open window notices the change by itself.
    void lightFollowsFileWhileOpen() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/light.json";
        LightCalc window(path);   // no file yet
        QSignalSpy spy(&window, &LightCalc::changed);
        write(path, R"({"measuredPercent": [null, 23]})");   // a new file
        QTRY_COMPARE(window.levelPercent(1), 23.0);
        QVERIFY(spy.size() >= 1);
        {
            LightCalc other(path);   // replaces the file, as a second window does
            other.setMeasuredPercent(2, 32);
            QVERIFY(other.save());
        }
        QTRY_COMPARE(window.levelPercent(2), 32.0);
        write(path, R"({"measuredPercent": [null, 23, 32, 41]})");   // written in place
        QTRY_COMPARE(window.levelPercent(3), 41.0);
        QCOMPARE(window.levelPercent(1), 23.0);
    }

    // G48: the light at the canopy over time, from the lamp levels in the history.
    void lightSeriesFromHistory() {
        QTemporaryDir dir;
        LightCalc l(dir.path() + "/light.json");
        l.setMeasuredPercent(4, 51);
        History h(dir.path());
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto sample = [](int p1, int p2, bool both = true) {
            History::Sample s;
            s.temperature = 24;
            s.fans[1] = p1;
            if (both)
                s.fans[2] = p2;
            s.fans[3] = 7;
            return s;
        };
        // Oldest first: off, level 4 on both, 10 and 0, then one without port 2.
        QVERIFY(h.record(sample(0, 0), now - 3 * History::SpacingMs));
        QVERIFY(h.record(sample(4, 4), now - 2 * History::SpacingMs));
        QVERIFY(h.record(sample(10, 0), now - History::SpacingMs));
        QVERIFY(h.record(sample(10, 0, false), now));
        const QVariantList points = l.ppfdSeries(&h, 24, now);
        QCOMPARE(points.size(), 3);   // the one without port 2 is no reading
        QCOMPARE(points[0].toList()[1].toDouble(), 0.0);
        QVERIFY(std::abs(points[1].toList()[1].toDouble() - 571.2) < 1e-9);
        QCOMPARE(points[2].toList()[1].toDouble(), 560.0);
        QCOMPARE(points[1].toList()[0].toDouble(), double(now - 2 * History::SpacingMs));
        const QVariantMap stats = l.ppfdStats(&h, 24, now);
        QCOMPARE(stats.value("count").toInt(), 3);
        QCOMPARE(stats.value("min").toDouble(), 0.0);
        QVERIFY(std::abs(stats.value("max").toDouble() - 571.2) < 1e-9);
        QVERIFY(std::abs(stats.value("mean").toDouble() - (571.2 + 560) / 3) < 1e-9);
        // Only the time asked for.
        QCOMPARE(l.ppfdSeries(&h, 0.1, now).size(), 1);
        QCOMPARE(l.ppfdSeries(nullptr, 24, now).size(), 0);
        QCOMPARE(l.ppfdStats(nullptr, 24, now).value("count").toInt(), 0);
    }

    // G48: the tent page offers the light line once the history has both lamp
    // ports, and draws it without a QML error.
    void tentPageOffersLightLine() {
        QQuickStyle::setStyle("Material");
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", ":/i18n");
        Theme theme(dir.path() + "/theme");
        Mixer mixer(dir.path() + "/s.json");
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        MemoryStore store;
        AcInfinity ac(&store, "http://127.0.0.1:1");
        Ecowitt eco(dir.path() + "/e.json");
        History history(dir.path());
        QQmlApplicationEngine engine;
        QStringList problems;
        connect(&engine, &QQmlApplicationEngine::warnings, this, [&problems](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        QQmlContext *ctx = engine.rootContext();
        ctx->setContextProperty("translator", &translator);
        ctx->setContextProperty("theme", &theme);
        ctx->setContextProperty("mixer", &mixer);
        ctx->setContextProperty("climate", &climate);
        ctx->setContextProperty("light", &light);
        ctx->setContextProperty("acinfinity", &ac);
        ctx->setContextProperty("ecowitt", &eco);
        ctx->setContextProperty("history", &history);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(problems.join('\n')));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, 3));
        const auto eval = [window](const QString &js) {
            QQmlExpression e(qmlContext(window), window, js);
            return e.evaluate();
        };
        const QString offered = "pageList[3].metricChoices.some(c => c.key === 'light')";
        QVERIFY(!eval(offered).toBool());   // no lamp levels in the history yet
        History::Sample s;
        s.temperature = 24;
        s.fans[1] = 4;
        QVERIFY(history.record(s, QDateTime::currentMSecsSinceEpoch() - History::SpacingMs));
        QVERIFY(!eval(offered).toBool());   // only one of the two lamps
        s.fans[2] = 4;
        QVERIFY(history.record(s));
        QVERIFY(eval(offered).toBool());
        eval("pageList[3].toggleMetric('light')");
        QVERIFY(eval("pageList[3].metrics.indexOf('light') >= 0").toBool());
        // The month view draws too (History::series marks the gaps itself).
        // Through the visual tree: a Repeater's items are not QObject children.
        std::function<QQuickItem *(QQuickItem *)> find = [&find](QQuickItem *item) -> QQuickItem * {
            if (item->objectName() == "historyChart")
                return item;
            for (QQuickItem *child : item->childItems())
                if (QQuickItem *found = find(child))
                    return found;
            return nullptr;
        };
        QQuickItem *chart = find(window->contentItem());
        QVERIFY(chart);
        eval("pageList[3].hours = 720");
        QTest::qWait(50);
        eval("pageList[3].hours = 24");
        const QString group = "pageList[3].metricGroups.find(g => g.light)";
        QCOMPARE(eval(group + ".unit").toString(), QString("µmol"));
        QTest::qWait(50);
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    // G41: seedling is a new stage saved as 3, shown first; 0–2 keep their meaning.
    void lightSeedlingStageKeepsOldNumbers() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/light.json";
        for (int old = 0; old <= 2; ++old) {
            write(path, QString(R"({"ppfd": 600, "hours": 18, "stage": %1})").arg(old).toUtf8());
            LightCalc l(path);
            QCOMPARE(l.stage(), old);
            QCOMPARE(l.stageIndex(), old + 1);   // seedling sits in front
        }
        LightCalc l(path);   // stage 2, flowering, from the old file
        QCOMPARE(l.stage(), int(Light::Flowering));
        QCOMPARE(l.level(), 5);        // old 600 µmol → nearest level (5.36)
        l.setStageIndex(0);
        QCOMPARE(l.stage(), int(Light::Seedling));
        QCOMPARE(l.stage(), 3);
        QCOMPARE(l.targetLow(), 100.0);
        QCOMPARE(l.targetHigh(), 300.0);
        QVERIFY(l.save());
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object().value("stage").toInt(), 3);
        LightCalc again(path);
        QCOMPARE(again.stage(), 3);
        QCOMPARE(again.stageIndex(), 0);
        write(path, R"({"stage": 9})");
        QCOMPARE(LightCalc(path).stage(), 3);   // clamped
        QCOMPARE(Light::targetLow(Light::Cuttings), 50.0);
        QCOMPARE(Light::targetHigh(Light::Cuttings), 200.0);
        QCOMPARE(Light::targetLow(Light::Vegetative), 300.0);
        QCOMPARE(Light::targetHigh(Light::Vegetative), 600.0);
        QCOMPARE(Light::targetLow(Light::Flowering), 550.0);
        QCOMPARE(Light::targetHigh(Light::Flowering), 1000.0);
    }

    // G43: the day's light from the levels of ports 1 and 2 in the history.
    void lightMeasuredDli() {
        QTemporaryDir dir;
        LightCalc l(dir.path() + "/light.json");
        const auto sample = [](qint64 t, int p1, int p2, bool both = true) {
            History::Sample s;
            s.time = t;
            s.temperature = 24;
            s.fans[1] = p1;
            if (both)
                s.fans[2] = p2;
            s.fans[3] = 7;   // a fan, not a lamp
            return s;
        };
        const qint64 min = 60 * 1000, hour = 60 * min;
        // Level 10 on both for 2 h (every 5 min), then off for 1 h.
        QList<History::Sample> s;
        for (qint64 t = 0; t < 2 * hour; t += 5 * min)
            s << sample(t, 10, 10);
        for (qint64 t = 2 * hour; t <= 3 * hour; t += 5 * min)
            s << sample(t, 0, 0);
        Light::DayLight d = l.daylight(s, 0, 24 * hour);
        QVERIFY(std::abs(d.dli - 1120 * 7200 / 1e6) < 1e-9);   // 8.064
        QVERIFY(std::abs(d.coveredHours - 3) < 1e-9);
        QVERIFY(std::abs(d.litHours - 2) < 1e-9);

        // Clipped to the window: one hour of it.
        d = l.daylight(s, hour, 2 * hour);
        QVERIFY(std::abs(d.dli - 1120 * 3600 / 1e6) < 1e-9);

        // Different levels per lamp: the mean; a gap over 15 min is not bridged.
        s = {sample(0, 8, 4), sample(10 * min, 8, 4), sample(40 * min, 8, 4), sample(55 * min, 8, 4)};
        d = l.daylight(s, 0, hour);
        QVERIFY(std::abs(d.coveredHours - 25.0 / 60) < 1e-9);
        QVERIFY(std::abs(d.dli - 672 * 25 * 60 / 1e6) < 1e-9);

        // Readings without port 2 count as no reading.
        s = {sample(0, 10, 0, false), sample(5 * min, 10, 0, false), sample(10 * min, 10, 10)};
        d = l.daylight(s, 0, hour);
        QCOMPARE(d.coveredHours, 0.0);
        QCOMPARE(d.dli, 0.0);

        // Yesterday and today so far, in local time, through the history file.
        History h(dir.path());
        const QDateTime noon(QDate(2026, 12, 10), QTime(12, 0));
        const qint64 now = noon.toMSecsSinceEpoch();
        const qint64 yesterday = QDateTime(QDate(2026, 12, 9), QTime(0, 0)).toMSecsSinceEpoch();
        QList<History::Sample> cloud;
        // Yesterday 06:00–24:00 at level 5 (18 h), the last reading at 00:00 today;
        // today 00:00–06:00 off, then level 10 until 11:55.
        for (qint64 t = yesterday + 6 * hour; t < now; t += 5 * min) {
            const qint64 today = yesterday + 24 * hour;
            const int lvl = t < today ? 5 : (t < today + 6 * hour ? 0 : 10);
            cloud << sample(t, lvl, lvl);
        }
        QVERIFY(h.import(cloud, now) > 0);
        const QVariantMap y = l.measuredDli(&h, 1, now);
        QVERIFY2(std::abs(y.value("dli").toDouble() - Light::dli(560, 18)) < 1e-9, qPrintable(QString::number(y.value("dli").toDouble())));
        QVERIFY(std::abs(y.value("coveredHours").toDouble() - 18) < 1e-9);
        QVERIFY(std::abs(y.value("litHours").toDouble() - 18) < 1e-9);
        QVERIFY(std::abs(y.value("dayHours").toDouble() - 24) < 1e-9);
        const QVariantMap t = l.measuredDli(&h, 0, now);
        // Up to the last reading at 11:55: 5 h 55 min at 1120.
        QVERIFY(std::abs(t.value("dli").toDouble() - 1120 * (5 * 3600 + 55 * 60) / 1e6) < 1e-9);
        QVERIFY(std::abs(t.value("coveredHours").toDouble() - (11 + 55.0 / 60)) < 1e-9);
        QVERIFY(std::abs(t.value("dayHours").toDouble() - 12) < 1e-9);
        QCOMPARE(l.measuredDli(nullptr, 0, now).value("dli").toDouble(), 0.0);
    }

    // G44: the tent warning only while a lamp is on and outside the stage's band.
    void lightLiveWarning() {
        QTemporaryDir dir;
        LightCalc l(dir.path() + "/light.json");
        l.setStage(Light::Flowering);   // 550–1000
        const auto controllers = [](bool online, int l1, int l2, bool port2 = true, bool port2Online = true) {
            QVariantList ports{QVariantMap{{"port", 1}, {"speed", l1}, {"online", true}},
                               QVariantMap{{"port", 3}, {"speed", 10}, {"online", true}}};
            if (port2)
                ports << QVariantMap{{"port", 2}, {"speed", l2}, {"online", port2Online}};
            return QVariantList{QVariantMap{{"id", "c"}, {"online", online}, {"ports", ports}}};
        };
        QVariantMap m = l.live(controllers(true, 7, 7));   // 784: in the band
        QVERIFY(m.value("known").toBool());
        QVERIFY(m.value("on").toBool());
        QCOMPARE(m.value("ppfd").toDouble(), 784.0);
        QVERIFY(!m.value("tooLow").toBool() && !m.value("tooHigh").toBool());
        QCOMPARE(m.value("levels").toList(), (QVariantList{7, 7}));

        m = l.live(controllers(true, 4, 4));   // 448: too low
        QVERIFY(m.value("tooLow").toBool() && !m.value("tooHigh").toBool());
        m = l.live(controllers(true, 10, 9));  // 1064: too high
        QVERIFY(m.value("tooHigh").toBool() && !m.value("tooLow").toBool());
        m = l.live(controllers(true, 0, 0));   // off: no warning although 0 < 550
        QVERIFY(m.value("known").toBool() && !m.value("on").toBool());
        QVERIFY(!m.value("tooLow").toBool() && !m.value("tooHigh").toBool());
        m = l.live(controllers(true, 6, 0));   // one lamp on: 336, too low
        QVERIFY(m.value("on").toBool() && m.value("tooLow").toBool());

        // Unknown: offline controller, lamp port missing or offline, no controller.
        for (const QVariantList &c : {controllers(false, 4, 4), controllers(true, 4, 4, false),
                                      controllers(true, 4, 4, true, false), QVariantList()}) {
            m = l.live(c);
            QVERIFY(!m.value("known").toBool());
            QVERIFY(!m.value("tooLow").toBool() && !m.value("tooHigh").toBool());
        }

        // The band follows the stage: 448 is fine for vegetative growth.
        l.setStage(Light::Vegetative);
        QVERIFY(!l.live(controllers(true, 4, 4)).value("tooLow").toBool());
        l.setStage(Light::Seedling);
        QVERIFY(l.live(controllers(true, 4, 4)).value("tooHigh").toBool());
    }

    // G44 in the window: the warning card on the tent page shows only while a
    // lamp is on and the light is outside the stage's range.
    // While the lamps dim up or down as their automation has it, little light
    // is no mistake.
    void littleLightIsFineWhileDimming() {
        QTemporaryDir dir;
        LightCalc l(dir.path() + "/l.json");
        l.setStage(Light::Flowering);   // level 7 is enough, level 2 is not
        const auto low = [&l](int level, const QTime &time, QVariantMap automation = {}, bool known = true, bool automatic = true) {
            const QDateTime at(QDate(2026, 3, 4), time);   // a Wednesday
            const QVariantMap changes = automation;
            automation = {{"mode", 1}, {"begin", 1200}, {"end", 480}, {"allDay", false}, {"everyDay", true}, {"onSpeed", 7}};
            automation.insert(changes);
            QVariantList ports;
            for (int port = 1; port <= 2; ++port)
                ports << QVariantMap{{"port", port}, {"online", true}, {"speed", level}, {"automation", automatic},
                                     {"automations", known ? QVariantList{automation} : QVariantList()}};
            return l.live({QVariantMap{{"online", true}, {"temperature", 24.0}, {"automationsKnown", known}, {"ports", ports}}}, at)
                .value("tooLow").toBool();
        };
        for (const QTime &at : {QTime(20, 0), QTime(20, 10), QTime(20, 55), QTime(7, 10), QTime(7, 54), QTime(8, 3)})
            QVERIFY2(!low(2, at), qPrintable(at.toString()));
        for (const QTime &at : {QTime(21, 30), QTime(0, 30), QTime(6, 30), QTime(12, 0), QTime(19, 50)})
            QVERIFY2(low(2, at), qPrintable(at.toString()));
        QVERIFY(low(2, QTime(20, 10), {{"onSpeed", 2}}));   // has got there: it stays that low
        QVERIFY(!low(2, QTime(0, 30), {}, false));          // not known yet what they are to do
        QVERIFY(!low(7, QTime(0, 30)));
        // A window shorter than the dimming: not before it, nor long after it.
        const QVariantMap brief{{"begin", 600}, {"end", 630}}, late{{"begin", 1430}, {"end", 10}};
        QVERIFY(!low(2, QTime(10, 15), brief) && !low(2, QTime(10, 35), brief));
        QVERIFY(low(2, QTime(9, 30), brief) && low(2, QTime(11, 0), brief));
        QVERIFY(!low(2, QTime(0, 5), late) && low(2, QTime(0, 45), late));
        // Begin and end the same: on all day.
        QVERIFY(low(2, QTime(9, 30), {{"begin", 600}, {"end", 600}}) && low(2, QTime(10, 5), {{"begin", 600}, {"end", 600}}));
        // Set by hand, whatever the groups say.
        QVERIFY(low(2, QTime(20, 10), {}, true, false));
        // Only on the days it runs: bit 0 is Monday.
        QVERIFY(low(2, QTime(20, 10), {{"everyDay", false}, {"days", 1 << 3}}));
        QVERIFY(!low(2, QTime(20, 10), {{"everyDay", false}, {"days", 1 << 2}}));
        // It ended at midnight, and with it its day.
        const QVariantMap tuesday{{"begin", 720}, {"end", 0}, {"everyDay", false}, {"days", 1 << 1}};
        QVERIFY(!low(2, QTime(0, 4), tuesday) && low(2, QTime(0, 20), tuesday));
    }

    void tentPageWarnsAboutLight() {
        QQuickStyle::setStyle("Material");
        int level1 = 10, level2 = 9;
        FakeServer server;
        server.handler = [&level1, &level2](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return QString(R"({"code":200,"data":[{"devId":"9","devName":"Tent","devType":18,"online":1,
                    "temperature":2400,"humidity":6000,"deviceInfo":{"ports":[
                    {"port":1,"portName":"Lamp 1","speak":%1,"online":1,"loadState":1},
                    {"port":2,"portName":"Lamp 2","speak":%2,"online":1,"loadState":1}]}}]})")
                    .arg(level1).arg(level2).toUtf8();
            return R"({"code":200,"data":{}})";
        };
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", ":/i18n");
        Theme theme(dir.path() + "/theme");
        Mixer mixer(dir.path() + "/s.json");
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        light.setStage(Light::Flowering);
        MemoryStore store;
        store.write("acinfinity-token", "tok");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        Ecowitt eco(dir.path() + "/e.json");
        History history(dir.path());
        QQmlApplicationEngine engine;
        QStringList problems;
        connect(&engine, &QQmlApplicationEngine::warnings, this, [&problems](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        QQmlContext *ctx = engine.rootContext();
        ctx->setContextProperty("translator", &translator);
        ctx->setContextProperty("theme", &theme);
        ctx->setContextProperty("mixer", &mixer);
        ctx->setContextProperty("climate", &climate);
        ctx->setContextProperty("light", &light);
        ctx->setContextProperty("acinfinity", &ac);
        ctx->setContextProperty("ecowitt", &eco);
        ctx->setContextProperty("history", &history);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(problems.join('\n')));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, 3));
        auto *card = window->findChild<QQuickItem *>("lightWarning");
        QVERIFY(card);
        QVERIFY(!card->isVisible());   // nothing known yet

        ac.start();
        QTRY_VERIFY(!ac.busy());
        QTRY_VERIFY(card->isVisible());   // 1064 > 1000 in flowering

        level1 = 7; level2 = 7;           // 784: in range
        ac.refresh();
        QTRY_VERIFY(!ac.busy());
        QTRY_VERIFY(!card->isVisible());

        level1 = 0; level2 = 0;           // off: no warning
        ac.refresh();
        QTRY_VERIFY(!ac.busy());
        QTest::qWait(50);
        QVERIFY(!card->isVisible());

        level1 = 3; level2 = 3;           // 336: too low for flowering …
        ac.refresh();
        QTRY_VERIFY(!ac.busy());
        QTRY_VERIFY(card->isVisible());
        light.setStage(Light::Vegetative);   // … and right for vegetative growth? 300–600: yes
        QTRY_VERIFY(!card->isVisible());
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void concentrationUnit() {
        QTemporaryDir dir;
        const QString path = dir.path() + "/settings.json";
        {
            Mixer m(path);
            QVERIFY(!m.massUnits());
            QVERIFY(std::abs(m.tapCa() * m.caMolarMass() - 80.16) < 0.01);
            QVERIFY(std::abs(m.tapMg() * m.mgMolarMass() - 9.72) < 0.01);
            QSignalSpy spy(&m, &Mixer::massUnitsChanged);
            m.setMassUnits(true);
            m.setMassUnits(true);
            QCOMPARE(spy.size(), 1);
        }
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QJsonObject saved = QJsonDocument::fromJson(file.readAll()).object();
        QCOMPARE(saved.value("massUnits").toBool(), true);
        QCOMPARE(saved.value("tapCa").toDouble(), 2.0);   // still mmol/l
        Mixer again(path);
        QVERIFY(again.massUnits());
    }

    void keyringStoreRoundTrip() {
        // Only where a Secret Service runs (not in the sandboxed test run).
        KeyringStore store;
        const QString key = "calmag-test-" + QString::number(QDateTime::currentMSecsSinceEpoch());
        if (!store.write(key, "value"))
            QSKIP("no keyring available");
        QCOMPARE(store.read(key), QString("value"));
        QVERIFY(store.remove(key));
        QVERIFY(store.read(key).isEmpty());
    }

    void mainWindowLoadsEveryPage() {
        // The whole window with every page, offscreen: a QML error (a clash
        // with a built-in property, a missing type) must fail here, not at
        // the user's start.
        QQuickStyle::setStyle("Material");
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", ":/i18n");
        Theme theme(dir.path() + "/theme");
        Mixer mixer(dir.path() + "/s.json");
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        MemoryStore store;
        AcInfinity ac(&store, "http://127.0.0.1:1");
        Ecowitt eco(dir.path() + "/e.json");
        History history(dir.path());
        QQmlApplicationEngine engine;
        QStringList problems;
        connect(&engine, &QQmlApplicationEngine::warnings, this, [&problems](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        QQmlContext *ctx = engine.rootContext();
        ctx->setContextProperty("translator", &translator);
        ctx->setContextProperty("theme", &theme);
        ctx->setContextProperty("mixer", &mixer);
        ctx->setContextProperty("climate", &climate);
        ctx->setContextProperty("light", &light);
        ctx->setContextProperty("acinfinity", &ac);
        ctx->setContextProperty("ecowitt", &eco);
        ctx->setContextProperty("history", &history);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(problems.join('\n')));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        for (int page = 0; page < 6; ++page) {
            QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, page));
            QTest::qWait(50);
        }

        // The amount slider ends at the tank's size.
        QQuickItem *slider = findItem(window->contentItem(), "volumeSlider");
        QVERIFY(slider);
        QCOMPARE(slider->property("to").toDouble(), 25.0);
        mixer.set_volume(12.5);
        QCOMPARE(slider->property("value").toDouble(), 12.5);
        QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, 0));
        QTRY_VERIFY(slider->isVisible() && slider->width() > 0);
        QTest::mouseClick(window, Qt::LeftButton, {}, slider->mapToScene({slider->width() - 4, slider->height() / 2}).toPoint());
        QTRY_COMPARE(mixer.volume(), 25.0);
        mixer.set_volume(20);

        // The round button on the watering page, clicked like a user would.
        QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, 0));
        QQuickItem *chip = findItem(window->contentItem(), "roundChip");
        QQuickItem *note = findItem(window->contentItem(), "roundingNote");
        QVERIFY(chip && note);
        QTRY_VERIFY(chip->isVisible() && chip->width() > 0);
        QVERIFY(!note->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, {}, chip->mapToScene({chip->width() / 2, chip->height() / 2}).toPoint());
        QTRY_VERIFY(mixer.roundAmounts() && mixer.rounded());
        QTRY_VERIFY(note->isVisible());
        QVERIFY2(note->property("text").toString().contains("instead of"), qPrintable(note->property("text").toString()));
        // The handles jump to what comes out, the wishes stay as set.
        QQuickItem *ecSlider = findItem(window->contentItem(), "ecSlider");
        QQuickItem *ratioSlider = findItem(window->contentItem(), "ratioSlider");
        QVERIFY(ecSlider && ratioSlider);
        const auto value = [](QQuickItem *item) { return item->property("value").toDouble(); };
        QTRY_COMPARE(value(slider), mixer.totalLitres());
        QCOMPARE(value(ecSlider), mixer.ecEstimate());
        QCOMPARE(value(ratioSlider), mixer.mixRatio());
        QCOMPARE(mixer.volume(), 20.0);
        QVERIFY(value(slider) != mixer.volume());
        QVERIFY(findItem(slider, "wishMark")->isVisible());
        // Dragging sets a new wish; on release the handle jumps again.
        const QPoint start = slider->mapToScene({slider->width() / 2, slider->height() / 2}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, {}, start);
        QTest::mouseMove(window, start + QPoint(30, 0));
        QTRY_VERIFY(mixer.volume() < 19);
        QCOMPARE(value(slider), mixer.volume());
        QTest::mouseRelease(window, Qt::LeftButton, {}, start + QPoint(30, 0));
        QTRY_COMPARE(value(slider), mixer.totalLitres());
        // Without rounding everything rests on the wishes again.
        mixer.setRoundAmounts(false);
        QCOMPARE(value(slider), mixer.volume());
        QCOMPARE(value(ecSlider), mixer.targetEc());
        QVERIFY(!findItem(slider, "wishMark")->isVisible());
        mixer.set_volume(20);
        mixer.set_targetEc(350);
        mixer.set_ratio(2.3);
        mixer.setRoundAmounts(true);
        QTest::qWait(50);
        if (const QByteArray shot = qgetenv("CALMAG_TEST_SHOT"); !shot.isEmpty())
            window->grabWindow().save(QString::fromLocal8Bit(shot));
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void tentPageListsAutomations() {
        // The tent page writes each automation of a port in ADVANCE as a line,
        // the running one first and marked.
        QQuickStyle::setStyle("Material");
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return devicesJson;
            if (r.path == "/api/dev/getdevModeSettingList")
                return portSettingsJson;
            if (r.path == "/api/version=2.0/dev/getGroups")
                return groupsJson;
            return R"({"code":404})";
        };
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", ":/i18n");
        Theme theme(dir.path() + "/theme");
        Mixer mixer(dir.path() + "/s.json");
        Climate climate(dir.path() + "/v.json");
        LightCalc light(dir.path() + "/l.json");
        MemoryStore store;
        store.write("acinfinity-token", "tok123");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        Ecowitt eco(dir.path() + "/e.json");
        History history(dir.path());
        QQmlApplicationEngine engine;
        QStringList problems;
        connect(&engine, &QQmlApplicationEngine::warnings, this, [&problems](const QList<QQmlError> &list) {
            for (const QQmlError &e : list)
                problems << e.toString();
        });
        QQmlContext *ctx = engine.rootContext();
        ctx->setContextProperty("translator", &translator);
        ctx->setContextProperty("theme", &theme);
        ctx->setContextProperty("mixer", &mixer);
        ctx->setContextProperty("climate", &climate);
        ctx->setContextProperty("light", &light);
        ctx->setContextProperty("acinfinity", &ac);
        ctx->setContextProperty("ecowitt", &eco);
        ctx->setContextProperty("history", &history);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY2(!engine.rootObjects().isEmpty(), qPrintable(problems.join('\n')));
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        ac.start();
        QTRY_VERIFY(!ac.busy());
        for (int page = 0; page < 6; ++page) {
            QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, page));
            QTest::qWait(50);
        }
        // Items made by repeaters hang in the visual tree, not always in the QObject tree.
        const auto texts = [window] {
            QStringList out;
            std::function<void(QQuickItem *)> walk = [&](QQuickItem *item) {
                const QString t = item->property("text").toString();
                if (t.contains("light:"))
                    out << t;
                for (QQuickItem *child : item->childItems())
                    walk(child);
            };
            walk(window->contentItem());
            return out;
        };
        QTRY_COMPARE(texts().size(), 2);
        QVERIFY2(texts().contains(QString::fromUtf8("▶ light: 10:00–16:00 · Off")), qPrintable(texts().join('|')));
        QVERIFY2(texts().contains(QString::fromUtf8("light: 16:00–10:00 Mon, Wed, Thu, Fri, Sat · On · speed 4")), qPrintable(texts().join('|')));
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Recipe").isNull());
    }

    void germanCatalogCoversEveryString() {
        // Every qsTr() in the QML must have a German entry, or part of the
        // window would stay English for a German desktop.
        QTemporaryDir dir;
        write(dir.path() + "/language", "de\n");
        Translator translator(dir.path() + "/language", ":/i18n");
        QCOMPARE(translator.language(), QString("de"));
        const QStringList sources = qmlStrings();
        QVERIFY(sources.size() > 20);
        for (const QString &source : sources)
            QVERIFY2(!translator.translate("Main", source.toUtf8().constData()).isNull(), qPrintable(source));
    }

    // --- Review 2026-12-08 (release, findings F-001 … F-014) ---

    void acInfinityFollowsASignOutElsewhere() {   // F-001
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return devicesJson;
            if (r.path == "/api/dev/getdevModeSettingList")
                return portSettingsJson;
            return R"({"code":200,"data":{}})";
        };
        MemoryStore store;
        store.write("acinfinity-email", "grower@example.org");
        store.write("acinfinity-password", "secret");
        store.write("acinfinity-token", "tok");
        AcInfinity window(&store, server.url()), recorder(&store, server.url());
        window.setPollInterval(0);
        recorder.setPollInterval(0);
        window.start();
        recorder.start();
        QTRY_COMPARE(recorder.controllers().size(), 2);
        QTRY_VERIFY(!window.busy() && !recorder.busy());

        // Signing out in the window stops the background recorder too.
        window.signOut();
        recorder.refresh();
        QTRY_COMPARE(recorder.status(), int(AcInfinity::SignedOut));
        QVERIFY(recorder.controllers().isEmpty());

        // An answer that arrives after signing out is dropped.
        store.write("acinfinity-token", "tok");
        window.start();
        QTRY_COMPARE(window.controllers().size(), 2);
        QTRY_VERIFY(!window.busy());
        window.refresh();
        window.signOut();
        QTRY_VERIFY(!window.busy());
        QVERIFY(window.controllers().isEmpty());
        QCOMPARE(window.status(), int(AcInfinity::SignedOut));
    }

    void acInfinitySignsInAgainOnlyOnce() {   // F-006
        FakeServer server;
        int logins = 0;
        server.handler = [&logins](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/appUserLogin") {
                ++logins;
                return R"({"code":200,"data":{"appId":"fresh"}})";
            }
            return R"({"code":10001,"msg":"token invalid"})";
        };
        MemoryStore store;
        store.write("acinfinity-email", "grower@example.org");
        store.write("acinfinity-password", "secret");
        store.write("acinfinity-token", "old");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Failed));
        QTest::qWait(300);
        QCOMPARE(logins, 1);
    }

    void acInfinityPollsAgainAfterANetworkFailure() {   // F-006
        FakeServer server;
        bool down = true;
        server.handler = [&down](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return down ? FakeServer::Drop : devicesJson;
            return R"({"code":200,"data":{}})";
        };
        MemoryStore store;
        store.write("acinfinity-token", "tok");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(100);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Failed));
        down = false;
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QCOMPARE(ac.controllers().size(), 2);
        ac.setPollInterval(0);
    }

    void acInfinityPortChangesGoOutInOrder() {   // F-008
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/appUserLogin")
                return R"({"code":200,"data":{"appId":"tok"}})";
            if (r.path == "/api/user/devInfoListAll")
                return R"({"code":200,"data":[]})";
            if (r.path == "/api/dev/getdevModeSettingList")
                return portSettingsJson;
            return R"({"code":200,"msg":"OK"})";
        };
        MemoryStore store;
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.signIn("grower@example.org", "pw");
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_VERIFY(!ac.busy());
        const qsizetype before = server.requests.size();
        QSignalSpy sent(&ac, &AcInfinity::portChanged);
        ac.setPort("1000000000000001", 1, AcInfinityApi::Off, -1);
        ac.setPort("1000000000000001", 1, AcInfinityApi::On, 4);
        ac.setPort("1000000000000001", 1, AcInfinityApi::Auto, -1);   // replaces the waiting "On"
        QTRY_COMPARE(sent.size(), 2);
        QTRY_VERIFY(!ac.busy());
        QStringList paths;
        QString lastMode;
        for (qsizetype i = before; i < server.requests.size(); ++i) {
            paths << QString::fromLatin1(server.requests[i].path);
            if (server.requests[i].path == "/api/dev/addDevMode")
                lastMode = QUrlQuery(QString::fromUtf8(server.requests[i].query)).queryItemValue("atType");
        }
        QCOMPARE(paths, QStringList({"/api/dev/getdevModeSettingList", "/api/dev/addDevMode",
                                     "/api/dev/getdevModeSettingList", "/api/dev/addDevMode"}));
        QCOMPARE(lastMode, QString::number(AcInfinityApi::Auto));
    }

    void liveAirSkipsOfflineControllers() {   // F-007
        const QVariantList controllers{
            QVariantMap{{"online", false}, {"temperature", 30.0}, {"humidity", 80.0}},
            QVariantMap{{"online", true}, {"temperature", 22.0}, {"humidity", 55.0}}};
        double t = 0, h = 0;
        QVERIFY(liveAir(controllers, t, h));
        QCOMPARE(t, 22.0);
        QCOMPARE(h, 55.0);
        QVERIFY(!liveAir(QVariantList{controllers.first()}, t, h));
    }

    void ecowittFollowsTheSavedAddress() {   // F-002
        FakeServer server;
        server.handler = [](const FakeServer::Request &) -> QByteArray {
            return R"({"common_list":[],"ch_soil":[{"channel":"1","name":"Pot","battery":"5","humidity":"42%"}]})";
        };
        QTemporaryDir dir;
        Ecowitt recorder(dir.path() + "/sensors.json");
        recorder.setPollInterval(0);
        Ecowitt window(dir.path() + "/sensors.json");
        window.setPollInterval(0);
        window.setHost(server.host());
        QTRY_COMPARE(window.status(), int(Ecowitt::Connected));

        recorder.refresh();
        QCOMPARE(recorder.host(), server.host());
        QTRY_COMPARE(recorder.status(), int(Ecowitt::Connected));
        QCOMPARE(recorder.channels().size(), 1);

        window.setHost("");
        recorder.refresh();
        QCOMPARE(recorder.host(), QString());
        QCOMPARE(recorder.status(), int(Ecowitt::NotSet));
        QVERIFY(recorder.channels().isEmpty());
    }

    void historyReportsAFailedWrite() {   // F-003
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        History h(dir.path());
        QVERIFY(h.record(20, 50, {}, now - History::SpacingMs));
        QVERIFY(QFile::setPermissions(h.path(), QFileDevice::ReadOwner));
        QVERIFY(!h.record(21, 50, {}, now));
        QCOMPARE(h.count(), 1);
        QVERIFY(!h.error().isEmpty());
        QVERIFY(QFile::setPermissions(h.path(), QFileDevice::ReadOwner | QFileDevice::WriteOwner));
        QVERIFY(h.record(21, 50, {}, now));
        QCOMPARE(h.count(), 2);
        QVERIFY(h.error().isEmpty());
    }

    void historyTakeoverReadsTheFileFirst() {   // F-004
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        auto first = std::make_unique<History>(dir.path());
        History second(dir.path());
        QVERIFY(first->writer());
        QVERIFY(!second.writer());
        QVERIFY(first->record(20, 50, {}, now));
        first.reset();
        QVERIFY(second.record(21, 50, {}, now + History::SpacingMs));
        QCOMPARE(second.count(), 2);
        QFile file(second.path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().count('\n'), 2);
    }

    void historyDropsOldSamplesWithoutNewReadings() {   // F-010
        QTemporaryDir dir;
        History h(dir.path());
        QVERIFY(h.record(20, 50, {}, QDateTime::currentMSecsSinceEpoch() - History::KeepMs - History::DayMs - 60000));
        QCOMPARE(h.count(), 1);
        h.reload();
        QCOMPARE(h.count(), 0);
        QFile file(h.path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().trimmed(), QByteArray());
    }

    void acInfinityFollowsAnotherAccount() {   // CodeRabbit on a7a5c9e
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return devicesJson;
            return R"({"code":200,"data":{}})";
        };
        MemoryStore store;
        store.write("acinfinity-email", "first@example.org");
        store.write("acinfinity-token", "tok-a");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_VERIFY(!ac.busy());
        // Another window signed in with a different account.
        store.write("acinfinity-email", "second@example.org");
        store.write("acinfinity-token", "tok-b");
        ac.refresh();
        QCOMPARE(ac.account(), QString("second@example.org"));
        QTRY_VERIFY(!ac.busy());
        QCOMPARE(server.requests.last().headers.value("token"), QByteArray("tok-b"));
    }

    // Another process renewed the login of the account that was there before
    // and took its token away again, and the new one's with it.
    void acInfinitySignsInWhenOnlyTheTokenIsGone() {
        FakeServer server;
        int logins = 0;
        bool accepts = true;
        server.handler = [&](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/appUserLogin") {
                ++logins;
                return accepts ? QByteArray(R"({"code":200,"data":{"appId":"fresh"}})") : QByteArray(R"({"code":10001,"msg":"no"})");
            }
            return r.path == "/api/user/devInfoListAll" ? QByteArray(devicesJson) : QByteArray(R"({"code":200,"data":{}})");
        };
        MemoryStore store;
        store.write("acinfinity-email", "grower@example.org");
        store.write("acinfinity-password", "secret");
        store.write("acinfinity-token", "tok");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_VERIFY(ac.status() == AcInfinity::Connected && !ac.busy());
        store.remove("acinfinity-token");
        ac.refresh();
        ac.refresh();   // while that sign-in is on its way
        QTRY_VERIFY(ac.status() == AcInfinity::Connected && !ac.busy());
        QCOMPARE(logins, 1);
        QCOMPARE(store.read("acinfinity-token"), QString("fresh"));
        QCOMPARE(ac.controllers().size(), 2);
        // Refused: not asked for ever.
        accepts = false;
        store.remove("acinfinity-token");
        ac.refresh();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Failed));
        ac.refresh();
        ac.refresh();
        QTRY_VERIFY(!ac.busy());
        QCOMPARE(logins, 2);
        QCOMPARE(ac.status(), int(AcInfinity::SignedOut));
        // Signed out elsewhere: that takes the e-mail away first.
        accepts = true;
        store.write("acinfinity-token", "tok");
        ac.start();
        QTRY_VERIFY(ac.status() == AcInfinity::Connected && !ac.busy());
        store.remove("acinfinity-email");
        store.remove("acinfinity-token");
        ac.refresh();
        QCOMPARE(ac.status(), int(AcInfinity::SignedOut));
        QCOMPARE(logins, 2);
    }

    // Another process renews the login of the account so far while this one
    // changes it. However their steps fall together, the new account's name
    // never stands above the tents of the old one.
    void acInfinityChangesTheAccountDuringARenewal() {
        struct Shared : MemoryStore {
            std::function<void()> before;
            bool write(const QString &key, const QString &value) override {
                if (before)
                    before();
                return MemoryStore::write(key, value);
            }
        };
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/appUserLogin")
                return R"({"code":200,"data":{"appId":"tok-b"}})";
            return r.path == "/api/user/devInfoListAll" ? QByteArray(devicesJson) : QByteArray(R"({"code":200,"data":{}})");
        };
        // How many of the other's four steps are done before each of the three writes here.
        for (int first = 0; first <= 4; ++first) {
            for (int second = first; second <= 4; ++second) {
                for (int third = second; third <= 4; ++third) {
                    Shared store;
                    store.write("acinfinity-email", "a@example.org");
                    store.write("acinfinity-password", "secret-a");
                    store.write("acinfinity-token", "tok-a");
                    AcInfinity ac(&store, server.url());
                    ac.setPollInterval(0);
                    ac.start();
                    QTRY_VERIFY(ac.status() == AcInfinity::Connected && !ac.busy());
                    int done = 0, writes = 0;
                    bool renews = true, away = false;
                    // As login() renews: look, write the token, look again, take it away.
                    const auto other = [&](int upTo) {
                        for (; done < upTo; ++done) {
                            const bool same = store.m_values.value("acinfinity-email") == "a@example.org";
                            if (done == 0)
                                renews = same;
                            else if (done == 1 && renews)
                                store.m_values.insert("acinfinity-token", "tok-a2");
                            else if (done == 2)
                                away = renews && !same;
                            else if (done == 3 && away)
                                store.m_values.remove("acinfinity-token");
                        }
                    };
                    store.before = [&] {
                        other(writes == 0 ? first : writes == 1 ? second : third);
                        ++writes;
                        if (writes == 3)
                            store.before = nullptr;
                    };
                    ac.signIn("b@example.org", "secret-b");
                    QTRY_VERIFY(writes >= 3);
                    other(4);
                    ac.refresh();
                    QTRY_VERIFY(ac.status() == AcInfinity::Connected && !ac.busy());
                    const QByteArray how = QByteArray::number(first) + QByteArray::number(second) + QByteArray::number(third);
                    QVERIFY2(ac.account() == "b@example.org", how);
                    QVERIFY2(server.requests.last().headers.value("token") == "tok-b", how);
                    QVERIFY2(store.read("acinfinity-token") == "tok-b", how);
                }
            }
        }
    }

    void historyRetriesAFailedCleanup() {   // CodeRabbit on a7a5c9e
        QTemporaryDir dir;
        History h(dir.path());
        QVERIFY(h.record(20, 50, {}, QDateTime::currentMSecsSinceEpoch() - History::KeepMs - History::DayMs - 60000));
        const auto all = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
        QVERIFY(QFile::setPermissions(dir.path(), QFileDevice::ReadOwner | QFileDevice::ExeOwner));
        h.reload();   // its day's line cannot be written, so the reading stays
        QCOMPARE(h.count(), 1);
        QVERIFY(!h.error().isEmpty());
        QVERIFY(QFile::setPermissions(dir.path(), all));
        h.reload();   // tried again once the folder is writable
        QVERIFY(h.error().isEmpty());
        QCOMPARE(h.count(), 0);
        QFile file(h.path());
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(file.readAll().trimmed(), QByteArray());
    }

    void numberFieldKeepsTheValueWhenOnlyFocused() {   // F-011
        QQuickStyle::setStyle("Material");
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", ":/i18n");
        Theme theme(dir.path() + "/theme");
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        QQmlComponent component(&engine);
        component.setData(numberFieldHost, QUrl("qrc:/NumberFieldHost.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        QQuickItem *field = nullptr;
        for (QQuickItem *item : root->findChildren<QQuickItem *>())
            if (item->inherits("QQuickTextField"))
                field = item;
        QVERIFY(field);
        QVERIFY(QTest::qWaitForWindowExposed(qobject_cast<QQuickWindow *>(root.get())));
        QTRY_VERIFY(!field->property("text").toString().isEmpty());
        QTest::mouseClick(qobject_cast<QQuickWindow *>(root.get()), Qt::LeftButton, {},
                          field->mapToScene(QPointF(field->width() / 2, field->height() / 2)).toPoint());
        QVERIFY(field->hasActiveFocus());
        // A click keeps the number in the field (it used to empty it) …
        QVERIFY(!field->property("text").toString().isEmpty());
        // … and leaving without typing does not take the rounded "0.21" over.
        QMetaObject::invokeMethod(field, "editingFinished");
        QCOMPARE(root->property("edits").toInt(), 0);   // the rounded "0.21" is not taken over
        // Typing still goes through.
        field->setProperty("text", "0.5");
        QMetaObject::invokeMethod(field, "textEdited");
        QCOMPARE(root->property("edits").toInt(), 1);
        // What was typed went out as it was typed; ending the edit must not
        // send it again, or it would write over a value that changed since.
        QMetaObject::invokeMethod(field, "editingFinished");
        QCOMPARE(root->property("edits").toInt(), 1);
    }

    void vpdChartIgnoresClicksWhileLive() {   // F-009
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", ":/i18n");
        Theme theme(dir.path() + "/theme");
        Climate climate(dir.path() + "/v.json");
        climate.setAirTemperature(25);
        climate.setHumidity(60);
        QQmlEngine engine;
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("climate", &climate);
        QQmlComponent component(&engine);
        component.setData(vpdChartHost, QUrl("qrc:/VpdChartHost.qml"));
        std::unique_ptr<QObject> root(component.create());
        QVERIFY2(root, qPrintable(component.errorString()));
        auto *window = qobject_cast<QQuickWindow *>(root.get());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        auto *chart = root->findChild<QQuickItem *>("chart");
        QVERIFY(chart);
        const QPoint point = chart->mapToScene(QPointF(100, 100)).toPoint();
        QTest::mouseClick(window, Qt::LeftButton, {}, point);
        QCOMPARE(climate.airTemperature(), 25.0);
        QCOMPARE(climate.humidity(), 60.0);
        root->setProperty("pick", true);
        QTest::mouseClick(window, Qt::LeftButton, {}, point);
        QVERIFY(climate.airTemperature() != 25.0);
    }

private:
    static QStringList qmlStrings() {
        QStringList result;
        const QDir src(QStringLiteral(SRC_DIR));
        // qsTr("…") in QML and tr("…") in C++.
        const QRegularExpression call(QStringLiteral("\\btr\\(\"((?:[^\"\\\\]|\\\\.)*)\"|qsTr\\(\"((?:[^\"\\\\]|\\\\.)*)\""));
        for (const QString &name : src.entryList({"*.qml", "*.cpp"})) {
            QFile file(src.filePath(name));
            if (!file.open(QIODevice::ReadOnly))
                continue;
            auto it = call.globalMatch(QString::fromUtf8(file.readAll()));
            while (it.hasNext())
            {
                const QRegularExpressionMatch m = it.next();
                result << (m.captured(1).isEmpty() ? m.captured(2) : m.captured(1)).replace("\\\"", "\"");
            }
        }
        result.removeDuplicates();
        return result;
    }

    static const Reference *references() {
        static const Reference refs[] = {
            {"defaults", input(400, 3), 5.42740221614718, 4.57259778385282, 0.955935195168720,
             9.55935195168720, 0, 43.5038852037493, 14.5012950679164, 400, false, false},
            {"gypsum", input(400, 12), 5.06267000192934, 4.93732999807066, 0, 0, 0.793934520749297,
             59.0631333105084, 4.92192777587570, 400, false, false},
            {"epsom 1:1", input(800, 1), 7.03587627785117, 2.96412372214883, 5.13538766584631,
             51.3538766584631, 0, 56.3967698927438, 56.3967698927438, 800, false, false},
            {"below RO", input(5, 3), 0, 10, 0, 0, 0, 0, 0, 10, true, false},
            {"7.5 litres", input(250, 2.7, 7.5), 2.42903948479067, 5.07096051520933, 0.502557128730826,
             5.02557128730826, 0, 25.9602785257175, 9.61491797248796, 250, false, false},
            {"above tap", input(800, 12), 10, 0, 0, 0, 1.56821305841924, 116.664000000000, 9.72200000000000,
             780.344501718213, false, true},
        };
        return refs;
    }

    static void write(const QString &path, const QByteArray &contents) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }

    // ---- alarms ----
private:

    // Finds an item by name among the visual children (a Repeater's and a
    // Loader's items are not QObject children of what shows them).
    static QQuickItem *findItem(QQuickItem *root, const QString &name) {
        if (root->objectName() == name)
            return root;
        for (QQuickItem *child : root->childItems())
            if (QQuickItem *found = findItem(child, name))
                return found;
        return nullptr;
    }

private slots:

    void theGatewayIsLookedForAtHomeOnly_data() {
        QTest::addColumn<bool>("pointToPoint");
        QTest::addColumn<bool>("home");
        for (const char *name : {"wlan0", "wlp2s0", "eth0", "enp3s0", "eno1", "enx001122334455", "br0", "br-lan", "bond0", "docking0"})
            QTest::newRow(name) << false << true;
        for (const char *name : {"docker0", "docker_gwbridge", "br-0123456789ab", "veth12ab34c", "virbr0", "vmnet8", "vboxnet0", "podman0", "cni0",
                                 "lxcbr0", "lxdbr0", "incusbr0", "waydroid0", "tap0", "tun0", "wg0", "tailscale0", "ztabcdefgh"})
            QTest::newRow(name) << false << false;
        QTest::newRow("work") << true << false;   // a VPN under a name of its own
    }

    void theGatewayIsLookedForAtHomeOnly() {
        QFETCH(bool, pointToPoint);
        QFETCH(bool, home);
        QCOMPARE(Ecowitt::homeNetwork(QTest::currentDataTag(), pointToPoint), home);
    }

    void tentAlarmLevels() {
        QTemporaryDir dir;
        Climate c(dir.path() + "/v.json");
        c.setStage(Vpd::Veg);   // 22–28 °C lights on, 17–25 °C off
        QCOMPARE(c.temperatureAlarm(25, 1), 0);
        QCOMPARE(c.temperatureAlarm(28.5, 1), 1);
        QCOMPARE(c.temperatureAlarm(21, 1), 1);
        QCOMPARE(c.temperatureAlarm(30.5, 1), 2);
        QCOMPARE(c.temperatureAlarm(14.5, 0), 2);
        QCOMPARE(c.temperatureAlarm(20, 0), 0);
        QCOMPARE(c.temperatureAlarm(25.5, 0), 1);
        QCOMPARE(c.temperatureAlarm(19, -1), 0);   // lights not known: either range
        QCOMPARE(c.temperatureAlarm(qQNaN(), 1), -1);
        c.setStage(Vpd::Flower);
        QCOMPARE(c.temperatureAlarm(27, 1), 1);   // flowering tops out at 26 °C
        // VPD: ideal and good fine, acceptable orange, outside red.
        bool seen[4] = {};
        for (double h = 20; h <= 95; h += 0.5) {
            const int zone = c.zoneAt(25, h), alarm = c.vpdAlarm(25, h);
            QCOMPARE(alarm, zone >= 2 ? 0 : zone == 1 ? 1 : 2);
            seen[zone] = true;
        }
        QVERIFY(seen[0] && seen[1] && seen[3]);
        QCOMPARE(c.vpdAlarm(qQNaN(), 50), -1);
        // Humidity: grey mould risk high is red; outside the ideal band orange.
        QCOMPARE(c.humidityAlarm(25, 90), 2);
        const QVariantList ideal = c.idealHumidity();
        c.setAirTemperature(25);
        const QVariantList band = c.idealHumidity();
        QCOMPARE(band.size(), 2);
        const double middle = (band[0].toDouble() + band[1].toDouble()) / 2;
        QCOMPARE(c.humidityAlarm(25, middle), Vpd::moldRisk(Vpd::Flower, 25, middle));
        QVERIFY(c.humidityAlarm(25, band[0].toDouble() - 5) >= 1);
        Q_UNUSED(ideal)
    }

    void desktopHasTheRecorderService() {
        // On Linux the recorder is the systemd user service; the switch shows.
        QTemporaryDir dir;
        History history(dir.path());
        QVERIFY(history.canRecordInBackground());
    }

    // ---- Findings of the full review of 0.6.11 (21.12.2026), A1 … A14 ----
private:
    // The cloud's device list with one controller; online: whether it is.
    static QByteArray oneController(bool online, int lamp = 5) {
        return QString(R"({"code":200,"data":[{"devId":"1","devName":"T","devType":18,"online":%1,"temperature":2456,
            "humidity":6123,"vpdnums":118,"deviceInfo":{"ports":[{"port":1,"portName":"L","speak":%2,"online":1,"loadState":1}]}}]})")
            .arg(online ? 1 : 0).arg(lamp).toUtf8();
    }
    // A history file: n samples five minutes apart, the last one at last.
    static void fillHistory(const QString &dir, qint64 last, int n, bool air = true, int lamp = -1) {
        QFile f(dir + "/history.jsonl");
        QVERIFY(f.open(QIODevice::WriteOnly));
        for (int i = n - 1; i >= 0; --i) {
            QJsonObject o{{"t", double(last - i * History::SpacingMs)}, {"soil", QJsonObject{{"1", 40}}}};
            if (air) {
                o["temp"] = 24.5;
                o["rh"] = 60.0;
            }
            if (lamp >= 0)
                o["fan"] = QJsonObject{{"1", lamp}};
            f.write(QJsonDocument(o).toJson(QJsonDocument::Compact) + '\n');
        }
    }
    // Every visible text below an item.
    static QStringList visibleTexts(QQuickItem *root) {
        QStringList out;
        if (root->isVisible() && !root->property("text").toString().isEmpty())
            out << root->property("text").toString();
        for (QQuickItem *child : root->childItems())
            out << visibleTexts(child);
        return out;
    }
    // The whole window with its own files.
    struct WholeWindow {
        QTemporaryDir dir;
        Translator translator{dir.path() + "/language", ":/i18n"};
        Theme theme{dir.path() + "/theme"};
        Mixer mixer{dir.path() + "/s.json"};
        Climate climate{dir.path() + "/v.json"};
        LightCalc light{dir.path() + "/l.json"};
        Ecowitt eco{dir.path() + "/e.json"};
        History history{dir.path()};
        QStringList problems;
        QQmlApplicationEngine engine;
        QQuickWindow *window = nullptr;

        explicit WholeWindow(AcInfinity &ac) {
            QQuickStyle::setStyle("Material");
            QObject::connect(&engine, &QQmlApplicationEngine::warnings, &engine, [this](const QList<QQmlError> &list) {
                for (const QQmlError &e : list)
                    problems << e.toString();
            });
            QQmlContext *ctx = engine.rootContext();
            ctx->setContextProperty("translator", &translator);
            ctx->setContextProperty("theme", &theme);
            ctx->setContextProperty("mixer", &mixer);
            ctx->setContextProperty("climate", &climate);
            ctx->setContextProperty("light", &light);
            ctx->setContextProperty("acinfinity", &ac);
            ctx->setContextProperty("ecowitt", &eco);
            ctx->setContextProperty("history", &history);
            engine.load(QUrl("qrc:/Main.qml"));
            if (!engine.rootObjects().isEmpty())
                window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        }
        void showPage(int page) { QMetaObject::invokeMethod(window, "showPage", Q_ARG(QVariant, page)); }
    };
    struct CloudFixture {
        FakeServer server;
        MemoryStore store;
        bool online = true;
        int asked = 0;   // for the history
        CloudFixture() {
            store.write("acinfinity-token", "tok");
            server.handler = [this](const FakeServer::Request &r) -> QByteArray {
                if (r.path == "/api/log/dataPage") {
                    ++asked;
                    return R"({"code":200,"data":{"rows":[]}})";
                }
                if (r.path == "/api/user/appUserLogin")
                    return R"({"code":200,"data":{"appId":"new"}})";
                return r.path == "/api/user/devInfoListAll" ? oneController(online) : QByteArray(R"({"code":200,"data":[]})");
            };
        }
    };

private slots:
    void cloudFillEndsWithoutAController() {   // A1
        // The controller is offline, the history ends 20 minutes ago: this
        // called itself for ever (a crash or a freeze in a debug build, as on
        // a slow device; an optimised build got away with a few rounds).
        CloudFixture cloud;
        cloud.online = false;
        QTemporaryDir dir;
        fillHistory(dir.path(), QDateTime::currentMSecsSinceEpoch() - 20 * 60000, 8600);
        AcInfinity ac(&cloud.store, cloud.server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_VERIFY(!ac.busy());
        History history(dir.path());
        CloudFill fill(history, ac);
        for (int i = 0; i < 20; ++i) {
            fill.run();
            QTest::qWait(2);
        }
        QCOMPARE(cloud.asked, 0);
    }

    void cloudFillAsksForAnOpenGapOnce() {   // A2
        CloudFixture cloud;
        QTemporaryDir dir;
        fillHistory(dir.path(), QDateTime::currentMSecsSinceEpoch() - 20 * 60000, 8630);
        AcInfinity ac(&cloud.store, cloud.server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_VERIFY(!ac.busy());
        History history(dir.path());
        CloudFill fill(history, ac);
        fill.run();
        QTest::qWait(500);
        fill.run();
        QTest::qWait(100);
        QCOMPARE(cloud.asked, 1);
    }

    void cloudFillAsksAgainLater() {   // A2: the cloud may know more by then
        CloudFixture cloud;
        QTemporaryDir dir;
        fillHistory(dir.path(), QDateTime::currentMSecsSinceEpoch() - 20 * 60000, 8630);
        AcInfinity ac(&cloud.store, cloud.server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_VERIFY(!ac.busy());
        History history(dir.path());
        CloudFill fill(history, ac, 300);
        fill.run();
        QTRY_VERIFY(cloud.asked == 1 && !ac.busy());
        QTest::qWait(350);
        fill.run();
        QTRY_COMPARE(cloud.asked, 2);
    }

    void cloudFillGoesOnAfterSigningOut() {   // A6
        CloudFixture cloud;
        QTemporaryDir dir;
        fillHistory(dir.path(), QDateTime::currentMSecsSinceEpoch() - 3 * 3600000, 10);
        AcInfinity ac(&cloud.store, cloud.server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_VERIFY(!ac.busy());
        History history(dir.path());
        CloudFill fill(history, ac);
        fill.run();
        ac.signOut();   // while the answer is on its way
        QTRY_VERIFY(!ac.busy());
        const int before = cloud.asked;
        ac.signIn("grower@example.org", "secret");
        QTRY_COMPARE(ac.status(), int(AcInfinity::Connected));
        QTRY_VERIFY(!ac.busy());
        fill.run();
        QTRY_VERIFY(cloud.asked > before);
    }

    void portChangeStopsWithoutSettings() {   // A3
        for (const QByteArray &answer : {QByteArray(R"({"code":200,"data":{}})"), QByteArray(R"({"code":200})"),
                                         QByteArray(R"({"code":200,"data":null})"), QByteArray(R"({"code":200,"data":{"atType":2}})")}) {
            FakeServer server;
            server.handler = [&answer](const FakeServer::Request &r) -> QByteArray {
                if (r.path == "/api/dev/getdevModeSettingList")
                    return answer;
                return r.path == "/api/user/devInfoListAll" ? oneController(true) : QByteArray(R"({"code":200,"data":[]})");
            };
            MemoryStore store;
            store.write("acinfinity-token", "tok");
            AcInfinity ac(&store, server.url());
            ac.setPollInterval(0);
            ac.start();
            QTRY_VERIFY(ac.status() == int(AcInfinity::Connected) && !ac.busy());
            QSignalSpy spy(&ac, &AcInfinity::portChanged);
            ac.setPort("1", 1, AcInfinityApi::On, 9);
            QTRY_COMPARE(spy.size(), 1);
            for (const FakeServer::Request &r : std::as_const(server.requests))
                QVERIFY2(r.path != "/api/dev/addDevMode", answer.constData());
            QVERIFY(!spy.first().at(0).toBool());
            QVERIFY(!spy.first().at(1).toString().isEmpty());
            // What the page shows is no made-up mode either.
            QCOMPARE(ac.controllers().at(0).toMap().value("ports").toList().at(0).toMap().value("mode").toInt(), -1);
        }
    }

    void soilDoesNotHideMissingAir() {   // A4
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch(), hour = 3600000;
        fillHistory(dir.path(), now - 60000, 8630, false);   // a month, soil only
        History history(dir.path());
        QCOMPARE(history.gaps(now).size(), 1);
        QCOMPARE(history.gaps(now).first().second, now);
        QList<History::Sample> cloud;
        for (qint64 t = now - 3 * hour; t <= now - hour; t += 60000) {
            History::Sample s;
            s.time = t;
            s.temperature = 25;
            s.humidity = 55;
            s.fans = {{1, 4}};
            cloud << s;
        }
        const int before = history.count();
        QVERIFY(history.import(cloud, now) >= 24);
        QCOMPARE(history.count(), before);   // filled in, none added between
        int filled = 0;
        for (const History::Sample &s : history.samples())
            if (std::isfinite(s.temperature)) {
                ++filled;
                QCOMPARE(s.soil.value(1), 40.0);   // the soil reading stays
                QCOMPARE(s.fans.value(1), 4);
            }
        QVERIFY(filled >= 24);
        QCOMPARE(history.import(cloud, now), 0);
        History again(dir.path());   // saved
        QCOMPARE(again.stats("temperature", 5).value("count").toInt(), filled);
    }

    void twoWindowsKeepEachOthersSettings() {   // A5
        QTemporaryDir dir;
        const QString water = dir.path() + "/s.json", vpd = dir.path() + "/v.json";
        {
            Mixer first(water), second(water);
            second.set_tapEc(555);
            QVERIFY(second.save());
            first.set_volume(7);
            QVERIFY(first.save());
        }
        {
            Climate first(vpd), second(vpd);
            second.setStage(2);
            QVERIFY(second.save());
            first.setHumidity(61);
            QVERIFY(first.save());
        }
        Mixer mixer(water);
        QCOMPARE(mixer.tapEc(), 555.0);
        QCOMPARE(mixer.volume(), 7.0);
        Climate climate(vpd);
        QCOMPARE(climate.stage(), 2);
        QCOMPARE(climate.humidity(), 61.0);
        // An open window shows the other one's change without doing anything.
        Mixer open(water), other(water);
        other.set_targetEc(321);
        QVERIFY(other.save());
        QTRY_COMPARE(open.targetEc(), 321.0);
        // What is changed here and not saved yet is not taken back by it.
        open.set_ratio(4.5);
        other.set_ratio(6);
        QVERIFY(other.save());
        QTest::qWait(200);
        QCOMPARE(open.ratio(), 4.5);
        // A key this version does not know stays.
        write(water, R"({"tapEc": 500, "later": 1})");
        open.set_volume(9);
        QVERIFY(open.save());
        QFile file(water);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QCOMPARE(QJsonDocument::fromJson(file.readAll()).object().value("later").toInt(), 1);
    }

    void signOutIsThereWithoutTheCloud() {   // A7
        FakeServer server;
        server.handler = [](const FakeServer::Request &) { return FakeServer::Drop; };
        MemoryStore store;
        store.write("acinfinity-token", "tok");
        store.write("acinfinity-email", "grower@example.org");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        WholeWindow w(ac);
        QVERIFY2(w.window, qPrintable(w.problems.join('\n')));
        w.showPage(5);
        ac.start();
        QTRY_COMPARE(ac.status(), int(AcInfinity::Failed));
        std::function<QQuickItem *(QQuickItem *)> find = [&](QQuickItem *item) -> QQuickItem * {
            if (item->objectName() == "connectionsCard")
                return item;
            for (QQuickItem *child : item->childItems())
                if (QQuickItem *found = find(child))
                    return found;
            return nullptr;
        };
        QQuickItem *page = find(w.window->contentItem());
        QVERIFY(page);
        QTRY_VERIFY(visibleTexts(page).contains("Sign out"));
        ac.signOut();
        QTRY_VERIFY(!visibleTexts(page).contains("Sign out"));
        QVERIFY(store.read("acinfinity-token").isEmpty());
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    void gatewaySearchFindsTheKnownAddress() {   // A8
        FakeServer server;
        bool down = true;
        server.handler = [&down](const FakeServer::Request &) -> QByteArray {
            return down ? FakeServer::Drop : QByteArray(R"({"common_list":[],"ch_soil":[]})");
        };
        QTemporaryDir dir;
        Ecowitt eco(dir.path() + "/s.json");
        eco.setPollInterval(0);
        eco.setHost(server.host());
        QTRY_COMPARE(eco.status(), int(Ecowitt::Failed));
        down = false;
        eco.useFound(server.host());
        QTRY_COMPARE(eco.status(), int(Ecowitt::Connected));
    }

    void gatewayComesBackByItself() {   // A9
        FakeServer server;
        bool down = true;
        server.handler = [&down](const FakeServer::Request &) -> QByteArray {
            return down ? FakeServer::Drop : QByteArray(R"({"common_list":[],"ch_soil":[{"channel":"1","humidity":"42%"}]})");
        };
        QTemporaryDir dir;
        Ecowitt eco(dir.path() + "/s.json");
        eco.setPollInterval(50);
        eco.setHost(server.host());
        QTRY_COMPARE(eco.status(), int(Ecowitt::Failed));
        QSignalSpy status(&eco, &Ecowitt::statusChanged);
        QTest::qWait(200);
        QCOMPARE(status.size(), 0);   // no flicker between "Asking" and "does not answer"
        down = false;
        QTRY_COMPARE(eco.status(), int(Ecowitt::Connected));
        QCOMPARE(eco.channels().size(), 1);
    }

    void gatewayChangeElsewhereDropsTheRoom() {
        FakeServer server;
        server.handler = [](const FakeServer::Request &) -> QByteArray {
            return R"({"common_list":[],"ch_soil":[],"wh25":[{"intemp":"21.0","unit":"C","inhumi":"52%"}]})";
        };
        QTemporaryDir dir;
        const QString path = dir.path() + "/s.json";
        Ecowitt eco(path);
        eco.setPollInterval(0);
        eco.setHost(server.host());
        QTRY_COMPARE(eco.roomTemperature(), 21.0);
        write(path, R"({"ecowittHost": "127.0.0.1:1"})");   // another window, another gateway
        eco.refresh();
        QVERIFY(std::isnan(eco.roomTemperature()));
        QVERIFY(std::isnan(eco.roomHumidity()));
        QVERIFY(!eco.updated().isValid());
    }

    void historyGoesOnAfterAWrongClock() {   // A10
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        const auto lines = [](const QString &path) {
            QFile f(path);
            return f.open(QIODevice::ReadOnly) ? int(f.readAll().count('\n')) : -1;
        };
        {
            History history(dir.path());
            QVERIFY(history.record(19, 50, {}, now - 3600000));
            QVERIFY(history.record(20, 50, {}, now + 2 * 3600000));   // the clock is two hours ahead
            QVERIFY(history.record(21, 50, {}, now));                 // and right again
            QCOMPARE(history.count(), 2);
            QCOMPARE(history.samples().last().temperature, 21.0);
            QCOMPARE(lines(dir.path() + "/history-clock.jsonl"), 1);   // kept, not deleted
            // The clock has lost the time instead: nothing is thrown out.
            QVERIFY(!history.record(22, 50, {}, 1000000));
            QCOMPARE(history.count(), 2);
        }
        History again(dir.path());
        QCOMPARE(again.count(), 2);
    }

    void historySurvivesACutOffLine() {   // A11
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        {
            History history(dir.path());
            QVERIFY(history.record(20, 50, {}, now - 1200000));
            QFile f(history.path());
            QVERIFY(f.open(QIODevice::Append));
            f.write("{\"t\":123,\"te");   // what a full disk leaves
            f.close();
            QVERIFY(history.record(21, 50, {}, now - 600000));
            QCOMPARE(history.count(), 2);
        }
        History again(dir.path());
        QCOMPARE(again.count(), 2);
    }

    void historyTakesReadingsALittleEarly() {
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        History history(dir.path());
        QVERIFY(history.record(20, 50, {}, now - 299900));
        QVERIFY(history.record(20, 50, {}, now));               // 4:59.9 later
        QVERIFY(!history.record(20, 50, {}, now + 270000));     // 4:30 is too early
    }

    void lightDropRemembersTheLastNight() {   // A12
        // By weekday: level 5 on the day the step-up starts again, 7 on the
        // others. The lamp ran at 7 until six hours ago; this process has
        // only just started, and the next window (in two hours) is the 5.
        const QDateTime current = QDateTime::currentDateTime(), start = current.addSecs(2 * 3600);
        const int begin = start.time().hour() * 60 + start.time().minute();
        const int day = 1 << (start.date().dayOfWeek() - 1);
        CloudFixture cloud;
        const auto common = cloud.server.handler;
        cloud.server.handler = [&](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return oneController(true, 0);
            if (r.path == "/api/version=2.0/dev/getGroups")
                return QString(R"({"code":200,"data":[
 {"advName":"l","isOn":1,"grouptDevType":1,"beginTime":%1,"endTime":0,"switchTime":%2,"currentMode":1,"onSpeed":5,"isExist":1},
 {"advName":"l","isOn":1,"grouptDevType":1,"beginTime":%1,"endTime":0,"switchTime":%3,"currentMode":1,"onSpeed":7,"isExist":1}]})")
                    .arg(begin).arg(day).arg(127 & ~day).toUtf8();
            return common(r);
        };
        QTemporaryDir dir;
        fillHistory(dir.path(), current.toMSecsSinceEpoch() - 6 * 3600000, 24, true, 7);
        AcInfinity ac(&cloud.store, cloud.server.url());
        ac.setPollInterval(0);
        Ecowitt eco(dir.path() + "/e.json");
        History history(dir.path());
        recordReadings(history, ac, eco);
        ac.start();
        QTRY_VERIFY(!ac.lightDrop().isEmpty());
        QTRY_VERIFY(!ac.busy());
        QCOMPARE(ac.lightDrop().value("at").toDateTime().date(), start.date());
        QCOMPARE(ac.lightDrop().value("from").toInt(), 7);
        QCOMPARE(ac.lightDrop().value("to").toInt(), 5);
        QCOMPARE(lightDropNotice(ac.lightDrop(), current).value("urgency").toString(), QString("critical"));
    }

    void pastRunsTakeTheLatestRunOnly() {   // A12
        QTemporaryDir dir;
        const qint64 now = QDateTime::currentMSecsSinceEpoch(), minute = 60000;
        History history(dir.path());
        const auto lamp = [&](qint64 ago, int speed) {
            History::Sample s;
            s.temperature = 24;
            s.fans = {{1, speed}};
            QVERIFY(history.record(s, now - ago * minute));
        };
        lamp(1500, 10);  // more than a day ago
        lamp(900, 9);    // the run before
        lamp(890, 0);
        lamp(600, 6);    // the latest run: 6, then 7, then 6
        lamp(540, 7);
        lamp(480, 6);
        lamp(470, 0);
        const auto runs = pastRuns(history, now);
        QCOMPARE(runs.size(), 1);
        QCOMPARE(runs.value(1).speed, 7);
        QCOMPARE(runs.value(1).seen.toMSecsSinceEpoch(), now - 480 * minute);
        QCOMPARE(runs.value(1).start.toMSecsSinceEpoch(), now - 600 * minute);
    }

    void waterResetCanBeUndone() {
        MemoryStore store;
        AcInfinity ac(&store, "http://127.0.0.1:1");
        WholeWindow w(ac);
        QVERIFY2(w.window, qPrintable(w.problems.join('\n')));
        Mixer &m = w.mixer;
        const double tap = m.tapEc();
        m.set_tapEc(555);
        m.set_epsomEc(700);
        m.set_ratio(4);
        QQuickItem *undo = findItem(w.window->contentItem(), "undoResetButton");
        QVERIFY(undo && !undo->isVisible());
        m.resetWater();
        QCOMPARE(m.tapEc(), tap);
        QVERIFY(m.canUndoReset());
        m.resetWater();   // a second press must not lose the way back
        m.set_ratio(5);   // a target, not a water value
        QVERIFY(m.canUndoReset());
        QVERIFY(QMetaObject::invokeMethod(undo, "clicked"));
        QCOMPARE(m.tapEc(), 555.0);
        QCOMPARE(m.epsomEc(), 700.0);
        QCOMPARE(m.ratio(), 5.0);
        QVERIFY(!m.canUndoReset());
        // New values after a reset stay.
        m.resetWater();
        m.set_tapEc(610);
        QVERIFY(!m.canUndoReset());
        m.undoResetWater();
        QCOMPARE(m.tapEc(), 610.0);
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    void lightAndAirComeFromTheSameTent() {   // F-007 of 13.12.2026
        const auto controller = [](bool online, double temperature, int speed) {
            return QVariantMap{{"id", "c"}, {"online", online}, {"temperature", temperature}, {"humidity", 50.0},
                               {"ports", QVariantList{QVariantMap{{"port", 1}, {"speed", speed}, {"online", true}},
                                                      QVariantMap{{"port", 2}, {"speed", speed}, {"online", true}}}}};
        };
        QTemporaryDir dir;
        LightCalc light(dir.path() + "/l.json");
        // The first one is online but has no temperature sensor.
        const QVariantList two{controller(true, qQNaN(), 9), controller(true, 25, 4)};
        double t = 0, h = 0;
        QVERIFY(liveAir(two, t, h));
        QCOMPARE(t, 25.0);
        QCOMPARE(light.live(two).value("levels").toList(), (QVariantList{4, 4}));
        QCOMPARE(liveFans(two).value(1), 4);
        const QVariantList off{controller(false, 20, 9), controller(true, 25, 4)};
        QCOMPARE(light.live(off).value("levels").toList(), (QVariantList{4, 4}));
    }

    void lightWarningNamesMeasuredLevels() {
        FakeServer server;
        server.handler = [](const FakeServer::Request &r) -> QByteArray {
            if (r.path != "/api/user/devInfoListAll")
                return R"({"code":200,"data":[]})";
            return R"({"code":200,"data":[{"devId":"9","devName":"Tent","devType":18,"online":1,"temperature":2400,"humidity":6000,
                "deviceInfo":{"ports":[{"port":1,"speak":3,"online":1},{"port":2,"speak":3,"online":1}]}}]})";
        };
        MemoryStore store;
        store.write("acinfinity-token", "tok");
        AcInfinity ac(&store, server.url());
        ac.setPollInterval(0);
        WholeWindow w(ac);
        QVERIFY2(w.window, qPrintable(w.problems.join('\n')));
        w.light.setStage(Light::Flowering);
        w.showPage(3);
        ac.start();
        auto *card = w.window->findChild<QQuickItem *>("lightWarning");
        QVERIFY(card);
        QTRY_VERIFY(card->isVisible());
        QVERIFY(visibleTexts(card).join('|').contains("assumption"));
        w.light.setMeasuredPercent(3, 39);
        QTRY_VERIFY(!visibleTexts(card).join('|').contains("assumption"));
        QVERIFY(visibleTexts(card).join('|').contains("measured"));
        QVERIFY2(w.problems.isEmpty(), qPrintable(w.problems.join('\n')));
    }

    void versionIsTheProjects() {
        QFile file(QStringLiteral(SRC_DIR "/main.cpp"));
        QVERIFY(file.open(QIODevice::ReadOnly));
        const auto m = QRegularExpression("setApplicationVersion\\(([^)]*)\\)").match(QString::fromUtf8(file.readAll()));
        QVERIFY(m.hasMatch());
        QCOMPARE(m.captured(1), QString("CALMAG_VERSION"));
    }

    // ---- Codex' findings on 0.6.12 (22.12.2026), F-001 … F-010 ----

    void fanScheduleIsNoLightWarning() {   // F-005
        // Port 3 (a fan) falls back by weekday; the lamps have no such plan.
        CloudFixture cloud;
        const auto common = cloud.server.handler;
        int port = 4;   // bit of port 3
        cloud.server.handler = [&](const FakeServer::Request &r) -> QByteArray {
            if (r.path == "/api/user/devInfoListAll")
                return R"({"code":200,"data":[{"devId":"1","devName":"T","devType":18,"online":1,"temperature":2400,"humidity":6000,
                    "deviceInfo":{"ports":[{"port":1,"speak":5,"online":1},{"port":3,"speak":7,"online":1}]}}]})";
            if (r.path == "/api/version=2.0/dev/getGroups")
                return QString(R"({"code":200,"data":[
 {"advName":"f","isOn":1,"grouptDevType":%1,"beginTime":600,"endTime":0,"switchTime":31,"currentMode":1,"onSpeed":3,"isExist":1},
 {"advName":"f","isOn":1,"grouptDevType":%1,"beginTime":600,"endTime":0,"switchTime":96,"currentMode":1,"onSpeed":7,"isExist":1}]})")
                    .arg(port).toUtf8();
            return common(r);
        };
        AcInfinity ac(&cloud.store, cloud.server.url());
        ac.setPollInterval(0);
        ac.start();
        QTRY_VERIFY(ac.status() == int(AcInfinity::Connected) && !ac.busy());
        QVERIFY(ac.lightDrop().isEmpty());
        port = 1;   // the same plan on a lamp does warn
        ac.refresh();
        QTRY_COMPARE(ac.lightDrop().value("port").toInt(), 1);
    }

    void roundingEndsWithAbsurdSalts() {   // F-006
        MixInput in;
        in.tapCa = 3;
        in.tapMg = 0.1;
        in.tapEc = 700;
        in.targetEc = 300;
        in.ratio = 2;
        in.volume = 10;
        in.epsomEc = 0;
        for (double percent : {1e-3, 1e-9, 1e-300}) {
            in.epsomMgPercent = percent;
            const MixResult exact = Mix::compute(in);
            QVERIFY(!Mix::roundAmounts(in, exact).valid);
        }
    }

    void lightSaysWhenItCannotSave() {   // F-007
        QTemporaryDir dir;
        const QString folder = dir.path() + "/conf";
        QVERIFY(QDir().mkpath(folder));
        const auto writable = [&folder](bool on) {
            return QFile::setPermissions(folder, on ? QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner
                                                    : QFile::ReadOwner | QFile::ExeOwner);
        };
        {
            LightCalc light(folder + "/l.json");
            QVERIFY(writable(false));
            light.setMeasuredPercent(4, 44);
            QVERIFY(!light.save());
            QVERIFY(!light.property("saveError").toString().isEmpty());
            QVERIFY(writable(true));
        }   // the last chance on closing
        LightCalc again(folder + "/l.json");
        QCOMPARE(again.levelPercent(4), 44.0);
        again.setMeasuredPercent(4, 45);
        QVERIFY(again.save());
        QVERIFY(again.property("saveError").toString().isEmpty());
    }

    void chipsWorkWithTheKeyboard() {   // F-009
        MemoryStore store;
        AcInfinity ac(&store, "http://127.0.0.1:1");
        WholeWindow w(ac);
        QVERIFY2(w.window, qPrintable(w.problems.join('\n')));
        w.light.setStage(Light::Vegetative);
        w.showPage(2);
        w.window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(w.window));
        QQuickItem *chip = nullptr;
        for (int i = 0; i < 40 && !chip; ++i) {
            QTest::keyClick(w.window, Qt::Key_Tab);
            QQuickItem *item = w.window->activeFocusItem();
            if (item && item->property("modelData").toString() == "Flowering")
                chip = item;
        }
        QVERIFY(chip);
        QTest::keyClick(w.window, Qt::Key_Space);
        QCOMPARE(w.light.stage(), int(Light::Flowering));
    }

    void firstWindowSeesTheFirstSave() {   // F-010
        QTemporaryDir dir;
        const QString path = dir.path() + "/new/s.json";   // the folder is not there yet
        Mixer first(path), second(path);
        second.set_tapEc(555);
        QVERIFY(second.save());
        QTRY_COMPARE(first.tapEc(), 555.0);
    }
};

QTEST_MAIN(CalmagTests)
#include "calmag_tests.moc"
