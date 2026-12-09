#include "snapshot_history.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QDebug>
#include <QFutureWatcher>
#include <QJsonDocument>
#include <QJsonObject>
#include <QtConcurrentRun>

namespace ose {

SnapshotHistory::SnapshotHistory(QObject* parent) : QObject(parent)
{
    m_queue.setMaxThreadCount(1);
}

int SnapshotHistory::enqueue(const QString& operation, const QString& projectId,
                             const QVariantMap& arguments)
{
    const int id = ++m_nextRequestId;
    if (++m_pendingJobs == 1)
        emit busyChanged();
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this,
            [this, watcher, id, operation, projectId] {
        QVariantMap result = watcher->result();
        watcher->deleteLater();
        --m_pendingJobs;
        if (!m_pendingJobs)
            emit busyChanged();
        emit operationPrepared(id, operation, projectId, result);
        result.remove(QStringLiteral("projectObject"));
        emit operationFinished(id, operation, projectId, result);
        if (result.value(QStringLiteral("ok")).toBool()
            && operation != QLatin1String("refresh"))
            emit historyChanged();
    });
    watcher->setFuture(QtConcurrent::run(&m_queue, [operation, projectId, arguments] {
        SnapshotHistory worker;
        QVariantMap result;
        bool ok = false;
        // QJsonObject est une copie implicite immuable, capturée avant l'enfilage.
        // Sa sérialisation potentiellement volumineuse a lieu dans le worker Git.
        const QVariant snapshot = arguments.value(QStringLiteral("projectSnapshot"));
        const QString json = snapshot.metaType() == QMetaType::fromType<QJsonObject>()
            ? QString::fromUtf8(QJsonDocument(snapshot.toJsonObject()).toJson(QJsonDocument::Indented))
            : arguments.value(QStringLiteral("json")).toString();
        const QString name = arguments.value(QStringLiteral("name")).toString();
        const QString message = arguments.value(QStringLiteral("message")).toString();
        if (operation == QLatin1String("save")) {
            ok = worker.saveSnapshot(projectId, json, message);
        } else if (operation == QLatin1String("refresh")) {
            ok = worker.gitAvailable();
            if (ok) {
                QVariantList commits = worker.list(projectId);
                if (commits.isEmpty() && !json.isEmpty()) {
                    ok = worker.saveSnapshot(projectId, json, QStringLiteral("État initial"));
                    if (ok)
                        commits = worker.list(projectId);
                }
                result.insert(QStringLiteral("commits"), commits);
                result.insert(QStringLiteral("branches"), worker.branches(projectId));
            }
        } else if (operation == QLatin1String("create")) {
            ok = worker.saveSnapshot(projectId, json, QStringLiteral("Sauvegarde avant nouvelle variante"))
                 && worker.createBranch(projectId, name);
        } else if (operation == QLatin1String("switch")) {
            ok = worker.saveSnapshot(projectId, json, QStringLiteral("Sauvegarde avant changement de variante"))
                 && worker.switchBranch(projectId, name);
            if (ok) {
                const QString workingTree = worker.readWorkingTree(projectId);
                ok = !workingTree.isEmpty();
                result.insert(QStringLiteral("json"), workingTree);
            }
        } else if (operation == QLatin1String("restore")) {
            const QString snapshot = worker.loadSnapshot(projectId, name);
            ok = !snapshot.isEmpty();
            result.insert(QStringLiteral("json"), snapshot);
        }
        if (ok && (operation == QLatin1String("switch") || operation == QLatin1String("restore"))) {
            // Préparer le projet sur le même worker que Git : le thread UI ne
            // doit ni analyser ni sérialiser une deuxième fois un gros historique.
            QJsonParseError error;
            const QJsonDocument document = QJsonDocument::fromJson(
                result.value(QStringLiteral("json")).toString().toUtf8(), &error);
            ok = error.error == QJsonParseError::NoError && document.isObject();
            if (ok) {
                QJsonObject project = document.object();
                project.insert(QStringLiteral("id"), projectId);
                result.insert(QStringLiteral("projectObject"), QVariant::fromValue(project));
            }
        }
        result.insert(QStringLiteral("ok"), ok);
        return result;
    }));
    return id;
}

QString SnapshotHistory::safeId(const QString& projectId) const
{
    QString id = projectId;
    id.replace(QRegularExpression(QStringLiteral("[^a-zA-Z0-9_\\-]")), QStringLiteral("_"));
    return id.isEmpty() ? QStringLiteral("unknown") : id;
}

QString SnapshotHistory::safeBranch(const QString& name) const
{
    QString b = name.trimmed();
    b.replace(QRegularExpression(QStringLiteral("[^a-zA-Z0-9._\\-]")), QStringLiteral("-"));
    while (b.startsWith(QLatin1Char('-')))
        b.remove(0, 1);
    while (b.endsWith(QLatin1Char('-')))
        b.chop(1);
    if (b.isEmpty())
        b = QStringLiteral("main");
    return b.left(80);
}

QString SnapshotHistory::repoDir(const QString& projectId) const
{
    const QString base = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
                         + QStringLiteral("/ose-git/") + safeId(projectId);
    QDir().mkpath(base);
    return base;
}

bool SnapshotHistory::gitAvailable() const
{
    QProcess p;
    p.start(QStringLiteral("git"), {QStringLiteral("--version")});
    if (!p.waitForFinished(3000))
        return false;
    return p.exitCode() == 0;
}

bool SnapshotHistory::runGit(const QString& projectId, const QStringList& args, QByteArray* stdoutOut,
                             QByteArray* stderrOut, int timeoutMs) const
{
    QProcess p;
    p.setWorkingDirectory(repoDir(projectId));
    p.setProcessChannelMode(QProcess::SeparateChannels);
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("GIT_AUTHOR_NAME"), QStringLiteral("Open Solar Energy"));
    env.insert(QStringLiteral("GIT_AUTHOR_EMAIL"), QStringLiteral("autosave@open-solar-energy.local"));
    env.insert(QStringLiteral("GIT_COMMITTER_NAME"), QStringLiteral("Open Solar Energy"));
    env.insert(QStringLiteral("GIT_COMMITTER_EMAIL"), QStringLiteral("autosave@open-solar-energy.local"));
    p.setProcessEnvironment(env);
    p.start(QStringLiteral("git"), args);
    if (!p.waitForFinished(timeoutMs)) {
        p.kill();
        return false;
    }
    if (stdoutOut)
        *stdoutOut = p.readAllStandardOutput();
    if (stderrOut)
        *stderrOut = p.readAllStandardError();
    return p.exitCode() == 0;
}

bool SnapshotHistory::ensureRepo(const QString& projectId) const
{
    if (!gitAvailable() || projectId.isEmpty())
        return false;
    const QString dir = repoDir(projectId);
    if (!QDir(dir + QStringLiteral("/.git")).exists()) {
        QProcess p;
        p.setWorkingDirectory(dir);
        p.start(QStringLiteral("git"), {QStringLiteral("init"), QStringLiteral("-b"), QStringLiteral("main")});
        if (!p.waitForFinished(5000) || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0) {
            // Un processus expiré doit être arrêté avant de réutiliser QProcess.
            if (p.state() != QProcess::NotRunning) {
                p.kill();
                p.waitForFinished();
            }
            // git ancien sans -b
            p.start(QStringLiteral("git"), {QStringLiteral("init")});
            if (!p.waitForFinished(5000) || p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
                return false;
            runGit(projectId, {QStringLiteral("checkout"), QStringLiteral("-b"), QStringLiteral("main")});
        }
        runGit(projectId, {QStringLiteral("config"), QStringLiteral("user.name"),
                           QStringLiteral("Open Solar Energy")});
        runGit(projectId, {QStringLiteral("config"), QStringLiteral("user.email"),
                           QStringLiteral("autosave@open-solar-energy.local")});
    }
    m_lastProjectId = projectId;
    return true;
}

bool SnapshotHistory::saveSnapshot(const QString& projectId, const QString& json,
                                   const QString& message)
{
    if (projectId.isEmpty() || json.isEmpty())
        return false;
    if (!ensureRepo(projectId))
        return false;

    const QString dir = repoDir(projectId);
    {
        QSaveFile f(dir + QStringLiteral("/project.json"));
        const QByteArray bytes = json.toUtf8();
        if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit())
            return false;
    }
    {
        // Garantit un commit même si le JSON est identique (comme .ose-stamp web)
        QFile s(dir + QStringLiteral("/.ose-stamp"));
        if (s.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            s.write(QByteArray::number(QDateTime::currentMSecsSinceEpoch()) + '\n');
            s.write(message.toUtf8().left(120) + '\n');
        }
    }

    if (!runGit(projectId, {QStringLiteral("add"), QStringLiteral("project.json"),
                            QStringLiteral(".ose-stamp")}))
        return false;

    const QString msg = message.trimmed().isEmpty() ? QStringLiteral("Sauvegarde") : message.trimmed().left(200);
    if (!runGit(projectId, {QStringLiteral("commit"), QStringLiteral("-m"), msg}))
        return false;

    emit historyChanged();
    return true;
}

QVariantList SnapshotHistory::list(const QString& projectId) const
{
    QVariantList out;
    if (!ensureRepo(projectId))
        return out;

    QByteArray stdoutOut;
    // format: hash<TAB>iso-date<TAB>subject
    if (!runGit(projectId,
                {QStringLiteral("log"), QStringLiteral("-n"), QStringLiteral("80"),
                 QStringLiteral("--pretty=format:%H\t%aI\t%s")},
                &stdoutOut)) {
        return out;
    }

    const QList<QByteArray> lines = stdoutOut.split('\n');
    for (const QByteArray& line : lines) {
        if (line.trimmed().isEmpty())
            continue;
        const QList<QByteArray> parts = line.split('\t');
        if (parts.size() < 3)
            continue;
        const QString hash = QString::fromUtf8(parts[0]);
        const QString date = QString::fromUtf8(parts[1]);
        QString message = QString::fromUtf8(parts.mid(2).join('\t'));
        out.append(QVariantMap{
            {QStringLiteral("id"), hash},
            {QStringLiteral("hash"), hash},
            {QStringLiteral("createdAt"), date},
            {QStringLiteral("date"), date},
            {QStringLiteral("message"), message},
        });
    }
    return out;
}

QString SnapshotHistory::loadSnapshot(const QString& projectId, const QString& snapshotId) const
{
    if (!ensureRepo(projectId) || snapshotId.isEmpty())
        return {};
    QByteArray stdoutOut;
    // Lire le blob sans détacher HEAD
    if (!runGit(projectId,
                {QStringLiteral("show"), snapshotId + QStringLiteral(":project.json")},
                &stdoutOut))
        return {};
    return QString::fromUtf8(stdoutOut);
}

QString SnapshotHistory::readWorkingTree(const QString& projectId) const
{
    if (!ensureRepo(projectId))
        return {};
    QFile f(repoDir(projectId) + QStringLiteral("/project.json"));
    if (!f.open(QIODevice::ReadOnly))
        return {};
    return QString::fromUtf8(f.readAll());
}

QVariantList SnapshotHistory::branches(const QString& projectId) const
{
    QVariantList out;
    if (!ensureRepo(projectId))
        return out;

    const QString cur = currentBranch(projectId);
    QByteArray stdoutOut;
    if (!runGit(projectId, {QStringLiteral("branch"), QStringLiteral("--format=%(refname:short)")},
                &stdoutOut)) {
        if (cur.isEmpty())
            out.append(QVariantMap{{QStringLiteral("name"), QStringLiteral("main")},
                                   {QStringLiteral("current"), true}});
        return out;
    }
    const QList<QByteArray> lines = stdoutOut.split('\n');
    for (const QByteArray& line : lines) {
        const QString name = QString::fromUtf8(line).trimmed();
        if (name.isEmpty())
            continue;
        out.append(QVariantMap{
            {QStringLiteral("name"), name},
            {QStringLiteral("current"), name == cur},
        });
    }
    if (out.isEmpty())
        out.append(QVariantMap{{QStringLiteral("name"), QStringLiteral("main")},
                               {QStringLiteral("current"), true}});
    return out;
}

QString SnapshotHistory::currentBranch(const QString& projectId) const
{
    const QString pid = projectId.isEmpty() ? m_lastProjectId : projectId;
    if (pid.isEmpty() || !ensureRepo(pid))
        return QStringLiteral("main");
    QByteArray stdoutOut;
    if (!runGit(pid, {QStringLiteral("branch"), QStringLiteral("--show-current")}, &stdoutOut))
        return QStringLiteral("main");
    const QString b = QString::fromUtf8(stdoutOut).trimmed();
    return b.isEmpty() ? QStringLiteral("main") : b;
}

bool SnapshotHistory::createBranch(const QString& projectId, const QString& branchName)
{
    if (!ensureRepo(projectId))
        return false;
    const QString name = safeBranch(branchName);
    if (!runGit(projectId, {QStringLiteral("checkout"), QStringLiteral("-b"), name}))
        return false;
    emit historyChanged();
    return true;
}

bool SnapshotHistory::switchBranch(const QString& projectId, const QString& branchName)
{
    if (!ensureRepo(projectId))
        return false;
    const QString name = safeBranch(branchName);
    // Évite l’échec si working tree dirty : commit stamp ou reset soft non
    runGit(projectId, {QStringLiteral("checkout"), QStringLiteral("--"), QStringLiteral("project.json"),
                        QStringLiteral(".ose-stamp")});
    if (!runGit(projectId, {QStringLiteral("checkout"), name}))
        return false;
    emit historyChanged();
    return true;
}

bool SnapshotHistory::exportGitBundle(const QString& projectId, const QString& outFile) const
{
    if (!gitAvailable() || projectId.isEmpty() || outFile.isEmpty())
        return false;
    if (!QDir(repoDir(projectId) + QStringLiteral("/.git")).exists())
        return false;
    QFile::remove(outFile);
    return runGit(projectId,
                  {QStringLiteral("bundle"), QStringLiteral("create"), outFile, QStringLiteral("--all")},
                  nullptr, nullptr, 60000);
}

bool SnapshotHistory::importGitBundle(const QString& projectId, const QString& bundleFile)
{
    if (!gitAvailable() || projectId.isEmpty() || !QFile::exists(bundleFile))
        return false;
    const QString dest = repoDir(projectId);
    // Prépare le dépôt sur le même système de fichiers avant de toucher à l’original.
    QTemporaryDir staging(QFileInfo(dest).absolutePath() + QStringLiteral("/.ose-import-XXXXXX"));
    if (!staging.isValid())
        return false;
    const QString replacement = staging.path() + QStringLiteral("/repo");
    const QString backup = staging.path() + QStringLiteral("/backup");
    QProcess p;
    p.setProcessChannelMode(QProcess::SeparateChannels);
    p.start(QStringLiteral("git"), {QStringLiteral("clone"), QStringLiteral("--"), bundleFile, replacement});
    if (!p.waitForFinished(60000)) {
        p.kill();
        p.waitForFinished();
        return false;
    }
    if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0)
        return false;
    if (!QDir().rename(dest, backup))
        return false;
    if (!QDir().rename(replacement, dest)) {
        if (!QDir().rename(backup, dest)) {
            // Ne jamais effacer la seule copie restante si la restauration échoue.
            staging.setAutoRemove(false);
            qCritical() << "Impossible de restaurer le dépôt Git, sauvegarde conservée :" << backup;
        }
        return false;
    }
    emit historyChanged();
    return true;
}

} // namespace ose
