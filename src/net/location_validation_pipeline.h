#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

namespace ose {

class WeatherClient;
class PvgisClient;
class TerrainClient;

/**
 * Orchestration de la validation d'un lieu : enchaîne séquentiellement les
 * imports de données météo/site, en exposant une progression et le succès de
 * chaque étape. Les résultats sont agrégés puis appliqués au projet par l'UI.
 *
 * Étapes :
 *   0. Relief du site (DEM Open-Meteo)
 *   1. Météo Open-Meteo (mensuel)
 *   2. TMY horaire Open-Meteo (mode étude)
 *   3. Météo PVGIS (mensuel MRcalc)
 *   4. Comparaison PVcalc (production annuelle)
 */
class LocationValidationPipeline : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int step READ step NOTIFY stepChanged)
    Q_PROPERTY(int stepCount READ stepCount CONSTANT)
    Q_PROPERTY(QString stepName READ stepName NOTIFY stepChanged)
    Q_PROPERTY(int overallProgress READ overallProgress NOTIFY progressChanged)
    Q_PROPERTY(QVariantList stepResults READ stepResults NOTIFY stepResultsChanged)
    Q_PROPERTY(QVariantMap results READ results NOTIFY resultsChanged)

public:
    explicit LocationValidationPipeline(WeatherClient* weather, PvgisClient* pvgis,
                                        TerrainClient* terrain, QObject* parent = nullptr);

    bool busy() const { return m_busy; }
    int step() const { return m_step; }
    int stepCount() const { return kStepCount; }
    QString stepName() const { return m_stepName; }
    int overallProgress() const { return m_overallProgress; }
    QVariantList stepResults() const { return m_stepResults; }
    QVariantMap results() const { return m_results; }

    Q_INVOKABLE void start(double lat, double lon, double tilt, double azimuth,
                           double peakKw, double loss = 14);

signals:
    void busyChanged();
    void stepChanged();
    void progressChanged();
    void stepResultsChanged();
    void resultsChanged();
    /** ok = imports météo essentiels (Open-Meteo mensuel + TMY horaire) réussis. */
    void finished(bool ok, const QVariantMap& results);

private:
    void runNextStep();
    void completeStep(bool ok, const QString& message);
    void finish();
    void setBusy(bool v);
    void setProgress(int pct);
    void setStep(int idx, const QString& name);
    void buildCrossCheck();

    WeatherClient* m_weather = nullptr;
    PvgisClient* m_pvgis = nullptr;
    TerrainClient* m_terrain = nullptr;

    QMetaObject::Connection m_stepConn;

    double m_lat = 0;
    double m_lon = 0;
    double m_tilt = 30;
    double m_azimuth = 0;
    double m_peakKw = 3;
    double m_loss = 14;

    bool m_busy = false;
    int m_step = -1;
    QString m_stepName;
    int m_overallProgress = 0;
    QVariantList m_stepResults;
    QVariantMap m_results;
    bool m_monthlyOk = false;
    bool m_hourlyOk = false;

    static constexpr int kStepCount = 5;
};

} // namespace ose
