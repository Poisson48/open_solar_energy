#include "project_pipeline.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QMetaType>
#include <algorithm>
#include <cmath>
#include <initializer_list>

namespace ose {

namespace {
// Ne stocker qu'un condensat des séries volumineuses dans resultsBasis.
QString digest(const QVariant& value)
{
    const QByteArray json = QJsonDocument(QJsonObject::fromVariantMap(
        {{QStringLiteral("value"), value}})).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(json, QCryptographicHash::Sha1).toHex());
}

QVariantMap selectFields(const QVariantMap& source, std::initializer_list<const char*> keys)
{
    QVariantMap selected;
    for (const char* key : keys) {
        const QString name = QString::fromLatin1(key);
        if (source.contains(name))
            selected.insert(name, source.value(name));
    }
    return selected;
}
} // namespace

ProjectPipeline::ProjectPipeline(QObject* parent) : QObject(parent) {}

QVariantMap ProjectPipeline::fingerprintParts(const QVariantMap& project) const
{
    const QVariantMap loc = project.value(QStringLiteral("location")).toMap();
    const QVariantMap site = project.value(QStringLiteral("siteSurvey")).toMap();
    const QVariantMap form = project.value(QStringLiteral("formState")).toMap();
    const QVariantMap enedis = project.value(QStringLiteral("enedisImport")).toMap();

    return {
        // Le changement de schéma invalide aussi les empreintes des anciennes versions.
        {QStringLiteral("schema"), 5},
        {QStringLiteral("installType"), project.value(QStringLiteral("installType")).toString()},
        {QStringLiteral("location"), selectFields(loc, {"name", "lat", "lon"})},
        {QStringLiteral("weather"), digest(project.value(QStringLiteral("weatherData")).toList())},
        {QStringLiteral("shade"), digest(selectFields(site, {"points", "obstacles", "monthlyLoss",
                                                            "annualLossPct", "halfHourlyKeep"}))},
        {QStringLiteral("monthlyKwh"),
         QString::fromUtf8(
             QJsonDocument(QJsonArray::fromVariantList(project.value(QStringLiteral("monthlyKwh")).toList()))
                 .toJson(QJsonDocument::Compact))},
        {QStringLiteral("tilt"), form.value(QStringLiteral("tilt")).toDouble()},
        {QStringLiteral("azimuth"), form.value(QStringLiteral("azimuth")).toDouble()},
        {QStringLiteral("panelId"), form.value(QStringLiteral("panelId")).toString()},
        {QStringLiteral("panelCount"), form.value(QStringLiteral("panelCount")).toInt()},
        {QStringLiteral("inverterId"), form.value(QStringLiteral("inverterId")).toString()},
        {QStringLiteral("batteryId"), form.value(QStringLiteral("batteryId")).toString()},
        {QStringLiteral("battKwh"), form.value(QStringLiteral("battKwh")).toDouble()},
        {QStringLiteral("strategy"), form.value(QStringLiteral("strategy")).toString()},
        {QStringLiteral("annualKwh"), form.value(QStringLiteral("annualKwh")).toDouble()},
        {QStringLiteral("energyMode"),
         form.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString()},
        {QStringLiteral("hourlyWeather"), digest(project.value(QStringLiteral("hourlyWeatherData")).toMap())},
        {QStringLiteral("loadProfile"), digest(selectFields(enedis, {"halfHourly", "halfHourlyProfile",
                                                                    "loadDayKwh", "loadNightKwh"}))},
        // Liste explicite : formState contient aussi des suggestions et valeurs de sortie.
        {QStringLiteral("simulation"), selectFields(form, {"Ppeak", "panelWp", "panelArea", "losses",
            "battDod", "dod", "dayShare", "loadDayKwh", "loadNightKwh", "dailyWh",
            "coverageTarget", "offgridCoverageTarget", "limitMode", "roofArea", "fixedPpeak", "offgridMode",
            "maxDeficitDaysPct", "thermal", "useInverterModel", "pacNom", "etaEuro", "mountU", "wind"})},
        {QStringLiteral("finance"), selectFields(form, {"systemCost", "costPerKwc", "priceBase",
            "priceHp", "priceHc", "gridKwhPrice", "injectionPrice", "tariff", "subscription", "electricityIncreasePct"})},
        {QStringLiteral("lossTree"),
         QString::fromUtf8(
             QJsonDocument(QJsonObject::fromVariantMap(form.value(QStringLiteral("lossTree")).toMap()))
                 .toJson(QJsonDocument::Compact))},
    };
}

QString ProjectPipeline::fingerprint(const QVariantMap& project) const
{
    const QVariantMap parts = fingerprintParts(project);
    const QByteArray json = QJsonDocument(QJsonObject::fromVariantMap(parts)).toJson(QJsonDocument::Compact);
    return QString::fromLatin1(QCryptographicHash::hash(json, QCryptographicHash::Sha1).toHex());
}

bool ProjectPipeline::isStale(const QVariantMap& project) const
{
    const QString saved = project.value(QStringLiteral("resultsFingerprint")).toString();
    if (saved.isEmpty())
        return project.contains(QStringLiteral("sizingResult"))
               || project.contains(QStringLiteral("offgridResult"))
               || project.contains(QStringLiteral("gridResult"));
    return saved != fingerprint(project);
}

QVariantMap ProjectPipeline::staleDiagnosis(const QVariantMap& project) const
{
    QVariantMap out;
    const bool stale = isStale(project);
    out.insert(QStringLiteral("stale"), stale);
    if (!stale) {
        out.insert(QStringLiteral("summary"), QStringLiteral("Résultats à jour."));
        out.insert(QStringLiteral("changes"), QVariantList{});
        out.insert(QStringLiteral("actions"), QVariantList{});
        out.insert(QStringLiteral("canRefresh"), false);
        return out;
    }

    const QVariantMap cur = fingerprintParts(project);
    const QVariantMap saved = project.value(QStringLiteral("resultsBasis")).toMap();
    QVariantList changes;

    auto addIf = [&](const QString& key, const QString& label) {
        if (saved.isEmpty())
            return;
        if (saved.value(key) != cur.value(key))
            changes.append(label);
    };
    addIf(QStringLiteral("schema"), QStringLiteral("version du moteur de calcul"));
    addIf(QStringLiteral("installType"), QStringLiteral("type d’installation"));
    addIf(QStringLiteral("location"), QStringLiteral("lieu"));
    addIf(QStringLiteral("weather"), QStringLiteral("météo"));
    addIf(QStringLiteral("shade"), QStringLiteral("ombrage site"));
    addIf(QStringLiteral("monthlyKwh"), QStringLiteral("consommation mensuelle"));
    addIf(QStringLiteral("tilt"), QStringLiteral("inclinaison"));
    addIf(QStringLiteral("azimuth"), QStringLiteral("azimut"));
    addIf(QStringLiteral("panelId"), QStringLiteral("panneau"));
    addIf(QStringLiteral("panelCount"), QStringLiteral("nombre de panneaux"));
    addIf(QStringLiteral("inverterId"), QStringLiteral("onduleur"));
    addIf(QStringLiteral("batteryId"), QStringLiteral("batterie sélectionnée"));
    addIf(QStringLiteral("battKwh"), QStringLiteral("batterie"));
    addIf(QStringLiteral("strategy"), QStringLiteral("stratégie de dimensionnement"));
    addIf(QStringLiteral("annualKwh"), QStringLiteral("conso annuelle"));
    addIf(QStringLiteral("energyMode"), QStringLiteral("mode énergie (horaire)"));
    addIf(QStringLiteral("hourlyWeather"), QStringLiteral("météo horaire"));
    addIf(QStringLiteral("lossTree"), QStringLiteral("arbre de pertes"));
    addIf(QStringLiteral("simulation"), QStringLiteral("paramètres de simulation"));
    addIf(QStringLiteral("finance"), QStringLiteral("coûts et tarifs"));
    addIf(QStringLiteral("loadProfile"), QStringLiteral("profil de consommation"));

    if (changes.isEmpty()) {
        if (project.value(QStringLiteral("resultsFingerprint")).toString().isEmpty())
            changes.append(QStringLiteral("résultats non liés aux paramètres actuels"));
        else
            changes.append(QStringLiteral("paramètres d’entrée (lieu, météo, orientation…)"));
    }

    const QString install = project.value(QStringLiteral("installType")).toString();
    const bool hasSizing = project.contains(QStringLiteral("sizingResult"));
    const bool hasOff = project.contains(QStringLiteral("offgridResult"));
    const bool hasGrid = project.contains(QStringLiteral("gridResult"));
    const auto form = project.value(QStringLiteral("formState")).toMap();
    const bool hasWeather = !project.value(QStringLiteral("weatherData")).toList().isEmpty()
        || (form.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString() == QLatin1String("study")
            && !project.value(QStringLiteral("hourlyWeatherData")).toMap().isEmpty());

    QVariantList actions;
    auto pushAction = [&](const QString& tab, const QString& label) {
        for (const QVariant& a : actions) {
            if (a.toMap().value(QStringLiteral("tab")).toString() == tab)
                return;
        }
        actions.append(QVariantMap{{QStringLiteral("tab"), tab}, {QStringLiteral("label"), label}});
    };

    if (install == QLatin1String("offgrid")) {
        pushAction(QStringLiteral("offgrid"), QStringLiteral("Hors réseau"));
        if (hasSizing)
            pushAction(QStringLiteral("sizing"), QStringLiteral("Dimensionnement"));
    } else if (install == QLatin1String("hybrid")) {
        pushAction(QStringLiteral("sizing"), QStringLiteral("Dimensionnement"));
        pushAction(QStringLiteral("offgrid"), QStringLiteral("Hors réseau"));
        if (hasGrid)
            pushAction(QStringLiteral("grid"), QStringLiteral("Système PV"));
    } else {
        pushAction(QStringLiteral("sizing"), QStringLiteral("Dimensionnement"));
        if (hasGrid || !hasSizing)
            pushAction(QStringLiteral("grid"), QStringLiteral("Système PV"));
    }
    // Toujours proposer les onglets qui ont déjà un résultat (même hors parcours)
    if (hasSizing)
        pushAction(QStringLiteral("sizing"), QStringLiteral("Dimensionnement"));
    if (hasOff)
        pushAction(QStringLiteral("offgrid"), QStringLiteral("Hors réseau"));
    if (hasGrid)
        pushAction(QStringLiteral("grid"), QStringLiteral("Système PV"));

    QStringList actionLabels;
    for (const QVariant& a : actions)
        actionLabels.append(a.toMap().value(QStringLiteral("label")).toString());

    QString summary;
    if (changes.size() == 1)
        summary = QStringLiteral("Changement : %1.").arg(changes.first().toString());
    else {
        QStringList parts;
        for (const QVariant& c : changes)
            parts.append(c.toString());
        summary = QStringLiteral("Changements : %1.").arg(parts.join(QStringLiteral(", ")));
    }
    if (!actionLabels.isEmpty())
        summary += QStringLiteral(" Recalculez : %1.").arg(actionLabels.join(QStringLiteral(" → ")));
    if (hasWeather)
        summary += QStringLiteral(" Ou utilisez « Mettre à jour » pour tout recalculer.");
    else
        summary += QStringLiteral(" Chargez d’abord une météo dans Lieu.");

    out.insert(QStringLiteral("summary"), summary);
    out.insert(QStringLiteral("changes"), changes);
    out.insert(QStringLiteral("actions"), actions);
    out.insert(QStringLiteral("canRefresh"), hasWeather && (!actions.isEmpty() || hasSizing || hasOff || hasGrid));
    return out;
}

QVariantList ProjectPipeline::applyMonthlyShade(const QVariantList& eMonth,
                                                const QVariantList& monthlyLoss) const
{
    QVariantList out;
    for (int i = 0; i < eMonth.size(); ++i) {
        double e = eMonth[i].toDouble();
        double loss = 0;
        if (i < monthlyLoss.size()) {
            loss = monthlyLoss[i].toDouble();
            if (loss > 1.0)
                loss /= 100.0; // accept % or fraction
        }
        out.append(e * (1.0 - std::clamp(loss, 0.0, 0.95)));
    }
    return out;
}

int ProjectPipeline::estimatePanelCount(double Ppeak, double panelWp) const
{
    if (panelWp <= 0)
        panelWp = 400;
    return std::max(1, int(std::lround(Ppeak * 1000.0 / panelWp)));
}

QVariantMap ProjectPipeline::buildReportMeta(const QVariantMap& project) const
{
    const QVariantMap loc = project.value(QStringLiteral("location")).toMap();
    const QVariantMap form = project.value(QStringLiteral("formState")).toMap();
    const QVariantMap sizing = project.value(QStringLiteral("sizingResult")).toMap()
                                   .value(QStringLiteral("best")).toMap();
    QString client = project.value(QStringLiteral("client")).toString();
    if (client.isEmpty()) {
        const QVariant c = project.value(QStringLiteral("client"));
        if (c.typeId() == QMetaType::QVariantMap)
            client = c.toMap().value(QStringLiteral("name")).toString();
    }
    return {
        {QStringLiteral("projectName"), project.value(QStringLiteral("name")).toString()},
        {QStringLiteral("client"), client},
        {QStringLiteral("location"), loc.value(QStringLiteral("name")).toString()},
        {QStringLiteral("lat"), loc.value(QStringLiteral("lat")).toDouble()},
        {QStringLiteral("lon"), loc.value(QStringLiteral("lon")).toDouble()},
        {QStringLiteral("tilt"), form.value(QStringLiteral("tilt"), 30).toDouble()},
        {QStringLiteral("azimuth"), form.value(QStringLiteral("azimuth"), 0).toDouble()},
        {QStringLiteral("Ppeak"), form.value(QStringLiteral("Ppeak"),
                                              sizing.value(QStringLiteral("Ppeak"))).toDouble()},
        {QStringLiteral("installType"), project.value(QStringLiteral("installType")).toString()},
        {QStringLiteral("stale"), isStale(project)},
        {QStringLiteral("fingerprint"), fingerprint(project)},
    };
}

} // namespace ose
