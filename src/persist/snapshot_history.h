#pragma once

#include <QObject>
#include <QVariantList>
#include <QVariantMap>
#include <QThreadPool>

namespace ose {

/**
 * Historique versionné par dépôt Git (un repo / projet), comme OseGit web.
 * - commits avec message (autosave)
 * - branches = variantes de config
 * - restauration d’un commit
 */
class SnapshotHistory : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString currentBranch READ currentBranch NOTIFY historyChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
public:
    explicit SnapshotHistory(QObject* parent = nullptr);

    bool busy() const { return m_pendingJobs > 0; }
    // Les opérations du dépôt sont exécutées dans l’ordre de soumission.
    Q_INVOKABLE int enqueue(const QString& operation, const QString& projectId,
                            const QVariantMap& arguments = {});

    /** Commit le JSON projet (équivalent OseGit.save). id = hash court. */
    Q_INVOKABLE bool saveSnapshot(const QString& projectId, const QString& json,
                                  const QString& message);

    /** Liste des commits (hash, date, message, id). */
    Q_INVOKABLE QVariantList list(const QString& projectId) const;

    /** Contenu project.json à un commit (hash). */
    Q_INVOKABLE QString loadSnapshot(const QString& projectId, const QString& snapshotId) const;

    /** project.json du working tree (branche courante). */
    Q_INVOKABLE QString readWorkingTree(const QString& projectId) const;

    Q_INVOKABLE QVariantList branches(const QString& projectId) const;
    Q_INVOKABLE QString currentBranch(const QString& projectId = {}) const;
    Q_INVOKABLE bool createBranch(const QString& projectId, const QString& branchName);
    Q_INVOKABLE bool switchBranch(const QString& projectId, const QString& branchName);
    Q_INVOKABLE bool gitAvailable() const;

    /** Chemin du dépôt local (créé si besoin). */
    QString repoPath(const QString& projectId) const { return repoDir(projectId); }
    /** Export git bundle (--all) vers un fichier. */
    bool exportGitBundle(const QString& projectId, const QString& outFile) const;
    /** Remplace le dépôt local par le contenu d’un git bundle. */
    bool importGitBundle(const QString& projectId, const QString& bundleFile);

signals:
    void historyChanged();
    void busyChanged();
    // Le signal natif transporte l'objet JSON partagé, sans conversion profonde
    // vers JavaScript pour les vues qui écoutent uniquement operationFinished.
    void operationPrepared(int requestId, const QString& operation, const QString& projectId,
                           const QVariantMap& result);
    void operationFinished(int requestId, const QString& operation, const QString& projectId,
                           const QVariantMap& result);

private:
    QString repoDir(const QString& projectId) const;
    bool ensureRepo(const QString& projectId) const;
    bool runGit(const QString& projectId, const QStringList& args, QByteArray* stdoutOut = nullptr,
                QByteArray* stderrOut = nullptr, int timeoutMs = 8000) const;
    QString safeId(const QString& projectId) const;
    QString safeBranch(const QString& name) const;

    mutable QString m_lastProjectId;
    QThreadPool m_queue;
    int m_pendingJobs = 0;
    int m_nextRequestId = 0;
};

} // namespace ose
