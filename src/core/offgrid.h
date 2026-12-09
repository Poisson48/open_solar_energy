#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>

namespace ose {

class OffgridSizing : public QObject {
    Q_OBJECT
public:
    explicit OffgridSizing(QObject* parent = nullptr);

    // Les deux modes privilégient les candidats respectant couverture et déficit.
    // « autonomy » maximise ensuite la couverture, « economic » minimise le coût.
    // Sans candidat admissible, ils maximisent tous deux la couverture.
    // En étude, la production suit l'année météo réelle par demi-heure ; la
    // charge reste un profil journalier répété (variable selon le mois si synthétique).
    // DoD en [0,100] %, rendement en [0,1] ; profil fourni (même vide) :
    // 48 énergies finies et positives ou nulles. Toute entrée invalide retourne ok=false.
    Q_INVOKABLE QVariantMap run(const QVariantMap& input) const;
};

} // namespace ose
