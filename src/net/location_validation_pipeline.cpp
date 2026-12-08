#include "location_validation_pipeline.h"

#include "net/pvgis_client.h"
#include "net/terrain_client.h"
#include "net/weather_client.h"

#include <algorithm>
#include <cmath>

namespace ose {

namespace {
QVariantMap stampMeta(const QVariantMap& meta, const QString& source, double lat, double lon)
{
    QVariantMap out = meta;
    out.insert(QStringLiteral("source"), source);
    out.insert(QStringLiteral("lat"), lat);
    out.insert(QStringLiteral("lon"), lon);
    return out;
}

double annualGhi(const QVariantList& monthly)
{
    double s = 0;
    for (const QVariant& v : monthly) {
        const double g = v.toMap().value(QStringLiteral("GHI")).toDouble();
        s += g;
    }
    return s;
}
} // namespace

LocationValidationPipeline::LocationValidationPipeline(WeatherClient* weather, PvgisClient* pvgis,
                                                       TerrainClient* terrain, QObject* parent)
    : QObject(parent), m_weather(weather), m_pvgis(pvgis), m_terrain(terrain)
{
}

void LocationValidationPipeline::setBusy(bool v)
{
    if (m_busy == v)
        return;
    m_busy = v;
    emit busyChanged();
}

void LocationValidationPipeline::setProgress(int pct)
{
    pct = std::clamp(pct, 0, 100);
    if (m_overallProgress == pct)
        return;
    m_overallProgress = pct;
    emit progressChanged();
}

void LocationValidationPipeline::setStep(int idx, const QString& name)
{
    m_step = idx;
    m_stepName = name;
    emit stepChanged();
}

void LocationValidationPipeline::start(double lat, double lon, double tilt, double azimuth,
                                       double peakKw, double loss)
{
    if (m_busy)
        return;
    m_lat = lat;
    m_lon = lon;
    m_tilt = tilt;
    m_azimuth = azimuth;
    m_peakKw = peakKw > 0 ? peakKw : 3.0;
    m_loss = loss;

    m_stepResults.clear();
    m_results.clear();
    m_monthlyOk = false;
    m_hourlyOk = false;
    m_step = -1;
    setProgress(0);
    emit stepResultsChanged();
    emit resultsChanged();
    setBusy(true);

    runNextStep();
}

void LocationValidationPipeline::runNextStep()
{
    if (m_stepConn)
        QObject::disconnect(m_stepConn);
    m_stepConn = {};

    ++m_step;
    const int base = static_cast<int>(std::round(m_step * 100.0 / kStepCount));
    setProgress(std::min(base, 95));

    switch (m_step) {
    case 0:
        setStep(0, QStringLiteral("Relief du site (DEM)"));
        m_stepConn = QObject::connect(m_terrain, &TerrainClient::finished, this,
                                      [this](bool ok) { completeStep(ok, m_terrain->status()); });
        m_terrain->estimate(m_lat, m_lon);
        break;
    case 1:
        setStep(1, QStringLiteral("Météo Open-Meteo (mensuel)"));
        m_stepConn = QObject::connect(m_weather, &WeatherClient::finished, this,
                                      [this](bool ok) { completeStep(ok, m_weather->status()); });
        m_weather->fetchOpenMeteo(m_lat, m_lon);
        break;
    case 2:
        setStep(2, QStringLiteral("TMY horaire Open-Meteo"));
        m_stepConn = QObject::connect(m_weather, &WeatherClient::hourlyFinished, this,
                                      [this](bool ok) { completeStep(ok, m_weather->status()); });
        m_weather->fetchOpenMeteoHourly(m_lat, m_lon, 2020);
        break;
    case 3:
        setStep(3, QStringLiteral("Météo PVGIS (mensuel)"));
        m_stepConn = QObject::connect(m_pvgis, &PvgisClient::finished, this,
                                      [this](bool ok) { completeStep(ok, m_pvgis->status()); });
        m_pvgis->fetch(m_lat, m_lon, m_tilt, m_azimuth);
        break;
    case 4:
        setStep(4, QStringLiteral("Comparaison PVcalc"));
        m_stepConn = QObject::connect(m_pvgis, &PvgisClient::pvcalcFinished, this,
                                      [this](bool ok) { completeStep(ok, m_pvgis->status()); });
        m_pvgis->fetchPvcalc(m_lat, m_lon, m_peakKw, m_tilt, m_azimuth, m_loss);
        break;
    default:
        finish();
        break;
    }
}

void LocationValidationPipeline::completeStep(bool ok, const QString& message)
{
    if (m_stepConn)
        QObject::disconnect(m_stepConn);
    m_stepConn = {};

    switch (m_step) {
    case 0:
        if (ok)
            m_results.insert(QStringLiteral("terrain"), m_terrain->result());
        break;
    case 1:
        m_monthlyOk = ok;
        if (ok) {
            m_results.insert(QStringLiteral("weatherData"), m_weather->weatherData());
            m_results.insert(QStringLiteral("weatherMeta"),
                             stampMeta(m_weather->meta(), QStringLiteral("open-meteo"), m_lat, m_lon));
        }
        break;
    case 2:
        m_hourlyOk = ok;
        if (ok)
            m_results.insert(QStringLiteral("hourlyWeatherData"), m_weather->hourlyWeatherData());
        break;
    case 3:
        if (ok) {
            m_results.insert(QStringLiteral("pvgisWeatherData"), m_pvgis->weatherData());
            m_results.insert(QStringLiteral("pvgisWeatherMeta"),
                             stampMeta({}, QStringLiteral("pvgis"), m_lat, m_lon));
        }
        break;
    case 4:
        if (ok)
            m_results.insert(QStringLiteral("pvgisPvcalc"), m_pvgis->lastPvcalc());
        break;
    default:
        break;
    }

    m_stepResults.append(QVariantMap{{QStringLiteral("step"), m_step},
                                     {QStringLiteral("name"), m_stepName},
                                     {QStringLiteral("ok"), ok},
                                     {QStringLiteral("message"), message}});
    emit stepResultsChanged();

    runNextStep();
}

void LocationValidationPipeline::buildCrossCheck()
{
    const QVariantList om = m_results.value(QStringLiteral("weatherData")).toList();
    const QVariantList pvgis = m_results.value(QStringLiteral("pvgisWeatherData")).toList();
    const QVariantMap hourly = m_results.value(QStringLiteral("hourlyWeatherData")).toMap();

    const double omAnnual = annualGhi(om);
    const double pvgisAnnual = annualGhi(pvgis);
    const double hourlyAnnual = hourly.value(QStringLiteral("annualGhiKwh")).toDouble();

    QVariantMap cc{{QStringLiteral("openMeteoAnnualKwh"), std::round(omAnnual * 10) / 10},
                   {QStringLiteral("pvgisAnnualKwh"), std::round(pvgisAnnual * 10) / 10},
                   {QStringLiteral("hourlyAnnualKwh"), std::round(hourlyAnnual * 10) / 10},
                   {QStringLiteral("nMonthsOpenMeteo"), om.size()},
                   {QStringLiteral("nMonthsPvgis"), pvgis.size()},
                   {QStringLiteral("nHoursHourly"),
                    hourly.value(QStringLiteral("nHours")).toInt()}};

    double maxDeltaPct = 0;
    QVariantList warnings;
    auto compare = [&](const QString& label, double a, double b) {
        if (a <= 0 || b <= 0)
            return;
        const double delta = std::abs(a - b) / std::max(a, b) * 100.0;
        maxDeltaPct = std::max(maxDeltaPct, delta);
        if (delta > 25.0)
            warnings.append(label + QStringLiteral(" (%1 %)").arg(std::round(delta)));
    };
    compare(QStringLiteral("Open-Meteo vs PVGIS"), omAnnual, pvgisAnnual);
    compare(QStringLiteral("Open-Meteo vs TMY horaire"), omAnnual, hourlyAnnual);

    cc.insert(QStringLiteral("maxDeltaPct"), std::round(maxDeltaPct * 10) / 10);
    cc.insert(QStringLiteral("warnings"), warnings);
    cc.insert(QStringLiteral("ok"), warnings.isEmpty());
    m_results.insert(QStringLiteral("weatherCrossCheck"), cc);
}

void LocationValidationPipeline::finish()
{
    buildCrossCheck();
    setProgress(100);
    setStep(m_step, m_stepName);
    setBusy(false);
    emit finished(m_monthlyOk && m_hourlyOk, m_results);
}

} // namespace ose
