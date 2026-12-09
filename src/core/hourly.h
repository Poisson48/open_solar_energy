#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

namespace ose {

class HourlyAnalysis : public QObject {
    Q_OBJECT
public:
    explicit HourlyAnalysis(QObject* parent = nullptr);

    Q_INVOKABLE QVariantList simulateDailyBattery(const QVariantList& pvHours,
                                                  const QVariantList& consoHours, double battKwh,
                                                  double dod, double eta = 0.97) const;

    /** Profil conso 24 h : part jour sur heures de soleil (lat + mois). */
    Q_INVOKABLE QVariantList syntheticLoadProfile(double dailyKwh, double dayShare = 0.55,
                                                  double lat = 46.0, int month = 6) const;

    /** PV 24 h pour un mois via SolarMath::hourlyIrradiance × Ppeak × PR approx. */
    Q_INVOKABLE QVariantList pvHourlyProfile(double lat, int month, double GHI, double DHI,
                                             double Ppeak, double tilt, double azimuth,
                                             double losses, double Tavg,
                                             const QVariantList& halfHourKeep = {}) const;

    Q_INVOKABLE QVariantMap analyzeMonth(const QVariantMap& params) const;
    /** Analyse les 12 mois (weatherData mensuel) ; retourne months[] + totaux. */
    Q_INVOKABLE QVariantMap analyzeYear(const QVariantMap& params) const;
    Q_INVOKABLE int analyzeYearAsync(const QVariantMap& params);

signals:
    void yearReady(int requestId, const QVariantMap& result);

private:
    int m_nextRequestId = 0;
};

} // namespace ose
