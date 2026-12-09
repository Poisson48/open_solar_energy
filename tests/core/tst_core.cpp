#include <QtTest/QtTest>
#include <QDate>
#include <QTimeZone>
#include <QFile>
#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <limits>

#include "core/solar_math.h"
#include "core/cable.h"
#include "core/finance.h"
#include "core/site_shade.h"
#include "core/hourly.h"
#include "core/horizon_engine.h"
#include "core/sizing.h"
#include "core/offgrid.h"
#include "core/enedis_import.h"
#include "core/inverter.h"
#include "core/project_pipeline.h"
#include "core/layout_3d.h"
#include "core/layout_roofs.h"
#include "core/shading_engine.h"
#include "core/year_pv.h"
#include "net/weather_client.h"
#include "persist/pdf_export.h"

static QVariantList demoWeather();

class TstCore : public QObject {
    Q_OBJECT
private slots:
    void calcRb_june_toulouse();
    void calcRb_azimuth_changes();
    void hourly_ghi_conservation();
    void pvProduction_june();
    void gridSystemAnnual_range();
    void offgrid_june_production();
    void cable_section_dc();
    void finance_payback();
    void site_shade_blocks_beam();
    void sizing_roi_positive();
    void sizing_finance_inputs_recorded();
    void offgrid_engine_best();
    void offgrid_modes_select_distinct_objectives();
    void offgrid_fast_temporal_shading_matches_hourly();
    void offgrid_study_uses_weather_calendar();
    void offgrid_study_preserves_weather_sequence();
    void offgrid_respects_half_hour_timing();
    void offgrid_rejects_invalid_battery_and_load();
    void annual_battery_validation_and_efficiency();
    void offgrid_fixed_battery_keeps_capacity();
    void enedis_parse_monthly();
    void enedis_interval_coverage();
    void inverter_stringing_options();
    void inverter_compatibility_warns();
    void pipeline_fingerprint_and_stale();
    void pipeline_fingerprint_inputs();
    void sizing_shade_reduces_energy();
    void sizing_hybrid_flag();
    void sizing_fast_day_night_battery_balance();
    void sizing_monthly_load_consistency();
    void offgrid_shade_increases_ppeak();
    void offgrid_heatmap_coherence_extremes();
    void offgrid_day_night_vs_enedis_shape();
    void layout3d_positions_and_shade();
    void layout3d_gaps_and_tilts();
    void layout3d_world_raycast_shade();
    void layout3d_cardinal_orientation();
    void layout_modeling_contract();
    void synthesized_shading_panels_match_declared_count();
    void fast_shading_uses_roof_local_coordinates();
    void layout_distribution_and_circular_azimuth();
    void horizon_claire_30y_30min();
    void rexel_catalog_bundled();
    void hourly_weather_year_validation();
    void annual_engines_reject_partial_weather();
    void annual_engines_reject_invalid_monthly_weather();
    void pdf_rejects_invalid_weather_and_mismatched_balances();
    void pdf_export_saved_project();
    void year_pv_loss_tree_and_slots();
    void year_pv_keeps_light_shade_proportional();
    void year_pv_aligns_open_meteo_intervals();
    void year_pv_inverter_clip_and_thermal();
    void year_pv_study_vs_fast_order();
    void year_pv_balances_report_pr();
    void study_balance_inverter_consistency();
    void study_shade_and_pr_consistency();
    void study_high_losses_not_clamped();
    void audit_calculation_regressions();
    void empty_loss_tree_not_zero_losses();
    void horizon_load_conserves_daily_kwh();
    void grid_applies_monthly_shade();
    void fast_shade_precedence_and_conservation();
    void annual_shading_indicators_match_sources();
    void loss_models_match_across_engines();
    void shading_irradiation_weighted_aggregation();
    void precise_shading_does_not_duplicate_incidence();
    void load_day_night_follows_sunrise();
};

void TstCore::hourly_weather_year_validation()
{
    auto sample = [](int year) {
        const int n = (QDate::isLeapYear(year) ? 366 : 365) * 24;
        QVariantList ghi, dhi, temp;
        QJsonArray times, g, d, t;
        const QDateTime start(QDate(year, 1, 1), QTime(0, 0), QTimeZone::utc());
        for (int i = 0; i < n; ++i) {
            ghi.append(100.0); dhi.append(40.0); temp.append(15.0);
            times.append(start.addSecs(i * 3600).toString(QStringLiteral("yyyy-MM-dd'T'HH:mm")));
            g.append(100.0); d.append(40.0); t.append(15.0);
        }
        return qMakePair(QVariantMap{{"year", year}, {"ghi", ghi}, {"dhi", dhi}, {"temp", temp}},
                         QJsonObject{{"time", times}, {"shortwave_radiation", g},
                                     {"diffuse_radiation", d}, {"temperature_2m", t}});
    };
    for (int year : {2021, 2020}) {
        const auto data = sample(year);
        QVERIFY(ose::YearPv::hasCompleteHourlyYear(data.first));
        QVERIFY(ose::WeatherClient::validHourlyResponse(data.second, year));
        QVariantMap missing = data.first;
        QVariantList ghi = missing.value("ghi").toList();
        ghi.removeLast();
        missing.insert("ghi", ghi);
        QVERIFY(!ose::YearPv::hasCompleteHourlyYear(missing));
        missing = data.first;
        QVariantList temp = missing.value("temp").toList();
        temp[10] = QVariant();
        missing.insert("temp", temp);
        QVERIFY(!ose::YearPv::hasCompleteHourlyYear(missing));
        QJsonObject broken = data.second;
        QJsonArray times = broken.value("time").toArray();
        times[10] = times[9];
        broken.insert("time", times);
        QVERIFY(!ose::WeatherClient::validHourlyResponse(broken, year));
        broken = data.second;
        QJsonArray radiation = broken.value("shortwave_radiation").toArray();
        radiation[10] = QJsonValue();
        broken.insert("shortwave_radiation", radiation);
        QVERIFY(!ose::WeatherClient::validHourlyResponse(broken, year));
    }
}

void TstCore::annual_engines_reject_partial_weather()
{
    QVariantList values;
    for (int i = 0; i < 31 * 24; ++i)
        values.append(100.0);
    const QVariantMap hourly{{"year", 2021}, {"ghi", values}, {"dhi", values}, {"temp", values}};
    QVariantMap p{{"energyMode", "study"}, {"hourlyWeatherData", hourly}, {"Ppeak", 3}};
    const auto checkError = [](const QVariantMap& result) {
        return result.contains("ok") && !result.value("ok").toBool()
               && !result.value("error").toString().isEmpty();
    };
    QVERIFY(checkError(ose::SolarMath().gridSystemAnnual(p)));
    QVERIFY(checkError(ose::SizingEngine().run(p)));
    QVERIFY(checkError(ose::OffgridSizing().run(p)));
    QVERIFY(checkError(ose::HourlyAnalysis().analyzeYear(p)));
    QVERIFY(checkError(ose::HorizonEngine().simulate(p)));
    QVERIFY(checkError(ose::YearPv::analyzeStudyYear(p)));
    QVERIFY(checkError(ose::YearPv::simulateHorizonStudy(p)));
    QVERIFY(checkError(ose::YearPv::buildBalancesReport(p)));
    p.insert("pvSlots", QVariantList{1.0, 2.0});
    QVERIFY(checkError(ose::YearPv::analyzeStudyYear(p)));
    p.remove("pvSlots");
    p.remove("hourlyWeatherData");
    p.insert("weatherData", demoWeather());
    QVERIFY(!checkError(ose::SolarMath().gridSystemAnnual(p)));
    QVERIFY(!checkError(ose::HourlyAnalysis().analyzeYear(p)));
    p.insert("hourlyWeatherData", hourly);
    p.insert("energyMode", "fast");
    QVERIFY(!checkError(ose::SolarMath().gridSystemAnnual(p)));
    p.insert("weatherData", demoWeather());
    const QVariantMap fastWithPartial = ose::YearPv::buildBalancesReport(p);
    QVERIFY(fastWithPartial.value("ok").toBool());
    QVERIFY(!fastWithPartial.value("studyBalances").toBool());
    p.remove("hourlyWeatherData");
    QCOMPARE(fastWithPartial, ose::YearPv::buildBalancesReport(p));
}

void TstCore::annual_engines_reject_invalid_monthly_weather()
{
    QVariantList ghi, dhi, temp;
    for (int h = 0; h < 8760; ++h) {
        ghi.append(h % 24 >= 8 && h % 24 < 17 ? 500.0 : 0.0);
        dhi.append(h % 24 >= 8 && h % 24 < 17 ? 100.0 : 0.0);
        temp.append(15.0);
    }
    const QVariantMap hourly{{"year", 2021}, {"ghi", ghi}, {"dhi", dhi}, {"temp", temp}};
    const QVariantList complete = demoWeather();
    QVERIFY(ose::SolarMath::hasCompleteMonthlyWeather(complete));
    QVariantList missing = complete;
    missing.removeLast();
    QVariantList extra = complete;
    extra.append(complete.first());
    QVariantList invalid = complete;
    QVariantMap month = invalid[4].toMap();
    month.insert("GHI", QVariant());
    invalid[4] = month;
    QVariantList negative = complete;
    month = negative[4].toMap();
    month.insert("DHI", -1.0);
    negative[4] = month;
    QVariantList badTemp = complete;
    month = badTemp[4].toMap();
    month.insert("T_avg", std::numeric_limits<double>::infinity());
    badTemp[4] = month;
    for (const QVariantList& weather : {QVariantList{}, missing, extra, invalid, negative, badTemp}) {
        QVERIFY(!ose::SolarMath::hasCompleteMonthlyWeather(weather));
        for (const QString& mode : {QStringLiteral("fast"), QStringLiteral("study")}) {
            QVariantMap p{{"weatherData", weather}, {"energyMode", mode}, {"Ppeak", 3.0}};
            if (mode == QLatin1String("fast"))
                p.insert("hourlyWeatherData", hourly);
            for (const QVariantMap& r : {ose::SolarMath().gridSystemAnnual(p),
                                         ose::SizingEngine().run(p),
                                         ose::YearPv::buildBalancesReport(p)}) {
                QVERIFY(r.contains("ok") && !r.value("ok").toBool());
                QVERIFY(r.value("error").toString().contains(QStringLiteral("mensuelle")));
            }
        }
        // Ces trois moteurs n'ont besoin des mois qu'en mode rapide (ou en
        // repli étude sans météo horaire) ; une année incomplète doit échouer.
        for (const QString& mode : {QStringLiteral("fast"), QStringLiteral("study")}) {
            const QVariantMap p{{"weatherData", weather}, {"energyMode", mode}, {"years", 1}};
            for (const QVariantMap& r : {ose::HourlyAnalysis().analyzeYear(p),
                                         ose::HorizonEngine().simulate(p),
                                         ose::OffgridSizing().run(p)}) {
                QVERIFY(r.contains("ok") && !r.value("ok").toBool());
                QVERIFY(r.value("error").toString().contains(QStringLiteral("mensuelle")));
            }
        }
    }
    // Une année horaire étude complète suffit sans données mensuelles.
    const QVariantMap hourlyOnly{{"energyMode", "study"}, {"hourlyWeatherData", hourly},
                                 {"years", 1}, {"ppeakValues", QVariantList{3.0}},
                                 {"battValues", QVariantList{5.0}}};
    QVERIFY(ose::HourlyAnalysis().analyzeYear(hourlyOnly).value("ok").toBool());
    QVERIFY(ose::HorizonEngine().simulate(hourlyOnly).value("ok").toBool());
    QVERIFY(!ose::OffgridSizing().run(hourlyOnly).value("best").toMap().isEmpty());

    QVariantList cold = complete;
    month = cold[0].toMap();
    month.insert("T_avg", -15.0);
    cold[0] = month;
    QVERIFY(ose::SolarMath::hasCompleteMonthlyWeather(cold));
    QVariantList alias = cold;
    for (int i = 0; i < alias.size(); ++i) {
        QVariantMap entry = alias[i].toMap();
        entry.insert("temp", entry.take("T_avg"));
        alias[i] = entry;
    }
    QVERIFY(ose::SolarMath::hasCompleteMonthlyWeather(alias));
    QVariantMap canonicalParams{{"energyMode", "fast"}, {"weatherData", cold}, {"years", 1},
                                {"ppeakValues", QVariantList{3.0}}, {"battValues", QVariantList{5.0}}};
    QVariantMap aliasParams = canonicalParams;
    aliasParams.insert("weatherData", alias);
    QCOMPARE(ose::SolarMath().gridSystemAnnual(aliasParams).value("E_annual"),
             ose::SolarMath().gridSystemAnnual(canonicalParams).value("E_annual"));
    QCOMPARE(ose::HourlyAnalysis().analyzeYear(aliasParams).value("pvYear"),
             ose::HourlyAnalysis().analyzeYear(canonicalParams).value("pvYear"));
    QCOMPARE(ose::HorizonEngine().simulate(aliasParams).value("pvTotal"),
             ose::HorizonEngine().simulate(canonicalParams).value("pvTotal"));
    QCOMPARE(ose::OffgridSizing().run(aliasParams).value("best"),
             ose::OffgridSizing().run(canonicalParams).value("best"));
    const QVariantMap p{{"weatherData", complete}, {"hourlyWeatherData", hourly},
                        {"energyMode", "study"}, {"Ppeak", 3.0}};
    const QVariantMap grid = ose::SolarMath().gridSystemAnnual(p);
    QCOMPARE(grid.value("monthly").toList().size(), 12);
    QVERIFY(grid.value("E_annual").toDouble() > 0);
}

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
static QString readReportSources(const QString& pdfPath)
{
    const QFileInfo pdf(pdfPath);
    const QDir folder = pdf.dir();
    QFile main(folder.filePath(pdf.completeBaseName() + QStringLiteral(".tex")));
    if (!main.open(QIODevice::ReadOnly))
        return {};
    QString text = QString::fromUtf8(main.readAll());
    const QRegularExpression include(QStringLiteral(R"(\\input\{(sections/[a-z0-9-]+\.tex)\})"));
    auto matches = include.globalMatch(text);
    QString contents = text;
    while (matches.hasNext()) {
        QFile part(folder.filePath(matches.next().captured(1)));
        if (!part.open(QIODevice::ReadOnly))
            return {};
        contents += QLatin1Char('\n') + QString::fromUtf8(part.readAll());
    }
    return contents;
}
#endif

void TstCore::pdf_rejects_invalid_weather_and_mismatched_balances()
{
    ose::PdfExport pdf;
    QVariantMap project{{"formState", QVariantMap{{"energyMode", "study"}}},
                        {"hourlyWeatherData", QVariantMap{{"year", 2021}, {"ghi", QVariantList{100.0}}}},
                        {"pvsystBalances", QVariantMap{{"ok", true}, {"studyBalances", true}}}};
    QVERIFY(pdf.exportSimulationReport(project).isEmpty());
    QVERIFY(pdf.lastError().contains(QStringLiteral("Météo")));
    project.insert("formState", QVariantMap{{"energyMode", "fast"}});
    QVERIFY(pdf.exportSimulationReport(project).isEmpty());
    QVERIFY(pdf.lastError().contains(QStringLiteral("balances enregistrées")));
    project.insert("weatherData", demoWeather());
    // Jeu de démonstration : il exerce aussi le tableau et le graphique mensuels.
    project.insert("name", QStringLiteral("Démonstration photovoltaïque"));
    project.insert("client", QVariantMap{{"name", QStringLiteral("Client de démonstration")}});
    project.insert("location", QVariantMap{{"name", QStringLiteral("Toulouse")}, {"lat", 43.6045}, {"lon", 1.444}});
    project.insert("installType", "grid");
    project.insert("pvgisPvcalc", QVariantMap{{"year_min", 2005}, {"year_max", 2020}});
    project.insert("formState", QVariantMap{{"energyMode", "fast"}, {"Ppeak", 6.0}, {"tilt", 30.0}, {"azimuth", 0.0}});
    QVariantList reportMonths;
    const QStringList monthNames{QStringLiteral("Janvier"), QStringLiteral("Février"), QStringLiteral("Mars"), QStringLiteral("Avril"), QStringLiteral("Mai"), QStringLiteral("Juin"), QStringLiteral("Juillet"), QStringLiteral("Août"), QStringLiteral("Septembre"), QStringLiteral("Octobre"), QStringLiteral("Novembre"), QStringLiteral("Décembre")};
    double reportTotal = 0;
    for (int i = 0; i < monthNames.size(); ++i) {
        const double energy = 250.0 + (6 - std::abs(6 - i)) * 100.0;
        reportTotal += energy;
        const double incident = energy / (6.0 * 0.8);
        reportMonths.append(QVariantMap{{"month", i + 1}, {"name", monthNames.at(i)}, {"E_Grid", energy}, {"PR", 0.8},
                                        {"GlobHor", incident * 0.9}, {"DiffHor", incident * 0.4},
                                        {"GlobInc", incident}, {"T_Amb", 15.0}});
    }
    project.insert("pvsystBalances", QVariantMap{{"ok", true}, {"studyBalances", false}, {"balancesMonthly", reportMonths},
        {"kpi", QVariantMap{{"E_Grid_y", reportTotal}, {"Ppeak", 6.0}, {"PR_pct", 80.0}, {"GlobHor_y", 1237.5}, {"GlobInc_y", 1375.0}}},
        {"lossDiagram", QVariantList{QVariantMap{{"id", "E_Grid"}, {"label", "Energy injected into grid"},
            {"energy", 6600.0}, {"unit", "kWh"}, {"deltaPct", -2.0}, {"isLoss", false}}}}});
    project.insert("sizingResult", QVariantMap{{"annualLoad", 3500.0}, {"best", QVariantMap{{"savings", 500.0}, {"systemCost", 6000.0},
        {"selfUseSavings", 400.25}, {"surplusRevenue", 99.75},
        {"E_annual", 5500}, {"autoconso", 1700}, {"injected", 3800}, {"autoconsoRate", 30.9}, {"coverage", 48.6}}}});
    const QString path = pdf.exportSimulationReport(project);
    qInfo().noquote() << "Rapport de test :" << path;
    QVERIFY2(!path.isEmpty(), qPrintable(pdf.lastError()));
    QVERIFY(QFile::exists(path));
    QVERIFY(pdf.lastError().isEmpty());
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    const QDir bundle = QFileInfo(path).dir();
    QVERIFY(bundle.exists(QStringLiteral("logo.png")));
    QVERIFY(bundle.exists(QStringLiteral("LISEZ-MOI.txt")));
    const QString content = readReportSources(path);
    QVERIFY(content.contains(QStringLiteral("\\input{sections/materiel.tex}")));
    QVERIFY(content.contains(QStringLiteral("\\input{sections/bilan-financier.tex}")));
    QVERIFY(!content.contains(QStringLiteral("6~000,00")));
    QVERIFY(!content.contains(QStringLiteral("Coût d’investissement enregistré")));
    QVERIFY(content.contains(QStringLiteral("\\kv{Économies sur la facture}{400,25 \\texteuro{}/an}")));
    QVERIFY(content.contains(QStringLiteral("\\kv{Recettes de vente du surplus}{99,75 \\texteuro{}/an}")));
    QVERIFY(content.contains(QStringLiteral("Irradiation globale horizontale")));
    QVERIFY(content.contains(QStringLiteral("Énergie AC disponible")));
    QVERIFY(content.contains(QStringLiteral("Juin")));
    QVERIFY(content.contains(QStringLiteral("Juil")));
    QVERIFY(content.contains(QStringLiteral("\\textbf{PR (\\%)}")));
    QVERIFY(content.contains(QStringLiteral("Janvier & 250,00 & 80,0")));
    QVERIFY(content.contains(QStringLiteral("\\textbf{Année} & 6~600,00 & 80,00")));
    QVERIFY(!content.contains(QStringLiteral("@@RESOURCE@@")));
    QVERIFY(!content.contains(QStringLiteral("@@LOSSES@@")));
    QVERIFY(!content.contains(QStringLiteral("@@WEATHERMONTHLY@@")));
    QVERIFY(!content.contains(QStringLiteral("@@ENERGYFLOW@@")));
    QVERIFY(content.contains(QStringLiteral("Bilan énergétique du dimensionnement")));
    QVERIFY(content.contains(QStringLiteral("Production et utilisation")));
    QVERIFY(content.contains(QStringLiteral("Consommation et couverture")));
    QVERIFY(content.contains(QStringLiteral("\\kv{Production photovoltaïque annuelle}{5~500,00 kWh/an}")));
    QVERIFY(content.contains(QStringLiteral("\\kv{Surplus injecté}{3~800,00 kWh/an}")));
    QVERIFY(content.contains(QStringLiteral("\\kv{Couverture \\textemdash{} part de la consommation}{48,60 \\%}")));
    QVERIFY(content.contains(QStringLiteral("Diffuse horizontale")));
    QVERIFY(content.contains(QStringLiteral("Traçabilité non vérifiable")));
    QVERIFY(content.contains(QStringLiteral("\\kv{PVGIS \\textemdash{} début de période}{2005}")));
    QVERIFY(content.contains(QStringLiteral("\\kv{PVGIS \\textemdash{} fin de période}{2020}")));
    QVERIFY(content.contains(QStringLiteral("CGV sont destinées exclusivement à une clientèle professionnelle")));
    QVERIFY(!content.contains(QStringLiteral("@@FRESHNESS@@")));
    QVERIFY(content.contains(QStringLiteral("tarifs effectivement utilisés par ce calcul ne sont pas enregistrés")));
    QVERIFY(content.contains(QStringLiteral("hypothèses du temps de retour ne sont pas enregistrées")));
    QVERIFY(content.contains(QStringLiteral("traçabilité du dimensionnement non vérifiable")));
    QVERIFY(content.contains(QStringLiteral("ne constituent pas nécessairement les hypothèses utilisées")));
    const QString unknownPhase = QStringLiteral("Phase du dimensionnement non enregistrée ou non reconnue");
    QCOMPARE(content.count(unknownPhase), 2);
    const QVariantMap originalSizing = project.value("sizingResult").toMap();
    {
        QVariantMap clientProject = project;
        QVariantMap consistentSizing = originalSizing;
        QVariantMap best = consistentSizing.value("best").toMap();
        best.insert("Ppeak", 6.0);
        best.insert("E_annual", reportTotal);
        consistentSizing.insert("best", best);
        clientProject.insert("sizingResult", consistentSizing);
        clientProject.insert("resultsFingerprint", ose::ProjectPipeline().fingerprint(clientProject));
        const QString customerPath = pdf.exportSimulationReport(clientProject);
        QVERIFY2(!customerPath.isEmpty(), qPrintable(pdf.lastError()));
        const QString customer = readReportSources(customerPath);
        QVERIFY(customer.contains(QStringLiteral("Vos économies et recettes")));
        QVERIFY(customer.contains(QStringLiteral("Projection sur 30 ans")));
        QVERIFY(customer.contains(QStringLiteral("\\input{sections/projection-30-ans.tex}")));
        QVERIFY(customer.contains(QStringLiteral("euros courants, non actualisés")));
        QVERIFY(customer.contains(QStringLiteral("3,00 \\% par an")));
        QVERIFY(customer.contains(QStringLiteral("\\input{sections/bilan-mensuel.tex}")));
        QVERIFY(customer.contains(QStringLiteral("\\input{sections/chaine-energetique.tex}")));
        QVERIFY(customer.contains(QStringLiteral("Électricité photovoltaïque disponible (AC)")));
        QVERIFY(customer.contains(QStringLiteral("Énergie de référence à puissance nominale")));
        QVERIFY(!customer.contains(QStringLiteral("Temps de retour simulé")));
        QVERIFY(customer.contains(QStringLiteral("Préparée pour Client de démonstration")));
        QVERIFY(customer.contains(QStringLiteral("400,25 \\texteuro{}/an")));
        QVERIFY(!customer.contains(QStringLiteral("BROUILLON TECHNIQUE")));
        QVERIFY(!customer.contains(QStringLiteral("non renseigné")));
        QVERIFY(!customer.contains(QStringLiteral("6~000,00")));
        QVERIFY(!customer.contains(QStringLiteral("\\input{sections/statut.tex}")));
        QCOMPARE(customer.count(QStringLiteral("\\input{sections/cgv.tex}")), 1);
        QVERIFY(customer.contains(QStringLiteral("promesse de rentabilité")));
        QVERIFY(customer.contains(QStringLiteral("diagramme-solaire.png")));
        QVERIFY(QFileInfo(customerPath).dir().exists(QStringLiteral("diagramme-solaire.png")));
        QVERIFY(content.contains(QStringLiteral("BROUILLON TECHNIQUE")));
        consistentSizing.insert("phase", QStringLiteral("estimate"));
        clientProject.insert("sizingResult", consistentSizing);
        clientProject.insert("resultsFingerprint", ose::ProjectPipeline().fingerprint(clientProject));
        const QString draftPath = pdf.exportSimulationReport(clientProject);
        QVERIFY2(!draftPath.isEmpty(), qPrintable(pdf.lastError()));
        QVERIFY(readReportSources(draftPath).contains(QStringLiteral("BROUILLON TECHNIQUE")));
    }
    for (const QString& phase : {QStringLiteral("estimate"), QStringLiteral("confirm"), QStringLiteral("future")}) {
        QVariantMap phasedSizing = originalSizing;
        phasedSizing.insert("phase", phase);
        project.insert("sizingResult", phasedSizing);
        const QString phasedPath = pdf.exportSimulationReport(project);
        QVERIFY2(!phasedPath.isEmpty(), qPrintable(pdf.lastError()));
        const QString phasedContent = readReportSources(phasedPath);
        const QString expected = phase == QLatin1String("estimate")
            ? QStringLiteral("Dimensionnement en phase d'estimation")
            : phase == QLatin1String("confirm")
                ? QStringLiteral("Dimensionnement confirmé dans l'application") : unknownPhase;
        QCOMPARE(phasedContent.count(expected), 2);
        QVERIFY(!phasedContent.contains(QStringLiteral("6~000,00")));
    }
    for (bool storage : {false, true}) {
        QVariantMap flows = originalSizing;
        QVariantMap best = flows.value("best").toMap();
        best.insert("hybrid", storage);
        // Sans stockage, la somme dépasse la production ; avec stockage, un déficit est normal.
        best.insert("injected", storage ? 3500 : 4000);
        flows.insert("best", best);
        project.insert("sizingResult", flows);
        const QString flowPath = pdf.exportSimulationReport(project);
        QVERIFY2(!flowPath.isEmpty(), qPrintable(pdf.lastError()));
        const QString flowContent = readReportSources(flowPath);
        QVERIFY(!flowContent.isEmpty());
        QCOMPARE(flowContent.contains(QStringLiteral("les flux ou les taux enregistrés sont incohérents")), !storage);
        QCOMPARE(flowContent.contains(QStringLiteral("\\kv{Surplus injecté}")), storage);
    }
    project.insert("sizingResult", originalSizing);
    const QVariantMap validReportBalances = project.value("pvsystBalances").toMap();
    const QVariantMap realBalances = ose::YearPv::buildBalancesReport(
        QVariantMap{{"energyMode", "fast"}, {"weatherData", demoWeather()}, {"Ppeak", 6.0}});
    QVERIFY(realBalances.value("ok").toBool());
    project.insert("pvsystBalances", realBalances);
    const QString realPath = pdf.exportSimulationReport(project);
    QVERIFY2(!realPath.isEmpty(), qPrintable(pdf.lastError()));
    const QString realContent = readReportSources(realPath);
    QVERIFY(!realContent.contains(QStringLiteral("Non affichées : calcul incomplet, incohérent")));
    QVERIFY(realContent.contains(QStringLiteral("\\textbf{Mois} & \\textbf{E\\_Grid")));
    for (int defect = 0; defect < 10; ++defect) {
        QVariantMap broken = validReportBalances;
        QVariantList rows = reportMonths;
        if (defect == 0) broken.remove("studyBalances");
        if (defect == 1) { rows.removeLast(); broken.insert("balancesMonthly", rows); }
        if (defect == 2) { QVariantMap row = rows[0].toMap(); row.insert("E_Grid", -1); rows[0] = row; broken.insert("balancesMonthly", rows); }
        if (defect == 3) { QVariantMap k = broken.value("kpi").toMap(); k.insert("E_Grid_y", 42); broken.insert("kpi", k); }
        if (defect == 4) { QVariantMap k = broken.value("kpi").toMap(); k.insert("Ppeak", 9); broken.insert("kpi", k); }
        if (defect == 5) { QVariantMap k = broken.value("kpi").toMap(); k.insert("GlobHor_y", 42); broken.insert("kpi", k); }
        if (defect == 9) broken.insert("prBasis", QVariantMap{{"energy", reportTotal}, {"irradiation", 1500.0}, {"power", 6.0}});
        if (defect == 6) { QVariantMap k = broken.value("kpi").toMap(); k.insert("GlobInc_y", "invalide"); broken.insert("kpi", k); }
        if (defect == 7) { QVariantMap k = broken.value("kpi").toMap(); k.insert("T_Amb_avg", -40); broken.insert("kpi", k); }
        if (defect == 8) { QVariantList nodes = broken.value("lossDiagram").toList(); QVariantMap n = nodes[0].toMap(); n.insert("energy", 42); nodes[0] = n; broken.insert("lossDiagram", nodes); }
        project.insert("pvsystBalances", broken);
        const QString badPath = pdf.exportSimulationReport(project);
        QVERIFY2(!badPath.isEmpty(), qPrintable(pdf.lastError()));
        const QString badContent = readReportSources(badPath);
        QVERIFY(badContent.contains(QStringLiteral("Non affichées : calcul incomplet, incohérent")));
        QVERIFY(!badContent.contains(QStringLiteral("\\textbf{Mois} & \\textbf{E\\_Grid")));
    }
    project.insert("pvsystBalances", validReportBalances);
    QVariantMap sizingWithInputs = project.value("sizingResult").toMap();
    sizingWithInputs.insert("financeInputs", QVariantMap{{"version", 1}, {"priceBase", 0.2356},
        {"priceBaseDefault", false}, {"injectionPrice", 0.011}, {"injectionPriceDefault", true}});
    sizingWithInputs.insert("paybackAssumptions", ose::Finance().paybackAssumptions());
    QVariantMap sizingBest = sizingWithInputs.value("best").toMap();
    sizingBest.insert("paybackStatus", "not_reached");
    sizingWithInputs.insert("best", sizingBest);
    project.insert("sizingResult", sizingWithInputs);

    const ose::ProjectPipeline pipeline;
    project.insert("resultsBasis", pipeline.fingerprintParts(project));
    project.insert("resultsFingerprint", pipeline.fingerprint(project));
    const QString freshPath = pdf.exportSimulationReport(project);
    QVERIFY2(!freshPath.isEmpty(), qPrintable(pdf.lastError()));
    const QString freshContent = readReportSources(freshPath);
    QVERIFY(freshContent.contains(QStringLiteral("Étude indicative \\textemdash{} résultats à vérifier avant utilisation")));
    QVERIFY(freshContent.contains(QStringLiteral("L'empreinte globale des paramètres correspond")));
    QVERIFY(!freshContent.contains(QStringLiteral("dimensionnement périmé")));
    QVERIFY(!freshContent.contains(QStringLiteral("traçabilité du dimensionnement non vérifiable")));
    QVERIFY(freshContent.contains(QStringLiteral("ne garantit pas la fraîcheur")));
    QVERIFY(freshContent.contains(QStringLiteral("0,2356")));
    QVERIFY(freshContent.contains(QStringLiteral("0,0110")));
    QVERIFY(freshContent.contains(QStringLiteral("valeur par défaut du moteur")));
    QVERIFY(!freshContent.contains(QStringLiteral("tarifs effectivement utilisés par ce calcul ne sont pas enregistrés")));
    QVERIFY(freshContent.contains(QStringLiteral("non atteint sur l'horizon simulé")));
    QVERIFY(freshContent.contains(QStringLiteral("sans intégrer d'aide")));
    QVERIFY(!freshContent.contains(QStringLiteral("Coût du dimensionnement")));
    QVERIFY(!freshContent.contains(QStringLiteral("6 000,00")));
    QVERIFY(freshContent.contains(QStringLiteral("0,50 \\%")));
    QVERIFY(freshContent.contains(QStringLiteral("4,00 \\%")));

    QVariantMap changedForm = project.value("formState").toMap();
    changedForm.insert("tilt", 45.0);
    project.insert("formState", changedForm);
    const QString stalePath = pdf.exportSimulationReport(project);
    QVERIFY2(!stalePath.isEmpty(), qPrintable(pdf.lastError()));
    const QString staleContent = readReportSources(stalePath);
    QVERIFY(staleContent.contains(QStringLiteral("Résultats périmés \\textemdash{} recalcul nécessaire avant utilisation")));
    QVERIFY(staleContent.contains(QStringLiteral("ne correspondent plus aux paramètres actuels")));
    QVERIFY(staleContent.contains(QStringLiteral("dimensionnement périmé ; les gains et temps de retour")));
    QVERIFY(staleContent.contains(QStringLiteral("dimensionnement périmé ; les flux ci-dessous")));
    QVERIFY(staleContent.contains(QStringLiteral("inclinaison")));
#endif
}

// Essai opt-in en lecture seule sur une sauvegarde réelle, sans modifier le projet.
void TstCore::pdf_export_saved_project()
{
    const QString storePath = qEnvironmentVariable("OSE_TEST_PROJECT_STORE");
    const QString projectName = qEnvironmentVariable("OSE_TEST_PROJECT_NAME");
    if (storePath.isEmpty() || projectName.isEmpty())
        QSKIP("OSE_TEST_PROJECT_STORE et OSE_TEST_PROJECT_NAME non définis");
    QFile store(storePath);
    QVERIFY2(store.open(QIODevice::ReadOnly), qPrintable(store.errorString()));
    QJsonParseError error;
    const QJsonDocument doc = QJsonDocument::fromJson(store.readAll(), &error);
    QVERIFY2(error.error == QJsonParseError::NoError && doc.isArray(), qPrintable(error.errorString()));
    QVariantMap selected;
    int matches = 0;
    for (const QJsonValue& item : doc.array()) {
        const QVariantMap project = item.toObject().toVariantMap();
        if (project.value(QStringLiteral("name")).toString() == projectName) {
            selected = project;
            ++matches;
        }
    }
    QCOMPARE(matches, 1);
    ose::PdfExport exporter;
    const QString path = exporter.exportSimulationReport(selected);
    QVERIFY2(!path.isEmpty(), qPrintable(exporter.lastError()));
    QVERIFY(QFile::exists(path));
    qInfo().noquote() << "Rapport du projet enregistré :" << path;
}

void TstCore::calcRb_june_toulouse()
{
    const double rb = ose::SolarMath::calcRb(43.6, 30, 0, 6);
    QVERIFY(rb > 0.85 && rb < 1.05);
}

void TstCore::calcRb_azimuth_changes()
{
    const double rbEast = ose::SolarMath::calcRb(43.6, 30, -90, 6);
    const double rbSouth = ose::SolarMath::calcRb(43.6, 30, 0, 6);
    QVERIFY(std::abs(rbEast - rbSouth) > 0.01);
}

void TstCore::hourly_ghi_conservation()
{
    const double GHI = 218.6;
    const double DHI = 72.1;
    double sumH = 0;
    for (int h = 0; h < 24; ++h)
        sumH += ose::SolarMath::hourlyIrradiance(43.6, 6, h, GHI, DHI, 0, 0);
    const double expected = GHI * 1000 / 30;
    QVERIFY2(std::abs(sumH - expected) <= GHI * 20,
             qPrintable(QStringLiteral("sum=%1 expected~%2").arg(sumH).arg(expected)));
}

void TstCore::pvProduction_june()
{
    const double prod = ose::SolarMath::pvProduction(150, 3, 14, 21, QStringLiteral("crystSi"), 6, 43.6);
    QVERIFY(prod > 300 && prod < 450);
}

void TstCore::gridSystemAnnual_range()
{
    ose::SolarMath sm;
    QVariantList weather;
    const double ghi[] = {60, 80, 120, 160, 200, 220, 230, 210, 170, 120, 70, 55};
    const double dhi[] = {30, 40, 55, 70, 85, 90, 95, 88, 72, 55, 35, 28};
    const double t[] = {5, 6, 9, 12, 16, 21, 24, 23, 18, 13, 8, 4};
    const char* names[] = {"Jan", "Fév", "Mar", "Avr", "Mai", "Jun",
                           "Jul", "Aoû", "Sep", "Oct", "Nov", "Déc"};
    for (int i = 0; i < 12; ++i) {
        weather.append(QVariantMap{{QStringLiteral("name"), QString::fromUtf8(names[i])},
                                   {QStringLiteral("GHI"), ghi[i]},
                                   {QStringLiteral("DHI"), dhi[i]},
                                   {QStringLiteral("T_avg"), t[i]}});
    }
    const QVariantMap grid = sm.gridSystemAnnual({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("Ppeak"), 3},
        {QStringLiteral("losses"), 14},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
        {QStringLiteral("systemCost"), 3600},
        {QStringLiteral("kwhPrice"), 0.25},
        {QStringLiteral("co2Factor"), 0.052},
    });
    const double E = grid.value(QStringLiteral("E_annual")).toDouble();
    const double PR = grid.value(QStringLiteral("PR")).toDouble();
    QVERIFY(E > 2500 && E < 5500);
    QVERIFY(PR > 0.7 && PR <= 1.0);
}

void TstCore::offgrid_june_production()
{
    ose::SolarMath sm;
    QVariantList weather;
    for (int i = 0; i < 12; ++i) {
        weather.append(QVariantMap{{QStringLiteral("name"), QStringLiteral("M")},
                                   {QStringLiteral("GHI"), i == 5 ? 220.0 : 100.0},
                                   {QStringLiteral("DHI"), 80},
                                   {QStringLiteral("T_avg"), 20}});
    }
    // Use realistic weather for june index 5
    const double ghi[] = {60, 80, 120, 160, 200, 220, 230, 210, 170, 120, 70, 55};
    const double dhi[] = {30, 40, 55, 70, 85, 90, 95, 88, 72, 55, 35, 28};
    weather.clear();
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{QStringLiteral("GHI"), ghi[i]},
                                   {QStringLiteral("DHI"), dhi[i]},
                                   {QStringLiteral("T_avg"), 15}});

    const QVariantList off = sm.offgridSystem({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("Ppeak"), 3},
        {QStringLiteral("battCap"), 10000},
        {QStringLiteral("dod"), 80},
        {QStringLiteral("dailyConsumption"), 8000},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    });
    const double solarDaily = off.at(5).toMap().value(QStringLiteral("solarDaily")).toDouble();
    QVERIFY2(solarDaily > 5 && solarDaily < 25,
             qPrintable(QStringLiteral("solarDaily=%1").arg(solarDaily)));
}

void TstCore::cable_section_dc()
{
    ose::CableCalc c;
    const QVariantMap r = c.calcSection({
        {QStringLiteral("I"), 10},
        {QStringLiteral("L"), 20},
        {QStringLiteral("U_system"), 400},
        {QStringLiteral("circuit"), QStringLiteral("dc")},
        {QStringLiteral("material"), QStringLiteral("Cu")},
    });
    QVERIFY(r.value(QStringLiteral("sectionRecommended")).toDouble() >= 1.5);
    QVERIFY(r.value(QStringLiteral("recommended")).toMap().value(QStringLiteral("dropPct")).toDouble()
            <= 1.0 + 1e-6);
    const auto impossible = c.calcSection({{QStringLiteral("I"), 1000}, {QStringLiteral("L"), 1000},
                                            {QStringLiteral("U_system"), 100}});
    QVERIFY(!impossible.value(QStringLiteral("ok")).toBool());
    QCOMPARE(impossible.value(QStringLiteral("sectionRecommended")).toDouble(), 0.0);
    const auto invalid = c.calcSection({{QStringLiteral("I"), 10}, {QStringLiteral("L"), 20},
        {QStringLiteral("U_system"), 400}, {QStringLiteral("maxDropPct"), 0}});
    QVERIFY(!invalid.value(QStringLiteral("ok")).toBool());
}

void TstCore::finance_payback()
{
    ose::Finance f;
    const QVariant pb = f.calcPayback(3600, 600);
    QVERIFY(pb.isValid());
    QVERIFY(pb.toInt() > 0 && pb.toInt() < 40);
    const QVariantMap shortLife{{QStringLiteral("lifetime"), 25},
        {QStringLiteral("elecEscalation"), 0}, {QStringLiteral("discountRate"), 0},
        {QStringLiteral("panelDegradation"), 0}};
    QVERIFY(!f.calcPayback(1000, 45, shortLife).isValid());
}

void TstCore::site_shade_blocks_beam()
{
    ose::SiteShade shade;
    QVariantList weather;
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{QStringLiteral("GHI"), 150}, {QStringLiteral("DHI"), 60}});
    // Mur au sud (az 180) très haut → ombre significative en juin
    QVariantList points{{QVariantMap{{QStringLiteral("az"), 180}, {QStringLiteral("elev"), 70}}}};
    const QVariantMap r = shade.computeShading(43.6, points, weather);
    QVERIFY(r.value(QStringLiteral("annualLossPct")).toDouble() > 5);
    QVERIFY(r.value(QStringLiteral("halfHourlyKeep")).toList().size() == 12);

    ose::HourlyAnalysis h;
    const QVariantList batt = h.simulateDailyBattery({1, 2, 3, 2, 1}, {2, 2, 2, 2, 2}, 5, 80);
    QCOMPARE(batt.size(), 5);
}

static QVariantList demoWeather()
{
    QVariantList weather;
    const double ghi[] = {60, 80, 120, 160, 200, 220, 230, 210, 170, 120, 70, 55};
    const double dhi[] = {30, 40, 55, 70, 85, 90, 95, 88, 72, 55, 35, 28};
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{QStringLiteral("GHI"), ghi[i]},
                                   {QStringLiteral("DHI"), dhi[i]},
                                   {QStringLiteral("T_avg"), 15}});
    return weather;
}

void TstCore::sizing_roi_positive()
{
    ose::SizingEngine eng;
    QVariantList monthly;
    for (int i = 0; i < 12; ++i)
        monthly.append(375.0);
    const QVariantMap r = eng.run({{QStringLiteral("lat"), 43.6},
                                   {QStringLiteral("weatherData"), demoWeather()},
                                   {QStringLiteral("monthlyKwh"), monthly},
                                   {QStringLiteral("tilt"), 30},
                                   {QStringLiteral("azimuth"), 0},
                                   {QStringLiteral("strategy"), QStringLiteral("roi")}});
    const QVariantMap best = r.value(QStringLiteral("best")).toMap();
    QVERIFY(best.value(QStringLiteral("Ppeak")).toDouble() > 0.5);
    QVERIFY(best.value(QStringLiteral("E_annual")).toDouble() > 500);
    QVERIFY(r.value(QStringLiteral("candidates")).toList().size() > 10);
}

void TstCore::sizing_finance_inputs_recorded()
{
    QVariantMap input{{"weatherData", demoWeather()}, {"energyMode", "fast"},
                      {"limitMode", "fixed"}, {"fixedPpeak", 3.0}};
    ose::SizingEngine engine;
    QVariantMap inputs = engine.run(input).value("financeInputs").toMap();
    QCOMPARE(inputs.value("version").toInt(), 1);
    QCOMPARE(inputs.value("priceBase").toDouble(), 0.2516);
    QCOMPARE(inputs.value("injectionPrice").toDouble(), 0.04);
    QVERIFY(inputs.value("priceBaseDefault").toBool());
    QVERIFY(inputs.value("injectionPriceDefault").toBool());
    input.insert("priceBase", 0.2356);
    input.insert("injectionPrice", 0.011);
    const QVariantMap result = engine.run(input);
    inputs = result.value("financeInputs").toMap();
    QCOMPARE(inputs.value("priceBase").toDouble(), 0.2356);
    QCOMPARE(inputs.value("injectionPrice").toDouble(), 0.011);
    QVERIFY(!inputs.value("priceBaseDefault").toBool());
    QVERIFY(!inputs.value("injectionPriceDefault").toBool());
    const QVariantMap best = result.value("best").toMap();
    const double reconstructed = best.value("autoconso").toDouble() * 0.2356
        + best.value("injected").toDouble() * 0.011;
    QVERIFY(std::abs(best.value("savings").toDouble() - reconstructed) < 1.0);
    const QVariantMap assumptions = result.value("paybackAssumptions").toMap();
    const ose::Finance finance;
    QCOMPARE(assumptions.value("gainEscalation").toDouble(), 0.03);
    QVERIFY(assumptions.value("purchaseOnly").toBool());
    input.insert("electricityIncreasePct", 0.0);
    const QVariantMap zeroRate = engine.run(input);
    QCOMPARE(zeroRate.value("financeInputs").toMap().value("electricityIncreasePct").toDouble(), 0.0);
    QCOMPARE(zeroRate.value("best").toMap().value("savings"), best.value("savings"));
    QVERIFY(zeroRate.value("best").toMap().value("npv").toDouble() < best.value("npv").toDouble());
    const auto projection = finance.benefitProjection(200.0, 50.0, 0.03, 30);
    const auto yearly = projection.value("annual").toList();
    QCOMPARE(yearly.size(), 30);
    QCOMPARE(yearly.first().toMap().value("savings").toDouble(), 200.0);
    QCOMPARE(yearly.first().toMap().value("revenue").toDouble(), 50.0);
    QVERIFY(std::abs(yearly.last().toMap().value("savings").toDouble() - 200 * std::pow(1.03 * 0.995, 29)) < 1e-8);
    QVERIFY(std::abs(yearly.last().toMap().value("revenue").toDouble() - 50 * std::pow(0.995, 29)) < 1e-8);
    QVERIFY(std::abs(projection.value("cumulativeRevenue").toDouble() - 50 * (1 - std::pow(0.995, 30)) / 0.005) < 1e-8);
    input.insert("electricityIncreasePct", 26.0);
    QVERIFY(engine.run(input).contains("error"));
    input.remove("electricityIncreasePct");
    QCOMPARE(assumptions.value("lifetimeYears").toInt(), 25);
    QCOMPARE(assumptions.value("discountRate").toDouble(), 0.04);
    QCOMPARE(assumptions.value("annualMaintenanceRate").toDouble(), 0.005);
    QCOMPARE(assumptions.value("replacementRate").toDouble(), 0.12);
    QCOMPARE(assumptions.value("replacementYear").toInt(), 15);
    input.insert("systemCost", 1000000.0);
    QVariantMap expensive = engine.run(input).value("best").toMap();
    QCOMPARE(expensive.value("paybackStatus").toString(), QStringLiteral("not_reached"));
    input.insert("priceBase", 0.0);
    input.insert("injectionPrice", 0.0);
    QVariantMap zeroGain = engine.run(input).value("best").toMap();
    QCOMPARE(zeroGain.value("paybackStatus").toString(), QStringLiteral("not_computable"));
    input.insert("systemCost", 100.0);
    input.insert("priceBase", 0.2356);
    input.insert("injectionPrice", 0.011);
    QVariantMap cheap = engine.run(input).value("best").toMap();
    QCOMPARE(cheap.value("paybackStatus").toString(), QStringLiteral("reached"));
    QVERIFY(cheap.value("payback").isValid());
}

void TstCore::offgrid_engine_best()
{
    ose::OffgridSizing eng;
    const QVariantMap r = eng.run({{QStringLiteral("lat"), 43.6},
                                   {QStringLiteral("weatherData"), demoWeather()},
                                   {QStringLiteral("dailyConsumptionWh"), 8000},
                                   {QStringLiteral("dod"), 80},
                                   {QStringLiteral("coverageTarget"), 95}});
    const QVariantMap best = r.value(QStringLiteral("best")).toMap();
    QVERIFY(best.value(QStringLiteral("Ppeak")).toDouble() > 0);
    QVERIFY(best.value(QStringLiteral("battKwh")).toDouble() > 0);
    QVERIFY(best.value(QStringLiteral("coverage")).toDouble() >= 95);
    QVERIFY(r.value(QStringLiteral("meetsTarget")).toBool());
    // Batterie doit influencer la couverture (pas seulement le PV)
    double covSmallBatt = -1, covBigBatt = -1;
    const double ppeak = best.value(QStringLiteral("Ppeak")).toDouble();
    for (const QVariant& v : r.value(QStringLiteral("candidates")).toList()) {
        const QVariantMap c = v.toMap();
        if (std::abs(c.value(QStringLiteral("Ppeak")).toDouble() - ppeak) > 0.01)
            continue;
        const double b = c.value(QStringLiteral("battKwh")).toDouble();
        const double cov = c.value(QStringLiteral("coverage")).toDouble();
        if (b <= 10 && (covSmallBatt < 0 || b < 10))
            covSmallBatt = cov;
        if (b >= 40)
            covBigBatt = cov;
    }
    QVERIFY(covBigBatt >= covSmallBatt);
}

void TstCore::offgrid_modes_select_distinct_objectives()
{
    ose::OffgridSizing engine;
    QVariantMap input{{"weatherData", demoWeather()}, {"energyMode", "fast"},
                      {"dailyConsumptionWh", 8000}, {"coverageTarget", 10},
                      {"maxDeficitDaysPct", 100},
                      {"ppeakValues", QVariantList{1.0, 3.0, 8.0}},
                      {"battValues", QVariantList{2.0, 10.0, 30.0}}};
    const QVariantMap autonomy = engine.run(input);
    input.insert("mode", "economic");
    const QVariantMap economic = engine.run(input);
    const QVariantMap bestAutonomy = autonomy.value("best").toMap();
    const QVariantMap bestEconomic = economic.value("best").toMap();
    QVERIFY(bestAutonomy.value("meetsTarget").toBool());
    QVERIFY(bestEconomic.value("meetsTarget").toBool());
    QVERIFY(bestAutonomy.value("coverage").toDouble() > bestEconomic.value("coverage").toDouble());
    QVERIFY(bestAutonomy.value("cost").toDouble() > bestEconomic.value("cost").toDouble());
    QCOMPARE(bestEconomic, economic.value("bestEconomic").toMap());
    for (const QVariant& value : autonomy.value("candidates").toList()) {
        const QVariantMap candidate = value.toMap();
        if (!candidate.value("meetsTarget").toBool()) continue;
        QVERIFY(bestAutonomy.value("coverage").toDouble() >= candidate.value("coverage").toDouble());
        QVERIFY(bestEconomic.value("cost").toDouble() <= candidate.value("cost").toDouble());
    }

    // À coût égal, le meilleur résultat économique privilégie aussi l'autonomie,
    // quel que soit l'ordre de parcours des puissances.
    QVariantMap tied = input;
    tied.insert("ppeakValues", QVariantList{1.0, 3.0});
    tied.insert("battValues", QVariantList{2.0});
    tied.insert("pvCostPerKwc", 0.0);
    const QVariantMap tieForward = engine.run(tied);
    QCOMPARE(tieForward.value("best"), tieForward.value("bestEconomic"));
    QCOMPARE(tieForward.value("best").toMap().value("Ppeak").toDouble(), 3.0);
    tied.insert("ppeakValues", QVariantList{3.0, 1.0});
    const QVariantMap tieReverse = engine.run(tied);
    QCOMPARE(tieReverse.value("best"), tieReverse.value("bestEconomic"));
    QCOMPARE(tieForward.value("best"), tieReverse.value("best"));
    tied.insert("mode", "autonomy");
    QCOMPARE(engine.run(tied).value("bestEconomic"), tieForward.value("bestEconomic"));

    // Sans solution admissible, les deux modes maximisent la couverture et ne
    // prétendent pas atteindre la cible ; l'ordre de la grille ne change rien.
    input.insert("coverageTarget", 101);
    const QVariantMap infeasibleEconomic = engine.run(input);
    input.insert("mode", "autonomy");
    input.insert("ppeakValues", QVariantList{8.0, 3.0, 1.0});
    input.insert("battValues", QVariantList{30.0, 10.0, 2.0});
    const QVariantMap infeasibleAutonomy = engine.run(input);
    QVERIFY(!infeasibleEconomic.value("meetsTarget").toBool());
    QVERIFY(infeasibleEconomic.value("bestEconomic").toMap().isEmpty());
    QCOMPARE(infeasibleEconomic.value("best"), infeasibleAutonomy.value("best"));
}

void TstCore::annual_battery_validation_and_efficiency()
{
    const QVariantMap base{{"weatherData", demoWeather()}, {"energyMode", "fast"},
                           {"Ppeak", 4.0}, {"battKwh", 10.0}, {"dailyKwh", 10.0},
                           {"years", 1}, {"limitMode", "fixed"}, {"fixedPpeak", 4.0}};
    for (const auto& invalid : QList<QPair<QString, QVariant>>{
             {"battKwh", -1.0}, {"battKwh", std::numeric_limits<double>::infinity()},
             {"dod", -1.0}, {"dod", 101.0}, {"dod", QStringLiteral("invalid")},
             {"etaBatt", -0.1}, {"etaBatt", 1.1},
             {"etaBatt", std::numeric_limits<double>::quiet_NaN()}}) {
        QVariantMap p = base;
        p.insert(invalid.first, invalid.second);
        for (const QVariantMap& r : {ose::HourlyAnalysis().analyzeMonth(p),
                                     ose::HourlyAnalysis().analyzeYear(p),
                                     ose::HorizonEngine().simulate(p),
                                     ose::YearPv::analyzeStudyYear(p),
                                     ose::YearPv::simulateHorizonStudy(p),
                                     ose::SizingEngine().run(p)}) {
            QVERIFY(r.contains("ok") && !r.value("ok").toBool());
            QVERIFY(r.value("error").toString().contains(QStringLiteral("Batterie")));
        }
    }
    QVariantMap p = base;
    p.insert("etaBatt", 0.0);
    const QVariantMap noCharge = ose::HourlyAnalysis().analyzeYear(p);
    p.insert("etaBatt", 1.0);
    const QVariantMap fullCharge = ose::HourlyAnalysis().analyzeYear(p);
    QVERIFY(fullCharge.value("autoconsoYear").toDouble() > noCharge.value("autoconsoYear").toDouble());
    p.insert("dod", 0.0);
    const QVariantMap noCapacity = ose::HourlyAnalysis().analyzeYear(p);
    QVERIFY(noCapacity.value("autoconsoYear").toDouble() <= noCharge.value("autoconsoYear").toDouble());
}

void TstCore::offgrid_rejects_invalid_battery_and_load()
{
    const QVariantMap base{{"energyMode", "fast"}, {"weatherData", demoWeather()},
                           {"ppeakValues", QVariantList{1.0}}, {"battValues", QVariantList{1.0}}};
    ose::OffgridSizing engine;
    for (const auto& test : QList<QPair<QString, QVariant>>{
             {"dod", -1.0}, {"dod", 101.0}, {"dod", QStringLiteral("abc")},
             {"dod", std::numeric_limits<double>::quiet_NaN()},
             {"battEta", -0.01}, {"battEta", 1.01},
             {"battEta", std::numeric_limits<double>::infinity()}}) {
        QVariantMap p = base;
        p.insert(test.first, test.second);
        const QVariantMap result = engine.run(p);
        QCOMPARE(result.value("ok").toBool(), false);
        QVERIFY(result.value("error").toString().contains(QStringLiteral("Batterie")));
    }
    for (double endpoint : {0.0, 1.0}) {
        QVariantMap p = base;
        p.insert("dod", endpoint * 100.0);
        p.insert("battEta", endpoint);
        QVERIFY(!engine.run(p).value("best").toMap().isEmpty());
    }
    QVariantList profile;
    for (int i = 0; i < 48; ++i) profile.append(0.0);
    QVariantMap p = base;
    p.insert("halfHourlyLoadProfile", profile);
    QVERIFY(!engine.run(p).value("best").toMap().isEmpty());
    for (const QVariant& bad : {QVariant(-1.0), QVariant(QStringLiteral("abc")),
                                QVariant(std::numeric_limits<double>::infinity()), QVariant()}) {
        QVariantList invalid = profile;
        invalid[0] = bad;
        p.insert("halfHourlyLoadProfile", invalid);
        const QVariantMap result = engine.run(p);
        QCOMPARE(result.value("ok").toBool(), false);
        QVERIFY(result.value("error").toString().contains(QStringLiteral("consommation")));
    }
    profile.removeLast();
    p.insert("halfHourlyLoadProfile", profile);
    QCOMPARE(engine.run(p).value("ok").toBool(), false);
    p.insert("halfHourlyLoadProfile", QVariantList{});
    QCOMPARE(engine.run(p).value("ok").toBool(), false);
    p.insert("halfHourlyLoadProfile", QStringLiteral("invalide"));
    QCOMPARE(engine.run(p).value("ok").toBool(), false);
    p.remove("halfHourlyLoadProfile");
    QVERIFY(!engine.run(p).value("best").toMap().isEmpty());
}

void TstCore::offgrid_respects_half_hour_timing()
{
    QVariantList ghi, dhi, temp, shade, dailyShade;
    for (int h = 0; h < 365 * 24; ++h) {
        const double irradiance = h % 24 == 12 ? 1000.0 : 0.0;
        ghi.append(irradiance); dhi.append(irradiance); temp.append(25.0);
    }
    for (int s = 0; s < 48; ++s)
        dailyShade.append(s == 24 ? 1.0 : 0.0);
    for (int m = 0; m < 12; ++m)
        shade.append(QVariant(dailyShade));
    QVariantMap p{{"lat", 0.0}, {"tilt", 0.0}, {"losses", 0.0},
                  {"dod", 100.0}, {"battEta", 1.0}, {"useElectricalShade", false},
                  {"ppeakValues", QVariantList{10.0}}, {"battValues", QVariantList{0.1}},
                  {"halfHourlyKeep", shade}, {"weatherData", demoWeather()},
                  {"hourlyWeatherData", QVariantMap{{"year", 2021}, {"ghi", ghi},
                                                     {"dhi", dhi}, {"temp", temp}}}};
    for (const QString& mode : {QStringLiteral("fast"), QStringLiteral("study")}) {
        p.insert("energyMode", mode);
        const auto january = [&](int loadSlot) {
            QVariantList load;
            for (int s = 0; s < 48; ++s)
                load.append(s == loadSlot ? 1.0 : 0.0);
            p.insert("halfHourlyLoadProfile", load);
            return ose::OffgridSizing().run(p).value("best").toMap()
                .value("monthly").toList().at(0).toMap();
        };
        const QVariantMap simultaneous = january(24);
        const QVariantMap delayed = january(25);
        QCOMPARE(simultaneous.value("solarDaily"), delayed.value("solarDaily"));
        QCOMPARE(simultaneous.value("consoDaily"), delayed.value("consoDaily"));
        QVERIFY(simultaneous.value("deficit").toDouble() < delayed.value("deficit").toDouble());
        QVERIFY(simultaneous.value("deficitDays").toInt() < delayed.value("deficitDays").toInt());
    }
}

void TstCore::offgrid_study_preserves_weather_sequence()
{
    const auto weather = [](bool clustered) {
        QVariantList ghi, dhi, temp;
        for (int day = 0; day < 365; ++day) {
            const bool sunny = day < 31 && (clustered ? day < 15 : day % 2 == 0 && day < 30);
            for (int h = 0; h < 24; ++h) {
                const double radiation = sunny && h == 12 ? 1000.0 : 0.0;
                ghi.append(radiation); dhi.append(radiation); temp.append(25.0);
            }
        }
        return QVariantMap{{"year", 2021}, {"ghi", ghi}, {"dhi", dhi}, {"temp", temp}};
    };
    QVariantList load;
    for (int slot = 0; slot < 48; ++slot)
        load.append(slot == 36 ? 1.0 : 0.0);
    QVariantMap p{{"energyMode", "study"}, {"lat", 0.0}, {"tilt", 0.0},
                  {"losses", 0.0}, {"dod", 100.0}, {"battEta", 1.0},
                  {"ppeakValues", QVariantList{10.0}}, {"battValues", QVariantList{3.0}},
                  {"halfHourlyLoadProfile", load}};
    const auto january = [&](bool clustered) {
        p.insert("hourlyWeatherData", weather(clustered));
        return ose::OffgridSizing().run(p).value("best").toMap()
            .value("monthly").toList().at(0).toMap();
    };
    const QVariantMap grouped = january(true);
    const QVariantMap alternating = january(false);
    // Même irradiation mensuelle, mais les longues séquences sans soleil
    // épuisent la batterie et provoquent davantage de jours déficitaires.
    QVERIFY(std::abs(grouped.value("solarDaily").toDouble()
                     - alternating.value("solarDaily").toDouble()) <= 0.01);
    QVERIFY(grouped.value("deficitDays").toInt() > alternating.value("deficitDays").toInt());
    QVERIFY(grouped.value("deficit").toDouble() > alternating.value("deficit").toDouble());
}

void TstCore::offgrid_study_uses_weather_calendar()
{
    const auto hourly = [](int year) {
        QVariantList zero, temperature;
        const int hours = (QDate::isLeapYear(year) ? 366 : 365) * 24;
        for (int i = 0; i < hours; ++i) {
            zero.append(0.0);
            temperature.append(15.0);
        }
        return QVariantMap{{"year", year}, {"ghi", zero}, {"dhi", zero}, {"temp", temperature}};
    };
    QVariantMap p{{"energyMode", "study"}, {"dailyConsumptionWh", 8000},
                  {"ppeakValues", QVariantList{1.0}}, {"battValues", QVariantList{0.1}}};
    for (int year : {2020, 2021}) {
        p.insert("hourlyWeatherData", hourly(year));
        const QVariantMap best = ose::OffgridSizing().run(p).value("best").toMap();
        const QVariantMap february = best.value("monthly").toList().at(1).toMap();
        const int febDays = QDate::isLeapYear(year) ? 29 : 28;
        QCOMPARE(february.value("deficitDays").toInt(), febDays);
        QCOMPARE(february.value("deficit").toDouble(), 8.0 * febDays);
        QCOMPARE(best.value("deficitDays").toInt(), QDate::isLeapYear(year) ? 366 : 365);
        QCOMPARE(best.value("deficitDaysPct").toDouble(), 100.0);
    }
    // Le mode rapide conserve son année conventionnelle de 365 jours, même
    // si une météo bissextile est présente mais explicitement ignorée.
    p.insert("hourlyWeatherData", hourly(2020));
    p.insert("energyMode", "fast");
    p.insert("weatherData", demoWeather());
    p.insert("losses", 100.0);
    const QVariantMap fast = ose::OffgridSizing().run(p).value("best").toMap();
    QCOMPARE(fast.value("deficitDays").toInt(), 365);
    QCOMPARE(fast.value("monthly").toList().at(1).toMap().value("deficitDays").toInt(), 28);
}

void TstCore::offgrid_fast_temporal_shading_matches_hourly()
{
    const QVariantList weather = demoWeather();
    QVariantList row;
    for (int s = 0; s < 48; ++s)
        row.append(s % 2 ? 1.0 : -1.0);
    QVariantMap input{{"weatherData", weather}, {"energyMode", "fast"}, {"lat", 43.6},
                      {"ppeakValues", QVariantList{4.0}}, {"battValues", QVariantList{5.0}},
                      {"halfHourlyKeep", QVariantList{QVariant(row)}}, {"annualLossPct", 80}};
    const auto compareMonth = [&](const QVariantMap& p, int month) {
        const QVariantList result = ose::OffgridSizing().run(p).value("best").toMap().value("monthly").toList();
        const QVariantMap w = weather[month - 1].toMap();
        QVariantMap day = p;
        day.insert("month", month);
        day.insert("Ppeak", 4.0);
        day.insert("GHI", w.value("GHI"));
        day.insert("DHI", w.value("DHI"));
        day.insert("T_avg", w.value("T_avg", 15));
        const double expected = ose::HourlyAnalysis().analyzeMonth(day).value("pvTotal").toDouble();
        return std::abs(result[month - 1].toMap().value("solarDaily").toDouble() - expected) < 0.011;
    };
    // Les valeurs hors limites sont bornées avant la moyenne. Les mois absents
    // de la table temporelle restent non ombragés, sans repli sur la perte annuelle.
    QVERIFY(compareMonth(input, 1));
    QVERIFY(compareMonth(input, 2));
    QVERIFY(ose::OffgridSizing().run(input).value("temporalShade").toBool());

    QVariantList electricalRow;
    for (int s = 0; s < 48; ++s) electricalRow.append(0.8);
    input.insert("halfHourlyKeep", QVariantList{QVariant(electricalRow)});
    const double irradianceOnly = ose::OffgridSizing().run(input).value("best").toMap()
                                      .value("monthly").toList().first().toMap().value("solarDaily").toDouble();
    input.insert("useElectricalShade", true);
    QVERIFY(compareMonth(input, 1));
    const double electrical = ose::OffgridSizing().run(input).value("best").toMap()
                                  .value("monthly").toList().first().toMap().value("solarDaily").toDouble();
    QCOMPARE(electrical, irradianceOnly);
}

void TstCore::offgrid_fixed_battery_keeps_capacity()
{
    ose::OffgridSizing eng;
    const QVariantMap r = eng.run({{QStringLiteral("lat"), 43.6},
                                   {QStringLiteral("weatherData"), demoWeather()},
                                   {QStringLiteral("dailyConsumptionWh"), 8000},
                                   {QStringLiteral("dod"), 80},
                                   {QStringLiteral("coverageTarget"), 50},
                                   {QStringLiteral("maxDeficitDaysPct"), 100},
                                   {QStringLiteral("battKwhFixed"), 20.0}});
    const QVariantMap best = r.value(QStringLiteral("best")).toMap();
    QCOMPARE(best.value(QStringLiteral("battKwh")).toDouble(), 20.0);
    for (const QVariant& v : r.value(QStringLiteral("candidates")).toList()) {
        const QVariantMap c = v.toMap();
        QCOMPARE(c.value(QStringLiteral("battKwh")).toDouble(), 20.0);
    }
}

void TstCore::enedis_parse_monthly()
{
    ose::EnedisImport en;
    const QString csv = QStringLiteral(
        "Date;kWh\n"
        "2024-01-15;300\n2024-02-15;280\n2024-03-15;310\n2024-04-15;290\n"
        "2024-05-15;320\n2024-06-15;340\n2024-07-15;360\n2024-08-15;350\n"
        "2024-09-15;330\n2024-10-15;300\n2024-11-15;270\n2024-12-15;260\n");
    const QVariantMap r = en.parse(csv);
    QVERIFY(r.value(QStringLiteral("ok")).toBool());
    QCOMPARE(r.value(QStringLiteral("monthlyKwh")).toList().size(), 12);
    QVERIFY(r.value(QStringLiteral("annualKwh")).toInt() > 3000);
    const QVariantMap wh = en.parse(QStringLiteral("Date;Energie (Wh)\n2024-01-01 00:00;50\n2024-01-01 00:30;51\n"));
    QVERIFY(wh.value(QStringLiteral("ok")).toBool());
    QCOMPARE(wh.value(QStringLiteral("monthlyKwh")).toList().first().toDouble(), 0.101);
    QVERIFY(!en.parse(QStringLiteral("Date;Valeur\n2024-01-01;300\n")).value("ok").toBool());
    QVERIFY(!en.parse(QStringLiteral("Date;kWh;Wh\n2024-01-01;1;1000\n")).value("ok").toBool());
    const auto zero = en.parse(QStringLiteral("Date;kWh\n2024-01-01;0\n"));
    QVERIFY(zero.value("ok").toBool());
    QCOMPARE(zero.value("observedMonths").toInt(), 1);
    QCOMPARE(zero.value("annualKwh").toDouble(), 0.0);
    const QVariantMap kwh = en.parse(QStringLiteral("Date;Consommation (kWh)\n2024-01-01;600\n"));
    QCOMPARE(kwh.value(QStringLiteral("annualKwh")).toInt(), 600);
}

void TstCore::enedis_interval_coverage()
{
    ose::EnedisImport en;
    const QVariantMap partial = en.parse(QStringLiteral("Date;Energie (kWh)\n2024-01-01 12:00;1\n"));
    QVERIFY(partial.value(QStringLiteral("ok")).toBool());
    QVERIFY(!partial.value(QStringLiteral("regularIntervals")).toBool());
    QVERIFY(!partial.contains(QStringLiteral("loadDayKwh")));
    QVERIFY(!partial.value(QStringLiteral("completeYear")).toBool());

    QString hourly = QStringLiteral("Date;Energie (kWh)\n");
    for (int day = 1; day <= 2; ++day)
        for (int hour = 0; hour < 24; ++hour)
            hourly += QStringLiteral("2024-01-%1 %2:00;1\n").arg(day, 2, 10, QLatin1Char('0')).arg(hour, 2, 10, QLatin1Char('0'));
    const QVariantMap hourlyResult = en.parse(hourly);
    QVERIFY(hourlyResult.value(QStringLiteral("regularIntervals")).toBool());
    QVERIFY(!hourlyResult.value(QStringLiteral("halfHourly")).toBool());
    QCOMPARE(hourlyResult.value(QStringLiteral("loadDayKwh")).toDouble(), 15.0);
    QCOMPARE(hourlyResult.value(QStringLiteral("loadNightKwh")).toDouble(), 9.0);
    QVERIFY(!hourlyResult.value(QStringLiteral("completeYear")).toBool());
    const QVariantMap duplicate = en.parse(hourly + QStringLiteral("2024-01-01 00:00;1\n"));
    QVERIFY(!duplicate.value(QStringLiteral("regularIntervals")).toBool());
    QVERIFY(!duplicate.contains(QStringLiteral("loadDayKwh")));

    QString year = QStringLiteral("Date;Energie (kWh)\n");
    for (QDate date(2024, 1, 1); date.year() == 2024; date = date.addDays(1))
        for (int slot = 0; slot < 48; ++slot)
            year += date.toString(Qt::ISODate) + QStringLiteral(" %1:%2;0.5\n")
                .arg(slot / 2, 2, 10, QLatin1Char('0')).arg((slot % 2) * 30, 2, 10, QLatin1Char('0'));
    const QVariantMap annual = en.parse(year);
    QVERIFY(annual.value(QStringLiteral("completeYear")).toBool());
    QVERIFY(annual.value(QStringLiteral("halfHourly")).toBool());
    QCOMPARE(annual.value(QStringLiteral("observedDays")).toInt(), 366);
    QCOMPARE(annual.value(QStringLiteral("annualKwh")).toInt(), 366 * 24);
    QCOMPARE(annual.value(QStringLiteral("halfHourlyProfile")).toList().size(), 48);
    QCOMPARE(annual.value(QStringLiteral("loadDayKwh")).toDouble(), 15.0);
    QCOMPARE(annual.value(QStringLiteral("loadNightKwh")).toDouble(), 9.0);

    const QTimeZone paris("Europe/Paris");
    QVERIFY(paris.isValid());
    QString explicitOffsets = QStringLiteral("Date;kWh\n");
    const QDateTime start(QDate(2024, 1, 1), QTime(0, 0), paris);
    for (int h = 0; h < 366 * 24; ++h)
        explicitOffsets += start.addSecs(h * 3600).toString(Qt::ISODate) + QStringLiteral(";0.125\n");
    const auto dst = en.parse(explicitOffsets);
    QVERIFY2(dst.value("completeYear").toBool(), qPrintable(dst.value("error").toString()));
    QCOMPARE(dst.value("annualKwh").toDouble(), 1098.0);
    QCOMPARE(dst.value("observedMonths").toInt(), 12);
    const auto monthly = dst.value("monthlyKwh").toList();
    QCOMPARE(monthly.at(2).toDouble(), (31 * 24 - 1) * 0.125);
    QCOMPARE(monthly.at(9).toDouble(), (31 * 24 + 1) * 0.125);
}

void TstCore::layout_distribution_and_circular_azimuth()
{
    ose::LayoutRoofs roofs;
    ose::Layout3D geometry;
    const QVariantMap rotated = geometry.computeLayout({
        {QStringLiteral("roofW"), 2}, {QStringLiteral("roofD"), 10},
        {QStringLiteral("panelW"), 1}, {QStringLiteral("panelH"), 3},
        {QStringLiteral("rows"), 1}, {QStringLiteral("cols"), 1},
        {QStringLiteral("nPanels"), 1}, {QStringLiteral("tilt"), 0},
        {QStringLiteral("azimuth"), 90}});
    QVERIFY(!rotated.value(QStringLiteral("fits")).toBool());
    QVariantList list;
    for (int i = 0; i < 4; ++i)
        list.append(roofs.defaultRoof({{QStringLiteral("nPanels"), 1}}));
    const QVariantMap layout{{QStringLiteral("roofs"), list}};
    const QVariantMap distributed = roofs.distributePanels(layout, 2);
    QCOMPARE(roofs.totalPanels(distributed), 2);
    list.clear();
    list.append(roofs.defaultRoof({{QStringLiteral("nPanels"), 1}, {QStringLiteral("azimuth"), 179}}));
    list.append(roofs.defaultRoof({{QStringLiteral("nPanels"), 1}, {QStringLiteral("azimuth"), -179}}));
    const QVariantMap orientation = roofs.weightedOrientation({{QStringLiteral("roofs"), list}});
    QCOMPARE(std::abs(orientation.value(QStringLiteral("azimuth")).toDouble()), 180.0);
}

void TstCore::inverter_stringing_options()
{
    ose::InverterSizing inv;
    const QVariantMap r = inv.calcStringing(
        {{QStringLiteral("voc"), 49.5},
         {QStringLiteral("vmp"), 41.0},
         {QStringLiteral("isc"), 10.5},
         {QStringLiteral("imp"), 9.8},
         {QStringLiteral("pmax"), 400}},
        {{QStringLiteral("maxInputV"), 600},
         {QStringLiteral("mpptMinV"), 120},
         {QStringLiteral("mpptMaxV"), 550},
         {QStringLiteral("maxInputI"), 20},
         {QStringLiteral("pac"), 5},
         {QStringLiteral("mpptCount"), 2}});
    QVERIFY(r.value(QStringLiteral("maxSeries")).toInt() >= 8);
    QVERIFY(!r.value(QStringLiteral("options")).toList().isEmpty());

    QVariantMap panel{{"voc", 50.0}, {"vmp", 40.0}, {"imp", 10.0}, {"isc", 11.0},
                      {"pmax", 0}, {"wp", 400}};
    QVariantMap specs{{"maxInputV", 0}, {"maxVocInput", 600}, {"mpptMinV", 120},
                      {"mpptMaxV", 200}, {"maxInputI", 20}, {"mpptCount", 0}, {"nMppt", 2},
                      {"pac", 0}, {"pnom", 5}};
    const QVariantMap legacy = inv.calcStringing(panel, specs);
    QCOMPARE(legacy.value("minSeries").toInt(), 3);
    QCOMPARE(legacy.value("maxSeries").toInt(), 5);
    QCOMPARE(legacy.value("maxVocSeries").toInt(), 10);
    const QVariantList options = legacy.value("options").toList();
    QCOMPARE(options.size(), 6);
    QCOMPARE(options.first().toMap().value("panels").toInt(), 6);
    QCOMPARE(options.first().toMap().value("dcPowerW").toInt(), 2400);
    QCOMPARE(options.first().toMap().value("dcAcRatio").toDouble(), 0.48);
    QCOMPARE(inv.checkCompatibility(panel, specs, {}, 6).value("stringing").toMap(), legacy);

    specs.insert("mpptMinV", 201);
    const auto incompatible = inv.calcStringing(panel, specs);
    QCOMPARE(incompatible.value("minSeries").toInt(), 6);
    QCOMPARE(incompatible.value("maxSeries").toInt(), 5);
    QVERIFY(incompatible.value("options").toList().isEmpty());
    specs.insert("mpptMinV", 120);
    specs.insert("maxInputI", 9.0);
    const auto lowCurrent = inv.checkCompatibility(panel, specs, {}, 6);
    QCOMPARE(lowCurrent.value("status").toString(), QStringLiteral("danger"));
    QVERIFY(lowCurrent.value("errors").toList().first().toString().contains(QStringLiteral("Imp")));
    specs.remove("maxInputI");
    const auto missingCurrent = inv.calcStringing(panel, specs);
    QVERIFY(!missingCurrent.value("error").toString().isEmpty());
    QVERIFY(missingCurrent.value("options").toList().isEmpty());
}

void TstCore::inverter_compatibility_warns()
{
    ose::InverterSizing inv;
    const QVariantMap panel{
        {QStringLiteral("voc"), 49.5},
        {QStringLiteral("vmp"), 41.0},
        {QStringLiteral("isc"), 10.5},
        {QStringLiteral("imp"), 9.8},
        {QStringLiteral("pmax"), 450}};
    QVariantMap inverter{
        {QStringLiteral("maxInputV"), 600},
        {QStringLiteral("mpptMinV"), 120},
        {QStringLiteral("mpptMaxV"), 550},
        {QStringLiteral("maxInputI"), 20},
        {QStringLiteral("pac"), 6},
        {QStringLiteral("mpptCount"), 2},
        {QStringLiteral("type"), QStringLiteral("hybrid")}};
    const QVariantMap battery{
        {QStringLiteral("name"), QStringLiteral("Test LFP")},
        {QStringLiteral("energy_kwh"), 10},
        {QStringLiteral("voltage_min_v"), 40},
        {QStringLiteral("voltage_max_v"), 58},
        {QStringLiteral("voltage_nominal_v"), 51.2},
        {QStringLiteral("chemistry"), QStringLiteral("LFP")}};

    const QVariantMap ok = inv.checkCompatibility(panel, inverter, battery, 12, 10);
    QVERIFY(ok.value(QStringLiteral("errors")).toList().isEmpty());
    QVERIFY(ok.value(QStringLiteral("stringing")).toMap().value(QStringLiteral("options")).toList().size() > 0);

    QVariantMap hvInverter = inverter;
    hvInverter.insert(QStringLiteral("batteryMinV"), 40);
    hvInverter.insert(QStringLiteral("batteryMaxV"), 60);
    QVariantMap badBattery = battery;
    badBattery.insert(QStringLiteral("voltage_min_v"), 30);
    badBattery.insert(QStringLiteral("voltage_max_v"), 80);
    const QVariantMap bad = inv.checkCompatibility(panel, hvInverter, badBattery, 12, 10);
    QVERIFY(!bad.value(QStringLiteral("errors")).toList().isEmpty());

    QVariantMap stringInverter = inverter;
    stringInverter.insert(QStringLiteral("type"), QStringLiteral("string"));
    const QVariantMap warn = inv.checkCompatibility(panel, stringInverter, battery, 12, 10);
    QVERIFY(!warn.value(QStringLiteral("warnings")).toList().isEmpty());
}

void TstCore::pipeline_fingerprint_and_stale()
{
    ose::ProjectPipeline pipe;
    QVariantMap project{
        {QStringLiteral("name"), QStringLiteral("T")},
        {QStringLiteral("installType"), QStringLiteral("hybrid")},
        {QStringLiteral("client"), QStringLiteral("Alice")},
        {QStringLiteral("location"),
         QVariantMap{{QStringLiteral("name"), QStringLiteral("Toulouse")},
                     {QStringLiteral("lat"), 43.6},
                     {QStringLiteral("lon"), 1.4}}},
        {QStringLiteral("formState"),
         QVariantMap{{QStringLiteral("tilt"), 30},
                     {QStringLiteral("azimuth"), 0},
                     {QStringLiteral("Ppeak"), 4},
                     {QStringLiteral("systemCost"), 5000},
                     {QStringLiteral("battKwh"), 5},
                     {QStringLiteral("panelWp"), 400}}},
        {QStringLiteral("sizingResult"),
         QVariantMap{{QStringLiteral("best"),
                      QVariantMap{{QStringLiteral("Ppeak"), 4},
                                  {QStringLiteral("E_annual"), 4800},
                                  {QStringLiteral("systemCost"), 5000}}}}},
        {QStringLiteral("siteSurvey"),
         QVariantMap{{QStringLiteral("annualLossPct"), 12.5}}},
    };
    const QString fp = pipe.fingerprint(project);
    project.insert(QStringLiteral("resultsFingerprint"), fp);
    QVERIFY(!pipe.isStale(project));
    auto form = project.value(QStringLiteral("formState")).toMap();
    form.insert(QStringLiteral("tilt"), 45);
    project.insert(QStringLiteral("formState"), form);
    QVERIFY(pipe.isStale(project));

    QCOMPARE(pipe.estimatePanelCount(4, 400), 10);
}

void TstCore::pipeline_fingerprint_inputs()
{
    ose::ProjectPipeline pipe;
    QVariantMap project{
        {QStringLiteral("formState"), QVariantMap{{QStringLiteral("Ppeak"), 4},
            {QStringLiteral("systemCost"), 5000}, {QStringLiteral("costPerKwc"), 1200},
            {QStringLiteral("priceBase"), 0.25}, {QStringLiteral("injectionPrice"), 0.04}}},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("hourlyWeatherData"), QVariantMap{{QStringLiteral("source"), QStringLiteral("TMY")},
            {QStringLiteral("year"), 2020}, {QStringLiteral("ghi"), QVariantList{1, 2}}}},
        {QStringLiteral("siteSurvey"), QVariantMap{{QStringLiteral("annualLossPct"), 10},
            {QStringLiteral("points"), QVariantList{QVariantMap{{QStringLiteral("az"), 180}, {QStringLiteral("elev"), 20}}}},
            {QStringLiteral("monthlyLoss"), QVariantList{0.1, 0.2}},
            {QStringLiteral("halfHourlyKeep"), QVariantList{QVariantList{1.0, 0.5}}}}},
        {QStringLiteral("sizingResult"), QVariantMap{{QStringLiteral("best"), QVariantMap{{QStringLiteral("Ppeak"), 4}}}}},
    };
    const QString fp = pipe.fingerprint(project);
    project.insert(QStringLiteral("resultsFingerprint"), fp);
    project.insert(QStringLiteral("resultsBasis"), pipe.fingerprintParts(project));
    QVERIFY(!pipe.isStale(project));

    for (const auto& change : QList<QPair<QString, QVariant>>{
             {QStringLiteral("Ppeak"), 5}, {QStringLiteral("systemCost"), 6000},
             {QStringLiteral("costPerKwc"), 1300}, {QStringLiteral("priceBase"), 0.3},
             {QStringLiteral("injectionPrice"), 0.08}, {QStringLiteral("electricityIncreasePct"), 4.25}}) {
        QVariantMap changed = project;
        QVariantMap form = changed.value(QStringLiteral("formState")).toMap();
        form.insert(change.first, change.second);
        changed.insert(QStringLiteral("formState"), form);
        QVERIFY2(pipe.isStale(changed), qPrintable(change.first));
        const QVariantList changes = pipe.staleDiagnosis(changed).value(QStringLiteral("changes")).toList();
        QVERIFY(changes.contains(change.first == QStringLiteral("Ppeak")
                                     ? QVariant(QStringLiteral("paramètres de simulation"))
                                     : QVariant(QStringLiteral("coûts et tarifs"))));
    }

    for (const auto& change : QList<QPair<QString, QVariant>>{
             {QStringLiteral("offgridCoverageTarget"), 98},
             {QStringLiteral("maxDeficitDaysPct"), 2},
             {QStringLiteral("offgridMode"), QStringLiteral("economic")}}) {
        QVariantMap changedCriteria = project;
        QVariantMap form = changedCriteria.value(QStringLiteral("formState")).toMap();
        form.insert(change.first, change.second);
        changedCriteria.insert(QStringLiteral("formState"), form);
        QVERIFY2(pipe.isStale(changedCriteria), qPrintable(change.first));
    }

    QVariantMap changed = project;
    QVariantList weather = project.value(QStringLiteral("weatherData")).toList();
    QVariantMap month = weather.at(1).toMap();
    month.insert(QStringLiteral("DHI"), 99); // Même taille et premier GHI.
    weather[1] = month;
    changed.insert(QStringLiteral("weatherData"), weather);
    QVERIFY(pipe.isStale(changed));
    changed = project;
    QVariantMap hourly = project.value(QStringLiteral("hourlyWeatherData")).toMap();
    hourly.insert(QStringLiteral("ghi"), QVariantList{1, 3}); // Même source, année et taille.
    changed.insert(QStringLiteral("hourlyWeatherData"), hourly);
    QVERIFY(pipe.isStale(changed));
    for (const auto& change : QList<QPair<QString, QVariant>>{
             {QStringLiteral("points"), QVariantList{QVariantMap{{QStringLiteral("az"), 180}, {QStringLiteral("elev"), 25}}}},
             {QStringLiteral("monthlyLoss"), QVariantList{0.2, 0.1}},
             {QStringLiteral("halfHourlyKeep"), QVariantList{QVariantList{0.5, 1.0}}}}) {
        changed = project;
        QVariantMap site = changed.value(QStringLiteral("siteSurvey")).toMap();
        site.insert(change.first, change.second);
        changed.insert(QStringLiteral("siteSurvey"), site);
        QVERIFY2(pipe.isStale(changed), qPrintable(change.first));
    }

    // Les résultats et leur suivi ne sont jamais des entrées de l'empreinte.
    changed = project;
    changed.insert(QStringLiteral("sizingResult"), QVariantMap{{QStringLiteral("best"), 99}});
    changed.insert(QStringLiteral("gridResult"), QVariantMap{{QStringLiteral("E_annual"), 100}});
    changed.insert(QStringLiteral("offgridResult"), QVariantMap{{QStringLiteral("best"), 123}});
    changed.insert(QStringLiteral("resultsBasis"), QVariantMap{{QStringLiteral("anything"), 1}});
    QCOMPARE(pipe.fingerprint(changed), fp);
    QVERIFY(!pipe.isStale(changed));

    // Ancien schéma pour un projet vide, avant ajout de la version et des entrées.
    const QVariantMap oldParts{{QStringLiteral("installType"), QString()},
        {QStringLiteral("location"), QStringLiteral("|0.0000|0.0000")},
        {QStringLiteral("weather"), QStringLiteral("|n=0|ghi0=0.0")},
        {QStringLiteral("shade"), QStringLiteral("0.00|h=0")},
        {QStringLiteral("monthlyKwh"), QStringLiteral("[]")}, {QStringLiteral("tilt"), 0.0},
        {QStringLiteral("azimuth"), 0.0}, {QStringLiteral("panelId"), QString()},
        {QStringLiteral("panelCount"), 0}, {QStringLiteral("inverterId"), QString()},
        {QStringLiteral("batteryId"), QString()}, {QStringLiteral("battKwh"), 0.0},
        {QStringLiteral("strategy"), QString()}, {QStringLiteral("annualKwh"), 0.0},
        {QStringLiteral("energyMode"), QStringLiteral("study")},
        {QStringLiteral("hourlyWeather"), QStringLiteral("|n=0|y=0")},
        {QStringLiteral("lossTree"), QStringLiteral("{}")}};
    const QByteArray oldJson = QJsonDocument(QJsonObject::fromVariantMap(oldParts)).toJson(QJsonDocument::Compact);
    const QString oldFp = QString::fromLatin1(QCryptographicHash::hash(oldJson, QCryptographicHash::Sha1).toHex());
    QVERIFY(pipe.isStale({{QStringLiteral("resultsFingerprint"), oldFp}}));
    QVERIFY(pipe.isStale({{QStringLiteral("gridResult"), QVariantMap{}}}));
}

void TstCore::sizing_shade_reduces_energy()
{
    ose::SizingEngine eng;
    QVariantList monthly;
    for (int i = 0; i < 12; ++i)
        monthly.append(375.0);
    QVariantList loss;
    for (int i = 0; i < 12; ++i)
        loss.append(0.25);
    const QVariantMap clear = eng.run({{QStringLiteral("lat"), 43.6},
                                       {QStringLiteral("weatherData"), demoWeather()},
                                       {QStringLiteral("monthlyKwh"), monthly},
                                       {QStringLiteral("strategy"), QStringLiteral("roi")}});
    const QVariantMap shaded = eng.run({{QStringLiteral("lat"), 43.6},
                                        {QStringLiteral("weatherData"), demoWeather()},
                                        {QStringLiteral("monthlyKwh"), monthly},
                                        {QStringLiteral("strategy"), QStringLiteral("roi")},
                                        {QStringLiteral("monthlyLoss"), loss}});
    const double eClear = clear.value(QStringLiteral("best")).toMap().value(QStringLiteral("E_annual")).toDouble();
    const double eShade = shaded.value(QStringLiteral("best")).toMap().value(QStringLiteral("E_annual")).toDouble();
    QVERIFY(eShade < eClear);
    QVERIFY(shaded.value(QStringLiteral("shadeApplied")).toBool());
}

void TstCore::sizing_fast_day_night_battery_balance()
{
    QVariantList loads;
    for (int i = 0; i < 12; ++i)
        loads.append(1000.0);
    QVariantMap p{{"weatherData", demoWeather()}, {"energyMode", "fast"},
                  {"limitMode", "fixed"}, {"fixedPpeak", 3.0},
                  {"monthlyKwh", loads}, {"dayShare", 0.0},
                  {"battKwh", 0.0}, {"dod", 100.0}};
    ose::SizingEngine sizing;
    const QVariantMap noBattery = sizing.run(p).value("best").toMap();
    const double energy = noBattery.value("E_annual").toDouble();
    QVERIFY(energy > 1000);
    QCOMPARE(noBattery.value("autoconso").toInt(), 0);
    QVERIFY(std::abs(noBattery.value("injected").toDouble() - energy) < 2);

    p.insert("installType", "hybrid");
    p.insert("battKwh", 1000.0);
    p.insert("etaBatt", 0.0);
    const QVariantMap zero = sizing.run(p).value("best").toMap();
    QCOMPARE(zero.value("autoconso").toInt(), 0);
    QVERIFY(std::abs(zero.value("injected").toDouble() - energy) < 2);
    p.insert("etaBatt", 0.5);
    const QVariantMap half = sizing.run(p).value("best").toMap();
    QVERIFY(std::abs(half.value("autoconso").toDouble() - energy * 0.5) < 2);
    QCOMPARE(half.value("injected").toInt(), 0);
    p.insert("etaBatt", 1.0);
    const QVariantMap ideal = sizing.run(p).value("best").toMap();
    QVERIFY(std::abs(ideal.value("autoconso").toDouble() - energy) < 2);
    QCOMPARE(ideal.value("injected").toInt(), 0);

    p.insert("battKwh", 1.0);
    const QVariantMap limited = sizing.run(p).value("best").toMap();
    QVERIFY(limited.value("autoconso").toDouble() <= 365.0);
    QVERIFY(std::abs(limited.value("autoconso").toDouble()
                     + limited.value("injected").toDouble() - energy) < 2);
    p.remove("installType");
    p.insert("battKwh", 0.01);
    const QVariantMap small = sizing.run(p).value("best").toMap();
    QVERIFY(small.value("hybrid").toBool());
    QVERIFY(small.value("autoconso").toDouble() > 0);
    p.insert("battKwh", 0.0);
    QCOMPARE(sizing.run(p).value("best").toMap().value("autoconso"), noBattery.value("autoconso"));
    p.insert("dayShare", 1.0);
    const QVariantMap dayLoad = sizing.run(p).value("best").toMap();
    QVERIFY(std::abs(dayLoad.value("autoconso").toDouble() - energy) < 2);
}

void TstCore::sizing_monthly_load_consistency()
{
    QVariantList ghi, dhi, temp, zeroSlots;
    for (int h = 0; h < 8784; ++h) {
        ghi.append(h % 24 >= 8 && h % 24 < 17 ? 600.0 : 0.0);
        dhi.append(h % 24 >= 8 && h % 24 < 17 ? 100.0 : 0.0);
        temp.append(20.0);
        zeroSlots.append(0.0);
        zeroSlots.append(0.0);
    }
    const QVariantMap hourly{{"year", 2020}, {"ghi", ghi}, {"dhi", dhi}, {"temp", temp}};
    QVariantMap direct{{"hourlyWeatherData", hourly}, {"pvSlots", zeroSlots},
                       {"monthlyKwh", QVariantList{310.0}}, {"dailyKwh", 50.0}};
    const QVariantMap partial = ose::YearPv::analyzeStudyYear(direct);
    QVERIFY(partial.value("ok").toBool());
    QCOMPARE(partial.value("loadYear").toInt(), 310);
    const QVariantList months = partial.value("months").toList();
    QCOMPARE(months.at(0).toMap().value("load").toInt(), 310);
    QCOMPARE(months.at(1).toMap().value("load").toInt(), 0);

    ose::SizingEngine sizing;
    QVariantMap p{{"weatherData", demoWeather()}, {"hourlyWeatherData", hourly},
                  {"energyMode", "study"}, {"monthlyKwh", QVariantList{310.0}},
                  {"annualKwh", 9999.0}, {"limitMode", "fixed"}, {"fixedPpeak", 3.0}};
    const QVariantMap result = sizing.run(p);
    QCOMPARE(result.value("annualLoad").toDouble(), 310.0);
    QVariantMap expected = p;
    expected.insert("Ppeak", 3.0);
    const QVariantMap analysis = ose::YearPv::analyzeStudyYear(expected);
    QCOMPARE(result.value("best").toMap().value("autoconso"), analysis.value("autoconso"));
    QCOMPARE(result.value("best").toMap().value("injected"), analysis.value("surplusYear"));

    for (const QString mode : {QStringLiteral("fast"), QStringLiteral("study")}) {
        p.insert("energyMode", mode);
        p.insert("monthlyKwh", QVariantList{0.0, 0.0});
        const QVariantMap zero = sizing.run(p);
        QCOMPARE(zero.value("annualLoad").toDouble(), 0.0);
        QCOMPARE(zero.value("best").toMap().value("autoconso").toInt(), 0);
        p.insert("monthlyKwh", QVariantList{});
        p.insert("annualKwh", 0.0);
        const QVariantMap annualZero = sizing.run(p);
        QCOMPARE(annualZero.value("annualLoad").toDouble(), 0.0);
        QCOMPARE(annualZero.value("best").toMap().value("autoconso").toInt(), 0);
        for (const QVariant invalid : {QVariant(-1.0), QVariant(QStringLiteral("bad")),
                                       QVariant(std::numeric_limits<double>::quiet_NaN()), QVariant()}) {
            p.insert("monthlyKwh", QVariantList{invalid});
            QVERIFY(!sizing.run(p).value("ok", true).toBool());
            direct.insert("monthlyKwh", QVariantList{invalid});
            QVERIFY(!ose::YearPv::analyzeStudyYear(direct).value("ok", true).toBool());
        }
        QVariantList tooMany;
        for (int i = 0; i < 13; ++i) tooMany.append(1.0);
        p.insert("monthlyKwh", tooMany);
        QVERIFY(!sizing.run(p).value("ok", true).toBool());
        p.insert("monthlyKwh", QVariantList{});
        p.insert("annualKwh", -1.0);
        QVERIFY(!sizing.run(p).value("ok", true).toBool());
    }
}

void TstCore::sizing_hybrid_flag()
{
    ose::SizingEngine eng;
    QVariantList monthly;
    for (int i = 0; i < 12; ++i)
        monthly.append(375.0);
    const QVariantMap r = eng.run({{QStringLiteral("lat"), 43.6},
                                   {QStringLiteral("weatherData"), demoWeather()},
                                   {QStringLiteral("monthlyKwh"), monthly},
                                   {QStringLiteral("installType"), QStringLiteral("hybrid")},
                                   {QStringLiteral("battKwh"), 8},
                                   {QStringLiteral("dod"), 80},
                                   {QStringLiteral("strategy"), QStringLiteral("autoconso")}});
    QVERIFY(r.value(QStringLiteral("hybrid")).toBool());
    QVERIFY(r.value(QStringLiteral("best")).toMap().value(QStringLiteral("hybrid")).toBool());
    QVERIFY(r.value(QStringLiteral("best")).toMap().value(QStringLiteral("battKwh")).toDouble() >= 8);
}

void TstCore::offgrid_shade_increases_ppeak()
{
    ose::OffgridSizing eng;
    const QVariantMap clear = eng.run({{QStringLiteral("lat"), 43.6},
                                       {QStringLiteral("weatherData"), demoWeather()},
                                       {QStringLiteral("dailyConsumptionWh"), 8000},
                                       {QStringLiteral("coverageTarget"), 90}});
    const QVariantMap shaded = eng.run({{QStringLiteral("lat"), 43.6},
                                        {QStringLiteral("weatherData"), demoWeather()},
                                        {QStringLiteral("dailyConsumptionWh"), 8000},
                                        {QStringLiteral("coverageTarget"), 90},
                                        {QStringLiteral("annualLossPct"), 30}});
    const double p0 = clear.value(QStringLiteral("best")).toMap().value(QStringLiteral("Ppeak")).toDouble();
    const double p1 = shaded.value(QStringLiteral("best")).toMap().value(QStringLiteral("Ppeak")).toDouble();
    QVERIFY(p1 >= p0);
    QVERIFY(shaded.value(QStringLiteral("shadeApplied")).toBool());

    // Ombrage demi-heure (matin bloqué) → couverture ↓ à Ppeak/batt égaux
    QVariantList keep;
    for (int m = 0; m < 12; ++m) {
        QVariantList row;
        for (int s = 0; s < 48; ++s)
            row.append(s < 20 ? 0.2 : 1.0); // matin très ombragé
        keep.append(QVariant(row));
    }
    const QVariantMap temporal = eng.run({{QStringLiteral("lat"), 43.6},
                                          {QStringLiteral("weatherData"), demoWeather()},
                                          {QStringLiteral("dailyConsumptionWh"), 8000},
                                          {QStringLiteral("coverageTarget"), 90},
                                          {QStringLiteral("halfHourlyKeep"), keep}});
    QVERIFY(temporal.value(QStringLiteral("temporalShade")).toBool());
    const double covClear = clear.value(QStringLiteral("best")).toMap().value(QStringLiteral("coverage")).toDouble();
    // Meilleure config ombragée peut compenser en taille, mais à iso-grille max couverture
    // des candidats à 3 kWc / 20 kWh doit baisser
    auto covAt = [](const QVariantMap& r, double p, double b) {
        for (const QVariant& v : r.value(QStringLiteral("candidates")).toList()) {
            const QVariantMap c = v.toMap();
            if (std::abs(c.value(QStringLiteral("Ppeak")).toDouble() - p) < 0.01
                && std::abs(c.value(QStringLiteral("battKwh")).toDouble() - b) < 0.01)
                return c.value(QStringLiteral("coverage")).toDouble();
        }
        return -1.0;
    };
    const double c0 = covAt(clear, 3.0, 20.0);
    const double c1 = covAt(temporal, 3.0, 20.0);
    QVERIFY(c0 > 0 && c1 > 0);
    QVERIFY(c1 < c0);
    Q_UNUSED(covClear);
}

void TstCore::offgrid_heatmap_coherence_extremes()
{
    ose::OffgridSizing eng;
    // Grille absurde : micro → gigantesque
    QVariantList ppeaks{0.1, 0.5, 1, 2, 3, 5, 8, 12, 20, 40, 80};
    QVariantList batts{0.5, 1, 2, 5, 10, 15, 25, 40, 60, 100, 200};
    const QVariantMap r = eng.run({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("dayKwhPerDay"), 6},
        {QStringLiteral("nightKwhPerDay"), 4},
        {QStringLiteral("dod"), 90},
        {QStringLiteral("coverageTarget"), 95},
        {QStringLiteral("ppeakValues"), ppeaks},
        {QStringLiteral("battValues"), batts},
    });
    const QVariantList cands = r.value(QStringLiteral("candidates")).toList();
    QCOMPARE(cands.size(), ppeaks.size() * batts.size());
    QCOMPARE(r.value(QStringLiteral("loadSource")).toString(), QStringLiteral("day_night"));
    QCOMPARE(r.value(QStringLiteral("dayKwhPerDay")).toDouble(), 6.0);
    QCOMPARE(r.value(QStringLiteral("nightKwhPerDay")).toDouble(), 4.0);

    auto cov = [&](double p, double b) {
        for (const QVariant& v : cands) {
            const QVariantMap c = v.toMap();
            if (std::abs(c.value(QStringLiteral("Ppeak")).toDouble() - p) < 1e-6
                && std::abs(c.value(QStringLiteral("battKwh")).toDouble() - b) < 1e-6)
                return c.value(QStringLiteral("coverage")).toDouble();
        }
        return -1.0;
    };

    // Micro système << gros système
    QVERIFY(cov(0.1, 0.5) < 40);
    QVERIFY(cov(80, 200) >= 99.0);

    // Monotonie batterie à Ppeak fixé : plus de stock ≥ couverture
    for (const QVariant& pv : ppeaks) {
        const double p = pv.toDouble();
        double prev = -1;
        for (const QVariant& bv : batts) {
            const double cur = cov(p, bv.toDouble());
            QVERIFY(cur >= 0);
            if (prev >= 0)
                QVERIFY2(cur + 0.15 >= prev,
                         qPrintable(QString("batt mono P=%1: %2 → %3").arg(p).arg(prev).arg(cur)));
            prev = cur;
        }
    }

    // Monotonie PV à batterie fixée
    for (const QVariant& bv : batts) {
        const double b = bv.toDouble();
        double prev = -1;
        for (const QVariant& pv : ppeaks) {
            const double cur = cov(pv.toDouble(), b);
            QVERIFY(cur >= 0);
            if (prev >= 0)
                QVERIFY2(cur + 0.15 >= prev,
                         qPrintable(QString("pv mono B=%1: %2 → %3").arg(b).arg(prev).arg(cur)));
            prev = cur;
        }
    }

    // Extrême : tout en nuit → batterie critique ; tout en jour → PV suffit mieux à petite batt
    const QVariantMap nightHeavy = eng.run({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("dayKwhPerDay"), 1},
        {QStringLiteral("nightKwhPerDay"), 9},
        {QStringLiteral("dod"), 90},
        {QStringLiteral("ppeakValues"), QVariantList{5}},
        {QStringLiteral("battValues"), QVariantList{2, 20}},
    });
    const QVariantMap dayHeavy = eng.run({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("dayKwhPerDay"), 9},
        {QStringLiteral("nightKwhPerDay"), 1},
        {QStringLiteral("dod"), 90},
        {QStringLiteral("ppeakValues"), QVariantList{5}},
        {QStringLiteral("battValues"), QVariantList{2, 20}},
    });
    auto covList = [](const QVariantMap& res, double b) {
        for (const QVariant& v : res.value(QStringLiteral("candidates")).toList()) {
            const QVariantMap c = v.toMap();
            if (std::abs(c.value(QStringLiteral("battKwh")).toDouble() - b) < 1e-6)
                return c.value(QStringLiteral("coverage")).toDouble();
        }
        return -1.0;
    };
    // À 2 kWh de batterie : profil jour lourd mieux couvert que nuit lourde
    QVERIFY(covList(dayHeavy, 2) > covList(nightHeavy, 2));
    // Gain batterie plus marqué sur profil nuit
    const double gainNight = covList(nightHeavy, 20) - covList(nightHeavy, 2);
    const double gainDay = covList(dayHeavy, 20) - covList(dayHeavy, 2);
    QVERIFY(gainNight >= gainDay - 1.0);

    // Best sur grille extrême doit privilégier un coin haut (couverture élevée)
    const QVariantMap best = r.value(QStringLiteral("best")).toMap();
    QVERIFY(best.value(QStringLiteral("coverage")).toDouble() >= 95);
    QVERIFY(best.value(QStringLiteral("Ppeak")).toDouble() >= 3);
    QVERIFY(best.value(QStringLiteral("battKwh")).toDouble() >= 5);
}

void TstCore::offgrid_day_night_vs_enedis_shape()
{
    ose::OffgridSizing eng;
    // Profil Enedis synthétique : pic soir, nuit non nulle
    QVariantList profile48;
    double daySum = 0, nightSum = 0;
    for (int s = 0; s < 48; ++s) {
        const int h = s / 2;
        double v = 0.05; // base
        if (h >= 7 && h < 9)
            v = 0.25;
        if (h >= 18 && h < 22)
            v = 0.35;
        if (h >= 21 || h < 6)
            v = 0.12;
        profile48.append(v);
        if (h >= 21 || h < 6)
            nightSum += v;
        else
            daySum += v;
    }
    const QVariantMap fromEnedis = eng.run({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("halfHourlyLoadProfile"), profile48},
        {QStringLiteral("dod"), 90},
        {QStringLiteral("ppeakValues"), QVariantList{4}},
        {QStringLiteral("battValues"), QVariantList{10}},
    });
    QCOMPARE(fromEnedis.value(QStringLiteral("loadSource")).toString(),
             QStringLiteral("enedis_halfhourly"));
    QVERIFY(fromEnedis.value(QStringLiteral("nightKwhPerDay")).toDouble() > 0.5);
    QVERIFY(fromEnedis.value(QStringLiteral("dayKwhPerDay")).toDouble() > 0.5);

    const QVariantMap fromSplit = eng.run({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("dayKwhPerDay"), daySum},
        {QStringLiteral("nightKwhPerDay"), nightSum},
        {QStringLiteral("dod"), 90},
        {QStringLiteral("ppeakValues"), QVariantList{4}},
        {QStringLiteral("battValues"), QVariantList{10}},
    });
    QCOMPARE(fromSplit.value(QStringLiteral("loadSource")).toString(), QStringLiteral("day_night"));
    // Même énergie jour/nuit → couvertures du même ordre (forme un peu différente)
    const double cE = fromEnedis.value(QStringLiteral("best")).toMap().value(QStringLiteral("coverage")).toDouble();
    const double cS = fromSplit.value(QStringLiteral("best")).toMap().value(QStringLiteral("coverage")).toDouble();
    QVERIFY(std::abs(cE - cS) < 15.0);
}

void TstCore::layout3d_positions_and_shade()
{
    ose::Layout3D lay;
    const QVariantMap layout = lay.computeLayout({
        {QStringLiteral("roofW"), 10},
        {QStringLiteral("roofD"), 6},
        {QStringLiteral("nPanels"), 8},
        {QStringLiteral("rows"), 2},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    });
    QCOMPARE(layout.value(QStringLiteral("panelsPlaced")).toInt(), 8);
    QVERIFY(layout.value(QStringLiteral("positions")).toList().size() == 8);
    QVERIFY(layout.value(QStringLiteral("fits")).toBool());

    // Midi juin : azimut boussole ~180° (Sud), soleil au sud géométrique (-Z)
    const QVariantMap noonDir = lay.sunDirection(180, 60);
    QVERIFY(noonDir.value(QStringLiteral("z")).toDouble() < -0.5);
    QVERIFY(std::abs(noonDir.value(QStringLiteral("x")).toDouble()) < 0.15);
    QCOMPARE(lay.northToPv(180.0), 0.0);
    QCOMPARE(lay.pvToNorth(0.0), 180.0);
    // DirectionalLight : pitch = −elev (zenith −90, pas ≈0 qui laissait le soleil à l’horizon)
    const QVariantMap noonEuler = lay.sunLightEuler(180, 60);
    QCOMPARE(noonEuler.value(QStringLiteral("x")).toDouble(), -60.0);
    QCOMPARE(noonEuler.value(QStringLiteral("y")).toDouble(), 360.0);

    const QVariantList obstacles{
        QVariantMap{{QStringLiteral("az"), 180}, {QStringLiteral("elev"), 40}, {QStringLiteral("dist"), 8}}};
    const QVariantMap noon = lay.sampleShading(layout, obstacles, 180, 60);
    QVERIFY(noon.value(QStringLiteral("totalPanels")).toInt() == 8);

    ose::LayoutRoofs roofs;
    const QVariantMap migrated = roofs.migrate({
        {QStringLiteral("roofL"), 10},
        {QStringLiteral("roofW"), 6},
        {QStringLiteral("nPanels"), 8},
        {QStringLiteral("positions"), layout.value(QStringLiteral("positions"))},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    });
    QVERIFY(migrated.value(QStringLiteral("roofs")).toList().size() == 1);
    QVERIFY(roofs.totalPanels(migrated) == 8);

    // generateGrid lignes×colonnes → positions concrètes (yaw 0)
    const QVariantMap gridded = roofs.generateGrid(migrated, 2, 4, {}, {});
    QCOMPARE(roofs.totalPanels(gridded), 8);
    const QVariantList gpos = roofs.getActiveRoof(gridded).value(QStringLiteral("positions")).toList();
    QCOMPARE(gpos.size(), 8);
    QCOMPARE(gpos.first().toMap().value(QStringLiteral("yaw")).toDouble(), 0.0);
    const double x0 = gpos[0].toMap().value(QStringLiteral("x")).toDouble();
    const double x1 = gpos[1].toMap().value(QStringLiteral("x")).toDouble();
    const double pw = gpos[0].toMap().value(QStringLiteral("w")).toDouble();
    QVERIFY(x1 != x0);
    // Espacement centres > largeur panneau → pas d’empilement si scale 3D = m/100
    QVERIFY(std::abs(x1 - x0) > pw * 0.9);
    // Contrat anti-régression : avec #Cube=100, scale DOIT être m/100
    // sinon largeur visuelle = 100*pw ≈ 113 pour un écart ~1.16 → overlap total
    QVERIFY(100.0 * pw > std::abs(x1 - x0) * 10.0);

    ose::ShadingEngine engine;
    const QVariantMap clear = engine.computeFull({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("horizonPoints"), QVariantList{}},
        {QStringLiteral("obstacles"), QVariantList{}},
        {QStringLiteral("layout"), migrated},
    });
    QCOMPARE(clear.value(QStringLiteral("monthlyLoss")).toList().size(), 12);
    QVERIFY(clear.value(QStringLiteral("annualLossPct")).toDouble() >= 0);

    const QVariantList boxObs{
        QVariantMap{{QStringLiteral("x"), 0},
                    {QStringLiteral("y"), 0},
                    {QStringLiteral("w"), 4},
                    {QStringLiteral("d"), 4},
                    {QStringLiteral("h"), 8},
                    {QStringLiteral("type"), QStringLiteral("box")}}};
    const QVariantMap shaded = engine.computeFull({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("horizonPoints"), QVariantList{}},
        {QStringLiteral("obstacles"), boxObs},
        {QStringLiteral("layout"), migrated},
    });
    QCOMPARE(shaded.value(QStringLiteral("monthlyLoss")).toList().size(), 12);
    QVERIFY2(shaded.value(QStringLiteral("annualLossPct")).toDouble()
                 > clear.value(QStringLiteral("annualLossPct")).toDouble() + 0.5,
             qPrintable(QStringLiteral("clear=%1 shaded=%2")
                            .arg(clear.value(QStringLiteral("annualLossPct")).toDouble())
                            .arg(shaded.value(QStringLiteral("annualLossPct")).toDouble())));

    const QVariantMap scene = lay.computeSceneShading(43.6, {
        {QStringLiteral("roofW"), 10},
        {QStringLiteral("roofD"), 6},
        {QStringLiteral("nPanels"), 8},
        {QStringLiteral("rows"), 2},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    }, obstacles, demoWeather());
    QCOMPARE(scene.value(QStringLiteral("monthlyLoss")).toList().size(), 12);
    QVERIFY(scene.value(QStringLiteral("annualLossPct")).toDouble() >= 0);
}

void TstCore::layout3d_gaps_and_tilts()
{
    ose::Layout3D lay;
    const double panelW = 1.13;
    const double panelH = 1.76;
    const double gapX = 0.10;
    const double gapZ = 0.25;

    // Écarts H/V indépendants
    const QVariantMap spaced = lay.computeLayout({
        {QStringLiteral("roofW"), 20},
        {QStringLiteral("roofD"), 20},
        {QStringLiteral("panelW"), panelW},
        {QStringLiteral("panelH"), panelH},
        {QStringLiteral("nPanels"), 6},
        {QStringLiteral("rows"), 2},
        {QStringLiteral("cols"), 3},
        {QStringLiteral("gapX"), gapX},
        {QStringLiteral("gapZ"), gapZ},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    });
    const QVariantList sp = spaced.value(QStringLiteral("positions")).toList();
    QCOMPARE(sp.size(), 6);
    QCOMPARE(spaced.value(QStringLiteral("gapX")).toDouble(), gapX);
    QCOMPARE(spaced.value(QStringLiteral("gapZ")).toDouble(), gapZ);
    const double dx = sp[1].toMap().value(QStringLiteral("x")).toDouble()
                      - sp[0].toMap().value(QStringLiteral("x")).toDouble();
    QVERIFY2(std::abs(dx - (panelW + gapX)) < 1e-6,
             qPrintable(QStringLiteral("dx=%1 expected=%2").arg(dx).arg(panelW + gapX)));
    // Rangée suivante = index 3 (3 cols) : pas le long du plan = panelH+gapZ
    const double a0 = sp[0].toMap().value(QStringLiteral("along")).toDouble();
    const double a3 = sp[3].toMap().value(QStringLiteral("along")).toDouble();
    QVERIFY2(std::abs((a3 - a0) - (panelH + gapZ)) < 1e-6,
             qPrintable(QStringLiteral("dAlong=%1 expected=%2").arg(a3 - a0).arg(panelH + gapZ)));

    // Tous les angles 0→90 : pas de NaN, coplanarité, pas d’empilement Y à tilt>0
    const double tilts[] = {0, 15, 30, 45, 60, 75, 89, 90};
    for (double tilt : tilts) {
        const QVariantMap layT = lay.computeLayout({
            {QStringLiteral("roofW"), 20},
            {QStringLiteral("roofD"), 20},
            {QStringLiteral("panelW"), panelW},
            {QStringLiteral("panelH"), panelH},
            {QStringLiteral("nPanels"), 9},
            {QStringLiteral("rows"), 3},
            {QStringLiteral("cols"), 3},
            {QStringLiteral("gapX"), 0.05},
            {QStringLiteral("gapZ"), 0.08},
            {QStringLiteral("tilt"), tilt},
            {QStringLiteral("azimuth"), 0},
        });
        const QVariantList pos = layT.value(QStringLiteral("positions")).toList();
        QCOMPARE(pos.size(), 9);
        const double tRad = tilt * M_PI / 180.0;
        const double cosT = std::cos(tRad);
        const double sinT = std::sin(tRad);
        for (const QVariant& v : pos) {
            const QVariantMap p = v.toMap();
            QVERIFY(!std::isnan(p.value(QStringLiteral("x")).toDouble()));
            QVERIFY(!std::isnan(p.value(QStringLiteral("y")).toDouble()));
            QVERIFY(!std::isnan(p.value(QStringLiteral("z")).toDouble()));
            const double along = p.value(QStringLiteral("along")).toDouble();
            const double y = p.value(QStringLiteral("y")).toDouble();
            const double z = p.value(QStringLiteral("z")).toDouble();
            QVERIFY2(std::abs(z - along * cosT) < 1e-5,
                     qPrintable(QStringLiteral("tilt=%1 z=%2 along*cos=%3")
                                    .arg(tilt).arg(z).arg(along * cosT)));
            // y = along*sin + clear → écart y cohérent avec sin (clear constant)
            Q_UNUSED(y);
            Q_UNUSED(sinT);
        }
        // Première vs dernière rangée (indices 0 et 6)
        const double y0 = pos[0].toMap().value(QStringLiteral("y")).toDouble();
        const double y6 = pos[6].toMap().value(QStringLiteral("y")).toDouble();
        const double z0 = pos[0].toMap().value(QStringLiteral("z")).toDouble();
        const double z6 = pos[6].toMap().value(QStringLiteral("z")).toDouble();
        if (tilt < 1e-6) {
            QVERIFY(std::abs(y6 - y0) < 1e-5); // plat : même hauteur
            QVERIFY(z6 > z0 + 0.5);
        } else if (tilt >= 89.0) {
            // Quasi-vertical : pas surtout en Y, z presque alignés
            QVERIFY2(y6 > y0 + 1.0,
                     qPrintable(QStringLiteral("tilt=%1 y0=%2 y6=%3").arg(tilt).arg(y0).arg(y6)));
            QVERIFY2(std::abs(z6 - z0) < 0.25,
                     qPrintable(QStringLiteral("tilt=%1 z0=%2 z6=%3").arg(tilt).arg(z0).arg(z6)));
        } else {
            QVERIFY(y6 > y0);
            QVERIFY(z6 > z0);
        }
    }

    // Legacy `gap` remplit gapX et gapZ
    const QVariantMap legacy = lay.computeLayout({
        {QStringLiteral("roofW"), 10},
        {QStringLiteral("roofD"), 8},
        {QStringLiteral("nPanels"), 4},
        {QStringLiteral("rows"), 2},
        {QStringLiteral("cols"), 2},
        {QStringLiteral("gap"), 0.07},
        {QStringLiteral("tilt"), 20},
    });
    QCOMPARE(legacy.value(QStringLiteral("gapX")).toDouble(), 0.07);
    QCOMPARE(legacy.value(QStringLiteral("gapZ")).toDouble(), 0.07);

    // mountHeight = dégagement bord bas / sol
    const double mountH = 0.45;
    const QVariantMap raised = lay.computeLayout({
        {QStringLiteral("roofW"), 12},
        {QStringLiteral("roofD"), 10},
        {QStringLiteral("panelW"), panelW},
        {QStringLiteral("panelH"), panelH},
        {QStringLiteral("nPanels"), 2},
        {QStringLiteral("rows"), 2},
        {QStringLiteral("cols"), 1},
        {QStringLiteral("gapZ"), 0.1},
        {QStringLiteral("mountHeight"), mountH},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    });
    QCOMPARE(raised.value(QStringLiteral("mountHeight")).toDouble(), mountH);
    const QVariantList rp = raised.value(QStringLiteral("positions")).toList();
    QCOMPARE(rp.size(), 2);
    const double tiltR = 30.0 * M_PI / 180.0;
    const double y0 = rp[0].toMap().value(QStringLiteral("y")).toDouble();
    const double along0 = rp[0].toMap().value(QStringLiteral("along")).toDouble();
    const double bottomY = y0 - (panelH / 2.0) * std::sin(tiltR);
    QVERIFY2(std::abs(bottomY - mountH) < 1e-5,
             qPrintable(QStringLiteral("bottomY=%1 mount=%2 along=%3")
                            .arg(bottomY)
                            .arg(mountH)
                            .arg(along0)));
}

void TstCore::layout3d_world_raycast_shade()
{
    ose::Layout3D lay;
    ose::LayoutRoofs roofs;
    ose::ShadingEngine eng;
    ose::SiteShade site;

    // Soleil unique : DirectionalLight euler cohérent avec sunDirection
    const QVariantMap dir = lay.sunDirection(180, 45); // Sud géo, 45°
    QVERIFY(dir.value(QStringLiteral("z")).toDouble() < -0.4);
    QVERIFY(dir.value(QStringLiteral("y")).toDouble() > 0.5);
    const QVariantMap eu = lay.sunLightEuler(180, 45);
    QCOMPARE(eu.value(QStringLiteral("x")).toDouble(), -45.0);
    QCOMPARE(eu.value(QStringLiteral("y")).toDouble(), 360.0);

    // Normale panneau tilt 30°, azimut toiture 0 (Sud) : composante −Z
    // Mesh monde après buildWorldShadeMesh
    QVariantMap layout = roofs.generateGrid(roofs.migrate({}), 2, 3, {
        {QStringLiteral("roofW"), 12},
        {QStringLiteral("roofD"), 10},
        {QStringLiteral("panelW"), 1.13},
        {QStringLiteral("panelH"), 1.76},
        {QStringLiteral("gapX"), 0.05},
        {QStringLiteral("gapZ"), 0.05},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    }, {});
    QCOMPARE(roofs.totalPanels(layout), 6);

    const QVariantMap mesh0 = roofs.buildWorldShadeMesh(layout, {});
    QCOMPARE(mesh0.value(QStringLiteral("panelCount")).toInt(), 6);
    const QVariantList pans0 = mesh0.value(QStringLiteral("panels")).toList();
    QVERIFY(!pans0.isEmpty());
    const QVariantMap p0 = pans0.first().toMap();
    QVERIFY(p0.value(QStringLiteral("nz")).toDouble() < -0.2); // vers le Sud
    QVERIFY(p0.value(QStringLiteral("ny")).toDouble() > 0.5);
    QCOMPARE(p0.value(QStringLiteral("corners")).toList().size(), 4);

    // Midi clair : keep élevé
    const QVariantMap noon = site.sunPos(43.6, 166, 12); // juin
    const QVariantMap clear = eng.samplePrecise(layout, {}, {}, noon.value(QStringLiteral("az")).toDouble(),
                                                noon.value(QStringLiteral("elev")).toDouble(), 0.7);
    QCOMPARE(clear.value(QStringLiteral("mode")).toString(), QStringLiteral("precise"));
    QVERIFY2(clear.value(QStringLiteral("keep")).toDouble() > 0.7,
             qPrintable(QStringLiteral("clear keep=%1").arg(clear.value(QStringLiteral("keep")).toDouble())));

    // Obstacle Est : plus d’ombre le matin que le soir
    const QString roofId = layout.value(QStringLiteral("activeId")).toString();
    const QVariantList eastObs{
        QVariantMap{{QStringLiteral("type"), QStringLiteral("box")},
                    {QStringLiteral("roofId"), roofId},
                    {QStringLiteral("x"), 14},
                    {QStringLiteral("y"), 2},
                    {QStringLiteral("w"), 2},
                    {QStringLiteral("d"), 2},
                    {QStringLiteral("h"), 8}}};
    const QVariantMap morning = site.sunPos(43.6, 166, 8);
    const QVariantMap evening = site.sunPos(43.6, 166, 16);
    const QVariantMap kAm = eng.samplePrecise(layout, eastObs, {}, morning.value(QStringLiteral("az")).toDouble(),
                                              morning.value(QStringLiteral("elev")).toDouble(), 0.7);
    const QVariantMap kPm = eng.samplePrecise(layout, eastObs, {}, evening.value(QStringLiteral("az")).toDouble(),
                                              evening.value(QStringLiteral("elev")).toDouble(), 0.7);
    QVERIFY2(kAm.value(QStringLiteral("keep")).toDouble()
                 <= kPm.value(QStringLiteral("keep")).toDouble() + 0.05,
             qPrintable(QStringLiteral("am=%1 pm=%2")
                            .arg(kAm.value(QStringLiteral("keep")).toDouble())
                            .arg(kPm.value(QStringLiteral("keep")).toDouble())));

    // Azimut toiture 90° : normale tourne (composante X)
    QVariantMap layoutE = roofs.generateGrid(roofs.migrate({}), 2, 2, {
        {QStringLiteral("roofW"), 10},
        {QStringLiteral("roofD"), 8},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 90},
    }, {});
    const QVariantMap meshE = roofs.buildWorldShadeMesh(layoutE, {});
    const QVariantMap pe = meshE.value(QStringLiteral("panels")).toList().first().toMap();
    QVERIFY2(std::abs(pe.value(QStringLiteral("nx")).toDouble()) > 0.2,
             qPrintable(QStringLiteral("nx=%1 (azimut 90 devrait tourner la normale)")
                            .arg(pe.value(QStringLiteral("nx")).toDouble())));

    // computeFull precise
    const QVariantMap full = eng.computeFull({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("horizonPoints"), QVariantList{}},
        {QStringLiteral("obstacles"), QVariantList{}},
        {QStringLiteral("layout"), layout},
        {QStringLiteral("shadeEngine"), QStringLiteral("precise")},
    });
    QCOMPARE(full.value(QStringLiteral("monthlyLoss")).toList().size(), 12);
    QCOMPARE(full.value(QStringLiteral("halfHourlyKeep")).toList().size(), 12);
    QCOMPARE(full.value(QStringLiteral("mode")).toString(), QStringLiteral("3d_raycast"));
    QCOMPARE(full.value(QStringLiteral("shadeEngine")).toString(), QStringLiteral("precise"));
    QVERIFY(full.value(QStringLiteral("annualLossPct")).toDouble() >= 0);
    QVERIFY(full.value(QStringLiteral("panelsPlaced")).toInt() == 6);
}

void TstCore::layout3d_cardinal_orientation()
{
    ose::Layout3D lay;
    ose::LayoutRoofs roofs;
    ose::ShadingEngine shade;
    for (const int azPv : {-90, 90}) {
        const double facingNorth = azPv < 0 ? 90.0 : 270.0;
        const double behindNorth = azPv < 0 ? 270.0 : 90.0;
        const QVariantMap layout = roofs.generateGrid(roofs.migrate({}), 1, 1, {
            {QStringLiteral("roofW"), 8}, {QStringLiteral("roofD"), 6},
            {QStringLiteral("tilt"), 90}, {QStringLiteral("azimuth"), azPv},
        }, {});
        const QVariantMap panel = roofs.buildWorldShadeMesh(layout, {})
                                      .value(QStringLiteral("panels")).toList().first().toMap();
        QVERIFY(panel.value(QStringLiteral("nx")).toDouble() * azPv < -89.0);
        QCOMPARE(shade.samplePrecise(layout, {}, {}, facingNorth, 20, 1.0)
                     .value(QStringLiteral("keep")).toDouble(), 1.0);
        QCOMPARE(shade.samplePrecise(layout, {}, {}, behindNorth, 20, 1.0)
                     .value(QStringLiteral("keep")).toDouble(), 0.0);

        const QVariantMap single = lay.computeLayout({
            {QStringLiteral("nPanels"), 1}, {QStringLiteral("rows"), 1},
            {QStringLiteral("tilt"), 90}, {QStringLiteral("azimuth"), azPv},
        });
        QCOMPARE(lay.sampleShading(single, {}, facingNorth, 20)
                     .value(QStringLiteral("keep")).toDouble(), 1.0);
        QCOMPARE(lay.sampleShading(single, {}, behindNorth, 20)
                     .value(QStringLiteral("keep")).toDouble(), 0.0);
        QCOMPARE(lay.sampleShading(single, {}, facingNorth, -1)
                     .value(QStringLiteral("shadedFraction")).toDouble(), 100.0);
    }

    // L'obstacle et les panneaux subissent la même rotation locale → monde.
    const QVariantMap west = roofs.generateGrid(roofs.migrate({}), 1, 1, {
        {QStringLiteral("roofW"), 8}, {QStringLiteral("roofD"), 6},
        {QStringLiteral("azimuth"), 90},
    }, {});
    const QVariantList obstacles{QVariantMap{
        {QStringLiteral("roofId"), west.value(QStringLiteral("activeId"))},
        {QStringLiteral("x"), 5}, {QStringLiteral("y"), 2},
        {QStringLiteral("w"), 1}, {QStringLiteral("d"), 1}, {QStringLiteral("h"), 1},
    }};
    const QVariantList triangle = roofs.buildWorldShadeMesh(west, obstacles)
                                      .value(QStringLiteral("obstacles")).toList().first().toMap()
                                      .value(QStringLiteral("triangles")).toList().first().toList();
    QVERIFY(std::abs(triangle.first().toList().at(2).toDouble() + 1.0) < 1e-9);

    // Rotation des centres : la deuxième colonne locale (+X) va vers −Z à +90°.
    const QVariantList positions = lay.computeLayout({
        {QStringLiteral("nPanels"), 2}, {QStringLiteral("rows"), 1},
        {QStringLiteral("cols"), 2}, {QStringLiteral("azimuth"), 90},
    }).value(QStringLiteral("positions")).toList();
    QVERIFY(positions.at(1).toMap().value(QStringLiteral("z")).toDouble()
            < positions.at(0).toMap().value(QStringLiteral("z")).toDouble());
}

void TstCore::layout_modeling_contract()
{
    ose::LayoutRoofs roofs;
    // Projet vide → au moins une toiture utilisable
    const QVariantMap empty = roofs.migrate({});
    QVERIFY(empty.value(QStringLiteral("roofs")).toList().size() >= 1);
    QVERIFY(!empty.value(QStringLiteral("activeId")).toString().isEmpty());

    // Dims catalogue (ex. module large) → grille plus large
    ose::Layout3D lay;
    const QVariantMap small = lay.computeLayout({
        {QStringLiteral("roofW"), 12},
        {QStringLiteral("roofD"), 8},
        {QStringLiteral("nPanels"), 6},
        {QStringLiteral("rows"), 2},
        {QStringLiteral("panelW"), 1.13},
        {QStringLiteral("panelH"), 1.72},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    });
    const QVariantMap large = lay.computeLayout({
        {QStringLiteral("roofW"), 12},
        {QStringLiteral("roofD"), 8},
        {QStringLiteral("nPanels"), 6},
        {QStringLiteral("rows"), 2},
        {QStringLiteral("panelW"), 2.28},
        {QStringLiteral("panelH"), 1.13},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    });
    QCOMPARE(small.value(QStringLiteral("panelsPlaced")).toInt(), 6);
    QCOMPARE(large.value(QStringLiteral("panelsPlaced")).toInt(), 6);
    // Emprise X du module large doit être plus grande
    const QVariantList sp = small.value(QStringLiteral("positions")).toList();
    const QVariantList lp = large.value(QStringLiteral("positions")).toList();
    QVERIFY(lp.first().toMap().value(QStringLiteral("w")).toDouble()
            > sp.first().toMap().value(QStringLiteral("w")).toDouble() + 0.5);

    // Contrat obstacle plan → shading (arbre sur toiture)
    const QVariantMap migrated = roofs.migrate({
        {QStringLiteral("roofW"), 10},
        {QStringLiteral("roofD"), 6},
        {QStringLiteral("nPanels"), 6},
        {QStringLiteral("positions"), small.value(QStringLiteral("positions"))},
        {QStringLiteral("panelW"), 1.13},
        {QStringLiteral("panelH"), 1.72},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
    });
    const QString roofId = migrated.value(QStringLiteral("activeId")).toString();
    const QVariantList tree{
        QVariantMap{{QStringLiteral("type"), QStringLiteral("tree")},
                    {QStringLiteral("roofId"), roofId},
                    {QStringLiteral("x"), 4},
                    {QStringLiteral("y"), 0.5},
                    {QStringLiteral("w"), 1.2},
                    {QStringLiteral("d"), 1.2},
                    {QStringLiteral("h"), 4}}};
    ose::ShadingEngine eng;
    const QVariantMap clear = eng.computeFull({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("layout"), migrated},
        {QStringLiteral("obstacles"), QVariantList{}},
    });
    const QVariantMap withTree = eng.computeFull({
        {QStringLiteral("lat"), 43.6},
        {QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("layout"), migrated},
        {QStringLiteral("obstacles"), tree},
    });
    QVERIFY2(withTree.value(QStringLiteral("annualLossPct")).toDouble()
                 >= clear.value(QStringLiteral("annualLossPct")).toDouble(),
             "tree should not reduce shade loss vs clear");
    // Pose / déplacement : updateRoof conserve id
    const QVariantMap moved = roofs.updateRoof(migrated, roofId, {
        {QStringLiteral("roofW"), 11},
    });
    QCOMPARE(moved.value(QStringLiteral("activeId")).toString(), roofId);
    QCOMPARE(roofs.getActiveRoof(moved).value(QStringLiteral("roofW")).toDouble(), 11.0);

    // buildPanelsForShading expose w/d pour le moteur d'ombre
    const QVariantMap built = roofs.buildPanelsForShading(migrated);
    QVERIFY(built.value(QStringLiteral("panels")).toList().size() >= 1);
    const QVariantMap p0 = built.value(QStringLiteral("panels")).toList().first().toMap();
    QVERIFY(p0.value(QStringLiteral("w")).toDouble() > 0.5);
    QVERIFY(p0.value(QStringLiteral("d")).toDouble() > 0.5);
}

void TstCore::synthesized_shading_panels_match_declared_count()
{
    ose::LayoutRoofs roofs;
    QVariantMap layout{{QStringLiteral("roofs"), QVariantList{roofs.defaultRoof()}}};
    // La toiture par défaut annonce 12 panneaux mais sa grille 2×4 était
    // auparavant tronquée à huit panneaux dans le maillage précis.
    for (int count : {12, 17, 3, 0}) {
        layout = roofs.distributePanels(layout, count);
        QCOMPARE(roofs.totalPanels(layout), count);
        const QVariantList fast = roofs.buildPanelsForShading(layout)
                                      .value(QStringLiteral("panels")).toList();
        const QVariantList precise = roofs.buildWorldShadeMesh(layout, {})
                                         .value(QStringLiteral("panels")).toList();
        QCOMPARE(fast.size(), count);
        QCOMPARE(precise.size(), count);
        // À azimut nul, les centres locaux des deux représentations coïncident.
        for (int i = 0; i < count; ++i) {
            const QVariantMap f = fast[i].toMap();
            const QVariantMap p = precise[i].toMap();
            QVERIFY(std::abs(f.value(QStringLiteral("x")).toDouble()
                             + f.value(QStringLiteral("w")).toDouble() / 2.0
                             - 4.0 - p.value(QStringLiteral("cx")).toDouble()) < 1e-9);
            QVERIFY(std::abs(f.value(QStringLiteral("y")).toDouble()
                             + f.value(QStringLiteral("d")).toDouble() / 2.0
                             - 3.0 - p.value(QStringLiteral("cz")).toDouble()) < 1e-9);
        }
    }

    // Un placement manuel a priorité sur nPanels et n'est jamais régénéré.
    const QVariantMap placed = roofs.generateGrid(layout, 1, 2, {}, {});
    const QVariantMap resized = roofs.distributePanels(placed, 12);
    QCOMPARE(roofs.totalPanels(resized), 2);
    QCOMPARE(roofs.getActiveRoof(resized).value(QStringLiteral("positions")).toList(),
             roofs.getActiveRoof(placed).value(QStringLiteral("positions")).toList());
    QCOMPARE(roofs.buildPanelsForShading(resized).value(QStringLiteral("panels")).toList().size(), 2);
    QCOMPARE(roofs.buildWorldShadeMesh(resized, {}).value(QStringLiteral("panels")).toList().size(), 2);
}

void TstCore::fast_shading_uses_roof_local_coordinates()
{
    ose::LayoutRoofs roofs;
    ose::ShadingEngine engine;
    for (const int roofAz : {0, 90, -90, 180}) {
        const QVariantMap roof = roofs.defaultRoof({{"id", "target"}, {"roofW", 8},
            {"roofD", 6}, {"nPanels", 1}, {"rows", 1}, {"cols", 1},
            {"tilt", 0}, {"azimuth", roofAz}});
        const QVariantMap first = roofs.defaultRoof({{"id", "first"}, {"nPanels", 1}});
        // Ajouter une toiture avant la cible introduit un décalage d'affichage
        // sceneX, sans déplacer l'obstacle local de la cible.
        const QVariantMap layout{{"activeId", "target"},
                                 {"roofs", QVariantList{first, roof}}};
        const QVariantMap placed = roofs.generateGrid(layout, 1, 1, {}, "target");
        for (const QVariantMap& geometry : {layout, placed}) {
            const QVariantList all = roofs.buildPanelsForShading(geometry).value("panels").toList();
            QCOMPARE(all.size(), 2);
            const QVariantMap target = all[1].toMap();
            QVERIFY(target.value("sceneX").toDouble() > 0);
            QCOMPARE(target.value("roofAzimuth").toInt(), roofAz);
            const QVariantList one{target};
            const QVariantList obstacle{QVariantMap{{"roofId", "target"},
                {"x", 5.0}, {"y", 2.5}, {"w", 1.0}, {"d", 1.0}, {"h", 2.0}}};
            // Est local est l'azimut géographique 90° + azimut PV toiture.
            const double towardObstacle = roofAz + 90.0;
            QCOMPARE(engine.sampleAt(one, obstacle, {}, towardObstacle, 30, 1.0)
                         .value("keep").toDouble(), 0.0);
            QCOMPARE(engine.sampleAt(one, obstacle, {}, towardObstacle + 180, 30, 1.0)
                         .value("keep").toDouble(), 1.0);
        }
    }

    // L'horizon demeure en azimut géographique, non dans le repère toiture.
    const QVariantMap rotated = roofs.defaultRoof({{"id", "r"}, {"nPanels", 1},
        {"rows", 1}, {"cols", 1}, {"tilt", 0}, {"azimuth", 90}});
    const QVariantList panels = roofs.buildPanelsForShading({{"roofs", QVariantList{rotated}}})
                                    .value("panels").toList();
    const QVariantList horizon{QVariantMap{{"az", 90}, {"elev", 0}},
                               QVariantMap{{"az", 180}, {"elev", 90}},
                               QVariantMap{{"az", 270}, {"elev", 0}}};
    QCOMPARE(engine.sampleAt(panels, {}, horizon, 180, 30, 1.0).value("keep").toDouble(), 0.0);
    QCOMPARE(engine.sampleAt(panels, {}, horizon, 90, 30, 1.0).value("keep").toDouble(), 1.0);

    QVariantMap a{{"id", "a"}, {"roofId", "r"}, {"x", 0.0}, {"y", 0.0}, {"w", 1.0}, {"d", 1.0}, {"h", 2.0}, {"row", 0}};
    QVariantMap b = a;
    b.insert("id", "b");
    b.insert("y", 2.0);
    b.insert("row", 1);
    const auto normal = engine.sampleAt({a, b}, {}, {}, 0, 30, 1.0);
    QCOMPARE(normal.value("keep").toDouble(), 0.5);
    a.insert("row", 1);
    b.insert("row", 0);
    QCOMPARE(engine.sampleAt({a, b}, {}, {}, 0, 30, 1.0), normal);
}

void TstCore::horizon_claire_30y_30min()
{
    QFile f(QStringLiteral(OSE_FIXTURES_DIR "/claire_project.json"));
    QVERIFY2(f.open(QIODevice::ReadOnly), qPrintable(f.fileName()));
    const QJsonObject claire = QJsonDocument::fromJson(f.readAll()).object();
    QVERIFY(claire.value(QStringLiteral("name")).toString().contains(QStringLiteral("Claire")));

    const QJsonObject loc = claire.value(QStringLiteral("location")).toObject();
    const QJsonObject form = claire.value(QStringLiteral("formState")).toObject();
    const QJsonObject site = claire.value(QStringLiteral("siteSurvey")).toObject();
    const QVariantList weather = claire.value(QStringLiteral("weatherData")).toArray().toVariantList();
    const QVariantList keep = site.value(QStringLiteral("halfHourlyKeep")).toArray().toVariantList();
    QVERIFY(weather.size() == 12);
    QVERIFY(keep.size() == 12);

    const double dailyWh = form.value(QStringLiteral("dailyWh")).toDouble(8000);
    const double dailyKwh = dailyWh > 50 ? dailyWh / 1000.0 : dailyWh;
    const double dayKwh = form.value(QStringLiteral("og2-load-day")).toVariant().toDouble();
    const double nightKwh = form.value(QStringLiteral("og2-load-night")).toVariant().toDouble();
    const double dayShare = ((dayKwh > 0 ? dayKwh : 6) + (nightKwh > 0 ? nightKwh : 2)) > 0
                                ? (dayKwh > 0 ? dayKwh : 6)
                                      / ((dayKwh > 0 ? dayKwh : 6) + (nightKwh > 0 ? nightKwh : 2))
                                : 0.55;
    const double lossesRaw = form.value(QStringLiteral("og2-losses")).toVariant().toDouble();
    const double losses = lossesRaw > 0 ? lossesRaw : 16.4;
    const double battRaw = form.value(QStringLiteral("og2-batt-kwh")).toVariant().toDouble();
    const double battAlt = form.value(QStringLiteral("battKwh")).toDouble(5);
    const double batt = battRaw > 0 ? battRaw : battAlt;

    ose::HorizonEngine eng;
    const QVariantMap withShade = eng.simulate({
        {QStringLiteral("lat"), loc.value(QStringLiteral("lat")).toDouble()},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("halfHourlyKeep"), keep},
        {QStringLiteral("Ppeak"), form.value(QStringLiteral("Ppeak")).toDouble(6)},
        {QStringLiteral("tilt"), form.value(QStringLiteral("tilt")).toDouble(20.1)},
        {QStringLiteral("azimuth"), form.value(QStringLiteral("azimuth")).toDouble(78.2)},
        {QStringLiteral("losses"), losses},
        {QStringLiteral("dailyKwh"), dailyKwh},
        {QStringLiteral("dayShare"), dayShare},
        {QStringLiteral("battKwh"), batt},
        {QStringLiteral("dod"), form.value(QStringLiteral("dod")).toDouble(90)},
        {QStringLiteral("years"), 30},
        {QStringLiteral("stepMin"), 30},
    });
    QVERIFY(withShade.value(QStringLiteral("ok")).toBool());
    QCOMPARE(withShade.value(QStringLiteral("years")).toInt(), 30);
    QCOMPARE(withShade.value(QStringLiteral("steps")).toLongLong(), 30LL * 365 * 48);
    QVERIFY(withShade.value(QStringLiteral("elapsedMs")).toLongLong() < 5000);
    QVERIFY(withShade.value(QStringLiteral("pvTotal")).toDouble() > 10000);
    QVERIFY(withShade.value(QStringLiteral("shadeApplied")).toBool());
    QCOMPARE(withShade.value(QStringLiteral("yearSeries")).toList().size(), 30);

    const QVariantMap noShade = eng.simulate({
        {QStringLiteral("lat"), loc.value(QStringLiteral("lat")).toDouble()},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("Ppeak"), form.value(QStringLiteral("Ppeak")).toDouble(6)},
        {QStringLiteral("tilt"), form.value(QStringLiteral("tilt")).toDouble(20.1)},
        {QStringLiteral("azimuth"), form.value(QStringLiteral("azimuth")).toDouble(78.2)},
        {QStringLiteral("losses"), losses},
        {QStringLiteral("dailyKwh"), dailyKwh},
        {QStringLiteral("dayShare"), dayShare},
        {QStringLiteral("battKwh"), batt},
        {QStringLiteral("dod"), form.value(QStringLiteral("dod")).toDouble(90)},
        {QStringLiteral("years"), 30},
        {QStringLiteral("stepMin"), 30},
    });
    QVERIFY(noShade.value(QStringLiteral("ok")).toBool());
    // Ombrage Claire (~45 % beam) doit réduire la prod sur 30 ans
    QVERIFY2(withShade.value(QStringLiteral("pvTotal")).toDouble()
                 < noShade.value(QStringLiteral("pvTotal")).toDouble() * 0.98,
             qPrintable(QStringLiteral("shade pv=%1 noShade pv=%2")
                            .arg(withShade.value(QStringLiteral("pvTotal")).toDouble())
                            .arg(noShade.value(QStringLiteral("pvTotal")).toDouble())));

    qInfo("Claire 30y: steps=%lld ms=%lld shadePv=%g noShadePv=%g coverage=%g deficitDays/y=%g",
          withShade.value(QStringLiteral("steps")).toLongLong(),
          withShade.value(QStringLiteral("elapsedMs")).toLongLong(),
          withShade.value(QStringLiteral("pvTotal")).toDouble(),
          noShade.value(QStringLiteral("pvTotal")).toDouble(),
          withShade.value(QStringLiteral("coveragePct")).toDouble(),
          withShade.value(QStringLiteral("avgDeficitDaysPerYear")).toDouble());
}

void TstCore::rexel_catalog_bundled()
{
#ifndef OSE_DATA_DIR
    QSKIP("OSE_DATA_DIR not defined");
#endif
    QFile f(QStringLiteral(OSE_DATA_DIR "/rexel_catalog/catalog.json"));
    QVERIFY2(f.open(QIODevice::ReadOnly), "catalogue Rexel introuvable");
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    QVERIFY(doc.isObject());
    const QJsonArray panels = doc.object().value(QStringLiteral("panels")).toArray();
    const QJsonArray invs = doc.object().value(QStringLiteral("inverters")).toArray();
    QVERIFY2(panels.size() >= 80, qPrintable(QStringLiteral("panels=%1").arg(panels.size())));
    QVERIFY2(invs.size() >= 200, qPrintable(QStringLiteral("inverters=%1").arg(invs.size())));
    int okP = 0;
    for (const QJsonValue& v : panels) {
        if (v.toObject().value(QStringLiteral("wp")).toDouble() > 0)
            ++okP;
    }
    QVERIFY(okP >= 80);
    int okI = 0;
    for (const QJsonValue& v : invs) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("pnom")).toDouble() > 0 || o.value(QStringLiteral("pac")).toDouble() > 0
            || o.value(QStringLiteral("type")).toString() == QLatin1String("micro"))
            ++okI;
    }
    QVERIFY2(okI >= 150, qPrintable(QStringLiteral("real inverters=%1").arg(okI)));
}

void TstCore::year_pv_loss_tree_and_slots()
{
    const QVariantMap tree = ose::YearPv::defaultLossTree(14);
    const double fTree = ose::YearPv::effectiveLossFactor({{QStringLiteral("lossTree"), tree}});
    const double fPct = ose::YearPv::effectiveLossFactor({{QStringLiteral("losses"), 14}});
    QVERIFY2(std::abs(fTree - fPct) < 1e-12,
             qPrintable(QStringLiteral("tree=%1 pct=%2").arg(fTree).arg(fPct)));
    for (double loss : {0.0, 0.05, 0.35, 1.0, 14.0, 40.0, 80.0, 100.0}) {
        const QVariantMap p{{"lossTree", ose::YearPv::defaultLossTree(loss)}, {"losses", loss}};
        QVERIFY2(std::abs(ose::YearPv::effectiveLossFactor(p) - (1.0 - loss / 100.0)) < 1e-12,
                 qPrintable(QStringLiteral("default tree loss=%1").arg(loss)));
    }

    // 48 h fixture (2 jours) — pvSlots non vides
    QVariantList ghi, dhi, temp;
    for (int i = 0; i < 48; ++i) {
        const int h = i % 24;
        const double g = (h >= 8 && h <= 17) ? 400.0 : 0.0;
        ghi.append(g);
        dhi.append(g * 0.3);
        temp.append(15.0);
    }
    const QVariantMap hourly{{QStringLiteral("ghi"), ghi},
                             {QStringLiteral("dhi"), dhi},
                             {QStringLiteral("temp"), temp},
                             {QStringLiteral("year"), 2020},
                             {QStringLiteral("lon"), 1.44}};
    const QVariantList pvSlots = ose::YearPv::buildYearPvSlots(
        hourly, {{QStringLiteral("lat"), 43.6},
                 {QStringLiteral("tilt"), 30},
                 {QStringLiteral("azimuth"), 0},
                 {QStringLiteral("losses"), 14}});
    QVERIFY(pvSlots.size() >= 48 * 2);
    double sum = 0;
    for (const QVariant& v : pvSlots)
        sum += v.toDouble();
    QVERIFY2(sum > 0.5, qPrintable(QStringLiteral("sum pvSlots=%1").arg(sum)));
}

void TstCore::year_pv_keeps_light_shade_proportional()
{
    QVariantList ghi, row;
    for (int h = 0; h < 24; ++h)
        ghi.append(h == 12 ? 800.0 : 0.0);
    for (int s = 0; s < 48; ++s)
        row.append(0.99);
    const QVariantMap hourly{{"ghi", ghi}, {"dhi", ghi}};
    QVariantMap params{{"tilt", 0.0}, {"losses", 0.0}};
    const auto clear = ose::YearPv::buildYearPvSlots(hourly, params);
    params.insert("halfHourlyKeep", QVariantList{QVariant(row)});
    params.insert("useElectricalShade", true); // Régresser le comportement des anciennes entrées.
    const auto shaded = ose::YearPv::buildYearPvSlots(hourly, params);
    QVERIFY(clear.at(24).toDouble() > 0);
    QVERIFY(std::abs(shaded.at(24).toDouble() / clear.at(24).toDouble() - 0.99) < 1e-9);
}

void TstCore::year_pv_aligns_open_meteo_intervals()
{
    QVariantList ghi, row;
    for (int h = 0; h < 24; ++h)
        ghi.append(h == 13 ? 800.0 : 0.0);
    for (int s = 0; s < 48; ++s)
        row.append(s == 25 ? 0.0 : 1.0);
    // L'irradiation datée 13:00 UTC appartient à 12:00–13:00 UTC.
    // À 7,5° E, le premier demi-créneau correspond au créneau solaire 25.
    const QVariantMap hourly{{"ghi", ghi}, {"dhi", ghi}, {"source", "open-meteo-hourly"}};
    const QVariantMap params{{"tilt", 0.0}, {"losses", 0.0}, {"lon", 7.5},
                             {"halfHourlyKeep", QVariantList{QVariant(row)}}};
    const auto pv = ose::YearPv::buildYearPvSlots(hourly, params);
    QCOMPARE(pv.at(24).toDouble(), 0.0);
    QVERIFY(pv.at(25).toDouble() > 0);
    QCOMPARE(pv.at(26).toDouble(), 0.0);
}

void TstCore::year_pv_inverter_clip_and_thermal()
{
    const QVariantMap ac = ose::YearPv::acFromDc(10.0, 5.0, 0.97);
    QVERIFY(ac.value(QStringLiteral("acKw")).toDouble() <= 5.0 + 1e-9);
    QVERIFY(ac.value(QStringLiteral("clippedKw")).toDouble() > 0);

    const double tNoct = ose::YearPv::cellTemperature(25, 800, {{QStringLiteral("noct"), 45}});
    QVERIFY(tNoct > 40 && tNoct < 55);
    const double tU = ose::YearPv::cellTemperature(
        25, 800, {{QStringLiteral("model"), QStringLiteral("uValue")},
                  {QStringLiteral("U"), 29},
                  {QStringLiteral("wind"), 1}});
    QVERIFY(tU > 40 && tU < 70);

    ose::InverterSizing inv;
    const QVariantMap ac2 = inv.acPower(3.0, 5.0, 0.97);
    QVERIFY(ac2.value(QStringLiteral("acKw")).toDouble() > 2.0);
    QVERIFY(ac2.value(QStringLiteral("clippedKw")).toDouble() < 1e-6);
}

void TstCore::year_pv_study_vs_fast_order()
{
    // 168 h (7 jours) — énergie study positive ; ordre de grandeur vs mensuel
    QVariantList ghi, dhi, temp;
    for (int i = 0; i < 168; ++i) {
        const int h = i % 24;
        const double g = (h >= 7 && h <= 18) ? 350.0 + 50.0 * std::sin((h - 7) / 11.0 * 3.14159) : 0.0;
        ghi.append(std::max(0.0, g));
        dhi.append(std::max(0.0, g) * 0.35);
        temp.append(12.0 + (h > 12 ? 8.0 : 0.0));
    }
    // Pad to ~month for buildYearPvSlots month loop (needs full year ideally)
    // Use short year pad: replicate to 8760-ish is heavy — monthlyYield needs full calendar.
    // Instead analyze with partial: buildYearPvSlots stops when hours exhausted.
    const QVariantMap hourly{{QStringLiteral("ghi"), ghi},
                             {QStringLiteral("dhi"), dhi},
                             {QStringLiteral("temp"), temp},
                             {QStringLiteral("year"), 2020},
                             {QStringLiteral("lon"), 1.44}};
    const QVariantList pvSlots = ose::YearPv::buildYearPvSlots(
        hourly, {{QStringLiteral("lat"), 43.6},
                 {QStringLiteral("tilt"), 30},
                 {QStringLiteral("azimuth"), 0},
                 {QStringLiteral("losses"), 14}});
    double e7 = 0;
    for (const QVariant& v : pvSlots)
        e7 += v.toDouble();
    // ~7 jours @ ~1 kWc → typiquement 15–40 kWh/kWc
    QVERIFY2(e7 > 5.0 && e7 < 80.0, qPrintable(QStringLiteral("e7=%1").arg(e7)));

    // L'ombrage géométrique diminue le productible.
    QVariantList keepRow;
    for (int s = 0; s < 48; ++s)
        keepRow.append(s >= 20 && s <= 30 ? 0.4 : 1.0);
    QVariantList keep;
    for (int m = 0; m < 12; ++m)
        keep.append(QVariant(keepRow));
    const QVariantList slotsShade = ose::YearPv::buildYearPvSlots(
        hourly, {{QStringLiteral("lat"), 43.6},
                 {QStringLiteral("tilt"), 30},
                 {QStringLiteral("azimuth"), 0},
                 {QStringLiteral("losses"), 14},
                 {QStringLiteral("halfHourlyKeep"), keep},
                 {QStringLiteral("useElectricalShade"), true}});
    double eShade = 0;
    for (const QVariant& v : slotsShade)
        eShade += v.toDouble();
    QVERIFY2(eShade < e7, qPrintable(QStringLiteral("eShade=%1 e7=%2").arg(eShade).arg(e7)));
}

void TstCore::year_pv_balances_report_pr()
{
    QVariantList weather;
    const double ghi[] = {60, 80, 120, 160, 200, 220, 230, 210, 170, 120, 70, 55};
    const double dhi[] = {30, 40, 55, 70, 85, 90, 95, 88, 72, 55, 35, 28};
    const double t[] = {5, 6, 9, 12, 16, 21, 24, 23, 18, 13, 8, 4};
    for (int i = 0; i < 12; ++i) {
        weather.append(QVariantMap{{QStringLiteral("GHI"), ghi[i]},
                                   {QStringLiteral("DHI"), dhi[i]},
                                   {QStringLiteral("T_avg"), t[i]},
                                   {QStringLiteral("name"), QString::number(i + 1)}});
    }
    const QVariantMap r = ose::YearPv::buildBalancesReport(
        {{QStringLiteral("lat"), 43.6},
         {QStringLiteral("tilt"), 30},
         {QStringLiteral("azimuth"), 0},
         {QStringLiteral("Ppeak"), 3},
         {QStringLiteral("weatherData"), weather},
         {QStringLiteral("losses"), 14},
         {QStringLiteral("lossTree"), ose::YearPv::defaultLossTree(14)}});
    QVERIFY(r.value(QStringLiteral("ok")).toBool());
    const QVariantMap kpi = r.value(QStringLiteral("kpi")).toMap();
    const double ey = kpi.value(QStringLiteral("E_Grid_y")).toDouble();
    const double pr = kpi.value(QStringLiteral("PR")).toDouble();
    const double ginc = kpi.value(QStringLiteral("GlobInc_y")).toDouble();
    QVERIFY2(ey > 2000 && ey < 6000, qPrintable(QStringLiteral("E_y=%1").arg(ey)));
    QVERIFY2(ginc > 1000 && ginc < 2500, qPrintable(QStringLiteral("GlobInc=%1").arg(ginc)));
    QVERIFY2(pr > 0.55 && pr < 0.95, qPrintable(QStringLiteral("PR=%1").arg(pr)));
    QCOMPARE(r.value(QStringLiteral("balancesMonthly")).toList().size(), 12);
    QVERIFY(r.value(QStringLiteral("lossDiagram")).toList().size() >= 8);
}

void TstCore::study_balance_inverter_consistency()
{
    QVariantList ghi, dhi, temp;
    for (int h = 0; h < 24 * 365; ++h) {
        ghi.append(h % 24 >= 8 && h % 24 < 17 ? 900.0 : 0.0);
        dhi.append(h % 24 >= 8 && h % 24 < 17 ? 100.0 : 0.0);
        temp.append(15.0);
    }
    const QVariantMap hourly{{"ghi", ghi}, {"dhi", dhi}, {"temp", temp}, {"year", 2021}};
    QVariantMap p{{"weatherData", demoWeather()}, {"hourlyWeatherData", hourly},
                  {"Ppeak", 3.0}, {"pacNom", 0.5}, {"etaEuro", 0.95},
                  {"useInverterModel", true}, {"losses", 14},
                  {"lossTree", ose::YearPv::defaultLossTree(14)}};
    const QVariantMap report = ose::YearPv::buildBalancesReport(p);
    const QVariantMap analysis = ose::YearPv::analyzeStudyYear(p);
    const auto kpi = report.value("kpi").toMap();
    const auto row = report.value("balancesMonthly").toList()[0].toMap();
    QVERIFY(row.value("EArray").toDouble() > row.value("E_Grid").toDouble());
    QVERIFY(std::abs(kpi.value("E_Grid_y").toDouble() - analysis.value("pvYear").toDouble()) <= 1);
    QVERIFY(std::abs(row.value("E_Grid").toDouble() - analysis.value("months").toList()[0].toMap().value("pv").toDouble()) <= 0.6);
    QVERIFY(analysis.value("clippedKwh").toDouble() > 0);
    p.insert("energyMode", "study");
    p.insert("limitMode", "fixed");
    p.insert("fixedPpeak", 3.0);
    const auto grid = ose::SolarMath().gridSystemAnnual(p);
    const auto best = ose::SizingEngine().run(p).value("best").toMap();
    const double acYear = analysis.value("pvYear").toDouble();
    QVERIFY(std::abs(grid.value("E_annual").toDouble() - acYear) <= 1);
    QVERIFY(std::abs(best.value("E_annual").toDouble() - acYear) <= 1);
    const auto gridMonth = grid.value("monthly").toList()[0].toMap();
    QVERIFY(std::abs(gridMonth.value("E_month").toDouble() - row.value("E_Grid").toDouble()) <= 0.2);
    const auto nodes = report.value("lossDiagram").toList();
    QCOMPARE(nodes.size(), 5);
    QCOMPARE(nodes[2].toMap().value("id").toString(), QStringLiteral("EffectiveArray"));
    QVERIFY(nodes[3].toMap().value("energy").toDouble() <= nodes[2].toMap().value("energy").toDouble());
    QCOMPARE(nodes[3].toMap().value("energy"), nodes[4].toMap().value("energy"));
    p.insert("useInverterModel", false);
    const auto noInv = ose::YearPv::buildBalancesReport(p).value("balancesMonthly").toList()[0].toMap();
    QCOMPARE(noInv.value("EArray"), noInv.value("E_Grid"));
    QVERIFY(noInv.value("E_Grid").toDouble() > row.value("E_Grid").toDouble());
    p.insert("energyMode", "fast");
    const auto fast = ose::YearPv::buildBalancesReport(p);
    QVERIFY(!fast.value("studyBalances").toBool());
    p.remove("hourlyWeatherData");
    QCOMPARE(fast, ose::YearPv::buildBalancesReport(p));
}

void TstCore::study_shade_and_pr_consistency()
{
    QVariantList ghi, dhi, temp, losses, load;
    for (int h = 0; h < 24 * 365; ++h) {
        ghi.append(h % 24 >= 8 && h % 24 < 17 ? 600.0 : 0.0);
        dhi.append(h % 24 >= 8 && h % 24 < 17 ? 150.0 : 0.0);
        temp.append(15.0);
    }
    for (int m = 0; m < 12; ++m) {
        losses.append(0.2);
        load.append(300.0);
    }
    const QVariantMap hourly{{QStringLiteral("ghi"), ghi}, {QStringLiteral("dhi"), dhi},
                             {QStringLiteral("temp"), temp}, {QStringLiteral("year"), 2021}};
    QVariantMap p{{QStringLiteral("lat"), 43.6}, {QStringLiteral("weatherData"), demoWeather()},
                  {QStringLiteral("hourlyWeatherData"), hourly}, {QStringLiteral("energyMode"), QStringLiteral("study")},
                  {QStringLiteral("Ppeak"), 3.0}, {QStringLiteral("monthlyKwh"), load},
                  {QStringLiteral("losses"), 14}, {QStringLiteral("limitMode"), QStringLiteral("fixed")},
                  {QStringLiteral("fixedPpeak"), 3.0}};
    const auto clear = ose::YearPv::monthlyYieldPerKwc(hourly, p);
    p.insert(QStringLiteral("monthlyLoss"), losses);
    const auto shaded = ose::YearPv::monthlyYieldPerKwc(hourly, p);
    QVERIFY(clear[0].toDouble() > 0);
    QVERIFY(std::abs(shaded[0].toDouble() / clear[0].toDouble() - 0.8) < 1e-8);
    QVariantMap smallAnnual = p;
    smallAnnual.remove(QStringLiteral("monthlyLoss"));
    smallAnnual.insert(QStringLiteral("annualLossPct"), 0.5);
    const auto smallShade = ose::YearPv::monthlyYieldPerKwc(hourly, smallAnnual);
    QVERIFY(std::abs(smallShade[0].toDouble() / clear[0].toDouble() - 0.995) < 1e-8);
    const auto grid = ose::SolarMath().gridSystemAnnual(p);
    const auto report = ose::YearPv::buildBalancesReport(p);
    const auto sizing = ose::SizingEngine().run(p).value(QStringLiteral("best")).toMap();
    const double energy = grid.value(QStringLiteral("E_annual")).toDouble();
    QVERIFY(energy > 0);
    QVERIFY(std::abs(report.value(QStringLiteral("kpi")).toMap().value(QStringLiteral("E_Grid_y")).toDouble() - energy) <= 1);
    QVERIFY(std::abs(sizing.value(QStringLiteral("E_annual")).toDouble() - energy) <= 1);
    QVERIFY(std::abs(sizing.value(QStringLiteral("PR")).toDouble() - grid.value(QStringLiteral("PR")).toDouble()) <= 0.002);

    QVariantList keep, row;
    for (int i = 0; i < 48; ++i) row.append(0.5);
    for (int m = 0; m < 12; ++m) keep.append(QVariant(row));
    p.insert(QStringLiteral("halfHourlyKeep"), keep);
    const auto temporal = ose::YearPv::monthlyYieldPerKwc(hourly, p);
    QVERIFY(std::abs(temporal[0].toDouble() / clear[0].toDouble() - 0.5) < 1e-8);

    // Horizontal : le plan reçoit exactement 0,6 × 9 kWh/m² par jour.
    // Assez froid pour rendre la perte thermique nulle ; PR = 0,86 × 0,8.
    p.remove("halfHourlyKeep");
    p.insert("tilt", 0);
    QVariantMap cold = hourly;
    for (QVariant& value : temp)
        value = -50.0;
    cold.insert("temp", temp);
    p.insert("hourlyWeatherData", cold);
    const auto hourlyGrid = ose::SolarMath().gridSystemAnnual(p);
    const auto hourlyReport = ose::YearPv::buildBalancesReport(p);
    const auto hourlySizing = ose::SizingEngine().run(p);
    const auto kpi = hourlyReport.value("kpi").toMap();
    const auto rows = hourlyReport.value("balancesMonthly").toList();
    QCOMPARE(rows.size(), 12);
    const auto january = rows.first().toMap();
    QCOMPARE(hourlyGrid.value("H_annual").toInt(), 1971);
    QCOMPARE(kpi.value("GlobInc_y").toDouble(), 1971.0);
    QCOMPARE(kpi.value("GlobEff_y").toDouble(), 1576.8);
    QCOMPARE(january.value("GlobInc").toDouble(), 167.4);
    QCOMPARE(january.value("PR").toDouble(), 0.688);
    QCOMPARE(hourlyGrid.value("PR").toDouble(), 0.688);
    QCOMPARE(kpi.value("PR").toDouble(), 0.688);
    QCOMPARE(hourlySizing.value("best").toMap().value("PR").toDouble(), 0.688);
    p.remove("weatherData");
    QCOMPARE(ose::SolarMath().gridSystemAnnual(p), hourlyGrid);
    QCOMPARE(ose::YearPv::buildBalancesReport(p), hourlyReport);
    QCOMPARE(ose::SizingEngine().run(p), hourlySizing);

    QVariantMap leap{{"year", 2020}, {"ghi", ghi + ghi.mid(0, 24)},
                     {"dhi", dhi + dhi.mid(0, 24)}, {"temp", temp + temp.mid(0, 24)}};
    p.insert("hourlyWeatherData", leap);
    // Même production par heure : le facteur de charge doit rester identique.
    const auto leapGrid = ose::SolarMath().gridSystemAnnual(p);
    QCOMPARE(leapGrid.value("H_annual").toInt(), 1976);
    QCOMPARE(leapGrid.value("CF"), hourlyGrid.value("CF"));

    // Balayage à PAC fixe : le rendement par kWc n’est pas linéaire après écrêtage.
    p.insert("hourlyWeatherData", cold);
    p.insert("limitMode", "roof");
    p.insert("roofAreaM2", 12.0);
    p.insert("panelAreaM2", 1.0);
    p.insert("panelWp", 400.0);
    p.insert("pacNom", 0.5);
    p.insert("useInverterModel", true);
    const auto candidates = ose::SizingEngine().run(p).value("candidates").toList();
    QVERIFY(candidates.size() > 10);
    QVERIFY(candidates.first().toMap().value("PR").toDouble() > candidates.last().toMap().value("PR").toDouble());
    for (const qsizetype index : {qsizetype(0), candidates.size() / 2, candidates.size() - 1}) {
        const auto candidate = candidates.at(index).toMap();
        p.insert("Ppeak", candidate.value("Ppeak"));
        const auto direct = ose::SolarMath().gridSystemAnnual(p);
        const auto balances = ose::YearPv::buildBalancesReport(p);
        QCOMPARE(candidate.value("E_annual"), direct.value("E_annual"));
        QCOMPARE(candidate.value("PR"), direct.value("PR"));
        QCOMPARE(balances.value("prBasis"), direct.value("prBasis"));
        QCOMPARE(candidate.value("prBasis"), direct.value("prBasis"));
    }

    p.insert("weatherData", demoWeather());
    p.insert("energyMode", "fast");
    p.insert("limitMode", "fixed");
    p.insert("fixedPpeak", 3.0);
    p.insert("Ppeak", 3.0);
    const auto fast = ose::SolarMath().gridSystemAnnual(p);
    const auto fastBalances = ose::YearPv::buildBalancesReport(p);
    QVERIFY(!fastBalances.value("inverterSimulated").toBool());
    QCOMPARE(fast.value("prBasis"), fastBalances.value("prBasis"));
    const auto fastCandidate = ose::SizingEngine().run(p).value("best").toMap();
    QCOMPARE(fastCandidate.value("prBasis"), fast.value("prBasis"));
    QCOMPARE(fastCandidate.value("PR"), fast.value("PR"));
    p.insert("pacNom", 20.0);
    QCOMPARE(ose::SolarMath().gridSystemAnnual(p), fast);
    QCOMPARE(ose::YearPv::buildBalancesReport(p), fastBalances);

    p.insert("Ppeak", 0.0);
    p.insert("battKwh", 2.0);
    p.insert("monthlyKwh", QVariantList{0.0, 0.125});
    const auto flows = ose::YearPv::analyzeStudyYear(p).value("energy").toMap();
    QVERIFY(std::abs(flows.value("grid").toDouble() - 0.125) < 1e-10);
    for (const char* key : {"pv", "autoconso", "surplus", "finalSoc", "batteryLoss"})
        QCOMPARE(flows.value(QLatin1String(key)).toDouble(), 0.0);
    for (const auto& invalid : QList<QVariantMap>{{{"monthlyKwh", "malformed"}},
             {{"monthlyKwh", QVariantList{-1.0}}}, {{"dayShare", 1.01}}, {{"dailyKwh", -1.0}}}) {
        QVariantMap bad = p;
        for (auto it = invalid.cbegin(); it != invalid.cend(); ++it)
            bad.insert(it.key(), it.value());
        QVERIFY(!ose::YearPv::analyzeStudyYear(bad).value("ok").toBool());
        QVERIFY(!ose::SizingEngine().run(bad).value("ok").toBool());
    }
}

void TstCore::study_high_losses_not_clamped()
{
    QVERIFY(std::abs(ose::YearPv::effectiveLossFactor({{QStringLiteral("losses"), 80}}) - 0.2) < 1e-12);
    const double defaultHigh = ose::YearPv::effectiveLossFactor({{QStringLiteral("lossTree"), ose::YearPv::defaultLossTree(80)}});
    QVERIFY(std::abs(defaultHigh - 0.2) < 1e-10);
    const double f = ose::YearPv::effectiveLossFactor({{QStringLiteral("lossTree"),
        QVariantMap{{QStringLiteral("soiling"), 50}, {QStringLiteral("mismatch"), 50}}}});
    QCOMPARE(f, 0.25);
    const auto zero = ose::SolarMath().gridSystemAnnual({{QStringLiteral("Ppeak"), 0},
                                                        {QStringLiteral("weatherData"), demoWeather()}});
    QCOMPARE(zero.value(QStringLiteral("CF")).toDouble(), 0.0);
}

void TstCore::audit_calculation_regressions()
{
    const double cold = ose::SolarMath::pvProduction(120, 1, 0, -10, QStringLiteral("crystSi"), 6, 43.6);
    const double warm = ose::SolarMath::pvProduction(120, 1, 0, 30, QStringLiteral("crystSi"), 6, 43.6);
    QVERIFY(cold > warm);
    QVERIFY(ose::SolarMath::pvProduction(120, 1, 80, 15, QStringLiteral("crystSi"), 6, 43.6) < 30);

    for (double boundary : {0.1, 0.2}) {
        const double below = ose::YearPv::acFromDc(boundary - 1e-7, 1, 1).value(QStringLiteral("acKw")).toDouble();
        const double above = ose::YearPv::acFromDc(boundary + 1e-7, 1, 1).value(QStringLiteral("acKw")).toDouble();
        QVERIFY(above >= below);
        QVERIFY(above - below < 1e-5);
    }
    QVariantList zeroWeather;
    for (int i = 0; i < 12; ++i)
        zeroWeather.append(QVariantMap{{QStringLiteral("GHI"), 0}, {QStringLiteral("DHI"), 0}});
    const auto emptySun = ose::HourlyAnalysis().analyzeYear({{QStringLiteral("dailyKwh"), 1.0},
        {QStringLiteral("battKwh"), 2.0}, {QStringLiteral("dod"), 100.0},
        {QStringLiteral("weatherData"), zeroWeather}});
    QVERIFY(emptySun.value(QStringLiteral("gridYear")).toDouble() >= 364.0);
    QVERIFY(emptySun.value(QStringLiteral("autoconsoYear")).toDouble() <= 1.0);

    ose::Finance finance;
    QVERIFY(finance.calcNPV(1000, 0) < -1000);
    QVERIFY(std::abs(finance.calcSavingsOnBill({QVariantMap{{QStringLiteral("autoconsoKwh"), 100}}}, {}) - 25.16) < 1e-8);

    QVariantList weather;
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{QStringLiteral("GHI"), 150}, {QStringLiteral("DHI"), 60}});
    const QVariantMap shading = ose::SiteShade().computeShading(43.6,
        {QVariantMap{{QStringLiteral("az"), 180}, {QStringLiteral("elev"), 90}}}, weather);
    QVERIFY(std::abs(shading.value(QStringLiteral("annualLossPct")).toDouble() - 60) < 0.2);
    QVERIFY(std::abs(shading.value(QStringLiteral("monthly")).toList()[5].toDouble() - 0.6) < 0.01);

    const QVariantMap sizing = ose::SizingEngine().run({{QStringLiteral("weatherData"), demoWeather()},
        {QStringLiteral("limitMode"), QStringLiteral("panels")}, {QStringLiteral("panelCount"), 9},
        {QStringLiteral("panelWp"), 405}, {QStringLiteral("systemCost"), 10000},
        {QStringLiteral("battKwh"), 10}}).value(QStringLiteral("best")).toMap();
    QCOMPARE(sizing.value(QStringLiteral("Ppeak")).toDouble(), 3.645);
    QCOMPARE(sizing.value(QStringLiteral("systemCost")).toInt(), 10000);

    QVariantList ghi, dhi, temp;
    for (int h = 0; h < 24 * 365; ++h) {
        ghi.append(h % 24 >= 8 && h % 24 < 17 ? 1000 : 0);
        dhi.append(h % 24 >= 8 && h % 24 < 17 ? 100 : 0);
        temp.append(15);
    }
    const QVariantMap p{{QStringLiteral("hourlyWeatherData"), QVariantMap{{QStringLiteral("ghi"), ghi},
            {QStringLiteral("dhi"), dhi}, {QStringLiteral("temp"), temp}, {QStringLiteral("year"), 2021}}},
        {QStringLiteral("Ppeak"), 3}, {QStringLiteral("useInverterModel"), true},
        {QStringLiteral("pacNom"), 0.5}, {QStringLiteral("etaEuro"), 1},
        {QStringLiteral("years"), 1}, {QStringLiteral("panelDegradation"), 0}};
    const auto study = ose::YearPv::analyzeStudyYear(p);
    const auto horizon = ose::YearPv::simulateHorizonStudy(p);
    QVERIFY(study.value(QStringLiteral("clippedKwh")).toDouble() > 0);
    QCOMPARE(study.value(QStringLiteral("pvYear")).toDouble(), horizon.value(QStringLiteral("pvTotal")).toDouble());
}

void TstCore::annual_shading_indicators_match_sources()
{
    QVariantList ghi, dhi, temp, monthlyLoss, halfKeep;
    for (int h = 0; h < 365 * 24; ++h) {
        ghi.append(h % 24 >= 8 && h % 24 < 17 ? 700 : 0);
        dhi.append(h % 24 >= 8 && h % 24 < 17 ? 150 : 0);
        temp.append(15);
    }
    for (int m = 0; m < 12; ++m) {
        monthlyLoss.append(0.5);
        QVariantList row;
        for (int s = 0; s < 48; ++s)
            row.append(0.5);
        halfKeep.append(QVariant(row));
    }
    QVariantMap p{{"hourlyWeatherData", QVariantMap{{"year", 2021}, {"ghi", ghi},
                                                     {"dhi", dhi}, {"temp", temp}}},
                  {"weatherData", demoWeather()}, {"energyMode", "study"},
                  {"Ppeak", 3}, {"years", 1}, {"panelDegradation", 0}};
    ose::SolarMath solar;
    const QVariantMap clearGrid = solar.gridSystemAnnual(p);
    const QVariantMap clearHorizon = ose::YearPv::simulateHorizonStudy(p);
    QVERIFY(!clearGrid.value("shadeApplied").toBool());
    QVERIFY(!clearHorizon.value("shadeApplied").toBool());
    const double baseGrid = clearGrid.value("E_annual").toDouble();
    const double baseHorizon = clearHorizon.value("pvTotal").toDouble();
    QVERIFY(baseGrid > 0);
    QCOMPARE(baseGrid, baseHorizon);
    for (const QVariantMap& shade : {
             QVariantMap{{"annualLossPct", 50}},
             QVariantMap{{"monthlyLoss", monthlyLoss}},
             QVariantMap{{"halfHourlyKeep", halfKeep}}}) {
        QVariantMap shaded = p;
        for (auto it = shade.cbegin(); it != shade.cend(); ++it)
            shaded.insert(it.key(), it.value());
        const QVariantMap grid = solar.gridSystemAnnual(shaded);
        const QVariantMap horizon = ose::YearPv::simulateHorizonStudy(shaded);
        QVERIFY(grid.value("shadeApplied").toBool());
        QVERIFY(horizon.value("shadeApplied").toBool());
        QVERIFY(std::abs(grid.value("E_annual").toDouble() - baseGrid * 0.5) <= 1.0);
        QVERIFY(std::abs(horizon.value("pvTotal").toDouble() - baseHorizon * 0.5) <= 1.0);
    }
    p.insert("energyMode", "fast");
    QVERIFY(!solar.gridSystemAnnual(p).value("shadeApplied").toBool());
    p.insert("annualLossPct", 25);
    QVERIFY(solar.gridSystemAnnual(p).value("shadeApplied").toBool());
}

void TstCore::loss_models_match_across_engines()
{
    QVariantList ghi, dhi, temp;
    for (int h = 0; h < 365 * 24; ++h) {
        ghi.append(h % 24 >= 8 && h % 24 < 17 ? 700 : 0);
        dhi.append(h % 24 >= 8 && h % 24 < 17 ? 150 : 0);
        temp.append(15);
    }
    const QVariantMap base{{"hourlyWeatherData", QVariantMap{{"year", 2021}, {"ghi", ghi},
                                                               {"dhi", dhi}, {"temp", temp}}},
                           {"weatherData", demoWeather()}, {"lat", 43.6}, {"Ppeak", 3},
                           {"limitMode", "fixed"}, {"fixedPpeak", 3}, {"years", 1},
                           {"panelDegradation", 0}};
    for (const QVariantMap& loss : {
             QVariantMap{{"losses", 14}},
             QVariantMap{{"losses", 14}, {"lossTree", QVariantMap{}}},
             QVariantMap{{"losses", 80}},
             QVariantMap{{"losses", 14}, {"lossTree", QVariantMap{{"soiling", 10}, {"mismatch", 20}}}}}) {
        QVariantMap p = base;
        for (auto it = loss.cbegin(); it != loss.cend(); ++it)
            p.insert(it.key(), it.value());
        p.insert("energyMode", "study");
        const double grid = ose::SolarMath().gridSystemAnnual(p).value("E_annual").toDouble();
        const double horizon = ose::YearPv::simulateHorizonStudy(p).value("pvTotal").toDouble();
        const double analysis = ose::YearPv::analyzeStudyYear(p).value("pvYear").toDouble();
        const double balances = ose::YearPv::buildBalancesReport(p).value("kpi").toMap().value("E_Grid_y").toDouble();
        const double sizing = ose::SizingEngine().run(p).value("best").toMap().value("E_annual").toDouble();
        QVERIFY(grid > 0);
        QVERIFY(std::abs(grid - horizon) <= 1);
        QVERIFY(std::abs(grid - analysis) <= 1);
        QVERIFY(std::abs(grid - balances) <= 1);
        QVERIFY(std::abs(grid - sizing) <= 1);
        p.insert("energyMode", "fast");
        const double fastGrid = ose::SolarMath().gridSystemAnnual(p).value("E_annual").toDouble();
        const double fastSizing = ose::SizingEngine().run(p).value("best").toMap().value("E_annual").toDouble();
        QVERIFY(fastGrid > 0);
        QVERIFY(std::abs(fastGrid - fastSizing) <= 1);
        // Un arbre explicite et sa perte globale équivalente doivent donner
        // la même production dans les simulations rapides journalière/annuelle.
        QVariantMap equivalent = p;
        equivalent.remove("lossTree");
        equivalent.insert("losses", (1.0 - ose::YearPv::effectiveLossFactor(p)) * 100.0);
        QCOMPARE(ose::HorizonEngine().simulate(p).value("pvTotal"),
                 ose::HorizonEngine().simulate(equivalent).value("pvTotal"));
        QCOMPARE(ose::HourlyAnalysis().analyzeYear(p).value("pvYear"),
                 ose::HourlyAnalysis().analyzeYear(equivalent).value("pvYear"));
        QCOMPARE(ose::OffgridSizing().run(p).value("best"),
                 ose::OffgridSizing().run(equivalent).value("best"));
    }
}

void TstCore::empty_loss_tree_not_zero_losses()
{
    // {} ne doit pas annuler les pertes techniques (régression Voisine PR≈0.98)
    const double fEmpty = ose::YearPv::effectiveLossFactor(
        {{QStringLiteral("lossTree"), QVariantMap{}},
         {QStringLiteral("losses"), 14}});
    const double fLegacy = ose::YearPv::effectiveLossFactor(
        {{QStringLiteral("losses"), 14}});
    QVERIFY2(std::abs(fEmpty - fLegacy) < 1e-9,
             qPrintable(QStringLiteral("fEmpty=%1 fLegacy=%2").arg(fEmpty).arg(fLegacy)));
    QVERIFY(fEmpty < 0.95);

    ose::SizingEngine eng;
    QVariantList monthly;
    for (int i = 0; i < 12; ++i)
        monthly.append(300.0);
    const QVariantMap withEmpty = eng.run(
        {{QStringLiteral("lat"), 43.6},
         {QStringLiteral("weatherData"), demoWeather()},
         {QStringLiteral("monthlyKwh"), monthly},
         {QStringLiteral("annualKwh"), 3600},
         {QStringLiteral("tilt"), 30},
         {QStringLiteral("azimuth"), 0},
         {QStringLiteral("losses"), 14},
         {QStringLiteral("lossTree"), QVariantMap{}},
         {QStringLiteral("limitMode"), QStringLiteral("fixed")},
         {QStringLiteral("fixedPpeak"), 3},
         {QStringLiteral("strategy"), QStringLiteral("roi")}});
    const double pr = withEmpty.value(QStringLiteral("best")).toMap()
                          .value(QStringLiteral("PR")).toDouble();
    QVERIFY2(pr > 0.5 && pr < 0.92,
             qPrintable(QStringLiteral("sizing PR with empty tree=%1").arg(pr)));
}

void TstCore::horizon_load_conserves_daily_kwh()
{
    ose::HorizonEngine hz;
    const double daily = 5.5;
    const double dayShare = 4.5 / 5.5; // ≠ 0.55 → ancien bug gonflait la charge
    const QVariantMap r = hz.simulate(
        {{QStringLiteral("lat"), 44.0},
         {QStringLiteral("Ppeak"), 4.4},
         {QStringLiteral("tilt"), 5.6},
         {QStringLiteral("azimuth"), -88},
         {QStringLiteral("losses"), 14},
         {QStringLiteral("dailyKwh"), daily},
         {QStringLiteral("dayShare"), dayShare},
         {QStringLiteral("years"), 1},
         {QStringLiteral("stepMin"), 30},
         {QStringLiteral("weatherData"), demoWeather()},
         {QStringLiteral("energyMode"), QStringLiteral("fast")}});
    QVERIFY(r.value(QStringLiteral("ok")).toBool() || r.contains(QStringLiteral("yearSeries"))
            || r.contains(QStringLiteral("loadTotal")));
    const QVariantList years = r.value(QStringLiteral("yearSeries")).toList();
    QVERIFY2(!years.isEmpty(), "horizon yearSeries empty");
    const double loadY = years.first().toMap().value(QStringLiteral("load")).toDouble();
    // 365 ou 366 jours selon moteur fast
    QVERIFY2(loadY > daily * 360 && loadY < daily * 370,
             qPrintable(QStringLiteral("loadY=%1 expected~%2").arg(loadY).arg(daily * 365)));
}

void TstCore::grid_applies_monthly_shade()
{
    ose::SolarMath sm;
    QVariantList loss;
    for (int i = 0; i < 12; ++i)
        loss.append(0.20);
    const QVariantMap clear = sm.gridSystemAnnual(
        {{QStringLiteral("lat"), 43.6},
         {QStringLiteral("weatherData"), demoWeather()},
         {QStringLiteral("Ppeak"), 4},
         {QStringLiteral("losses"), 14},
         {QStringLiteral("tilt"), 30},
         {QStringLiteral("azimuth"), 0},
         {QStringLiteral("systemCost"), 4800},
         {QStringLiteral("kwhPrice"), 0.25}});
    const QVariantMap shaded = sm.gridSystemAnnual(
        {{QStringLiteral("lat"), 43.6},
         {QStringLiteral("weatherData"), demoWeather()},
         {QStringLiteral("Ppeak"), 4},
         {QStringLiteral("losses"), 14},
         {QStringLiteral("tilt"), 30},
         {QStringLiteral("azimuth"), 0},
         {QStringLiteral("systemCost"), 4800},
         {QStringLiteral("kwhPrice"), 0.25},
         {QStringLiteral("monthlyLoss"), loss}});
    const double eClear = clear.value(QStringLiteral("E_annual")).toDouble();
    const double eShade = shaded.value(QStringLiteral("E_annual")).toDouble();
    QVERIFY2(eShade < eClear * 0.85,
             qPrintable(QStringLiteral("clear=%1 shaded=%2").arg(eClear).arg(eShade)));
    QVERIFY(shaded.value(QStringLiteral("shadeApplied")).toBool());
}

void TstCore::fast_shade_precedence_and_conservation()
{
    QVariantList half, monthly, nightOnly;
    for (int m = 0; m < 12; ++m) {
        QVariantList row, night;
        for (int s = 0; s < 48; ++s) {
            row.append(0.5);
            night.append((s < 10 || s >= 42) ? 0.0 : 1.0);
        }
        half.append(QVariant(row));
        nightOnly.append(QVariant(night));
        monthly.append(0.9);
    }
    QVariantMap p{{"lat", 43.6}, {"weatherData", demoWeather()}, {"Ppeak", 4.0},
                  {"losses", 14}, {"tilt", 30}, {"azimuth", 0}, {"energyMode", "fast"},
                  {"annualKwh", 4000}, {"limitMode", "fixed"}, {"fixedPpeak", 4.0},
                  {"years", 1}, {"dailyKwh", 10}};
    const QVariantMap clear = p;
    p.insert("monthlyLoss", monthly);
    p.insert("annualLossPct", 80);
    p.insert("halfHourlyKeep", half);
    ose::SolarMath solar;
    const double eg0 = solar.gridSystemAnnual(clear).value("E_annual").toDouble();
    const double eg = solar.gridSystemAnnual(p).value("E_annual").toDouble();
    QVERIFY(std::abs(eg / eg0 - 0.5) < 0.002);
    QVariantMap nightParams = clear;
    nightParams.insert("halfHourlyKeep", nightOnly);
    QVERIFY(ose::SolarMath::fastShadeFactor(nightParams, 0, 43.6, 100, 40, 30, 0) > 0.999);
    const QVariantMap balances = ose::YearPv::buildBalancesReport(p);
    const QVariantList months = balances.value("balancesMonthly").toList();
    QVERIFY(!months.isEmpty());
    QCOMPARE(months.first().toMap().value("shadeKeep").toDouble(), 0.5);
    ose::HorizonEngine horizon;
    const auto h0 = horizon.simulate(clear);
    const auto h = horizon.simulate(p);
    QVERIFY(h.value("shadeApplied").toBool());
    QVERIFY(std::abs(h.value("pvTotal").toDouble() / h0.value("pvTotal").toDouble() - 0.5) < 0.002);
    QVariantMap monthlyOnly = clear;
    monthlyOnly.insert("annualLossPct", 50);
    const auto hm = horizon.simulate(monthlyOnly);
    QVERIFY(hm.value("shadeApplied").toBool());
    QVERIFY(std::abs(hm.value("pvTotal").toDouble() / h0.value("pvTotal").toDouble() - 0.5) < 0.002);
    // Une atténuation constante de 50 % doit aussi diviser par deux la
    // production hors réseau, y compris par forte température ambiante.
    QVariantList hotWeather = demoWeather();
    for (QVariant& value : hotWeather) {
        QVariantMap w = value.toMap();
        w.insert("T_avg", 35);
        value = w;
    }
    QVariantMap offClear = clear;
    offClear.insert("weatherData", hotWeather);
    offClear.insert("ppeakValues", QVariantList{4.0});
    offClear.insert("battValues", QVariantList{5.0});
    QVariantMap offShade = offClear;
    offShade.insert("halfHourlyKeep", half);
    const QVariantList oc = ose::OffgridSizing().run(offClear).value("best").toMap().value("monthly").toList();
    const QVariantList os = ose::OffgridSizing().run(offShade).value("best").toMap().value("monthly").toList();
    QCOMPARE(oc.size(), 12);
    QCOMPARE(os.size(), 12);
    for (int i = 0; i < 12; ++i) {
        const double a = oc[i].toMap().value("solarDaily").toDouble();
        const double b = os[i].toMap().value("solarDaily").toDouble();
        QVERIFY(std::abs(b - a * 0.5) <= 0.01);
    }
    ose::HourlyAnalysis hourly;
    QVariantMap day0 = clear; day0.insert("month", 6); day0.insert("GHI", 150); day0.insert("DHI", 50);
    QVariantMap day = day0; day.insert("monthlyLoss", monthly); day.insert("annualLossPct", 50); day.insert("halfHourlyKeep", half);
    QVERIFY(std::abs(hourly.analyzeMonth(day).value("pvTotal").toDouble()
                     / hourly.analyzeMonth(day0).value("pvTotal").toDouble() - 0.5) < 0.002);
    day.remove("halfHourlyKeep"); day.remove("monthlyLoss");
    QVERIFY(std::abs(hourly.analyzeMonth(day).value("pvTotal").toDouble()
                     / hourly.analyzeMonth(day0).value("pvTotal").toDouble() - 0.5) < 0.002);
    ose::SizingEngine sizing;
    const auto s0 = sizing.run(clear).value("best").toMap();
    const auto s = sizing.run(p).value("best").toMap();
    const double es = s.value("E_annual").toDouble();
    QVERIFY(std::abs(es / s0.value("E_annual").toDouble() - 0.5) < 0.002);
    QVERIFY(std::abs(es - s.value("autoconso").toDouble() - s.value("injected").toDouble()) < 2);
}

void TstCore::shading_irradiation_weighted_aggregation()
{
    ose::ShadingEngine engine;
    QVariantList weather;
    for (int month = 0; month < 12; ++month) {
        const double ghi = 50.0 + 20.0 * month;
        const double diffuseFraction = month % 2 == 0 ? 0.2 : 0.8;
        weather.append(QVariantMap{{"GHI", ghi}, {"DHI", ghi * diffuseFraction}});
    }
    const QVariantMap options{{"lat", 44.0}, {"weatherData", weather},
                              {"shadeEngine", "fast"}};
    const QVariantMap clear = engine.computeFull(options);
    QCOMPARE(clear.value("annualLossPct").toDouble(), 0.0);
    for (const QVariant& loss : clear.value("monthlyLoss").toList())
        QCOMPARE(loss.toDouble(), 0.0);

    QVariantMap blockedOptions = options;
    blockedOptions.insert("horizonPoints", QVariantList{QVariantMap{{"az", 0}, {"elev", 90}}});
    const QVariantMap blocked = engine.computeFull(blockedOptions);
    const QVariantList monthly = blocked.value("monthlyLoss").toList();
    const QVariantList keeps = blocked.value("halfHourlyKeep").toList();
    QCOMPARE(monthly.size(), 12);
    double weightedLoss = 0, totalGhi = 0;
    for (int month = 0; month < 12; ++month) {
        const QVariantMap w = weather[month].toMap();
        const double ghi = w.value("GHI").toDouble();
        const double beamShare = (ghi - w.value("DHI").toDouble()) / ghi;
        // Horizon à 90° : direct entièrement masqué, facteur diffus 0,3625.
        const double expected = 1.0 - (1.0 - beamShare) * 0.3625;
        QVERIFY(std::abs(monthly[month].toDouble() - expected) <= 0.00051);
        QCOMPARE(keeps[month].toList().first().toDouble(), 1.0); // nuit sans irradiation
        QVERIFY(std::abs(keeps[month].toList()[24].toDouble() - (1.0 - expected)) < 1e-9);
        weightedLoss += ghi * expected;
        totalGhi += ghi;
    }
    QVERIFY(std::abs(blocked.value("annualLossPct").toDouble()
                     - 100.0 * weightedLoss / totalGhi) <= 0.051);
}

void TstCore::precise_shading_does_not_duplicate_incidence()
{
    ose::LayoutRoofs roofs;
    ose::ShadingEngine engine;
    const QVariantMap layout = roofs.generateGrid(roofs.migrate({}), 1, 1, {
        {"roofW", 8}, {"roofD", 6}, {"tilt", 90}, {"azimuth", -90},
    }, {});
    // Le soleil à l'ouest est derrière ce panneau est : l'affichage instantané
    // garde son comportement historique, mais pas la table de perte d'ombrage.
    QCOMPARE(engine.samplePrecise(layout, {}, {}, 270, 20, 1.0)
                 .value("keep").toDouble(), 0.0);
    const QVariantMap options{{"lat", 44.0}, {"layout", layout},
                              {"weatherData", demoWeather()}, {"shadeEngine", "precise"}};
    const QVariantMap clear = engine.computeFull(options);
    QCOMPARE(clear.value("panelsPlaced").toInt(), 1);
    QCOMPARE(clear.value("annualLossPct").toDouble(), 0.0);
    for (const QVariant& loss : clear.value("monthlyLoss").toList())
        QCOMPARE(loss.toDouble(), 0.0);
    for (const QVariant& row : clear.value("halfHourlyKeep").toList())
        for (const QVariant& keep : row.toList())
            QVERIFY(std::abs(keep.toDouble() - 1.0) < 1e-12);

    QVariantMap masked = options;
    masked.insert("horizonPoints", QVariantList{QVariantMap{{"az", 0}, {"elev", 90}}});
    const QVariantMap obstructed = engine.computeFull(masked);
    QVERIFY(obstructed.value("annualLossPct").toDouble() > 0);
    // En milieu d'après-midi, seul le diffus est présent sur la face est :
    // l'horizon atténue ce diffus, mais la part directe n'est pas retranchée.
    const double behindKeep = obstructed.value("halfHourlyKeep").toList()[5]
                                  .toList()[32].toDouble();
    QVERIFY(std::abs(behindKeep - 0.3625) < 1e-9);
}

void TstCore::load_day_night_follows_sunrise()
{
    // Décembre vs juin à 44°N : bien moins d'heures « jour »
    const auto jun = ose::SolarMath::sunriseSunset(44.0, 172); // ~21 juin
    const auto dec = ose::SolarMath::sunriseSunset(44.0, 355); // ~21 déc
    const double dayJun = jun.value(QStringLiteral("daylightHours")).toDouble();
    const double dayDec = dec.value(QStringLiteral("daylightHours")).toDouble();
    QVERIFY2(dayJun > 14 && dayJun < 16, qPrintable(QStringLiteral("juin=%1").arg(dayJun)));
    QVERIFY2(dayDec > 8 && dayDec < 10, qPrintable(QStringLiteral("déc=%1").arg(dayDec)));

    const QVariantList loadJun =
        ose::SolarMath::dayNightLoadProfile24(5.5, 4.5 / 5.5, 44.0, 172);
    const QVariantList loadDec =
        ose::SolarMath::dayNightLoadProfile24(5.5, 4.5 / 5.5, 44.0, 355);
    QCOMPARE(loadJun.size(), 24);
    double sumJ = 0, sumD = 0;
    for (int h = 0; h < 24; ++h) {
        sumJ += loadJun[h].toDouble();
        sumD += loadDec[h].toDouble();
    }
    QVERIFY2(std::abs(sumJ - 5.5) < 1e-6, qPrintable(QStringLiteral("sumJ=%1").arg(sumJ)));
    QVERIFY2(std::abs(sumD - 5.5) < 1e-6, qPrintable(QStringLiteral("sumD=%1").arg(sumD)));

    // Conservation jour/nuit sur les 48 demi-heures (pas sur les heures mixtes lever/coucher)
    double slotsJun[48], slotsDec[48];
    ose::SolarMath::fillDayNightLoadSlots48(slotsJun, 5.5, 4.5 / 5.5, 44.0, 172, 0.0);
    ose::SolarMath::fillDayNightLoadSlots48(slotsDec, 5.5, 4.5 / 5.5, 44.0, 355, 0.0);
    double dayEnergyJun = 0, dayEnergyDec = 0;
    int nDayJun = 0, nDayDec = 0;
    for (int s = 0; s < 48; ++s) {
        const double mid = s * 0.5 + 0.25;
        if (ose::SolarMath::isDaylightSolar(44.0, 172, mid)) {
            ++nDayJun;
            dayEnergyJun += slotsJun[s];
        }
        if (ose::SolarMath::isDaylightSolar(44.0, 355, mid)) {
            ++nDayDec;
            dayEnergyDec += slotsDec[s];
        }
    }
    QVERIFY(nDayJun > nDayDec);
    QVERIFY2(std::abs(dayEnergyJun - 4.5) < 1e-6, qPrintable(QStringLiteral("dayJ=%1").arg(dayEnergyJun)));
    QVERIFY2(std::abs(dayEnergyDec - 4.5) < 1e-6, qPrintable(QStringLiteral("dayD=%1").arg(dayEnergyDec)));
    // En décembre la conso jour est concentrée sur moins de créneaux → plus dense
    const double densJun = dayEnergyJun / std::max(1, nDayJun);
    const double densDec = dayEnergyDec / std::max(1, nDayDec);
    QVERIFY2(densDec > densJun * 1.2,
             qPrintable(QStringLiteral("densJun=%1 densDec=%2").arg(densJun).arg(densDec)));
}

QTEST_MAIN(TstCore)
#include "tst_core.moc"
