#include "year_pv.h"

#include "constants.h"
#include "solar_math.h"

#include <QElapsedTimer>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace ose {
namespace {

constexpr int kSlotsDay = 48;

int daysInMonth(int month1to12, int year)
{
    static const int kDays[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (month1to12 < 1 || month1to12 > 12)
        return 30;
    int d = kDays[month1to12 - 1];
    if (month1to12 == 2) {
        const bool leap = (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
        if (leap)
            d = 29;
    }
    return d;
}

double gammaForTech(const QString& tech)
{
    if (tech == QLatin1String("CIS"))
        return -0.0036;
    if (tech == QLatin1String("CdTe"))
        return -0.0025;
    return -0.0045;
}

} // namespace

YearPv::YearPv(QObject* parent) : QObject(parent) {}

QVariantMap YearPv::batteryParametersError(const QVariantMap& params)
{
    const auto valid = [&params](const char* key, double fallback, double min, double max) {
        bool ok = false;
        const QVariant value = params.value(QLatin1String(key), fallback);
        const double n = value.toDouble(&ok);
        return !value.isNull() && ok && std::isfinite(n) && n >= min && n <= max;
    };
    if (!valid("battKwh", 0, 0, std::numeric_limits<double>::max())
        || !valid("dod", 80, 0, 100) || !valid("etaBatt", 0.97, 0, 1))
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("Batterie invalide : capacité positive ou nulle, profondeur de décharge de 0 à 100 % et rendement de 0 à 1 requis.")}};
    return {};
}

QVariantMap YearPv::loadParametersError(const QVariantMap& params)
{
    const QVariant raw = params.value(QStringLiteral("monthlyKwh"));
    if (params.contains(QStringLiteral("monthlyKwh"))) {
        if (raw.metaType().id() != QMetaType::QVariantList)
            return {{QStringLiteral("ok"), false}, {QStringLiteral("error"),
                     QStringLiteral("Consommation mensuelle invalide : une liste est requise.")}};
        if (const auto error = monthlyLoadError(raw.toList()); !error.isEmpty())
            return error;
    }
    for (const char* key : {"dailyKwh", "dayShare"}) {
        if (!params.contains(QLatin1String(key)))
            continue;
        const QVariant value = params.value(QLatin1String(key));
        bool ok = false;
        const double n = value.toDouble(&ok);
        if (value.isNull() || !ok || !std::isfinite(n) || n < 0 || (qstrcmp(key, "dayShare") == 0 ? n > 1 : n > std::numeric_limits<double>::max() / 366))
            return {{QStringLiteral("ok"), false}, {QStringLiteral("error"),
                     QStringLiteral("Consommation invalide : vérifiez la quantité journalière et la part de jour (0 à 1).")}};
    }
    return {};
}

QVariantMap YearPv::monthlyLoadError(const QVariantList& monthly)
{
    if (monthly.size() > 12)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"),
                 QStringLiteral("Consommation mensuelle invalide : au plus 12 mois sont autorisés.")}};
    double total = 0;
    for (const QVariant& value : monthly) {
        bool ok = false;
        const double n = value.toDouble(&ok);
        total += n;
        if (value.isNull() || !ok || !std::isfinite(total) || n < 0)
            return {{QStringLiteral("ok"), false}, {QStringLiteral("error"),
                     QStringLiteral("Consommation mensuelle invalide : les valeurs doivent être finies et positives ou nulles.")}};
    }
    return {};
}

bool YearPv::hasCompleteHourlyYear(const QVariantMap& hourly)
{
    bool yearOk = false;
    const int year = hourly.value(QStringLiteral("year")).toInt(&yearOk);
    if (!yearOk || year < 1 || year > 9999)
        return false;
    const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    const int expected = (leap ? 366 : 365) * 24;
    for (const char* key : {"ghi", "dhi", "temp"}) {
        const QVariantList values = hourly.value(QString::fromLatin1(key)).toList();
        if (values.size() != expected)
            return false;
        for (const QVariant& value : values) {
            bool ok = false;
            const double n = value.toDouble(&ok);
            if (value.isNull() || !ok || !std::isfinite(n))
                return false;
        }
    }
    return true;
}

QVariantMap YearPv::incompleteHourlyYearError()
{
    return {{QStringLiteral("ok"), false},
            {QStringLiteral("error"), QStringLiteral("Météo horaire incomplète ou invalide : une année civile entière est nécessaire. Rechargez la météo ou choisissez le mode rapide.")}};
}

QVariantMap YearPv::defaultLossTree(double totalLossPct)
{
    // Conserver les proportions types et résoudre leur produit multiplicatif,
    // plutôt que d'arrondir chaque poste puis supposer que leurs sommes s'ajoutent.
    totalLossPct = std::clamp(totalLossPct, 0.0, 100.0);
    const double target = 1.0 - totalLossPct / 100.0;
    const auto factor = [](double scale) {
        double f = 1.0;
        for (double base : {2.0, 1.5, 2.0, 2.0, 1.5, 1.0, 2.0, 2.5})
            f *= 1.0 - base * scale / 100.0;
        return f;
    };
    double lo = 0.0, hi = 40.0; // le poste « autre » atteint 100 % à 40
    for (int i = 0; i < 64; ++i) {
        const double mid = (lo + hi) / 2.0;
        if (factor(mid) > target)
            lo = mid;
        else
            hi = mid;
    }
    const double scale = (lo + hi) / 2.0;
    return {{QStringLiteral("soiling"), 2.0 * scale},
            {QStringLiteral("lid"), 1.5 * scale},
            {QStringLiteral("mismatch"), 2.0 * scale},
            {QStringLiteral("iam"), 2.0 * scale},
            {QStringLiteral("ohmicDc"), 1.5 * scale},
            {QStringLiteral("ohmicAc"), 1.0 * scale},
            {QStringLiteral("availability"), 2.0 * scale},
            {QStringLiteral("other"), 2.5 * scale}};
}

static bool lossTreeHasValues(const QVariantMap& t)
{
    static const char* keys[] = {"soiling", "lid", "mismatch", "iam",
                                 "ohmicDc", "ohmicAc", "availability", "other"};
    for (const char* k : keys) {
        if (t.value(QString::fromLatin1(k)).toDouble() > 1e-9)
            return true;
    }
    return false;
}

double YearPv::effectiveLossFactor(const QVariantMap& params)
{
    if (params.contains(QStringLiteral("lossTree"))) {
        const QVariantMap t = params.value(QStringLiteral("lossTree")).toMap();
        // {} vide ou tout à 0 → ignorer (sinon pertes techniques = 0 % et PR ~ 1)
        if (lossTreeHasValues(t)) {
            const double soiling = t.value(QStringLiteral("soiling"), 0).toDouble();
            const double lid = t.value(QStringLiteral("lid"), 0).toDouble();
            const double mismatch = t.value(QStringLiteral("mismatch"), 0).toDouble();
            const double iam = t.value(QStringLiteral("iam"), 0).toDouble();
            const double ohmDc = t.value(QStringLiteral("ohmicDc"), 0).toDouble();
            const double ohmAc = t.value(QStringLiteral("ohmicAc"), 0).toDouble();
            const double avail = t.value(QStringLiteral("availability"), 0).toDouble();
            const double other = t.value(QStringLiteral("other"), 0).toDouble();
            double f = 1.0;
            for (double p : {soiling, lid, mismatch, iam, ohmDc, ohmAc, avail, other})
                f *= 1.0 - std::clamp(p, 0.0, 100.0) / 100.0;
            return std::clamp(f, 0.0, 1.0);
        }
    }
    const double losses = params.value(QStringLiteral("losses"), 14).toDouble();
    return std::clamp(1.0 - losses / 100.0, 0.0, 1.0);
}

/** Profil charge 48 × 30 min via lever/coucher (délègue à SolarMath). */
static void fillLoadSlots30min(std::array<double, 48>& loadSlot, double dailyKwh, double dayShare,
                               double lat, int dayOfYear, double lonCorr = 0)
{
    SolarMath::fillDayNightLoadSlots48(loadSlot.data(), dailyKwh, dayShare, lat, dayOfYear, lonCorr);
}

QVariantList YearPv::monthlyYieldPerKwc(const QVariantMap& hourly, const QVariantMap& params)
{
    QVariantList out;
    for (const StudyMonth& month : monthlyStudy(hourly, params))
        out.append(month.acYield);
    return out;
}

double YearPv::monthlyShadeKeep(const QVariantList& monthlyLoss, int month0, double annualLossPct)
{
    double loss = annualLossPct / 100.0;
    if (month0 >= 0 && month0 < monthlyLoss.size()) {
        loss = monthlyLoss[month0].toDouble();
        if (loss > 1.0)
            loss /= 100.0;
    }
    return 1.0 - std::clamp(loss, 0.0, 0.95);
}

double YearPv::keepAt(const QVariantList& halfHourlyKeep, int month0, int slot)
{
    if (month0 < 0 || month0 >= halfHourlyKeep.size() || slot < 0 || slot >= kSlotsDay)
        return 1.0;
    const QVariantList row = halfHourlyKeep[month0].toList();
    if (slot >= row.size())
        return 1.0;
    return std::clamp(row[slot].toDouble(), 0.0, 1.0);
}

double YearPv::cellTemperature(double tAir, double poaWm2, const QVariantMap& thermal)
{
    if (thermal.value(QStringLiteral("model")).toString() == QLatin1String("uValue")) {
        // Tcell ≈ Ta + G / U ; U typique 20–29 W/m²K selon montage
        const double U = std::max(5.0, thermal.value(QStringLiteral("U"), 29).toDouble());
        const double wind = thermal.value(QStringLiteral("wind"), 1).toDouble();
        const double Ueff = U + 1.5 * wind;
        return tAir + poaWm2 / Ueff;
    }
    // NOCT classique (équivalent G/800 * 25)
    const double noct = thermal.value(QStringLiteral("noct"), 45).toDouble();
    return tAir + (noct - 20.0) / 800.0 * poaWm2;
}

double YearPv::inverterNominal(const QVariantMap& params, double peak)
{
    const double nominal = params.value(QStringLiteral("pacNom")).toDouble();
    return std::isfinite(nominal) && nominal > 0 ? nominal : peak * 0.9;
}

QVariantMap YearPv::acFromDc(double dcKw, double pacNomKw, double etaEuro)
{
    etaEuro = std::clamp(etaEuro, 0.5, 1.0);
    pacNomKw = std::isfinite(pacNomKw) && pacNomKw > 0 ? pacNomKw : 0.1;
    if (dcKw <= 0)
        return {{QStringLiteral("acKw"), 0.0},
                {QStringLiteral("clippedKw"), 0.0},
                {QStringLiteral("eta"), etaEuro}};

    // Courbe η simplifiée : bas régime un peu moins bon
    const double load = std::clamp(dcKw / pacNomKw, 0.0, 1.5);
    double eta = etaEuro;
    if (load < 0.1)
        eta = etaEuro * (0.7 + 1.5 * load);
    else if (load < 0.2)
        eta = etaEuro * (0.85 + 1.5 * (load - 0.1));

    double ac = dcKw * eta;
    double clipped = 0;
    if (ac > pacNomKw) {
        clipped = ac - pacNomKw;
        ac = pacNomKw;
    }
    return {{QStringLiteral("acKw"), ac},
            {QStringLiteral("clippedKw"), clipped},
            {QStringLiteral("eta"), eta}};
}

QVariantList YearPv::buildYearPvSlots(const QVariantMap& hourly, const QVariantMap& params)
{
    QVariantList pvSlots;
    simulateHourly(hourly, params, &pvSlots, nullptr);
    return pvSlots;
}

QVariantList YearPv::studySlotsAndMonths(const QVariantMap& hourly, const QVariantMap& params,
                                        QVector<StudyMonth>& months)
{
    QVariantList slotsOut;
    simulateHourly(hourly, params, &slotsOut, &months);
    return slotsOut;
}

QVector<YearPv::StudyMonth> YearPv::monthlyStudy(const QVariantMap& hourly, const QVariantMap& params)
{
    QVector<StudyMonth> months;
    simulateHourly(hourly, params, nullptr, &months);
    return months;
}

void YearPv::simulateHourly(const QVariantMap& hourly, const QVariantMap& params,
                            QVariantList* pvSlots, QVector<StudyMonth>* months)
{
    const QVariantList ghiL = hourly.value(QStringLiteral("ghi")).toList();
    const QVariantList dhiL = hourly.value(QStringLiteral("dhi")).toList();
    const QVariantList tempL = hourly.value(QStringLiteral("temp")).toList();
    const int nHours = ghiL.size();
    if (nHours < 24)
        return;

    const double lat = params.value(QStringLiteral("lat"), hourly.value(QStringLiteral("lat"), 43.6)).toDouble();
    const double lon = params.value(QStringLiteral("lon"),
                                    hourly.value(QStringLiteral("lon"), 0).toDouble())
                           .toDouble();
    const double tilt = params.value(QStringLiteral("tilt"), 30).toDouble();
    const double azimuth = params.value(QStringLiteral("azimuth"), 0).toDouble();
    const QString tech = params.value(QStringLiteral("tech"), QStringLiteral("crystSi")).toString();
    const double gamma = gammaForTech(tech);
    const double lossF = effectiveLossFactor(params);
    const double lonCorr = lon / 15.0;
    const int year = hourly.value(QStringLiteral("year"), 2020).toInt();

    // Le keep est déjà un ratio d'irradiation du champ, pas une fraction de
    // sous-chaîne ombragée. Un calcul bypass exige la topologie électrique.
    const QVariantList keep = params.value(QStringLiteral("halfHourlyKeep")).toList();
    const bool radiationEndsAtTimestamp = hourly.value(QStringLiteral("source")).toString()
                                          == QLatin1String("open-meteo-hourly");

    const QVariantMap thermal = params.value(QStringLiteral("thermal")).toMap();
    const QVariantList monthlyLoss = params.value(QStringLiteral("monthlyLoss")).toList();
    const double annualLossPct = params.value(QStringLiteral("annualLossPct"), 0).toDouble();

    if (pvSlots)
        pvSlots->reserve(nHours * 2);
    if (months)
        months->resize(12);
    const double peak = params.value(QStringLiteral("Ppeak"), 1.0).toDouble();
    const bool useInv = months && params.value(QStringLiteral("useInverterModel"), false).toBool() && peak > 0;
    const double pacNom = inverterNominal(params, peak);
    const double eta = params.value(QStringLiteral("etaEuro"), 0.97).toDouble();

    int h = 0;
    int doy = 1;
    for (int m = 0; m < 12 && h < nHours; ++m) {
        StudyMonth* stats = months ? &(*months)[m] : nullptr;
        const int firstHour = h;
        const int nDays = daysInMonth(m + 1, year);
        const double monthlyKeep = monthlyShadeKeep(monthlyLoss, m, annualLossPct);
        for (int d = 0; d < nDays && h < nHours; ++d, ++doy) {
            for (int hh = 0; hh < 24 && h < nHours; ++hh, ++h) {
                // Open-Meteo date la moyenne à la fin de l'intervalle. La
                // dernière heure de l'année n'est pas fournie par l'archive.
                const int radiationHour = h + (radiationEndsAtTimestamp ? 1 : 0);
                const double ghiVal = std::max(0.0, ghiL.value(radiationHour, 0).toDouble());
                const double dhiVal = std::clamp(dhiL.value(radiationHour, 0).toDouble(), 0.0, ghiVal);
                const double tempVal = tempL.value(h, 15).toDouble();
                if (stats) {
                    stats->horizontal += ghiVal / 1000.0;
                    stats->diffuse += dhiVal / 1000.0;
                    stats->temperature += tempVal;
                }

                for (int half = 0; half < 2; ++half) {
                    const double solarHour = hh + (half == 0 ? 0.25 : 0.75) + lonCorr;
                    const double Htilt = SolarMath::transposeHourlyReal(
                        ghiVal, dhiVal, lat, tilt, azimuth, doy, solarHour);
                    const double Tcell = cellTemperature(tempVal, Htilt, thermal);
                    const double PRtemp = 1.0 + gamma * std::max(0.0, Tcell - 25.0);
                    const double PR = std::max(0.0, lossF * std::min(1.0, PRtemp));
                    // Les masques 3D/horizon sont indexés en heure solaire, pas UTC.
                    const int shadeSlot = (static_cast<int>(std::floor(solarHour * 2)) + kSlotsDay) % kSlotsDay;
                    const double k = keep.isEmpty() ? monthlyKeep : keepAt(keep, m, shadeSlot);
                    const double incident = Htilt / 1000.0 * 0.5;
                    const double dcYield = incident * PR * k;
                    if (pvSlots)
                        pvSlots->append(dcYield);
                    if (stats) {
                        stats->incident += incident;
                        stats->shaded += incident * k;
                        stats->dcYield += dcYield;
                        const double dcEnergy = dcYield * std::max(0.0, peak);
                        stats->acEnergy += useInv ? acFromDc(dcEnergy / 0.5, pacNom, eta)
                                                       .value(QStringLiteral("acKw")).toDouble() * 0.5
                                                 : dcEnergy;
                    }
                }
            }
        }
        if (stats) {
            stats->temperature /= h - firstHour;
            stats->acYield = useInv ? stats->acEnergy / peak : stats->dcYield;
        }
    }
}

QVariantMap YearPv::analyzeStudyYear(const QVariantMap& params)
{
    if (const QVariantMap error = batteryParametersError(params); !error.isEmpty())
        return error;
    QElapsedTimer timer;
    timer.start();

    const QVariantList monthlyLoad = params.value(QStringLiteral("monthlyKwh")).toList();
    if (const QVariantMap error = loadParametersError(params); !error.isEmpty())
        return error;
    const QVariantMap hourly = params.value(QStringLiteral("hourlyWeatherData")).toMap();
    QVariantList pvSlots = params.value(QStringLiteral("pvSlots")).toList();
    if (pvSlots.isEmpty()) {
        if (!hasCompleteHourlyYear(hourly))
            return incompleteHourlyYearError();
        pvSlots = buildYearPvSlots(hourly, params);
    } else {
        bool yearOk = false;
        const int year = hourly.value(QStringLiteral("year"), 2020).toInt(&yearOk);
        if (!yearOk || year < 1 || year > 9999)
            return incompleteHourlyYearError();
        const bool leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
        if (pvSlots.size() != (leap ? 366 : 365) * kSlotsDay)
            return incompleteHourlyYearError();
        for (const QVariant& slot : pvSlots) {
            bool ok = false;
            const double value = slot.toDouble(&ok);
            if (slot.isNull() || !ok || !std::isfinite(value) || value < 0)
                return incompleteHourlyYearError();
        }
    }

    const double Ppeak = std::max(0.0, params.value(QStringLiteral("Ppeak"), 3).toDouble());
    const double dailyKwh = params.value(QStringLiteral("dailyKwh"), 12).toDouble();
    const double dayShare = params.value(QStringLiteral("dayShare"), 0.55).toDouble();
    const double battKwh = params.value(QStringLiteral("battKwh"), 0).toDouble();
    const double dod = params.value(QStringLiteral("dod"), 80).toDouble();
    const double etaBatt = params.value(QStringLiteral("etaBatt"), 0.97).toDouble();
    const double usable = battKwh * (dod / 100.0);
    const bool useInv = params.value(QStringLiteral("useInverterModel"), false).toBool();
    const double pacNom = inverterNominal(params, Ppeak);
    const double etaEuro = params.value(QStringLiteral("etaEuro"), 0.97).toDouble();
    const double lat = params.value(QStringLiteral("lat"),
                                    hourly.value(QStringLiteral("lat"), 43.6)).toDouble();
    const double lon = params.value(QStringLiteral("lon"),
                                    hourly.value(QStringLiteral("lon"), 0)).toDouble();
    const double lonCorr = lon / 15.0;

    double soc = 0; // Seule l’énergie photovoltaïque chargée peut être autoconsommée.
    double pvTot = 0, loadTot = 0, acTot = 0, surplusTot = 0, gridTot = 0, clippedTot = 0, batteryLoss = 0;
    QVariantList months;
    const int nSlots = pvSlots.size();
    const int year = hourly.value(QStringLiteral("year"), 2020).toInt();

    int idx = 0;
    int doy = 1;
    for (int m = 0; m < 12; ++m) {
        const int nDays = daysInMonth(m + 1, year);
        double mPv = 0, mLoad = 0, mAc = 0, mGrid = 0;
        for (int d = 0; d < nDays; ++d, ++doy) {
            std::array<double, kSlotsDay> loadSlot{};
            const double dayLoad = monthlyLoad.isEmpty() ? dailyKwh
                : (m < monthlyLoad.size() ? monthlyLoad[m].toDouble() / nDays : 0.0);
            fillLoadSlots30min(loadSlot, dayLoad, dayShare, lat, doy, lonCorr);
            for (int s = 0; s < kSlotsDay; ++s) {
                if (idx >= nSlots)
                    break;
                double pv = pvSlots[idx].toDouble() * Ppeak;
                ++idx;
                if (useInv) {
                    const auto acMap = acFromDc(pv / 0.5, pacNom, etaEuro);
                    clippedTot += acMap.value(QStringLiteral("clippedKw")).toDouble() * 0.5; // kWh
                    pv = acMap.value(QStringLiteral("acKw")).toDouble() * 0.5;
                }
                const double load = loadSlot[static_cast<size_t>(s)];
                mPv += pv;
                mLoad += load;

                if (usable <= 1e-9) {
                    const double ac = std::min(pv, load);
                    mAc += ac;
                    mGrid += std::max(0.0, load - pv);
                    surplusTot += std::max(0.0, pv - load);
                } else {
                    const double balance = pv - load;
                    if (balance >= 0) {
                        mAc += load;
                        const double charge = std::min(balance * etaBatt, usable - soc);
                        soc += charge;
                        const double inputEnergy = etaBatt > 0 ? charge / etaBatt : 0;
                        surplusTot += balance - inputEnergy;
                        batteryLoss += inputEnergy - charge;
                    } else {
                        mAc += pv;
                        const double needed = -balance;
                        const double fromBatt = std::min(needed, soc);
                        soc -= fromBatt;
                        mAc += fromBatt;
                        mGrid += needed - fromBatt;
                    }
                }
            }
        }
        pvTot += mPv;
        loadTot += mLoad;
        acTot += mAc;
        gridTot += mGrid;
        months.append(QVariantMap{
            {QStringLiteral("month"), m + 1},
            {QStringLiteral("pv"), std::round(mPv)},
            {QStringLiteral("load"), std::round(mLoad)},
            {QStringLiteral("autoconso"), std::round(mAc)},
            {QStringLiteral("grid"), std::round(mGrid)},
        });
    }

    const double coverage = loadTot > 0 ? (1.0 - gridTot / loadTot) * 100.0 : 100.0;
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("mode"), QStringLiteral("study")},
            {QStringLiteral("pvYear"), std::round(pvTot)},
            {QStringLiteral("E_annual"), std::round(pvTot)},
            {QStringLiteral("loadYear"), std::round(loadTot)},
            {QStringLiteral("autoconso"), std::round(acTot)},
            {QStringLiteral("autoconsoRate"),
             pvTot > 0 ? std::round(acTot / pvTot * 1000) / 10 : 0},
            {QStringLiteral("coverage"), std::round(coverage * 10) / 10},
            {QStringLiteral("gridYear"), std::round(gridTot)},
            {QStringLiteral("surplusYear"), std::round(surplusTot)},
            {QStringLiteral("clippedKwh"), std::round(clippedTot)},
            {QStringLiteral("energy"), QVariantMap{{QStringLiteral("pv"), pvTot},
                {QStringLiteral("load"), loadTot}, {QStringLiteral("autoconso"), acTot},
                {QStringLiteral("grid"), gridTot}, {QStringLiteral("surplus"), surplusTot},
                {QStringLiteral("finalSoc"), soc}, {QStringLiteral("batteryLoss"), batteryLoss}}},
            {QStringLiteral("months"), months},
            {QStringLiteral("slots"), nSlots},
            {QStringLiteral("elapsedMs"), QVariant::fromValue(timer.elapsed())},
            {QStringLiteral("lossFactor"), effectiveLossFactor(params)}};
}

QVariantMap YearPv::simulateHorizonStudy(const QVariantMap& params)
{
    if (const QVariantMap error = batteryParametersError(params); !error.isEmpty())
        return error;
    if (const QVariantMap error = loadParametersError(params); !error.isEmpty())
        return error;
    const QVariantList monthlyLoad = params.value(QStringLiteral("monthlyKwh")).toList();
    QElapsedTimer timer;
    timer.start();

    const QVariantMap hourly = params.value(QStringLiteral("hourlyWeatherData")).toMap();
    if (!hasCompleteHourlyYear(hourly))
        return incompleteHourlyYearError();
    QVariantList pvSlots = buildYearPvSlots(hourly, params);

    const double Ppeak0 = params.value(QStringLiteral("Ppeak"), 3).toDouble();
    const int years = std::max(1, params.value(QStringLiteral("years"), 30).toInt());
    const double degr = params.value(QStringLiteral("panelDegradation"), kPanelDegradation).toDouble();
    const double dailyKwh = params.value(QStringLiteral("dailyKwh"), 12).toDouble();
    const double dayShare = params.value(QStringLiteral("dayShare"), 0.55).toDouble();
    const double battKwh = params.value(QStringLiteral("battKwh"), 0).toDouble();
    const double dod = params.value(QStringLiteral("dod"), 80).toDouble();
    const double etaBatt = params.value(QStringLiteral("etaBatt"), 0.97).toDouble();
    const double usable0 = battKwh * (dod / 100.0);
    const bool useInv = params.value(QStringLiteral("useInverterModel"), false).toBool();
    const double pacNom = inverterNominal(params, Ppeak0);
    const double etaEuro = params.value(QStringLiteral("etaEuro"), 0.97).toDouble();
    const double lat = params.value(QStringLiteral("lat"),
                                    hourly.value(QStringLiteral("lat"), 43.6)).toDouble();
    const double lon = params.value(QStringLiteral("lon"),
                                    hourly.value(QStringLiteral("lon"), 0)).toDouble();
    const double lonCorr = lon / 15.0;
    const int calYear = hourly.value(QStringLiteral("year"), 2020).toInt();

    double soc = 0;
    double pvTot = 0, loadTot = 0, acTot = 0, surplusTot = 0, gridTot = 0;
    double deficitDays = 0;
    qint64 steps = 0;
    QVariantList yearRows;
    const int nSlots = pvSlots.size();
    const int slotsPerDay = kSlotsDay;

    for (int y = 0; y < years; ++y) {
        const double pScale = Ppeak0 * std::pow(1.0 - degr, y);
        double yPv = 0, yLoad = 0, yAc = 0, ySurplus = 0, yGrid = 0;
        int yDefDays = 0;
        int idx = 0;
        int doy = 1;
        for (int m = 0; m < 12 && idx + slotsPerDay <= nSlots; ++m) {
            const int nDays = daysInMonth(m + 1, calYear);
            for (int d = 0; d < nDays && idx + slotsPerDay <= nSlots; ++d, ++doy) {
                std::array<double, kSlotsDay> loadSlot{};
                const double dayLoad = monthlyLoad.isEmpty() ? dailyKwh
                    : (m < monthlyLoad.size() ? monthlyLoad[m].toDouble() / nDays : 0.0);
                fillLoadSlots30min(loadSlot, dayLoad, dayShare, lat, doy, lonCorr);
                double dayGrid = 0;
                for (int s = 0; s < slotsPerDay; ++s) {
                    double pv = pvSlots[idx + s].toDouble() * pScale;
                    if (useInv) {
                        const auto acMap = acFromDc(pv / 0.5, pacNom, etaEuro);
                        pv = acMap.value(QStringLiteral("acKw")).toDouble() * 0.5;
                    }
                    const double load = loadSlot[static_cast<size_t>(s)];
                    ++steps;
                    yPv += pv;
                    yLoad += load;
                    if (usable0 <= 1e-9) {
                        yAc += std::min(pv, load);
                        ySurplus += std::max(0.0, pv - load);
                        const double g = std::max(0.0, load - pv);
                        yGrid += g;
                        dayGrid += g;
                    } else {
                        const double balance = pv - load;
                        if (balance >= 0) {
                            yAc += load;
                            const double charge = std::min(balance * etaBatt, usable0 - soc);
                            soc += charge;
                            ySurplus += balance - (etaBatt > 0 ? charge / etaBatt : 0);
                        } else {
                            yAc += pv;
                            const double needed = -balance;
                            const double fromBatt = std::min(needed, soc);
                            soc -= fromBatt;
                            yAc += fromBatt;
                            const double g = needed - fromBatt;
                            yGrid += g;
                            dayGrid += g;
                        }
                    }
                }
                idx += slotsPerDay;
                if (dayGrid > 0.05)
                    ++yDefDays;
            }
        }
        pvTot += yPv;
        loadTot += yLoad;
        acTot += yAc;
        surplusTot += ySurplus;
        gridTot += yGrid;
        deficitDays += yDefDays;
        yearRows.append(QVariantMap{
            {QStringLiteral("year"), y + 1},
            {QStringLiteral("pv"), std::round(yPv)},
            {QStringLiteral("load"), std::round(yLoad)},
            {QStringLiteral("autoconso"), std::round(yAc)},
            {QStringLiteral("surplus"), std::round(ySurplus)},
            {QStringLiteral("grid"), std::round(yGrid)},
            {QStringLiteral("deficitDays"), yDefDays},
            {QStringLiteral("coverage"),
             yLoad > 0 ? std::round((1.0 - yGrid / yLoad) * 1000) / 10 : 100.0},
            {QStringLiteral("Ppeak"), std::round(pScale * 100) / 100},
        });
    }

    const double coverage = loadTot > 0 ? (1.0 - gridTot / loadTot) * 100.0 : 100.0;
    return {{QStringLiteral("ok"), true},
            {QStringLiteral("mode"), QStringLiteral("study")},
            {QStringLiteral("years"), years},
            {QStringLiteral("stepMin"), 30},
            {QStringLiteral("steps"), QVariant::fromValue(steps)},
            {QStringLiteral("elapsedMs"), QVariant::fromValue(timer.elapsed())},
            {QStringLiteral("pvTotal"), std::round(pvTot)},
            {QStringLiteral("loadTotal"), std::round(loadTot)},
            {QStringLiteral("autoconsoTotal"), std::round(acTot)},
            {QStringLiteral("surplusTotal"), std::round(surplusTot)},
            {QStringLiteral("gridTotal"), std::round(gridTot)},
            {QStringLiteral("coveragePct"), std::round(coverage * 10) / 10},
            {QStringLiteral("avgDeficitDaysPerYear"),
             std::round((deficitDays / years) * 10) / 10},
            {QStringLiteral("shadeApplied"),
             !params.value(QStringLiteral("halfHourlyKeep")).toList().isEmpty()
                 || !params.value(QStringLiteral("monthlyLoss")).toList().isEmpty()
                 || params.value(QStringLiteral("annualLossPct"), 0).toDouble() > 0},
            {QStringLiteral("yearSeries"), yearRows}};
}

static QVariantMap fastLossTree(const QVariantMap& params)
{
    const QVariantMap tree = params.value(QStringLiteral("lossTree")).toMap();
    return lossTreeHasValues(tree) ? tree : YearPv::defaultLossTree(
        params.value(QStringLiteral("losses"), 14).toDouble());
}

QVector<YearPv::FastMonth> YearPv::monthlyFast(const QVariantList& weatherData, const QVariantMap& params)
{
    const double lat = params.value(QStringLiteral("lat"), 43.6).toDouble();
    const double tilt = params.value(QStringLiteral("tilt"), 30).toDouble();
    const double azimuth = params.value(QStringLiteral("azimuth"), 0).toDouble();
    const QString tech = params.value(QStringLiteral("tech"), QStringLiteral("crystSi")).toString();
    const double gamma = gammaForTech(tech);
    const QVariantMap thermal = params.value(QStringLiteral("thermal")).toMap();
    const QVariantMap tree = fastLossTree(params);
    const auto keep = [&tree](const char* key) {
        return 1.0 - std::clamp(tree.value(QLatin1String(key), 0).toDouble(), 0.0, 100.0) / 100.0;
    };
    const auto weather = SolarMath::weatherFromVariant(weatherData);
    QVector<FastMonth> months;
    months.reserve(weather.size());
    for (int i = 0; i < int(weather.size()) && i < 12; ++i) {
        const auto& w = weather[i];
        FastMonth m;
        m.horizontal = w.GHI;
        m.diffuse = w.DHI;
        m.temperature = w.T_avg;
        m.incident = SolarMath::tiltedIrradiation(w.GHI, w.DHI, lat, tilt, azimuth, i + 1);
        m.shadeKeep = SolarMath::fastShadeFactor(params, i, lat, w.GHI, w.DHI, tilt, azimuth);
        m.shaded = m.incident * m.shadeKeep;
        m.soiled = m.shaded * keep("soiling");
        m.effective = m.soiled * keep("iam");
        // Calcul thermique avant ombrage, cohérent avec le moteur journalier.
        const double sunHours = std::max(3.0, SolarMath::daylightHours(lat, i + 1));
        const double poa = m.incident * 1000.0 / (daysInMonth(i + 1, 2021) * sunHours);
        const double tc = cellTemperature(w.T_avg, poa, thermal);
        const double tempFactor = std::clamp(1.0 + gamma * std::max(0.0, tc - 25.0), 0.0, 1.0);
        m.afterTemperature = m.effective * tempFactor;
        m.afterLid = m.afterTemperature * keep("lid");
        m.afterMismatch = m.afterLid * keep("mismatch");
        m.afterDcWiring = m.afterMismatch * keep("ohmicDc");
        m.dcYield = m.afterDcWiring * keep("other");
        // Pas de puissance instantanée à partir d'une somme mensuelle : ni
        // écrêtage ni courbe d'onduleur, seules les pertes configurées s'appliquent.
        m.afterAcWiring = m.dcYield * keep("ohmicAc");
        m.acYield = m.afterAcWiring * keep("availability");
        months.append(m);
    }
    return months;
}

QVariantMap YearPv::buildBalancesReport(const QVariantMap& params)
{
    const QVariantMap hourlyWx = params.value(QStringLiteral("hourlyWeatherData")).toMap();
    const QString mode = params.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString();
    const bool useStudy = mode == QLatin1String("study") && !hourlyWx.isEmpty();
    if (useStudy && !hasCompleteHourlyYear(hourlyWx))
        return incompleteHourlyYearError();

    const double Ppeak = std::max(0.0, params.value(QStringLiteral("Ppeak"), 3).toDouble());
    const QVariantList weather = params.value(QStringLiteral("weatherData")).toList();
    if (!useStudy && !SolarMath::hasCompleteMonthlyWeather(weather))
        return SolarMath::incompleteMonthlyWeatherError();

    const QVariantMap tree = fastLossTree(params);
    const auto fast = useStudy ? QVector<FastMonth>{} : monthlyFast(weather, params);
    double sumGlobHor = 0, sumDiffHor = 0, sumGlobInc = 0, sumGlobShaded = 0, sumGlobEff = 0;
    double sumSoiled = 0, sumAfterTemp = 0, sumAfterLid = 0, sumAfterMis = 0;
    double sumAfterOhmDc = 0, sumEArrMpp = 0, sumAfterOhmAc = 0;
    double sumAfterInv = 0, sumEGrid = 0, sumTAmb = 0;
    int nMonths = 0;

    QVariantList months;
    QVariantMap studyParams = params;
    studyParams.insert(QStringLiteral("Ppeak"), Ppeak);
    const auto study = useStudy ? monthlyStudy(hourlyWx, studyParams) : QVector<StudyMonth>{};
    const bool studyBalances = useStudy;
    static const char* monthNames[] = {"Jan", "Fév", "Mar", "Avr", "Mai", "Jun",
                                       "Jul", "Aoû", "Sep", "Oct", "Nov", "Déc"};

    for (int m = 0; m < 12; ++m) {
        if (studyBalances) {
            // EArray est une énergie effective, déjà nette des pertes forfaitaires.
            const StudyMonth& s = study[m];
            const double ac = s.acEnergy;
            const double dc = s.dcYield * Ppeak;
            const double pr = Ppeak > 0 && s.incident > 0 ? s.acYield / s.incident : 0;
            const double keep = s.incident > 0 ? s.shaded / s.incident : 1;
            auto tenth = [](double x) { return std::round(x * 10) / 10; };
            months.append(QVariantMap{
                {QStringLiteral("month"), m + 1},
                {QStringLiteral("name"), QString::fromUtf8(monthNames[m])},
                {QStringLiteral("GlobHor"), tenth(s.horizontal)},
                {QStringLiteral("DiffHor"), tenth(s.diffuse)},
                {QStringLiteral("T_Amb"), tenth(s.temperature)},
                {QStringLiteral("GlobInc"), tenth(s.incident)},
                {QStringLiteral("GlobEff"), tenth(s.shaded)},
                {QStringLiteral("EArray"), tenth(dc)},
                {QStringLiteral("E_Grid"), tenth(ac)},
                {QStringLiteral("PR"), std::round(pr * 1000) / 1000},
                {QStringLiteral("shadeKeep"), std::round(keep * 1000) / 1000},
            });
            sumGlobHor += s.horizontal;
            sumDiffHor += s.diffuse;
            sumGlobInc += s.incident;
            sumGlobEff += s.shaded;
            sumEArrMpp += dc;
            sumAfterInv += ac;
            sumEGrid += ac;
            sumTAmb += s.temperature;
            ++nMonths;
            continue;
        }
        const FastMonth& f = fast[m];
        const double GHI = f.horizontal;
        const double DHI = f.diffuse;
        const double Tavg = f.temperature;
        const QString name = weather[m].toMap().value(QStringLiteral("name"),
            QString::fromUtf8(monthNames[m])).toString();
        const double GlobInc = f.incident;
        const double GlobEff = f.effective;
        const double shadeK = f.shadeKeep;
        const double EArrMPP = f.dcYield * Ppeak;
        const double E_Grid = f.acYield * Ppeak;
        const double PR = Ppeak > 0 && GlobInc > 0 ? f.acYield / GlobInc : 0;

        months.append(QVariantMap{
            {QStringLiteral("month"), m + 1},
            {QStringLiteral("name"), name},
            {QStringLiteral("GlobHor"), std::round(GHI * 10) / 10},
            {QStringLiteral("DiffHor"), std::round(DHI * 10) / 10},
            {QStringLiteral("T_Amb"), std::round(Tavg * 10) / 10},
            {QStringLiteral("GlobInc"), std::round(GlobInc * 10) / 10},
            {QStringLiteral("GlobEff"), std::round(GlobEff * 10) / 10},
            {QStringLiteral("EArray"), std::round(EArrMPP * 10) / 10},
            {QStringLiteral("E_Grid"), std::round(E_Grid * 10) / 10},
            {QStringLiteral("PR"), std::round(PR * 1000) / 1000},
            {QStringLiteral("shadeKeep"), std::round(shadeK * 1000) / 1000},
        });

        sumGlobHor += GHI;
        sumDiffHor += DHI;
        sumGlobInc += GlobInc;
        sumGlobShaded += f.shaded;
        sumSoiled += f.soiled;
        sumGlobEff += f.effective;
        sumAfterTemp += f.afterTemperature * Ppeak;
        sumAfterLid += f.afterLid * Ppeak;
        sumAfterMis += f.afterMismatch * Ppeak;
        sumAfterOhmDc += f.afterDcWiring * Ppeak;
        sumEArrMpp += EArrMPP;
        sumAfterOhmAc += f.afterAcWiring * Ppeak;
        sumEGrid += E_Grid;
        sumTAmb += Tavg;
        ++nMonths;
    }

    auto relPct = [](double prev, double next) -> double {
        if (std::abs(prev) < 1e-9)
            return 0;
        return std::round((next / prev - 1.0) * 1000) / 10;
    };

    QVariantList diagram;
    auto pushNode = [&](const QString& id, const QString& label, double energy, const QString& unit,
                        double deltaPct, bool isLoss) {
        diagram.append(QVariantMap{
            {QStringLiteral("id"), id},
            {QStringLiteral("label"), label},
            {QStringLiteral("energy"), std::round(energy * 10) / 10},
            {QStringLiteral("unit"), unit},
            {QStringLiteral("deltaPct"), deltaPct},
            {QStringLiteral("isLoss"), isLoss},
        });
    };

    pushNode(QStringLiteral("GlobHor"), QStringLiteral("Global horizontal irradiation"), sumGlobHor,
             QStringLiteral("kWh/m²"), 0, false);
    pushNode(QStringLiteral("GlobInc"), QStringLiteral("Global incident in coll. plane"), sumGlobInc,
             QStringLiteral("kWh/m²"), relPct(sumGlobHor, sumGlobInc), false);
    if (studyBalances) {
        // Le moteur horaire ne restitue pas les étapes intermédiaires de pertes ;
        // ne pas mélanger ses énergies avec les estimations mensuelles ci-dessous.
        pushNode(QStringLiteral("EffectiveArray"),
                 QStringLiteral("Effective array energy (all lumped losses included)"),
                 sumEArrMpp, QStringLiteral("kWh"), 0, false);
        pushNode(QStringLiteral("StudyInv"),
                 QStringLiteral("Inverter efficiency and clipping (if enabled)"),
                 sumAfterInv, QStringLiteral("kWh"), relPct(sumEArrMpp, sumAfterInv), true);
        pushNode(QStringLiteral("StudyAC"), QStringLiteral("Available AC energy"), sumEGrid,
                 QStringLiteral("kWh"), 0, false);
    } else {
        pushNode("Shade", "Near/far shadings (irradiance)", sumGlobShaded,
                 "kWh/m²", relPct(sumGlobInc, sumGlobShaded), true);
        pushNode("Soiling", "Soiling loss factor", sumSoiled,
                 "kWh/m²", relPct(sumGlobShaded, sumSoiled), true);
        pushNode("IAM", "IAM factor on global", sumGlobEff,
                 "kWh/m²", relPct(sumSoiled, sumGlobEff), true);
        const double nominal = sumGlobEff * Ppeak;
        pushNode("EArrNom", "Array nominal energy (at STC effic.)", nominal, "kWh", 0, false);
        pushNode("TempLoss", "PV loss due to temperature", sumAfterTemp,
                 "kWh", relPct(nominal, sumAfterTemp), true);
        pushNode("LID", "LID loss", sumAfterLid, "kWh", relPct(sumAfterTemp, sumAfterLid), true);
        pushNode("Mismatch", "Mismatch loss", sumAfterMis,
                 "kWh", relPct(sumAfterLid, sumAfterMis), true);
        pushNode("OhmDC", "DC wiring loss", sumAfterOhmDc,
                 "kWh", relPct(sumAfterMis, sumAfterOhmDc), true);
        pushNode("Other", "Other array losses", sumEArrMpp,
                 "kWh", relPct(sumAfterOhmDc, sumEArrMpp), true);
        pushNode("EArrMPP", "Array energy before AC losses", sumEArrMpp, "kWh", 0, false);
        pushNode("OhmAC", "AC wiring loss", sumAfterOhmAc,
                 "kWh", relPct(sumEArrMpp, sumAfterOhmAc), true);
        pushNode("Availability", "Availability loss", sumEGrid,
                 "kWh", relPct(sumAfterOhmAc, sumEGrid), true);
        pushNode("E_Grid", "Available AC energy (no clipping simulated)", sumEGrid, "kWh", 0, false);
    }

    const double E_y = sumEGrid;
    const double specific = Ppeak > 0 ? E_y / Ppeak : 0;
    const double PR_y = (Ppeak * sumGlobInc > 1e-9) ? E_y / (Ppeak * sumGlobInc) : 0;
    // Normalized daily (IEC)
    const int weatherYear = hourlyWx.value(QStringLiteral("year"), 2020).toInt();
    const double daysYear = studyBalances && daysInMonth(2, weatherYear) == 29 ? 366.0 : 365.0;
    const double Yr_d = sumGlobInc / daysYear;           // kWh/m²/day ≡ kWh/kWp/day
    const double Ya_d = Ppeak > 0 ? sumEArrMpp / Ppeak / daysYear : 0;
    const double Yf_d = specific / daysYear;
    const double Lc_d = Yr_d - Ya_d;
    const double Ls_d = Ya_d - Yf_d;

    return {{QStringLiteral("ok"), true},
            {QStringLiteral("mode"), QStringLiteral("pvsyst-like")},
            {QStringLiteral("studyBalances"), studyBalances},
            {QStringLiteral("inverterSimulated"), studyBalances && params.value(QStringLiteral("useInverterModel")).toBool() && Ppeak > 0},
            {QStringLiteral("prBasis"), QVariantMap{{QStringLiteral("energy"), E_y},
                {QStringLiteral("irradiation"), sumGlobInc}, {QStringLiteral("power"), Ppeak}}},
            {QStringLiteral("balancesMonthly"), months},
            {QStringLiteral("lossDiagram"), diagram},
            {QStringLiteral("kpi"),
             QVariantMap{{QStringLiteral("E_Grid_y"), std::round(E_y)},
                         {QStringLiteral("EArray_y"), std::round(sumEArrMpp)},
                         {QStringLiteral("GlobHor_y"), std::round(sumGlobHor * 10) / 10},
                         {QStringLiteral("GlobInc_y"), std::round(sumGlobInc * 10) / 10},
                         {QStringLiteral("GlobEff_y"), std::round(sumGlobEff * 10) / 10},
                         {QStringLiteral("DiffHor_y"), std::round(sumDiffHor * 10) / 10},
                         {QStringLiteral("T_Amb_avg"),
                          std::round((sumTAmb / std::max(1, nMonths)) * 10) / 10},
                         {QStringLiteral("specificYield"), std::round(specific)},
                         {QStringLiteral("PR"), std::round(PR_y * 1000) / 1000},
                         {QStringLiteral("PR_pct"), std::round(PR_y * 1000) / 10},
                         {QStringLiteral("Yr_d"), std::round(Yr_d * 100) / 100},
                         {QStringLiteral("Ya_d"), std::round(Ya_d * 100) / 100},
                         {QStringLiteral("Yf_d"), std::round(Yf_d * 100) / 100},
                         {QStringLiteral("Lc_d"), std::round(Lc_d * 100) / 100},
                         {QStringLiteral("Ls_d"), std::round(Ls_d * 100) / 100},
                         {QStringLiteral("Ppeak"), Ppeak}}},
            {QStringLiteral("lossTree"), tree}};
}

} // namespace ose
