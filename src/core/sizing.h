#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

namespace ose {

/** Dimensionnement réseau : balayage discret kWc + stratégies.
 * En rapide, bilan jour/nuit mensuel : PV diurne et simultanéité parfaite le jour,
 * au plus un cycle batterie par jour, avec rendement de charge etaBatt. */
class SizingEngine : public QObject {
    Q_OBJECT
public:
    explicit SizingEngine(QObject* parent = nullptr);

    Q_INVOKABLE QVariantMap run(const QVariantMap& input) const;
    Q_INVOKABLE int runAsync(const QVariantMap& input, const QVariantMap& balances = {},
                             const QVariantMap& layoutRequest = {});

signals:
    void sizingReady(int requestId, const QVariantMap& result);

private:
    int m_nextRequestId = 0;
};

} // namespace ose
