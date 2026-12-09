#include "offgrid.h"

#include "constants.h"
#include "solar_math.h"
#include "year_pv.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

namespace ose {
namespace {

constexpr int kHours = 24;
constexpr int kSlots = 48;

/** Répartition uniforme sur heures de soleil du mois (lat) / nuit. */
std::array<double, kHours> buildDayNightLoad(double dayKwh, double nightKwh, double lat, int month)
{
    dayKwh = std::max(0.0, dayKwh);
    nightKwh = std::max(0.0, nightKwh);
    const double daily = dayKwh + nightKwh;
    const double share = daily > 0 ? dayKwh / daily : 0.55;
    const QVariantList prof = SolarMath::dayNightLoadProfile24(daily, share, lat, SolarMath::midMonthDay(month), 0.0);
    std::array<double, kHours> out{};
    for (int h = 0; h < kHours && h < prof.size(); ++h)
        out[static_cast<size_t>(h)] = prof[h].toDouble();
    return out;
}

/** Profil charge résidentiel (fallback total journalier) — aussi calé soleil. */
std::array<double, kHours> buildLoadProfile(double dailyKwh, double dayShare, double lat, int month)
{
    dayShare = std::clamp(dayShare, 0.0, 1.0);
    const QVariantList prof = SolarMath::dayNightLoadProfile24(dailyKwh, dayShare, lat,
                                                               SolarMath::midMonthDay(month), 0.0);
    std::array<double, kHours> out{};
    for (int h = 0; h < kHours && h < prof.size(); ++h)
        out[static_cast<size_t>(h)] = prof[h].toDouble();
    return out;
}

/** Profil 24 h depuis Enedis (48 demi-heures → 24 h). */
std::array<double, kHours> buildLoadFromHalfHourly(const QVariantList& profile48)
{
    std::array<double, kHours> out{};
    if (profile48.size() < 48)
        return out;
    for (int h = 0; h < kHours; ++h)
        out[static_cast<size_t>(h)] =
            profile48[h * 2].toDouble() + profile48[h * 2 + 1].toDouble();
    return out;
}

struct MonthResult {
    double soc_end = 0;
    int deficit_days = 0;
    double deficit_kwh = 0;
    double prod_kwh = 0;
    double conso_kwh = 0;
};

MonthResult simulateMonth(const std::array<double, kSlots>& pvSlots,
                          const std::array<double, kSlots>& loadSlots, int days,
                          double soc_init, double C_usable, double eta,
                          const std::vector<double>& studyPv, int startSlot, double ppeak)
{
    MonthResult r;
    double soc = std::min(soc_init, C_usable);
    for (int d = 0; d < days; ++d) {
        double dayDeficit = 0;
        for (int s = 0; s < kSlots; ++s) {
            const double pv = studyPv.empty() ? pvSlots[static_cast<size_t>(s)]
                : studyPv[static_cast<size_t>(startSlot + d * kSlots + s)] * ppeak;
            const double load = loadSlots[static_cast<size_t>(s)];
            r.prod_kwh += pv;
            r.conso_kwh += load;
            const double balance = pv - load;
            if (balance >= 0) {
                const double room = std::max(0.0, C_usable - soc);
                const double stored = std::min(balance * eta, room);
                soc = std::min(C_usable, soc + stored);
            } else {
                const double needed = -balance;
                const double fromBatt = std::min(needed, soc);
                soc -= fromBatt;
                dayDeficit += needed - fromBatt;
            }
        }
        r.deficit_kwh += dayDeficit;
        if (dayDeficit > 0.05)
            r.deficit_days++;
    }
    r.soc_end = soc;
    return r;
}

} // namespace

OffgridSizing::OffgridSizing(QObject* parent) : QObject(parent) {}

QVariantMap OffgridSizing::run(const QVariantMap& input) const
{
    const double lat = input.value(QStringLiteral("lat"), 46.5).toDouble();
    const QVariantList weather = input.value(QStringLiteral("weatherData")).toList();
    const QVariantList monthlyLoss = input.value(QStringLiteral("monthlyLoss")).toList();
    const QVariantList halfHourlyKeep = input.value(QStringLiteral("halfHourlyKeep")).toList();
    const double annualLossPct = input.value(QStringLiteral("annualLossPct"), 0).toDouble();
    const double dailyWhIn = input.value(QStringLiteral("dailyConsumptionWh"), 8000).toDouble();
    const double dayKwhIn = input.value(QStringLiteral("dayKwhPerDay"), -1).toDouble();
    const double nightKwhIn = input.value(QStringLiteral("nightKwhPerDay"), -1).toDouble();
    const QVariantList halfHourlyLoad = input.value(QStringLiteral("halfHourlyLoadProfile")).toList();
    const double tilt = input.value(QStringLiteral("tilt"), 30).toDouble();
    const double azimuth = input.value(QStringLiteral("azimuth"), 0).toDouble();
    bool dodOk = false, etaOk = false;
    const double dodPct = input.value(QStringLiteral("dod"), 80).toDouble(&dodOk);
    const double eta = input.value(QStringLiteral("battEta"), 0.97).toDouble(&etaOk);
    if (!dodOk || !std::isfinite(dodPct) || dodPct < 0 || dodPct > 100
        || !etaOk || !std::isfinite(eta) || eta < 0 || eta > 1) {
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("Batterie invalide : la profondeur de décharge doit être comprise entre 0 et 100 % et le rendement entre 0 et 1.")}};
    }
    const double dod = dodPct / 100.0;
    if (input.contains(QStringLiteral("halfHourlyLoadProfile"))) {
        if (halfHourlyLoad.size() != kSlots)
            return {{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("Profil de consommation invalide : 48 demi-heures sont nécessaires.")}};
        for (const QVariant& value : halfHourlyLoad) {
            bool ok = false;
            const double load = value.toDouble(&ok);
            if (value.isNull() || !ok || !std::isfinite(load) || load < 0)
                return {{QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("Profil de consommation invalide : les énergies doivent être finies et positives ou nulles.")}};
        }
    }
    const double dayShare = std::clamp(
        input.value(QStringLiteral("dayShare"), 0.55).toDouble(), 0.2, 0.9);
    const double battCostPerKwh = input.value(QStringLiteral("battCostPerKwh"), 400).toDouble();
    const double pvCostPerKwc = input.value(QStringLiteral("pvCostPerKwc"), 1000).toDouble();
    const double coverageTarget = input.value(QStringLiteral("coverageTarget"), 95).toDouble();
    const double maxDeficitDaysPct = input.value(QStringLiteral("maxDeficitDaysPct"), 10).toDouble();
    const QString mode = input.value(QStringLiteral("mode"), QStringLiteral("autonomy")).toString();
    const double systemLosses = input.value(QStringLiteral("losses"), 14).toDouble();
    double lossF = std::clamp(1.0 - systemLosses / 100.0, 0.0, 1.0);
    if (input.contains(QStringLiteral("lossTree")))
        lossF = YearPv::effectiveLossFactor(input);

    // Charge : Enedis demi-heures > jour/nuit explicite > total journalier
    std::array<double, kHours> loadHour{};
    QString loadSource = QStringLiteral("synthetic");
    double dayKwh = 0, nightKwh = 0, dailyKwh = 0;
    const bool loadFixedProfile = halfHourlyLoad.size() >= 48;
    if (loadFixedProfile) {
        loadHour = buildLoadFromHalfHourly(halfHourlyLoad);
        loadSource = QStringLiteral("enedis_halfhourly");
        const int doyRef = SolarMath::midMonthDay(6);
        for (int h = 0; h < kHours; ++h) {
            const double v = loadHour[static_cast<size_t>(h)];
            dailyKwh += v;
            if (SolarMath::isDaylightSolar(lat, doyRef, h + 0.5))
                dayKwh += v;
            else
                nightKwh += v;
        }
    } else if (dayKwhIn >= 0 || nightKwhIn >= 0) {
        dayKwh = std::max(0.0, dayKwhIn);
        nightKwh = std::max(0.0, nightKwhIn);
        dailyKwh = dayKwh + nightKwh;
        loadHour = buildDayNightLoad(dayKwh, nightKwh, lat, 6);
        loadSource = QStringLiteral("day_night");
    } else {
        dailyKwh = dailyWhIn / 1000.0;
        loadHour = buildLoadProfile(dailyKwh, dayShare, lat, 6);
        loadSource = QStringLiteral("daily_total");
        for (int h = 0; h < kHours; ++h) {
            const double v = loadHour[static_cast<size_t>(h)];
            const int doyRef = SolarMath::midMonthDay(6);
            if (SolarMath::isDaylightSolar(lat, doyRef, h + 0.5))
                dayKwh += v;
            else
                nightKwh += v;
        }
    }
    const double dailyWh = dailyKwh * 1000.0;

    const bool hasTemporalShade = !halfHourlyKeep.isEmpty();
    const bool hasMonthlyShade = !monthlyLoss.isEmpty() || annualLossPct > 0;
    const bool shadeApplied = hasTemporalShade || hasMonthlyShade;

    const auto wx = SolarMath::weatherFromVariant(weather);

    const QString energyMode = input.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString();
    const QVariantMap hourlyWx = input.value(QStringLiteral("hourlyWeatherData")).toMap();
    if (energyMode == QLatin1String("study") && !hourlyWx.isEmpty()
        && !YearPv::hasCompleteHourlyYear(hourlyWx))
        return YearPv::incompleteHourlyYearError();
    const bool studyYield = energyMode == QLatin1String("study") && !hourlyWx.isEmpty();
    // La simulation doit couvrir la même année que la météo horaire.
    const auto daysPerMonth = studyYield
        ? monthlyDays(hourlyWx.value(QStringLiteral("year")).toInt()) : kDaysInMonth;
    if (!studyYield && !SolarMath::hasCompleteMonthlyWeather(weather))
        return SolarMath::incompleteMonthlyWeatherError();

    // PV demi-horaire @ 1 kWc : météo + orientation + ombrage.
    std::array<std::array<double, kSlots>, 12> pvUnit{};
    std::vector<double> studyPv;
    if (studyYield) {
        QVariantMap yp = input;
        yp.insert(QStringLiteral("lat"), lat);
        yp.insert(QStringLiteral("tilt"), tilt);
        yp.insert(QStringLiteral("azimuth"), azimuth);
        if (!yp.contains(QStringLiteral("lossTree")))
            yp.insert(QStringLiteral("losses"), systemLosses);
        if (hasTemporalShade)
            yp.insert(QStringLiteral("halfHourlyKeep"), halfHourlyKeep);
        const QVariantList pvSlots = YearPv::buildYearPvSlots(hourlyWx, yp);
        studyPv.reserve(static_cast<size_t>(pvSlots.size()));
        for (const QVariant& slot : pvSlots)
            studyPv.push_back(slot.toDouble());
    } else {
        const QVariantList& fastKeep = halfHourlyKeep;
        for (int m = 0; m < 12; ++m) {
            const int month = m + 1;
            double GHI = 100, DHI = 40, Tavg = 15;
            if (m < static_cast<int>(wx.size())) {
                GHI = wx[static_cast<size_t>(m)].GHI;
                DHI = wx[static_cast<size_t>(m)].DHI;
                Tavg = wx[static_cast<size_t>(m)].T_avg;
            }
            const double monthFactor = YearPv::monthlyShadeKeep(monthlyLoss, m, annualLossPct);

            for (int h = 0; h < kHours; ++h) {
                const double irr = SolarMath::hourlyIrradiance(lat, month, h, GHI, DHI, tilt, azimuth);
                const double Tcell = Tavg + 25.0 * irr / 800.0;
                const double PRtemp = 1.0 - 0.0045 * std::max(0.0, Tcell - 25.0);
                for (int half = 0; half < 2; ++half) {
                    const int slot = h * 2 + half;
                    pvUnit[static_cast<size_t>(m)][static_cast<size_t>(slot)] =
                        (irr / 1000.0) * 0.5 * lossF * std::min(1.0, PRtemp)
                        * (hasTemporalShade ? YearPv::keepAt(fastKeep, m, slot) : monthFactor);
                }
            }
        }
    }

    // Grille : listes custom (tests / extrêmes) ou balayage standard
    std::vector<double> ppeaks;
    std::vector<double> batts;
    const QVariantList ppeakIn = input.value(QStringLiteral("ppeakValues")).toList();
    const QVariantList battIn = input.value(QStringLiteral("battValues")).toList();
    if (!ppeakIn.isEmpty()) {
        for (const QVariant& v : ppeakIn)
            ppeaks.push_back(std::max(0.05, v.toDouble()));
    } else {
        const double ppeakMax = shadeApplied ? 20.0 : 15.0;
        for (int pi = 5; pi <= int(ppeakMax * 10 + 0.1); pi += 5)
            ppeaks.push_back(pi / 10.0);
    }
    if (!battIn.isEmpty()) {
        for (const QVariant& v : battIn)
            batts.push_back(std::max(0.1, v.toDouble()));
    } else if (input.value(QStringLiteral("battKwhFixed"), 0.0).toDouble() > 0.05) {
        // Batterie physique déjà choisie : on optimise uniquement le PV pour cette capacité.
        batts.push_back(input.value(QStringLiteral("battKwhFixed")).toDouble());
    } else {
        const double battCeil = std::min(100.0, std::max(50.0, std::ceil(std::max(1.0, dailyKwh) * 8)));
        // Grille fine bas de gamme puis pas de 5 — 1 kWh inclus (cas courant DIY)
        static constexpr double kFineBatts[] = {
            1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 12, 14, 16, 18, 20, 25};
        for (double b : kFineBatts) {
            if (b <= battCeil + 0.05)
                batts.push_back(b);
        }
        for (int bi = 30; bi <= int(battCeil + 0.1); bi += 5)
            batts.push_back(bi);
        if (batts.empty())
            batts.push_back(1.0);
    }

    QVariantMap best;
    QVariantMap bestEconomic;
    double bestCoverage = 0.0;
    double bestCost = 0.0;
    double bestEconomicCost = 0.0;
    double bestEconomicCoverage = 0.0;
    int bestEconomicDeficitDays = 0;
    int bestDeficitDays = 0;
    QVariantList candidates;

    for (double Ppeak : ppeaks) {
        for (double battKwh : batts) {
            const double C_usable = battKwh * dod;
            double soc = C_usable * 0.5;
            double totalConso = 0;
            double totalDeficit = 0;
            int deficitDays = 0;
            int totalDays = 0;
            QVariantList monthly;
            int startSlot = 0;

            for (int m = 0; m < 12; ++m) {
                std::array<double, kSlots> pvSlots{};
                for (int s = 0; s < kSlots; ++s)
                    pvSlots[static_cast<size_t>(s)] =
                        pvUnit[static_cast<size_t>(m)][static_cast<size_t>(s)] * Ppeak;

                const int days = daysPerMonth[static_cast<size_t>(m)];
                std::array<double, kHours> loadM = loadHour;
                if (!loadFixedProfile) {
                    if (loadSource == QLatin1String("day_night"))
                        loadM = buildDayNightLoad(dayKwh, nightKwh, lat, m + 1);
                    else
                        loadM = buildLoadProfile(dailyKwh, dayShare, lat, m + 1);
                }
                std::array<double, kSlots> loadSlots{};
                for (int s = 0; s < kSlots; ++s)
                    loadSlots[static_cast<size_t>(s)] = loadFixedProfile
                        ? halfHourlyLoad[s].toDouble() : loadM[static_cast<size_t>(s / 2)] * 0.5;
                const MonthResult sim =
                    simulateMonth(pvSlots, loadSlots, days, soc, C_usable, eta,
                                  studyPv, startSlot, Ppeak);
                startSlot += days * kSlots;
                soc = sim.soc_end;
                totalConso += sim.conso_kwh;
                totalDeficit += sim.deficit_kwh;
                deficitDays += sim.deficit_days;
                totalDays += days;

                const double covMonth = sim.conso_kwh > 0
                    ? std::max(0.0, (sim.conso_kwh - sim.deficit_kwh) / sim.conso_kwh * 100.0)
                    : 100.0;
                monthly.append(QVariantMap{
                    {QStringLiteral("month"), m + 1},
                    {QStringLiteral("name"),
                     m < static_cast<int>(wx.size()) ? wx[static_cast<size_t>(m)].name
                                                     : QString::number(m + 1)},
                    {QStringLiteral("solarDaily"),
                     std::round((sim.prod_kwh / days) * 100) / 100},
                    {QStringLiteral("consoDaily"),
                     std::round((sim.conso_kwh / days) * 100) / 100},
                    {QStringLiteral("coverageRatio"), int(std::lround(covMonth))},
                    {QStringLiteral("deficit"), std::round(sim.deficit_kwh * 10) / 10},
                    {QStringLiteral("deficitDays"), sim.deficit_days},
                });
            }

            const double coverage = totalConso > 0
                ? std::max(0.0, (totalConso - totalDeficit) / totalConso * 100.0)
                : 0.0;
            const double deficitPct =
                totalDays > 0 ? (100.0 * deficitDays / totalDays) : 0.0;
            const double cost = Ppeak * pvCostPerKwc + battKwh * battCostPerKwh;

            const bool ok = coverage >= coverageTarget && deficitPct <= maxDeficitDaysPct;
            QVariantMap c{
                {QStringLiteral("meetsTarget"), ok},
                {QStringLiteral("Ppeak"), Ppeak},
                {QStringLiteral("battKwh"), battKwh},
                {QStringLiteral("coverage"), std::round(coverage * 10) / 10},
                {QStringLiteral("deficitDaysPct"), std::round(deficitPct * 10) / 10},
                {QStringLiteral("deficitDays"), deficitDays},
                {QStringLiteral("cost"), int(std::lround(cost))},
                {QStringLiteral("monthly"), monthly},
                {QStringLiteral("shadeApplied"), shadeApplied},
                {QStringLiteral("temporalShade"), hasTemporalShade},
            };
            candidates.append(c);

            const bool bestOk = best.value(QStringLiteral("meetsTarget")).toBool();
            // Les valeurs arrondies sont destinées à l'affichage, pas au classement.
            constexpr double eps = 1e-7;
            const bool coverageTie = std::abs(coverage - bestCoverage) <= eps;
            const bool autonomyBetter = coverage > bestCoverage + eps
                || (coverageTie && (deficitDays < bestDeficitDays
                    || (deficitDays == bestDeficitDays && cost < bestCost)));
            bool better = best.isEmpty() || (ok && !bestOk);
            if (!best.isEmpty() && ok == bestOk) {
                if (ok && mode == QLatin1String("economic"))
                    better = cost < bestCost - eps
                        || (std::abs(cost - bestCost) <= eps && autonomyBetter);
                else
                    better = autonomyBetter;
            }
            if (better) {
                best = c;
                bestCoverage = coverage;
                bestDeficitDays = deficitDays;
                bestCost = cost;
            }

            const bool economicCoverageTie = std::abs(coverage - bestEconomicCoverage) <= eps;
            const bool economicAutonomyBetter = coverage > bestEconomicCoverage + eps
                || (economicCoverageTie && (deficitDays < bestEconomicDeficitDays
                    || (deficitDays == bestEconomicDeficitDays && cost < bestEconomicCost)));
            if (ok && (bestEconomic.isEmpty() || cost < bestEconomicCost - eps
                       || (std::abs(cost - bestEconomicCost) <= eps && economicAutonomyBetter))) {
                bestEconomic = c;
                bestEconomicCost = cost;
                bestEconomicCoverage = coverage;
                bestEconomicDeficitDays = deficitDays;
            }
        }
    }

    return {{QStringLiteral("best"), best},
            {QStringLiteral("bestEconomic"), bestEconomic},
            {QStringLiteral("candidates"), candidates},
            {QStringLiteral("dailyConsumptionWh"), dailyWh},
            {QStringLiteral("dayKwhPerDay"), std::round(dayKwh * 100) / 100},
            {QStringLiteral("nightKwhPerDay"), std::round(nightKwh * 100) / 100},
            {QStringLiteral("loadSource"), loadSource},
            {QStringLiteral("coverageTarget"), coverageTarget},
            {QStringLiteral("maxDeficitDaysPct"), maxDeficitDaysPct},
            {QStringLiteral("mode"), mode},
            {QStringLiteral("shadeApplied"), shadeApplied},
            {QStringLiteral("temporalShade"), hasTemporalShade},
            {QStringLiteral("tilt"), tilt},
            {QStringLiteral("azimuth"), azimuth},
            {QStringLiteral("meetsTarget"),
             best.value(QStringLiteral("meetsTarget")).toBool()}};
}

} // namespace ose
