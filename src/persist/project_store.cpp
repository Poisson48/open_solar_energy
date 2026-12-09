#include "project_store.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QHash>
#include <QJsonDocument>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>
#include <QtConcurrentRun>
#include <QTimer>

#include <algorithm>
#include <cmath>

namespace ose {

ProjectStore::ProjectStore(QObject* parent, const QString& storagePath)
    : QAbstractListModel(parent), m_storagePath(storagePath)
{
    m_savePool.setMaxThreadCount(1);
    m_saveTimer = new QTimer(this);
    m_saveTimer->setSingleShot(true);
    m_saveTimer->setInterval(350);
    connect(m_saveTimer, &QTimer::timeout, this, &ProjectStore::flushToDisk);
    m_saveWatcher = new QFutureWatcher<QString>(this);
    connect(m_saveWatcher, &QFutureWatcher<QString>::finished, this, &ProjectStore::saveFinished);
}

ProjectStore::~ProjectStore()
{
    m_saveTimer->stop();
    // Filet de sécurité pour les sorties sans boucle d'événements (mise à jour,
    // destruction du contrôleur). La fermeture normale attend sans bloquer l'UI.
    if (m_saveInFlight) {
        m_saveFuture.waitForFinished();
        if (m_saveFuture.result().isEmpty())
            m_writtenGeneration = m_activeGeneration;
    }
    if (!m_writesBlocked && saveDirty()) {
        auto finalSave = QtConcurrent::run(&m_savePool, &ProjectStore::writeSnapshot,
                                                  backupPath(), m_projects);
        finalSave.waitForFinished();
        if (!finalSave.result().isEmpty())
            qWarning().noquote() << finalSave.result();
    }
}

bool ProjectStore::savePending() const
{
    return m_saveInFlight || m_saveTimer->isActive();
}

int ProjectStore::rowCount(const QModelIndex& parent) const
{
    if (parent.isValid())
        return 0;
    return m_projects.size();
}

QHash<int, QByteArray> ProjectStore::roleNames() const
{
    return {
        {IdRole, "projectId"},
        {NameRole, "name"},
        {InstallTypeRole, "installType"},
        {LocationRole, "locationLabel"},
        {UpdatedAtRole, "updatedAt"},
        {ClientRole, "client"},
        {IsDemoRole, "isDemo"},
        {SummaryRole, "summary"},
    };
}

QVariant ProjectStore::data(const QModelIndex& index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_projects.size())
        return {};
    const QJsonObject o = m_projects.at(index.row()).toObject();
    switch (role) {
    case IdRole:
        return o.value(QStringLiteral("id")).toString();
    case NameRole:
        return o.value(QStringLiteral("name")).toString();
    case InstallTypeRole:
        return o.value(QStringLiteral("installType")).toString(QStringLiteral("grid"));
    case LocationRole: {
        const QJsonObject loc = o.value(QStringLiteral("location")).toObject();
        const QString n = loc.value(QStringLiteral("name")).toString();
        if (!n.isEmpty())
            return n;
        if (loc.contains(QStringLiteral("lat")))
            return QStringLiteral("%1, %2")
                .arg(loc.value(QStringLiteral("lat")).toDouble(), 0, 'f', 3)
                .arg(loc.value(QStringLiteral("lon")).toDouble(), 0, 'f', 3);
        return QStringLiteral("—");
    }
    case UpdatedAtRole:
        return o.value(QStringLiteral("updatedAt")).toString();
    case ClientRole: {
        const QJsonValue c = o.value(QStringLiteral("client"));
        if (c.isObject())
            return c.toObject().value(QStringLiteral("name")).toString();
        return c.toString();
    }
    case IsDemoRole:
        return o.value(QStringLiteral("isDemo")).toBool();
    case SummaryRole:
        return o.value(QStringLiteral("summary")).toObject().toVariantMap();
    default:
        return {};
    }
}

QVariantMap ProjectStore::currentProject() const
{
    if (!m_currentProjectCacheValid) {
        const int i = indexOfId(m_currentId);
        m_currentProjectCache = i < 0 ? QVariantMap{} : m_projects.at(i).toObject().toVariantMap();
        m_currentProjectCacheValid = true;
    }
    return m_currentProjectCache;
}

QString ProjectStore::backupPath() const
{
    if (!m_storagePath.isEmpty())
        return m_storagePath;
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
           + QStringLiteral("/projects_backup.json");
}

QString ProjectStore::newId() const
{
    return QStringLiteral("proj_%1_%2")
        .arg(QDateTime::currentMSecsSinceEpoch())
        .arg(QRandomGenerator::global()->bounded(0x10000), 4, 16, QLatin1Char('0'));
}

int ProjectStore::indexOfId(const QString& id) const
{
    for (int i = 0; i < m_projects.size(); ++i) {
        if (m_projects.at(i).toObject().value(QStringLiteral("id")).toString() == id)
            return i;
    }
    return -1;
}

void ProjectStore::sortByUpdated()
{
    QVector<QJsonObject> objs;
    objs.reserve(m_projects.size());
    for (const QJsonValue& v : m_projects)
        objs.append(v.toObject());
    std::sort(objs.begin(), objs.end(), [](const QJsonObject& a, const QJsonObject& b) {
        return a.value(QStringLiteral("updatedAt")).toString()
               > b.value(QStringLiteral("updatedAt")).toString();
    });
    m_projects = QJsonArray();
    for (const QJsonObject& o : objs)
        m_projects.append(o);
}

bool ProjectStore::load()
{
    if (savePending() || saveDirty()) {
        emit errorOccurred(QStringLiteral("Impossible de recharger : des modifications ne sont pas encore enregistrées"));
        return false;
    }
    const QString path = backupPath();
    QJsonArray loaded;
    if (QFileInfo::exists(path)) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) {
            m_writesBlocked = true;
            m_saveError = QStringLiteral("Impossible de lire la sauvegarde projets : %1").arg(f.errorString());
            emit saveStateChanged();
            emit errorOccurred(m_saveError);
            return false;
        }
        const QByteArray bytes = f.readAll();
        QJsonParseError err;
        const QJsonDocument doc = QJsonDocument::fromJson(bytes, &err);
        if (f.error() != QFileDevice::NoError || err.error != QJsonParseError::NoError || !doc.isArray()) {
            m_writesBlocked = true;
            m_saveError = QStringLiteral("Sauvegarde projets illisible ou invalide ; fichier original conservé");
            emit saveStateChanged();
            emit errorOccurred(m_saveError);
            return false;
        }
        loaded = doc.array();
    }
    m_writesBlocked = false;
    m_saveError.clear();
    m_currentProjectCacheValid = false;
    beginResetModel();
    m_projects = loaded;
    // Migration : une batterie EVShop sélectionnée impose sa capacité réelle.
    // Corrige les anciens projets où l'optimiseur hors-réseau avait écrasé
    // 75 kWh par sa recommandation (ex. 2 kWh) et purge le résultat obsolète.
    bool repaired = false;
    QHash<QString, QPair<QString, double>> packs;
    QFile batteryFile(QStringLiteral(":/data/evshop_batteries/catalog.json"));
    if (batteryFile.open(QIODevice::ReadOnly)) {
        const QJsonDocument bdoc = QJsonDocument::fromJson(batteryFile.readAll());
        const QJsonArray items = bdoc.object().value(QStringLiteral("items")).toArray();
        for (const QJsonValue& v : items) {
            const QJsonObject o = v.toObject();
            const QString id = o.value(QStringLiteral("id")).toString();
            const double kwh = o.value(QStringLiteral("energy_kwh")).toDouble();
            if (!id.isEmpty() && kwh > 0)
                packs.insert(id, {o.value(QStringLiteral("name")).toString(), kwh});
        }
    }
    if (!packs.isEmpty()) {
        for (int i = 0; i < m_projects.size(); ++i) {
            QJsonObject project = m_projects.at(i).toObject();
            QJsonObject form = project.value(QStringLiteral("formState")).toObject();
            const QString batteryId = form.value(QStringLiteral("batteryId")).toString();
            if (batteryId.isEmpty() || !packs.contains(batteryId))
                continue;
            const auto pack = packs.value(batteryId);
            const double kwh = pack.second;
            bool projectChanged = false;
            if (std::abs(form.value(QStringLiteral("battKwh")).toDouble() - kwh) > 0.1) {
                form.insert(QStringLiteral("battKwh"), kwh);
                projectChanged = true;
            }
            if (form.value(QStringLiteral("batteryModel")).toString().isEmpty()) {
                form.insert(QStringLiteral("batteryModel"), pack.first);
                projectChanged = true;
            }
            if (projectChanged)
                project.insert(QStringLiteral("formState"), form);
            const QJsonObject og = project.value(QStringLiteral("offgridResult")).toObject();
            const QJsonObject best = og.value(QStringLiteral("best")).toObject();
            const double bestKwh = best.value(QStringLiteral("battKwh")).toDouble();
            if (bestKwh > 0 && std::abs(bestKwh - kwh) > 0.1) {
                project.insert(QStringLiteral("offgridResult"), QJsonObject());
                projectChanged = true;
            }
            if (projectChanged) {
                m_projects.replace(i, project);
                repaired = true;
            }
        }
    }
    sortByUpdated();
    if (repaired)
        ++m_generation;
    m_currentProjectCacheValid = false;
    endResetModel();
    emit saveStateChanged();
    emit countChanged();
    if (repaired)
        saveAll();
    seedDemosIfEmpty();
    return true;
}

bool ProjectStore::saveAll()
{
    if (m_writesBlocked) {
        emit errorOccurred(m_saveError);
        return false;
    }
    ++m_generation;
    m_saveTimer->stop();
    flushToDisk();
    return true; // demande acceptée, et non confirmation d'écriture
}

QString ProjectStore::writeSnapshot(const QString& path, const QJsonArray& projects)
{
    const QFileInfo target(path);
    if (!QDir().mkpath(target.absolutePath()))
        return QStringLiteral("Impossible de créer le dossier de sauvegarde : %1").arg(target.absolutePath());
    QSaveFile f(path);
    f.setDirectWriteFallback(false);
    if (!f.open(QIODevice::WriteOnly))
        return QStringLiteral("Impossible d'ouvrir la sauvegarde projets : %1").arg(f.errorString());
    const QByteArray json = QJsonDocument(projects).toJson(QJsonDocument::Compact);
    if (f.write(json) != json.size()) {
        const QString error = f.errorString();
        f.cancelWriting();
        return QStringLiteral("Impossible d'écrire la sauvegarde projets : %1").arg(error);
    }
    if (!f.commit())
        return QStringLiteral("Impossible de finaliser la sauvegarde projets : %1").arg(f.errorString());
    return {};
}

void ProjectStore::flushToDisk()
{
    m_saveTimer->stop();
    if (m_writesBlocked) {
        emit saveStateChanged();
        emit saveSettled(false);
        return;
    }
    if (m_saveInFlight || !saveDirty())
        return;
    m_activeGeneration = m_generation;
    const QJsonArray snapshot = m_projects;
    const QString path = backupPath();
    m_saveInFlight = true;
    m_saveError.clear();
    m_saveFuture = QtConcurrent::run(&m_savePool, &ProjectStore::writeSnapshot, path, snapshot);
    m_saveWatcher->setFuture(m_saveFuture);
    emit saveStateChanged();
}

void ProjectStore::saveFinished()
{
    const QString error = m_saveFuture.result();
    m_saveInFlight = false;
    if (error.isEmpty())
        m_writtenGeneration = m_activeGeneration;
    if (m_generation != m_activeGeneration) {
        // Toujours attendre le commit physique précédent avant de lancer le suivant.
        flushToDisk();
        return;
    }
    m_saveError = error;
    emit saveStateChanged();
    if (!error.isEmpty())
        emit errorOccurred(error);
    if (!savePending())
        emit saveSettled(error.isEmpty() && !saveDirty());
}

void ProjectStore::scheduleSave()
{
    ++m_generation;
    if (m_writesBlocked) {
        emit errorOccurred(m_saveError);
        emit saveStateChanged();
        return;
    }
    m_saveTimer->start();
    emit saveStateChanged();
}

bool ProjectStore::requestFlush()
{
    if (!saveDirty() && !savePending())
        return true;
    m_saveTimer->stop();
    flushToDisk();
    return false;
}

void ProjectStore::seedDemosIfEmpty()
{
    if (m_writesBlocked || !m_projects.isEmpty())
        return;
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    QJsonObject demo;
    demo.insert(QStringLiteral("id"), QStringLiteral("demo_ose_v2"));
    demo.insert(QStringLiteral("name"), QStringLiteral("Démo — Maison Toulouse"));
    demo.insert(QStringLiteral("installType"), QStringLiteral("grid"));
    demo.insert(QStringLiteral("isDemo"), true);
    demo.insert(QStringLiteral("createdAt"), now);
    demo.insert(QStringLiteral("updatedAt"), now);
    demo.insert(QStringLiteral("client"), QStringLiteral("Client démo"));
    demo.insert(QStringLiteral("location"),
                QJsonObject{{QStringLiteral("name"), QStringLiteral("Toulouse")},
                            {QStringLiteral("lat"), 43.6045},
                            {QStringLiteral("lon"), 1.444},
                            {QStringLiteral("alt"), 150}});
    demo.insert(QStringLiteral("formState"), QJsonObject{
                                                 {QStringLiteral("tilt"), 30},
                                                 {QStringLiteral("azimuth"), 0},
                                                 {QStringLiteral("losses"), 14},
                                                 {QStringLiteral("Ppeak"), 3},
                                             });
    beginInsertRows({}, 0, 0);
    m_projects.append(demo);
    ++m_generation;
    endInsertRows();
    saveAll();
    emit countChanged();
}

QString ProjectStore::createProject(const QString& name, const QString& installType,
                                    const QString& client)
{
    if (m_writesBlocked) {
        emit errorOccurred(m_saveError);
        return {};
    }
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    QJsonObject o;
    o.insert(QStringLiteral("id"), newId());
    o.insert(QStringLiteral("name"), name.isEmpty() ? QStringLiteral("Nouveau projet") : name);
    o.insert(QStringLiteral("installType"),
             installType.isEmpty() ? QStringLiteral("grid") : installType);
    o.insert(QStringLiteral("client"), client);
    o.insert(QStringLiteral("createdAt"), now);
    o.insert(QStringLiteral("updatedAt"), now);
    o.insert(QStringLiteral("isDemo"), false);
    o.insert(QStringLiteral("location"), QJsonObject());
    o.insert(QStringLiteral("formState"), QJsonObject());
    o.insert(QStringLiteral("weatherData"), QJsonArray());

    beginInsertRows({}, 0, 0);
    m_projects.prepend(o);
    ++m_generation;
    endInsertRows();
    saveAll();
    emit countChanged();
    openProject(o.value(QStringLiteral("id")).toString());
    return o.value(QStringLiteral("id")).toString();
}

bool ProjectStore::openProject(const QString& id)
{
    if (indexOfId(id) < 0)
        return false;
    m_currentId = id;
    m_currentProjectCacheValid = false;
    emit currentChanged();
    return true;
}

bool ProjectStore::removeProject(const QString& id)
{
    if (m_writesBlocked) {
        emit errorOccurred(m_saveError);
        return false;
    }
    const int i = indexOfId(id);
    if (i < 0)
        return false;
    if (m_currentId == id)
        m_currentProjectCacheValid = false;
    beginRemoveRows({}, i, i);
    m_projects.removeAt(i);
    ++m_generation;
    if (m_currentId == id)
        m_currentProjectCacheValid = false;
    endRemoveRows();
    if (m_currentId == id) {
        m_currentId.clear();
        emit currentChanged();
    }
    saveAll();
    emit countChanged();
    return true;
}

QString ProjectStore::cloneProject(const QString& id, const QString& newName)
{
    if (m_writesBlocked) {
        emit errorOccurred(m_saveError);
        return {};
    }
    const int i = indexOfId(id);
    if (i < 0)
        return {};
    QJsonObject copy = m_projects.at(i).toObject();
    const QString now = QDateTime::currentDateTimeUtc().toString(Qt::ISODate);
    copy.insert(QStringLiteral("id"), newId());
    copy.insert(QStringLiteral("name"),
                newName.isEmpty()
                    ? copy.value(QStringLiteral("name")).toString() + QStringLiteral(" (copie)")
                    : newName);
    copy.insert(QStringLiteral("isDemo"), false);
    copy.insert(QStringLiteral("createdAt"), now);
    copy.insert(QStringLiteral("updatedAt"), now);
    copy.remove(QStringLiteral("share"));
    beginInsertRows({}, 0, 0);
    m_projects.prepend(copy);
    ++m_generation;
    endInsertRows();
    saveAll();
    emit countChanged();
    return copy.value(QStringLiteral("id")).toString();
}

bool ProjectStore::updateCurrent(const QVariantMap& patch)
{
    if (m_writesBlocked) {
        emit errorOccurred(m_saveError);
        return false;
    }
    const int i = indexOfId(m_currentId);
    if (i < 0)
        return false;
    QJsonObject o = m_projects.at(i).toObject();
    for (auto it = patch.begin(); it != patch.end(); ++it)
        o.insert(it.key(), QJsonValue::fromVariant(it.value()));
    o.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    m_projects.replace(i, o);
    ++m_generation;
    m_currentProjectCacheValid = false;
    const QModelIndex idx = index(i);
    emit dataChanged(idx, idx);
    // currentChanged recharge tous les onglets — coûteux ; on l’émet mais
    // la sauvegarde disque est différée pour ne pas figer le thread UI (ANR).
    emit currentChanged();
    scheduleSave();
    return true;
}

bool ProjectStore::setCurrentField(const QString& key, const QVariant& value)
{
    return updateCurrent({{key, value}});
}

bool ProjectStore::closeCurrent()
{
    m_currentId.clear();
    m_currentProjectCacheValid = false;
    emit currentChanged();
    return true;
}

QString ProjectStore::exportCurrentJson() const
{
    const int i = indexOfId(m_currentId);
    if (i < 0)
        return {};
    return QString::fromUtf8(
        QJsonDocument(m_projects.at(i).toObject()).toJson(QJsonDocument::Indented));
}

QString ProjectStore::exportAllJson() const
{
    return QString::fromUtf8(QJsonDocument(m_projects).toJson(QJsonDocument::Indented));
}

QVariantMap ProjectStore::clientObject() const
{
    const QVariantMap p = currentProject();
    const QVariant c = p.value(QStringLiteral("client"));
    if (c.typeId() == QMetaType::QVariantMap)
        return c.toMap();
    QVariantMap o;
    if (c.typeId() == QMetaType::QString)
        o.insert(QStringLiteral("name"), c.toString());
    return o;
}

bool ProjectStore::setClientObject(const QVariantMap& client)
{
    return setCurrentField(QStringLiteral("client"), client);
}

bool ProjectStore::importProjectJson(const QString& json)
{
    QJsonParseError err;
    const QJsonDocument doc = QJsonDocument::fromJson(json.toUtf8(), &err);
    if (err.error != QJsonParseError::NoError || !doc.isObject()) {
        emit errorOccurred(QStringLiteral("JSON projet invalide"));
        return false;
    }
    return importProjectObject(doc.object());
}

bool ProjectStore::importProjectObject(const QJsonObject& project)
{
    QJsonObject o = project;
    if (!o.contains(QStringLiteral("id")))
        o.insert(QStringLiteral("id"), newId());
    if (!upsertProjectObject(o, true))
        return false;
    openProject(o.value(QStringLiteral("id")).toString());
    return true;
}

QJsonObject ProjectStore::projectObject(const QString& id) const
{
    const int i = indexOfId(id);
    if (i < 0)
        return {};
    return m_projects.at(i).toObject();
}

QStringList ProjectStore::projectIds() const
{
    QStringList ids;
    ids.reserve(m_projects.size());
    for (const QJsonValue& v : m_projects)
        ids.append(v.toObject().value(QStringLiteral("id")).toString());
    return ids;
}

bool ProjectStore::upsertProjectObject(const QJsonObject& obj, bool stampUpdatedAt)
{
    QJsonObject o = obj;
    if (!o.contains(QStringLiteral("id")) || o.value(QStringLiteral("id")).toString().isEmpty())
        o.insert(QStringLiteral("id"), newId());
    if (stampUpdatedAt)
        o.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    return replaceProjectObject(o);
}

bool ProjectStore::replaceProjectObject(const QJsonObject& obj)
{
    if (m_writesBlocked) {
        emit errorOccurred(m_saveError);
        return false;
    }
    QJsonObject o = obj;
    const QString id = o.value(QStringLiteral("id")).toString();
    if (id.isEmpty()) {
        emit errorOccurred(QStringLiteral("Projet sans id"));
        return false;
    }
    const int existing = indexOfId(id);
    if (m_currentId == id)
        m_currentProjectCacheValid = false;
    if (existing >= 0) {
        m_projects.replace(existing, o);
        ++m_generation;
        emit dataChanged(index(existing), index(existing));
    } else {
        beginInsertRows({}, 0, 0);
        m_projects.prepend(o);
        ++m_generation;
        endInsertRows();
        emit countChanged();
    }
    saveAll();
    if (m_currentId == id)
        emit currentChanged();
    return true;
}

} // namespace ose
