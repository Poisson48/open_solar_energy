#include "hourly.h"

#include "constants.h"
#include "solar_math.h"
#include "year_pv.h"

#include <QFutureWatcher>
#include <QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace ose {

HourlyAnalysis::HourlyAnalysis(QObject* parent) : QObject(parent) {}

int HourlyAnalysis::analyzeYearAsync(const QVariantMap& params)
{
    const int requestId = ++m_nextRequestId;
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, requestId]() {
        const QVariantMap result = watcher->result();
        watcher->deleteLater();
        emit yearReady(requestId, result);
    });
    watcher->setFuture(QtConcurrent::run([params]() {
        HourlyAnalysis worker;
        return worker.analyzeYear(params);
    }));
    return requestId;
}

QVariantList HourlyAnalysis::simulateDailyBattery(const QVariantList& pvHours,
                                                  const QVariantList& consoHours, double battKwh,
                                                  double dod, double eta) const
{
    const double usable = battKwh * (dod / 100.0);
    double soc = 0; // Pas de réserve solaire sans production préalable.
    QVariantList out;
    const int n = std::max(pvHours.size(), consoHours.size());
    for (int h = 0; h < n; ++h) {
        const double pv = h < pvHours.size() ? pvHours[h].toDouble() : 0;
        const double conso = h < consoHours.size() ? consoHours[h].toDouble() : 0;
        const double balance = pv - conso;
        double autoconso = 0;
        double surplus = 0;
        double grid = 0;
        if (balance >= 0) {
            autoconso = conso;
            const double charge = std::min(balance * eta, usable - soc);
            soc += charge;
            surplus = balance - (eta > 0 ? charge / eta : 0);
            grid = 0;
        } else {
            autoconso = pv;
            const double needed = -balance;
            const double fromBatt = std::min(needed, soc);
            soc -= fromBatt;
            surplus = 0;
            grid = needed - fromBatt;
            autoconso += fromBatt;
        }
        out.append(QVariantMap{{QStringLiteral("hour"), h},
                               {QStringLiteral("pv"), pv},
                               {QStringLiteral("conso"), conso},
                               {QStringLiteral("soc"), std::round(soc * 100) / 100},
                               {QStringLiteral("autoconso"), autoconso},
                               {QStringLiteral("surplus"), surplus},
                               {QStringLiteral("grid"), grid}});
    }
    return out;
}

QVariantList HourlyAnalysis::syntheticLoadProfile(double dailyKwh, double dayShare, double lat,
                                                   int month) const
{
    const int doy = SolarMath::midMonthDay(std::clamp(month, 1, 12));
    return SolarMath::dayNightLoadProfile24(dailyKwh, dayShare, lat, doy, 0.0);
}

QVariantList HourlyAnalysis::pvHourlyProfile(double lat, int month, double GHI, double DHI,
                                             double Ppeak, double tilt, double azimuth,
                                             double losses, double Tavg,
                                             const QVariantList& halfHourKeep) const
{
    QVariantList out;
    const double lossF = std::clamp(1.0 - losses / 100.0, 0.0, 1.0);
    for (int h = 0; h < 24; ++h) {
        const double irr = SolarMath::hourlyIrradiance(lat, month, h, GHI, DHI, tilt, azimuth);
        double shadeKeep = 1.0;
        // Ombrage : moyenne des 2 demi-heures si fourni
        if (!halfHourKeep.isEmpty())
            shadeKeep = (YearPv::keepAt(halfHourKeep, month - 1, h * 2)
                         + YearPv::keepAt(halfHourKeep, month - 1, h * 2 + 1)) / 2.0;
        // Wh/m² → kWh pour Ppeak kWc : irr/1000 * Ppeak * PR
        const double Tcell = Tavg + 25 * irr / 800.0;
        const double PRtemp = 1 - 0.0045 * std::max(0.0, Tcell - 25);
        const double e = (irr / 1000.0) * Ppeak * lossF * std::clamp(PRtemp, 0.0, 1.0) * shadeKeep;
        out.append(e);
    }
    return out;
}

QVariantMap HourlyAnalysis::analyzeMonth(const QVariantMap& params) const
{
    if (const QVariantMap error = YearPv::batteryParametersError(params); !error.isEmpty())
        return error;
    if (const auto error = YearPv::loadParametersError(params); !error.isEmpty())
        return error;
    const double lat = params.value(QStringLiteral("lat"), 43.6).toDouble();
    const int month = params.value(QStringLiteral("month"), 6).toInt();
    const double GHI = params.value(QStringLiteral("GHI")).toDouble();
    const double DHI = params.value(QStringLiteral("DHI")).toDouble();
    const double Tavg = params.value(QStringLiteral("T_avg"), 15).toDouble();
    const double Ppeak = params.value(QStringLiteral("Ppeak"), 3).toDouble();
    const double tilt = params.value(QStringLiteral("tilt"), 30).toDouble();
    const double azimuth = params.value(QStringLiteral("azimuth"), 0).toDouble();
    const double losses = (1.0 - YearPv::effectiveLossFactor(params)) * 100.0;
    const double dailyKwh = params.value(QStringLiteral("dailyKwh"), 12).toDouble();
    const double dayShare = params.value(QStringLiteral("dayShare"), 0.55).toDouble();
    const double battKwh = params.value(QStringLiteral("battKwh"), 0).toDouble();
    const double dod = params.value(QStringLiteral("dod"), 80).toDouble();
    const QVariantList keep = params.value(QStringLiteral("halfHourlyKeep")).toList();

    QVariantList pv = pvHourlyProfile(lat, month, GHI, DHI, Ppeak, tilt, azimuth, losses,
                                       Tavg, keep);
    if (keep.isEmpty()) {
        const double factor = YearPv::monthlyShadeKeep(params.value(QStringLiteral("monthlyLoss")).toList(),
                                                        month - 1,
                                                        params.value(QStringLiteral("annualLossPct"), 0).toDouble());
        for (QVariant& value : pv)
            value = value.toDouble() * factor;
    }
    const QVariantList load = syntheticLoadProfile(dailyKwh, dayShare, lat, month);
    const QVariantList sim = battKwh > 0 ? simulateDailyBattery(
                                              pv, load, battKwh, dod,
                                              params.value(QStringLiteral("etaBatt"), 0.97).toDouble())
                                         : [&]() {
                                               QVariantList r;
                                               for (int h = 0; h < 24; ++h) {
                                                   const double p = pv[h].toDouble();
                                                   const double c = load[h].toDouble();
                                                   r.append(QVariantMap{
                                                       {QStringLiteral("hour"), h},
                                                       {QStringLiteral("pv"), p},
                                                       {QStringLiteral("conso"), c},
                                                       {QStringLiteral("soc"), 0},
                                                       {QStringLiteral("autoconso"), std::min(p, c)},
                                                       {QStringLiteral("surplus"), std::max(0.0, p - c)},
                                                       {QStringLiteral("grid"), std::max(0.0, c - p)},
                                                   });
                                               }
                                               return r;
                                           }();

    double pvTot = 0, loadTot = 0, ac = 0, surplus = 0, grid = 0;
    for (const QVariant& v : sim) {
        const QVariantMap m = v.toMap();
        pvTot += m.value(QStringLiteral("pv")).toDouble();
        loadTot += m.value(QStringLiteral("conso")).toDouble();
        ac += m.value(QStringLiteral("autoconso")).toDouble();
        surplus += m.value(QStringLiteral("surplus")).toDouble();
        grid += m.value(QStringLiteral("grid")).toDouble();
    }

    return {{QStringLiteral("hours"), sim},
            {QStringLiteral("pvTotal"), std::round(pvTot * 100) / 100},
            {QStringLiteral("loadTotal"), std::round(loadTot * 100) / 100},
            {QStringLiteral("autoconso"), std::round(ac * 100) / 100},
            {QStringLiteral("surplus"), std::round(surplus * 100) / 100},
            {QStringLiteral("grid"), std::round(grid * 100) / 100},
            {QStringLiteral("autoconsoRate"),
             pvTot > 0 ? std::round(ac / pvTot * 1000) / 10 : 0}};
}

QVariantMap HourlyAnalysis::analyzeYear(const QVariantMap& params) const
{
    if (const QVariantMap error = YearPv::batteryParametersError(params); !error.isEmpty())
        return error;
    if (const auto error = YearPv::loadParametersError(params); !error.isEmpty())
        return error;
    const QString mode = params.value(QStringLiteral("energyMode")).toString();
    const QVariantMap hourly = params.value(QStringLiteral("hourlyWeatherData")).toMap();
    if (mode == QLatin1String("study") && !hourly.isEmpty()) {
        if (!YearPv::hasCompleteHourlyYear(hourly))
            return YearPv::incompleteHourlyYearError();
        QVariantMap study = YearPv::analyzeStudyYear(params);
        // Alias pour UI Analyse (noms legacy)
        if (study.value(QStringLiteral("ok")).toBool()) {
            study.insert(QStringLiteral("pvYear"), study.value(QStringLiteral("E_annual")));
            study.insert(QStringLiteral("autoconsoYear"), study.value(QStringLiteral("autoconso")));
            study.insert(QStringLiteral("surplusYear"), study.value(QStringLiteral("surplusYear")));
            study.insert(QStringLiteral("gridYear"), study.value(QStringLiteral("gridYear")));
            study.insert(QStringLiteral("loadYear"), study.value(QStringLiteral("loadYear")));
        }
        return study;
    }

    const QVariantList weather = params.value(QStringLiteral("weatherData")).toList();
    if (!SolarMath::hasCompleteMonthlyWeather(weather))
        return SolarMath::incompleteMonthlyWeatherError();
    QVariantList months;
    double pvY = 0, loadY = 0, acY = 0, surplusY = 0, gridY = 0;
    const double usable = std::max(0.0, params.value(QStringLiteral("battKwh"), 0).toDouble()
                                             * params.value(QStringLiteral("dod"), 80).toDouble() / 100.0);
    double soc = 0; // Pas de réserve solaire sans production préalable.
    const double eta = params.value(QStringLiteral("etaBatt"), 0.97).toDouble();
    for (int m = 1; m <= 12; ++m) {
        QVariantMap p = params;
        p.insert(QStringLiteral("month"), m);
        if (m - 1 < weather.size()) {
            const QVariantMap w = weather[m - 1].toMap();
            p.insert(QStringLiteral("GHI"), w.value(QStringLiteral("GHI")));
            p.insert(QStringLiteral("DHI"), w.value(QStringLiteral("DHI")));
            p.insert(QStringLiteral("T_avg"), w.value(QStringLiteral("T_avg"), w.value(QStringLiteral("temp"), 15)));
        }
        QVariantMap r = analyzeMonth(p);
        r.insert(QStringLiteral("month"), m);
        // Approx jours/mois
        static const int dim[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
        const int days = dim[m - 1];
        // Conserver l'état de charge entre journées et entre mois : il ne doit
        // pas être réinitialisé à 50 % pour chaque journée représentative.
        for (int day = 0; day < days; ++day) {
            for (const QVariant& hour : r.value(QStringLiteral("hours")).toList()) {
                const QVariantMap slot = hour.toMap();
                const double pv = slot.value(QStringLiteral("pv")).toDouble();
                const double load = slot.value(QStringLiteral("conso")).toDouble();
                const double direct = std::min(pv, load);
                pvY += pv;
                loadY += load;
                acY += direct;
                if (pv >= load) {
                    const double charge = std::min((pv - load) * eta, usable - soc);
                    soc += charge;
                    surplusY += pv - load - (eta > 0 ? charge / eta : 0);
                } else {
                    const double discharge = std::min(load - pv, soc);
                    soc -= discharge;
                    acY += discharge;
                    gridY += load - pv - discharge;
                }
            }
        }
        months.append(r);
    }
    return {{QStringLiteral("months"), months},
            {QStringLiteral("pvYear"), std::round(pvY)},
            {QStringLiteral("loadYear"), std::round(loadY)},
            {QStringLiteral("autoconsoYear"), std::round(acY)},
            {QStringLiteral("surplusYear"), std::round(surplusY)},
            {QStringLiteral("gridYear"), std::round(gridY)},
            {QStringLiteral("autoconsoRate"),
             pvY > 0 ? std::round(acY / pvY * 1000) / 10 : 0}};
}

} // namespace ose
