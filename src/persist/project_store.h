#pragma once

#include <QAbstractListModel>
#include <QJsonArray>
#include <QJsonObject>
#include <QFuture>
#include <QObject>
#include <QThreadPool>
#include <QVariantMap>

class QTimer;
template<typename T> class QFutureWatcher;

namespace ose {

class ProjectStore : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)
    Q_PROPERTY(QString currentId READ currentId NOTIFY currentChanged)
    Q_PROPERTY(QVariantMap currentProject READ currentProject NOTIFY currentChanged)
    Q_PROPERTY(bool savePending READ savePending NOTIFY saveStateChanged)
    Q_PROPERTY(bool saveDirty READ saveDirty NOTIFY saveStateChanged)
    Q_PROPERTY(bool saveBlocked READ saveBlocked NOTIFY saveStateChanged)
    Q_PROPERTY(QString saveError READ saveError NOTIFY saveStateChanged)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        NameRole,
        InstallTypeRole,
        LocationRole,
        UpdatedAtRole,
        ClientRole,
        IsDemoRole,
        SummaryRole,
    };

    explicit ProjectStore(QObject* parent = nullptr, const QString& storagePath = {});
    ~ProjectStore() override;

    bool savePending() const;
    bool saveDirty() const { return m_generation != m_writtenGeneration; }
    bool saveBlocked() const { return m_writesBlocked; }
    QString saveError() const { return m_saveError; }
    // true si déjà enregistré ; sinon saveSettled indique la fin asynchrone.
    Q_INVOKABLE bool requestFlush();

    int rowCount(const QModelIndex& parent = {}) const override;
    QVariant data(const QModelIndex& index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    QString currentId() const { return m_currentId; }
    QVariantMap currentProject() const;
    QJsonArray projectsSnapshot() const { return m_projects; }

    Q_INVOKABLE bool load();
    /** Accepte une demande asynchrone ; le résultat est signalé par saveSettled. */
    Q_INVOKABLE bool saveAll();
    Q_INVOKABLE QString createProject(const QString& name, const QString& installType,
                                      const QString& client = {});
    Q_INVOKABLE bool openProject(const QString& id);
    Q_INVOKABLE bool removeProject(const QString& id);
    Q_INVOKABLE QString cloneProject(const QString& id, const QString& newName = {});
    Q_INVOKABLE bool updateCurrent(const QVariantMap& patch);
    Q_INVOKABLE bool setCurrentField(const QString& key, const QVariant& value);
    Q_INVOKABLE bool closeCurrent();
    Q_INVOKABLE QString exportCurrentJson() const;
    Q_INVOKABLE QString exportAllJson() const;
    Q_INVOKABLE bool importProjectJson(const QString& json);
    Q_INVOKABLE void seedDemosIfEmpty();
    Q_INVOKABLE QVariantMap clientObject() const;
    Q_INVOKABLE bool setClientObject(const QVariantMap& client);

    /** Importe un objet déjà analysé, sans sérialisation JSON supplémentaire. */
    bool importProjectObject(const QJsonObject& project);
    /** Objet projet brut (sync). */
    QJsonObject projectObject(const QString& id) const;
    /** Liste des ids. */
    QStringList projectIds() const;
    /**
     * Remplace ou crée un projet entier (sync full).
     * stampUpdatedAt=false conserve updatedAt distant.
     */
    bool upsertProjectObject(const QJsonObject& obj, bool stampUpdatedAt = true);
    /** Remplace uniquement l’objet déjà merge-sélectif (sync partiel). */
    bool replaceProjectObject(const QJsonObject& obj);

signals:
    void countChanged();
    void currentChanged();
    void errorOccurred(const QString& message);
    void saveStateChanged();
    void saveSettled(bool ok);

private:
    int indexOfId(const QString& id) const;
    QString backupPath() const;
    QString newId() const;
    void sortByUpdated();
    void flushToDisk();
    void scheduleSave();
    void saveFinished();
    static QString writeSnapshot(const QString& path, const QJsonArray& projects);

    QJsonArray m_projects;
    mutable QVariantMap m_currentProjectCache;
    mutable bool m_currentProjectCacheValid = false;
    QString m_currentId;
    QTimer* m_saveTimer = nullptr;
    QFutureWatcher<QString>* m_saveWatcher = nullptr;
    QThreadPool m_savePool;
    QFuture<QString> m_saveFuture;
    QString m_storagePath;
    QString m_saveError;
    quint64 m_generation = 0;
    quint64 m_writtenGeneration = 0;
    quint64 m_activeGeneration = 0;
    bool m_saveInFlight = false;
    bool m_writesBlocked = false;
};

} // namespace ose
