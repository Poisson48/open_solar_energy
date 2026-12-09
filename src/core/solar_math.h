#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <vector>

namespace ose {

struct MonthWeather {
    QString name;
    double GHI = 0;
    double DHI = 0;
    double T_avg = 15;
};

class SolarMath : public QObject {
    Q_OBJECT
public:
    explicit SolarMath(QObject* parent = nullptr);

    static int midMonthDay(int month);
    static double declination(int dayOfYear);
    static double sunriseHourAngle(double lat, double decl);
    Q_INVOKABLE static double daylightHours(double lat, int month);
    /** Lever / coucher en heure solaire (midi = 12) pour un jour de l’année 1–365/366. */
    Q_INVOKABLE static QVariantMap sunriseSunset(double lat, int dayOfYear);
    /** true si solarHour (0–24, éventuellement fractionnaire) est entre lever et coucher. */
    Q_INVOKABLE static bool isDaylightSolar(double lat, int dayOfYear, double solarHour);
    /**
     * Profil charge 24 h : part jour sur les heures de soleil, part nuit sinon.
     * lonCorr = longitude/15 pour aligner heure locale ≈ solaire (comme le PV étude).
     */
    Q_INVOKABLE static QVariantList dayNightLoadProfile24(double dailyKwh, double dayShare,
                                                         double lat, int dayOfYear,
                                                         double lonCorr = 0);
    /** Idem en 48 créneaux de 30 min (écrit out[48]). */
    static void fillDayNightLoadSlots48(double* out48, double dailyKwh, double dayShare,
                                        double lat, int dayOfYear, double lonCorr = 0);
    Q_INVOKABLE static double extraterrestrialIrradiation(double lat, int month);
    Q_INVOKABLE static double calcRb(double lat, double tilt, double azimuth, int month);
    Q_INVOKABLE static double tiltedIrradiation(double GHI, double DHI, double lat,
                                                double tilt, double azimuth, int month,
                                                double albedo = 0.2);
    Q_INVOKABLE static double pvProduction(double Htilt, double Ppeak, double losses,
                                           double Tavg, const QString& tech = QStringLiteral("crystSi"),
                                           int month = 6, double lat = 44);
    /** Ombrage rapide : keep temporel pondéré par l'irradiance, sinon mensuel/annuel. */
    static double fastShadeFactor(const QVariantMap& params, int month0, double lat, double GHI,
                                  double DHI, double tilt, double azimuth);
    Q_INVOKABLE static double hourlyIrradiance(double lat, int month, int hour,
                                               double GHI, double DHI,
                                               double tilt = 0, double azimuth = 0);
    Q_INVOKABLE static double transposeHourlyReal(double ghiWm2, double dhiWm2, double lat,
                                                  double tilt, double azimuth, int dayOfYear,
                                                  double solarHour);

    Q_INVOKABLE QVariantMap optimalTilt(double lat, const QVariantList& weatherData,
                                        bool optimizeAzimuth = false,
                                        const QVariantMap& shade = {}) const;
    /** Douze mois ordonnés avec GHI/DHI finis et non négatifs ; température facultative. */
    static bool hasCompleteMonthlyWeather(const QVariantList& weather);
    static QVariantMap incompleteMonthlyWeatherError();
    Q_INVOKABLE QVariantMap gridSystemAnnual(const QVariantMap& params) const;
    Q_INVOKABLE QVariantList offgridSystem(const QVariantMap& params) const;
    /**
     * Heatmap tilt×azimut. shade optionnel : { monthlyLoss, annualLossPct, halfHourlyKeep }
     * — le productible tient compte du masque site (diagramme / ombrage).
     */
    Q_INVOKABLE QVariantList tiltAzimuthHeatmap(double lat, const QVariantList& weatherData,
                                                const QVariantMap& shade = {}) const;

    Q_INVOKABLE int heatmapAsync(double lat, const QVariantList& weatherData,
                                 const QVariantMap& shade = {});
    Q_INVOKABLE int optimalTiltAsync(double lat, const QVariantList& weatherData,
                                     bool optimizeAzimuth = false, const QVariantMap& shade = {});
    static std::vector<MonthWeather> weatherFromVariant(const QVariantList& list);

signals:
    void heatmapReady(int requestId, const QVariantMap& result);
    void optimalTiltReady(int requestId, const QVariantMap& result);

private:
    int m_nextHeatmapRequestId = 0;
    int m_nextOptimalTiltRequestId = 0;
};

} // namespace ose
