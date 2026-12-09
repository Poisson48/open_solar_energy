#include "sizing.h"

#include "constants.h"
#include "finance.h"
#include "layout_roofs.h"
#include "solar_math.h"
#include "year_pv.h"

#include <QFutureWatcher>
#include <QtConcurrentRun>

#include <algorithm>
#include <cmath>

namespace ose {

SizingEngine::SizingEngine(QObject* parent) : QObject(parent) {}

int SizingEngine::runAsync(const QVariantMap& input, const QVariantMap& balances,
                           const QVariantMap& layoutRequest)
{
    const int requestId = ++m_nextRequestId;
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, requestId] {
        const QVariantMap result = watcher->result();
        watcher->deleteLater();
        emit sizingReady(requestId, result);
    });
    watcher->setFuture(QtConcurrent::run([input, balances, layoutRequest] {
        try {
            constexpr int maxPanels = 2000;
            const double count = layoutRequest.value(QStringLiteral("panelCount")).toDouble();
            if (!layoutRequest.isEmpty() && (!std::isfinite(count) || count < 1
                    || count > maxPanels || std::floor(count) != count)) {
                return QVariantMap{{QStringLiteral("ok"), false},
                    {QStringLiteral("error"), QStringLiteral("Le nombre de panneaux doit être compris entre 1 et %1.").arg(maxPanels)}};
            }
            SizingEngine worker;
            const QVariantMap result = worker.run(input);
            if (result.contains(QStringLiteral("ok")) && !result.value(QStringLiteral("ok")).toBool())
                return result;
            QVariantMap out{{QStringLiteral("ok"), true}, {QStringLiteral("sizing"), result}};
            if (!balances.isEmpty()) {
                // Le bilan décrit le candidat calculé, jamais un second scénario.
                QVariantMap params = input;
                const QVariantMap best = result.value(QStringLiteral("best")).toMap();
                if (best.isEmpty())
                    return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"),
                        QStringLiteral("Aucun candidat de dimensionnement à confirmer.")}};
                params.insert(QStringLiteral("Ppeak"), best.value(QStringLiteral("Ppeak")));
                const QVariantMap report = YearPv::buildBalancesReport(params);
                if (report.contains(QStringLiteral("ok")) && !report.value(QStringLiteral("ok")).toBool())
                    return report;
                out.insert(QStringLiteral("balances"), report);
            }
            if (!layoutRequest.isEmpty()) {
                LayoutRoofs roofs;
                const QVariantMap layout = roofs.migrate(layoutRequest.value(QStringLiteral("layout")).toMap());
                // Le placement historique privilégie une seule rangée.
                out.insert(QStringLiteral("layout"), roofs.generateGrid(layout, 1, int(count),
                    layoutRequest.value(QStringLiteral("dims")).toMap()));
            }
            return out;
        } catch (const std::exception& e) {
            return QVariantMap{{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QString::fromUtf8(e.what())}};
        } catch (...) {
            return QVariantMap{{QStringLiteral("ok"), false},
                               {QStringLiteral("error"), QStringLiteral("Erreur inattendue")}};
        }
    }));
    return requestId;
}

static double monthLoad(const QVariantList& monthlyKwh, int i, double annualLoad)
{
    if (!monthlyKwh.isEmpty())
        return i < monthlyKwh.size() ? monthlyKwh[i].toDouble() : 0.0;
    return annualLoad / 12.0;
}

/** Approximation mensuelle : PV diurne, simultanéité parfaite pendant le jour,
 * puis un cycle batterie par jour pour la demande nocturne. */
static void hybridMonth(double E_m, double load_m, double dayShare, double battUsableKwh,
                        double eta, int days, double* autoconso, double* injected)
{
    const double loadDay = load_m * dayShare;
    const double loadNight = load_m - loadDay;
    const double direct = std::min(E_m, loadDay);
    const double surplus = std::max(0.0, E_m - direct);
    // Le débit de charge est en énergie PV, la capacité et la demande en
    // énergie stockée/restituée : le rendement ne doit être appliqué qu'une fois.
    const double stored = std::min({surplus * eta, battUsableKwh * days, loadNight});
    const double charged = eta > 0 ? stored / eta : 0;
    *autoconso = direct + stored;
    *injected = surplus - charged;
}

QVariantMap SizingEngine::run(const QVariantMap& input) const
{
    if (const QVariantMap error = YearPv::batteryParametersError(input); !error.isEmpty())
        return error;
    const QVariantList weather = input.value(QStringLiteral("weatherData")).toList();
    const QVariantList monthlyKwh = input.value(QStringLiteral("monthlyKwh")).toList();
    const QVariantList monthlyLoss = input.value(QStringLiteral("monthlyLoss")).toList();
    const double annualLossPct = input.value(QStringLiteral("annualLossPct"), 0).toDouble();
    const double costPerKwc = input.value(QStringLiteral("costPerKwc"), 1200).toDouble();
    const double priceBase = input.value(QStringLiteral("priceBase"), 0.2516).toDouble();
    const double injectionPrice = input.value(QStringLiteral("injectionPrice"), 0.04).toDouble();
    bool rateOk = false;
    const double increasePct = input.value(QStringLiteral("electricityIncreasePct"), 100 * kElecEscalation).toDouble(&rateOk);
    if (!rateOk || !std::isfinite(increasePct) || increasePct < 0 || increasePct > 25)
        return {{QStringLiteral("error"), QStringLiteral("La hausse annuelle du prix de l’électricité doit être comprise entre 0 et 25 %.")}};
    const double escalation = increasePct / 100;
    const QString strategy = input.value(QStringLiteral("strategy"), QStringLiteral("roi")).toString();
    const double coverageTarget = input.value(QStringLiteral("coverageTarget"), 70).toDouble() / 100.0;
    const double battKwh = input.value(QStringLiteral("battKwh"), 0).toDouble();
    const double dod = input.value(QStringLiteral("dod"), 80).toDouble();
    const double dayShare = std::clamp(input.value(QStringLiteral("dayShare"), 0.55).toDouble(), 0.0, 1.0);
    const double etaBatt = input.value(QStringLiteral("etaBatt"), 0.97).toDouble();
    const double battCostPerKwh = input.value(QStringLiteral("battCostPerKwh"), 400).toDouble();
    const bool hybrid = battKwh > 0.0
                        || input.value(QStringLiteral("installType")).toString() == QLatin1String("hybrid");

    if (const QVariantMap error = YearPv::loadParametersError(input); !error.isEmpty())
        return error;
    double annualLoad = 0;
    if (!monthlyKwh.isEmpty()) {
        for (const QVariant& v : monthlyKwh)
            annualLoad += v.toDouble();
    } else {
        const QVariant value = input.value(QStringLiteral("annualKwh"), 3500);
        bool ok = false;
        annualLoad = value.toDouble(&ok);
        if (value.isNull() || !ok || !std::isfinite(annualLoad) || annualLoad < 0)
            return {{QStringLiteral("ok"), false}, {QStringLiteral("error"),
                     QStringLiteral("Consommation annuelle invalide : une valeur finie et positive ou nulle est requise.")}};
    }

    if (!std::isfinite(annualLoad))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"),
                 QStringLiteral("Consommation annuelle invalide : somme trop élevée.")}};

    const QString energyMode = input.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString();
    const QVariantMap hourlyWx = input.value(QStringLiteral("hourlyWeatherData")).toMap();
    const bool studyYield = energyMode == QLatin1String("study") && !hourlyWx.isEmpty();
    if (studyYield && !YearPv::hasCompleteHourlyYear(hourlyWx))
        return YearPv::incompleteHourlyYearError();
    if (!studyYield && !SolarMath::hasCompleteMonthlyWeather(weather))
        return SolarMath::incompleteMonthlyWeatherError();
    const auto fastMonths = studyYield ? QVector<YearPv::FastMonth>{} : YearPv::monthlyFast(weather, input);
    QVariantMap studyInput = input;
    double studyIncident = 0;
    if (studyYield) {
        studyInput.insert(QStringLiteral("useInverterModel"), false);
        QVector<YearPv::StudyMonth> months;
        studyInput.insert(QStringLiteral("pvSlots"), YearPv::studySlotsAndMonths(hourlyWx, studyInput, months));
        for (const auto& month : months)
            studyIncident += month.incident;
        studyInput.insert(QStringLiteral("useInverterModel"), input.value(QStringLiteral("useInverterModel"), false));
    }

    const QString limitMode = input.value(QStringLiteral("limitMode"), QStringLiteral("none")).toString();
    double maxPpeak = 15.0;
    double minPpeak = 0.1;
    if (limitMode == QLatin1String("fixed")) {
        const double fp = input.value(QStringLiteral("fixedPpeak"), 3).toDouble();
        minPpeak = maxPpeak = std::max(0.1, fp);
    } else if (limitMode == QLatin1String("panels")) {
        const int n = std::max(1, input.value(QStringLiteral("panelCount")).toInt());
        const double panelWp = input.value(QStringLiteral("panelWp"), 400).toDouble();
        minPpeak = maxPpeak = std::max(0.1, n * panelWp / 1000.0);
    } else if (limitMode == QLatin1String("roof")) {
        const double area = input.value(QStringLiteral("roofAreaM2"), 40).toDouble();
        const double panelArea = input.value(QStringLiteral("panelAreaM2"), 2.0).toDouble();
        const double panelWp = input.value(QStringLiteral("panelWp"), 400).toDouble();
        const int n = static_cast<int>(std::floor(area / std::max(0.5, panelArea)));
        maxPpeak = std::max(0.0, n * panelWp / 1000.0);
    }

    Finance fin;
    QVariantList candidates;
    QVariantMap best;
    const double battUsable = battKwh * (dod / 100.0);

    const bool fixedPower = limitMode == QLatin1String("fixed") || limitMode == QLatin1String("panels");
    const int stepMin = fixedPower ? 0 : static_cast<int>(std::ceil(minPpeak * 10 - 1e-9));
    const int stepMax = fixedPower ? 0 : static_cast<int>(std::floor(maxPpeak * 10 + 1e-9));
    // Coût total forcé (saisi par l'installateur) pour limite fixed/panels — sinon Ppeak × €/kWc
    const bool hasFixedCost = input.contains(QStringLiteral("systemCost"))
                              && input.value(QStringLiteral("systemCost")).toDouble() > 0
                              && (limitMode == QLatin1String("fixed")
                                  || limitMode == QLatin1String("panels"));
    const double fixedSystemCost = input.value(QStringLiteral("systemCost")).toDouble();

    for (int step = stepMin; step <= stepMax; ++step) {
        const double Ppeak = fixedPower ? minPpeak : step * 0.1;
        double systemCost = hasFixedCost ? fixedSystemCost : (Ppeak * costPerKwc);
        if (!hasFixedCost && hybrid && battKwh > 0)
            systemCost += battKwh * battCostPerKwh;

        double E = 0;
        double autoconso = 0;
        double injected = 0;
        double incident = 0;
        if (studyYield) {
            QVariantMap sp = studyInput;
            sp.insert(QStringLiteral("Ppeak"), Ppeak);
            // La consommation annuelle/mensuelle du dimensionnement est la
            // référence, y compris si elle est nulle ou si l'année est bissextile.
            if (monthlyKwh.isEmpty()) {
                QVariantList distributed;
                for (int month = 0; month < 12; ++month)
                    distributed.append(annualLoad / 12.0);
                sp.insert(QStringLiteral("monthlyKwh"), distributed);
            }
            sp.insert(QStringLiteral("dayShare"), dayShare);
            sp.insert(QStringLiteral("battKwh"), hybrid ? battKwh : 0.0);
            sp.insert(QStringLiteral("dod"), dod);
            const QVariantMap study = YearPv::analyzeStudyYear(sp);
            if (!study.value(QStringLiteral("ok")).toBool())
                return study;
            const auto energy = study.value(QStringLiteral("energy")).toMap();
            E = energy.value(QStringLiteral("pv")).toDouble();
            incident = studyIncident;
            autoconso = energy.value(QStringLiteral("autoconso")).toDouble();
            injected = energy.value(QStringLiteral("surplus")).toDouble();
        } else {
            for (int i = 0; i < fastMonths.size(); ++i) {
                const auto& month = fastMonths[i];
                const double E_m = month.acYield * Ppeak;
                E += E_m;
                incident += month.incident;
                const double load_m = monthLoad(monthlyKwh, i, annualLoad);
                double ac = 0, inj = 0;
                hybridMonth(E_m, load_m, dayShare, hybrid ? battUsable : 0.0,
                            etaBatt, kDaysInMonth[static_cast<size_t>(i)], &ac, &inj);
                autoconso += ac;
                injected += inj;
            }
        }
        const double selfUseSavings = autoconso * priceBase;
        const double surplusRevenue = injected * injectionPrice;
        const double savings = selfUseSavings + surplusRevenue;
        const QVariantMap finOpts{{QStringLiteral("elecEscalation"), escalation},
                                  {QStringLiteral("fixedAnnualRevenue"), surplusRevenue}};
        const QVariant payback = fin.calcPayback(systemCost, savings, finOpts);
        const double coverage = annualLoad > 0 ? autoconso / annualLoad : 0;
        const double autoconsoRate = E > 0 ? autoconso / E : 0;
        const double incentive = fin.calcFrenchIncentive(Ppeak);
        QVariantMap npvOpts = finOpts;
        npvOpts.insert(QStringLiteral("discountRate"), 0.03);
        const double npv = fin.calcNPV(systemCost, savings, npvOpts);
        const double prFinal = incident > 0 ? E / (Ppeak * incident) : 0;
        const double lcoeFinal = [&]() {
            if (systemCost <= 0 || E <= 0)
                return 0.0;
            const double omAnnual = systemCost * 0.005;
            const double inverterRpl = systemCost * 0.12;
            double cumCost = systemCost;
            double cumProd25 = 0;
            for (int y = 1; y <= 25; ++y) {
                cumProd25 += E * std::pow(1 - 0.005, y - 1);
                cumCost += omAnnual + (y == 15 ? inverterRpl : 0);
            }
            return cumProd25 > 0 ? cumCost / cumProd25 : 0;
        }();

        QVariantMap c{
            {QStringLiteral("Ppeak"), Ppeak},
            {QStringLiteral("E_annual"), int(std::lround(E))},
            {QStringLiteral("autoconso"), int(std::lround(autoconso))},
            {QStringLiteral("injected"), int(std::lround(injected))},
            {QStringLiteral("savings"), int(std::lround(savings))},
            {QStringLiteral("selfUseSavings"), selfUseSavings},
            {QStringLiteral("surplusRevenue"), surplusRevenue},
            {QStringLiteral("systemCost"), int(std::lround(systemCost))},
            {QStringLiteral("coverage"), std::round(coverage * 1000) / 10},
            {QStringLiteral("autoconsoRate"), std::round(autoconsoRate * 1000) / 10},
            {QStringLiteral("payback"), payback},
            {QStringLiteral("paybackStatus"), (!std::isfinite(systemCost) || !std::isfinite(savings) || systemCost <= 0 || savings <= 0)
                 ? QStringLiteral("not_computable")
                 : (payback.isValid() ? QStringLiteral("reached") : QStringLiteral("not_reached"))},
            {QStringLiteral("PR"), std::round(prFinal * 1000) / 1000},
            {QStringLiteral("prBasis"), QVariantMap{{QStringLiteral("energy"), E},
                {QStringLiteral("irradiation"), incident}, {QStringLiteral("power"), Ppeak}}},
            {QStringLiteral("LCOE"), std::round(lcoeFinal * 10000) / 10000},
            {QStringLiteral("incentive"), int(std::lround(incentive))},
            {QStringLiteral("npv"), int(std::lround(npv))},
            {QStringLiteral("hybrid"), hybrid && battKwh > 0},
            {QStringLiteral("battKwh"), battKwh},
            {QStringLiteral("shadeApplied"), !monthlyLoss.isEmpty() || annualLossPct > 0
                                              || !input.value(QStringLiteral("halfHourlyKeep")).toList().isEmpty()},
        };
        candidates.append(c);

        bool better = false;
        if (best.isEmpty()) {
            better = true;
        } else if (strategy == QLatin1String("autoconso")) {
            // Maximiser l'autoconsommation absolue (kWh), pas le taux (sinon Ppeak→0)
            const double ac = c.value(QStringLiteral("autoconso")).toDouble();
            const double bestAc = best.value(QStringLiteral("autoconso")).toDouble();
            if (ac > bestAc + 1)
                better = true;
            else if (std::abs(ac - bestAc) <= 1)
                better = c.value(QStringLiteral("autoconsoRate")).toDouble()
                         > best.value(QStringLiteral("autoconsoRate")).toDouble();
        } else if (strategy == QLatin1String("coverage")) {
            const double cov = c.value(QStringLiteral("coverage")).toDouble() / 100.0;
            const double bestCov = best.value(QStringLiteral("coverage")).toDouble() / 100.0;
            if (cov >= coverageTarget && bestCov < coverageTarget)
                better = true;
            else if (cov >= coverageTarget && bestCov >= coverageTarget)
                better = c.value(QStringLiteral("systemCost")).toDouble()
                         < best.value(QStringLiteral("systemCost")).toDouble();
            else if (cov < coverageTarget && bestCov < coverageTarget)
                better = cov > bestCov;
        } else {
            const QVariant pb = c.value(QStringLiteral("payback"));
            const QVariant bestPb = best.value(QStringLiteral("payback"));
            if (pb.isValid() && !bestPb.isValid())
                better = true;
            else if (pb.isValid() && bestPb.isValid())
                better = pb.toInt() < bestPb.toInt()
                         || (pb.toInt() == bestPb.toInt()
                             && c.value(QStringLiteral("savings")).toDouble()
                                    > best.value(QStringLiteral("savings")).toDouble());
        }
        if (better)
            best = c;
    }

    return {{QStringLiteral("best"), best},
            {QStringLiteral("candidates"), candidates},
            {QStringLiteral("annualLoad"), annualLoad},
            {QStringLiteral("paybackAssumptions"), fin.paybackAssumptions({{QStringLiteral("elecEscalation"), escalation},
                                                                {QStringLiteral("fixedAnnualRevenue"), true}})},
            // Valeurs effectivement utilisées, après application des valeurs par défaut.
            // Elles restent associées au résultat même si le formulaire change ensuite.
            {QStringLiteral("financeInputs"), QVariantMap{
                {QStringLiteral("version"), 1},
                {QStringLiteral("priceBase"), priceBase},
                 {QStringLiteral("electricityIncreasePct"), increasePct},
                {QStringLiteral("priceBaseDefault"), !input.contains(QStringLiteral("priceBase"))},
                {QStringLiteral("injectionPrice"), injectionPrice},
                {QStringLiteral("injectionPriceDefault"), !input.contains(QStringLiteral("injectionPrice"))}}},
            {QStringLiteral("strategy"), strategy},
            {QStringLiteral("hybrid"), hybrid && battKwh > 0},
            {QStringLiteral("shadeApplied"), !monthlyLoss.isEmpty() || annualLossPct > 0
                                              || !input.value(QStringLiteral("halfHourlyKeep")).toList().isEmpty()}};
}

} // namespace ose
