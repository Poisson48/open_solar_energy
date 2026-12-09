#pragma once

#include <QJsonArray>
#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <atomic>
#include <memory>
#include <optional>

namespace ose {

class CatalogStore : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList panels READ panels NOTIFY panelsChanged)
    Q_PROPERTY(QVariantList inverters READ inverters NOTIFY invertersChanged)
    Q_PROPERTY(QVariantList batteries READ batteries NOTIFY batteriesChanged)
    Q_PROPERTY(int catalogPanelCount READ catalogPanelCount NOTIFY panelsChanged)
    Q_PROPERTY(int catalogInverterCount READ catalogInverterCount NOTIFY invertersChanged)
    Q_PROPERTY(int catalogBatteryCount READ catalogBatteryCount NOTIFY batteriesChanged)
    Q_PROPERTY(int userPanelCount READ userPanelCount NOTIFY panelsChanged)
    Q_PROPERTY(int userInverterCount READ userInverterCount NOTIFY invertersChanged)

public:
    explicit CatalogStore(QObject* parent = nullptr);

    QVariantList panels() const;
    QVariantList inverters() const;
    QVariantList batteries() const;
    int catalogPanelCount() const { return m_catalogPanels.size(); }
    int catalogInverterCount() const { return m_catalogInverters.size(); }
    int catalogBatteryCount() const { return m_catalogBatteries.size(); }
    int userPanelCount() const { return m_userPanels.size(); }
    int userInverterCount() const { return m_userInverters.size(); }

    Q_INVOKABLE void load();
    Q_INVOKABLE QString savePanel(const QVariantMap& data);
    Q_INVOKABLE bool removePanel(const QString& id);
    Q_INVOKABLE QString saveInverter(const QVariantMap& data);
    Q_INVOKABLE bool removeInverter(const QString& id);
    Q_INVOKABLE QVariantMap getPanel(const QString& id) const;
    Q_INVOKABLE QVariantMap getInverter(const QString& id) const;
    Q_INVOKABLE QVariantMap getBattery(const QString& id) const;
    Q_INVOKABLE QVariantList searchPanels(const QString& query) const;
    Q_INVOKABLE QVariantList searchInverters(const QString& query) const;
    Q_INVOKABLE QVariantList searchBatteries(const QString& query) const;
    /** Trie et vérifie les onduleurs sur des instantanés JSON, hors thread UI. */
    Q_INVOKABLE int inverterChoicesAsync(const QString& panelId, const QString& batteryId,
                                         double panelCount, double ppeak, double batteryKwh,
                                         bool showAll, const QString& selectedId);
    Q_INVOKABLE int sizingInverterChoicesAsync(const QString& panelId, const QString& batteryId,
                                                double panelCount, double batteryKwh, bool showAll);
    /** Recherche la puissance la plus proche sur un instantané du catalogue. */
    Q_INVOKABLE int recommendInverterAsync(double ppeak);
    Q_INVOKABLE void cancelInverterRecommendation();
    Q_INVOKABLE void seedDefaults();
    Q_INVOKABLE bool isCatalogId(const QString& id) const;

    QJsonArray userPanelsArray() const { return m_userPanels; }
    QJsonArray userInvertersArray() const { return m_userInverters; }
    /** Upsert par id (écrase les entrées user présentes dans arr). */
    bool upsertUserPanels(const QJsonArray& arr);
    bool upsertUserInverters(const QJsonArray& arr);

signals:
    void panelsChanged();
    void invertersChanged();
    void batteriesChanged();
    void inverterChoicesReady(int requestId, const QVariantList& choices, const QString& error);
    void inverterRecommendationReady(int requestId, const QVariantMap& inverter, const QString& error);

private:
    QString panelsPath() const;
    QString invertersPath() const;
    bool writeArray(const QString& path, const QJsonArray& arr) const;
    QJsonArray readArray(const QString& path) const;
    void loadBundledRexel();
    void loadBundledBatteries();
    void ensureDemoSeeds();
    static QJsonObject normalizePanel(const QJsonObject& raw);
    static QJsonObject normalizeInverter(const QJsonObject& raw);
    static QJsonObject normalizeRackBattery(const QJsonObject& raw);
    static bool isRealInverter(const QJsonObject& inv);
    static bool matchTokens(const QString& hay, const QString& query);
    QVariantList mergePanels() const;
    QVariantList mergeInverters() const;

    int startInverterChoices(const QString& panelId, const QString& batteryId,
                             double panelCount, double ppeak, double batteryKwh,
                             bool showAll, const QString& selectedId, bool sizing);

    int m_inverterRecommendationRequest = 0;
    std::shared_ptr<std::atomic<quint64>> m_inverterRecommendationEpoch = std::make_shared<std::atomic<quint64>>(0);
    int m_inverterChoicesRequest = 0;
    std::shared_ptr<std::atomic<quint64>> m_inverterChoicesEpoch = std::make_shared<std::atomic<quint64>>(0);
    std::shared_ptr<std::atomic<quint64>> m_sizingInverterChoicesEpoch = std::make_shared<std::atomic<quint64>>(0);
    mutable std::optional<QVariantList> m_panelsCache;
    mutable std::optional<QVariantList> m_invertersCache;
    mutable std::optional<QVariantList> m_batteriesCache;
    QJsonArray m_userPanels;
    QJsonArray m_userInverters;
    QJsonArray m_catalogPanels;
    QJsonArray m_catalogInverters;
    QJsonArray m_catalogBatteries;
};

} // namespace ose
