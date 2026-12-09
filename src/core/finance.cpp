#include "finance.h"

#include "constants.h"

#include <cmath>

namespace ose {

Finance::Finance(QObject* parent) : QObject(parent) {}

namespace {

constexpr double kPaybackAnnualMaintenance = 0.005;
constexpr double kPaybackInverterReplacement = 0.12;
constexpr int kPaybackReplacementYear = 15;

struct FinOpts {
    double esc = kElecEscalation;
    double disc = kDiscountRate;
    double deg = kPanelDegradation;
    int life = kSystemLifetime;
    double fixedAnnualRevenue = 0;

    double annualGain(double firstYearGain, int year) const
    {
        return ((firstYearGain - fixedAnnualRevenue) * std::pow(1 + esc, year - 1)
                + fixedAnnualRevenue) * std::pow(1 - deg, year - 1);
    }
};

FinOpts finOpts(const QVariantMap& opts)
{
    FinOpts o;
    if (opts.contains(QStringLiteral("elecEscalation")))
        o.esc = opts.value(QStringLiteral("elecEscalation")).toDouble();
    o.fixedAnnualRevenue = opts.value(QStringLiteral("fixedAnnualRevenue")).toDouble();
    if (opts.contains(QStringLiteral("discountRate")))
        o.disc = opts.value(QStringLiteral("discountRate")).toDouble();
    if (opts.contains(QStringLiteral("panelDegradation")))
        o.deg = opts.value(QStringLiteral("panelDegradation")).toDouble();
    if (opts.contains(QStringLiteral("lifetime")))
        o.life = opts.value(QStringLiteral("lifetime")).toInt();
    return o;
}

} // namespace

double Finance::calcCurrentAnnualBill(const QVariantMap& bill) const
{
    double total = bill.value(QStringLiteral("subscriptionPerYear")).toDouble();
    const QVariantList monthly = bill.value(QStringLiteral("monthlyKwh")).toList();
    const QString tariff = bill.value(QStringLiteral("tariff"), QStringLiteral("base")).toString();
    if (tariff == QLatin1String("base")) {
        const double price = bill.value(QStringLiteral("priceBase"), 0.2516).toDouble();
        for (const QVariant& k : monthly)
            total += k.toDouble() * price;
    } else {
        const QVariantList hpList = bill.value(QStringLiteral("monthlyKwh_hp")).toList();
        const QVariantMap priceHpHc = bill.value(QStringLiteral("priceHpHc")).toMap();
        const double hp = priceHpHc.value(QStringLiteral("hp"), 0.2460).toDouble();
        const double hc = priceHpHc.value(QStringLiteral("hc"), 0.1860).toDouble();
        for (int i = 0; i < monthly.size(); ++i) {
            const double kwh = monthly[i].toDouble();
            if (kwh <= 0)
                continue;
            double hpRatio = 0.65;
            if (!hpList.isEmpty() && i < hpList.size())
                hpRatio = std::min(1.0, std::max(0.0, hpList[i].toDouble() / kwh));
            total += kwh * hpRatio * hp + kwh * (1 - hpRatio) * hc;
        }
    }
    return total;
}

double Finance::calcSavingsOnBill(const QVariantList& monthlyMetrics, const QVariantMap& bill) const
{
    if (bill.value(QStringLiteral("tariff"), QStringLiteral("base")).toString() == QLatin1String("base")) {
        const double price = bill.value(QStringLiteral("priceBase"), 0.2516).toDouble();
        double sum = 0;
        for (const QVariant& v : monthlyMetrics)
            sum += v.toMap().value(QStringLiteral("autoconsoKwh")).toDouble() * price;
        return sum;
    }
    const QVariantMap priceHpHc = bill.value(QStringLiteral("priceHpHc")).toMap();
    const double hp = priceHpHc.value(QStringLiteral("hp"), 0.2460).toDouble();
    double sum = 0;
    for (const QVariant& v : monthlyMetrics)
        sum += v.toMap().value(QStringLiteral("autoconsoKwh")).toDouble() * hp;
    return sum;
}

QVariantMap Finance::paybackAssumptions(const QVariantMap& opts) const
{
    const FinOpts o = finOpts(opts);
    return {{QStringLiteral("version"), 1},
            {QStringLiteral("lifetimeYears"), o.life},
            {QStringLiteral("gainEscalation"), o.esc},
            {QStringLiteral("purchaseOnly"), opts.contains(QStringLiteral("fixedAnnualRevenue"))},
            {QStringLiteral("discountRate"), o.disc},
            {QStringLiteral("panelDegradation"), o.deg},
            {QStringLiteral("annualMaintenanceRate"), kPaybackAnnualMaintenance},
            {QStringLiteral("replacementRate"), kPaybackInverterReplacement},
            {QStringLiteral("replacementYear"), kPaybackReplacementYear}};
}

QVariantMap Finance::benefitProjection(double firstYearSavings, double firstYearRevenue,
                                       double escalation, int years) const
{
    const FinOpts opts = finOpts({{QStringLiteral("elecEscalation"), escalation}});
    QVariantList annual;
    double cumSavings = 0, cumRevenue = 0;
    for (int year = 1; year <= years; ++year) {
        const double savings = opts.annualGain(firstYearSavings, year);
        const double revenue = firstYearRevenue * std::pow(1 - opts.deg, year - 1);
        cumSavings += savings;
        cumRevenue += revenue;
        annual.append(QVariantMap{{QStringLiteral("savings"), savings}, {QStringLiteral("revenue"), revenue}});
    }
    return {{QStringLiteral("version"), 1}, {QStringLiteral("years"), years},
            {QStringLiteral("electricityIncreasePct"), 100 * escalation},
            {QStringLiteral("degradationPct"), 100 * opts.deg},
            {QStringLiteral("annual"), annual}, {QStringLiteral("cumulativeSavings"), cumSavings},
            {QStringLiteral("cumulativeRevenue"), cumRevenue}};
}

QVariant Finance::calcPayback(double systemCost, double firstYearGain, const QVariantMap& opts) const
{
    if (firstYearGain <= 0 || systemCost <= 0)
        return QVariant();
    const FinOpts o = finOpts(opts);
    const double omCost = systemCost * kPaybackAnnualMaintenance;
    const double inverterRpl = systemCost * kPaybackInverterReplacement;
    double cum = 0;
    for (int y = 1; y <= o.life; ++y) {
        const double gain = o.annualGain(firstYearGain, y);
        const double netGain = gain - omCost - (y == kPaybackReplacementYear ? inverterRpl : 0);
        cum += netGain / std::pow(1 + o.disc, y);
        if (cum >= systemCost)
            return y;
    }
    return QVariant();
}

double Finance::calcNPV(double systemCost, double firstYearGain, const QVariantMap& opts) const
{
    if (systemCost <= 0)
        return 0;
    const FinOpts o = finOpts(opts);
    const double omCost = systemCost * 0.005;
    const double inverterRpl = systemCost * 0.12;
    double npv = -systemCost;
    for (int y = 1; y <= o.life; ++y) {
        const double gain = o.annualGain(firstYearGain, y);
        const double netGain = gain - omCost - (y == 15 ? inverterRpl : 0);
        npv += netGain / std::pow(1 + o.disc, y);
    }
    return npv;
}

double Finance::calcLCOE(double systemCost, double annualProd, const QVariantMap& opts) const
{
    if (annualProd <= 0 || systemCost <= 0)
        return 0;
    const FinOpts o = finOpts(opts);
    constexpr double omRate = 0.005;
    const double inverterRepl = systemCost * 0.12;
    double cumProd = 0;
    double cumCost = systemCost;
    for (int y = 1; y <= o.life; ++y) {
        cumProd += annualProd * std::pow(1 - o.deg, y - 1);
        cumCost += systemCost * omRate;
        if (y == 15)
            cumCost += inverterRepl;
    }
    return cumCost / cumProd;
}

double Finance::calcFrenchIncentive(double Ppeak) const
{
    if (Ppeak <= 0)
        return 0;
    if (Ppeak <= 3)
        return std::round(Ppeak * 300);
    if (Ppeak <= 9)
        return std::round(Ppeak * 230);
    if (Ppeak <= 36)
        return std::round(Ppeak * 100);
    if (Ppeak <= 100)
        return std::round(Ppeak * 60);
    return 0;
}

} // namespace ose
