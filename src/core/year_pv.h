#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QVector>

namespace ose {

/**
 * Production annuelle slot-par-slot (30 min) depuis météo horaire réelle,
 * arbre de pertes nommé, et keep d’ombrage (géométrique ou électrique).
 */
class YearPv : public QObject {
    Q_OBJECT
public:
    explicit YearPv(QObject* parent = nullptr);

    /** Vérifie la longueur et les valeurs des trois séries pour une année civile entière.
     * Sans horodatages, la continuité et la date de départ restent à vérifier à la source. */
    static bool hasCompleteHourlyYear(const QVariantMap& hourly);
    static QVariantMap incompleteHourlyYearError();

    /** Erreur si capacité, DoD ou rendement de batterie sont physiquement invalides. */
    static QVariantMap batteryParametersError(const QVariantMap& params);

    /** Une série mensuelle partielle représente les mois manquants par zéro. */
    static QVariantMap monthlyLoadError(const QVariantList& monthly);
    static QVariantMap loadParametersError(const QVariantMap& params);

    /** Facteur multiplicatif (0–1) depuis lossTree ou losses % legacy. */
    Q_INVOKABLE static double effectiveLossFactor(const QVariantMap& params);

    /** Répartit totalLossPct (défaut 14 %) en pertes multiplicatives de même effet. */
    Q_INVOKABLE static QVariantMap defaultLossTree(double totalLossPct = 14);

    struct StudyMonth {
        double horizontal = 0;      // kWh/m²
        double diffuse = 0;         // kWh/m²
        double incident = 0;        // kWh/m² dans le plan, sans ombrage
        double shaded = 0;          // kWh/m² dans le plan après ombrage géométrique
        double temperature = 0;     // °C, moyenne des heures
        double dcYield = 0;         // kWh/kWc après pertes forfaitaires
        double acYield = 0;         // kWh/kWc après onduleur éventuel
        double acEnergy = 0;        // kWh Étude : somme directe des énergies par créneau
    };
    static QVector<StudyMonth> monthlyStudy(const QVariantMap& hourly, const QVariantMap& params);
    static QVariantList studySlotsAndMonths(const QVariantMap& hourly, const QVariantMap& params,
                                            QVector<StudyMonth>& months);

    struct FastMonth : StudyMonth {
        double shadeKeep = 1;
        double soiled = 0;
        double effective = 0;       // après ombrage, encrassement et IAM
        double afterTemperature = 0;
        double afterLid = 0;
        double afterMismatch = 0;
        double afterDcWiring = 0;
        double afterAcWiring = 0;
    };
    /** Bilan mensuel commun, sans simulation d'écrêtage ni rendement horaire. */
    static QVector<FastMonth> monthlyFast(const QVariantList& weather, const QVariantMap& params);

    /** Yield mensuel kWh/kWc : l'onduleur optionnel utilise Ppeak et pacNom. */
    Q_INVOKABLE static QVariantList monthlyYieldPerKwc(const QVariantMap& hourly,
                                                      const QVariantMap& params);

    /** Repli mensuel ou annuel, si aucune courbe temporelle n'est fournie. */
    static double monthlyShadeKeep(const QVariantList& monthlyLoss, int month0, double annualLossPct);

    /** Keep 0–1 pour mois 0–11 et slot 0–47 (30 min). */
    Q_INVOKABLE static double keepAt(const QVariantList& halfHourlyKeep, int month0, int slot);

    /**
     * Construit Float32-like list de nHours×2 slots (kWh / kWc / 30 min).
     * hourly: { ghi[], dhi[], temp[], year?, lon? }
     * params: lat, tilt, azimuth, losses|lossTree, halfHourlyKeep, monthlyLoss,
     *         annualLossPct, tech. Le keep en heure solaire prime sur l'ombrage mensuel.
     */
    Q_INVOKABLE static QVariantList buildYearPvSlots(const QVariantMap& hourly,
                                                     const QVariantMap& params);

    /**
     * Analyse année study : PV × Ppeak, charge synthétique ou profil, batterie optionnelle,
     * onduleur η + clipping optionnel. Exige une année météo complète ou des
     * slots pré-calculés couvrant l'année civile spécifiée (2020 par défaut).
     * Si monthlyKwh est fourni et non vide, les mois manquants valent zéro.
     */
    Q_INVOKABLE static QVariantMap analyzeStudyYear(const QVariantMap& params);

    /**
     * Horizon multi-années en mode study : réutilise les slots année × dégradation.
     * shadeApplied indique qu'une source d'ombrage a été fournie, y compris
     * si sa perte effective est nulle.
     */
    Q_INVOKABLE static QVariantMap simulateHorizonStudy(const QVariantMap& params);

    /** Puissance AC nominale explicite positive, sinon 90 % de la puissance du candidat. */
    static double inverterNominal(const QVariantMap& params, double peak);

    /** Onduleur : DC → AC avec η Euro (ou courbe simple) + clipping Pnom. */
    Q_INVOKABLE static QVariantMap acFromDc(double dcKw, double pacNomKw, double etaEuro = 0.97);

    /** Température cellule : NOCT classique ou modèle U / vent (study). */
    Q_INVOKABLE static double cellTemperature(double tAir, double poaWm2,
                                             const QVariantMap& thermal = {});

    /**
     * Rapport type PVsyst : balances mensuelles (GlobHor…PR), KPI Yr/Ya/Yf/Lc/Ls,
     * et lossDiagram séquentiel (énergies kWh + % relatifs).
     * params: lat,tilt,azimuth,Ppeak,weatherData,losses|lossTree,halfHourlyKeep,
     *         monthlyLoss,annualLossPct,pacNom,etaEuro,useInverterModel,thermal,tech
     * En étude, EArray est une énergie effective avant onduleur : le facteur de
     * pertes global inclut déjà les pertes AC ; ce n'est pas le DC physique au MPP.
     * En étude, GlobInc et le PR reposent sur l'irradiation horaire non ombragée ;
     * GlobEff représente l'irradiation après ombrage géométrique uniquement.
     * En étude, une météo horaire fournie doit couvrir l'année civile complète ;
     * le mode rapide l'ignore, et son absence utilise le calcul mensuel.
     */
    Q_INVOKABLE static QVariantMap buildBalancesReport(const QVariantMap& params);

private:
    static void simulateHourly(const QVariantMap& hourly, const QVariantMap& params,
                               QVariantList* pvSlots, QVector<StudyMonth>* months);
};

} // namespace ose
