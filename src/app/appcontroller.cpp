#include "appcontroller.h"

#include "platform.h"
#include "core/constants.h"

#include <QDesktopServices>
#include <QDir>
#include <QDateTime>
#include <QCryptographicHash>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTemporaryFile>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QHash>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QPointer>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>
#include <cmath>
#include <limits>
#include <utility>

#include "qrcodegen.hpp"
#ifdef OSE_HAS_WIDGETS
#  include <QtWidgets/QFileDialog>
#endif

namespace app {

static bool validEnergyLocation(const QVariantMap& location)
{
    const auto valid = [&](const char* key, double limit) {
        bool ok = false;
        const QVariant value = location.value(QLatin1String(key));
        const double n = value.toDouble(&ok);
        return !value.isNull() && ok && std::isfinite(n) && std::abs(n) <= limit;
    };
    return valid("lat", 90) && valid("lon", 180);
}

static QVariantMap missingEnergyLocation()
{
    return {{QStringLiteral("ok"), false}, {QStringLiteral("error"),
        QStringLiteral("Renseignez les coordonnées du site dans Lieu avant le calcul.")}};
}

static QVariantMap energyThermal(const QVariantMap& form, const QString& mode)
{
    auto thermal = form.value(QStringLiteral("thermal")).toMap();
    if (!thermal.isEmpty())
        return thermal;
    return {{QStringLiteral("model"), mode == QLatin1String("study") ? QStringLiteral("uValue") : QStringLiteral("noct")},
        {QStringLiteral("U"), form.value(QStringLiteral("mountU"), 29)},
        {QStringLiteral("wind"), form.value(QStringLiteral("wind"), 1)}};
}

// L’onglet Réseau n’effectue pas de simulation de charge. Ne pas y copier
// les résultats d’un dimensionnement (même à puissance identique).
static void addGridFinance(QVariantMap& result, double peak, double cost, double retail, double injection)
{
    const double production = result.value(QStringLiteral("prBasis")).toMap().value(QStringLiteral("energy")).toDouble();
    const double gain = production * (0.55 * retail + 0.45 * injection);
    const QVariantMap opts{{QStringLiteral("lifetime"), 25}, {QStringLiteral("discountRate"), 0.03},
                           {QStringLiteral("panelDegradation"), 0.005}};
    ose::Finance finance;
    result.insert(QStringLiteral("financeBasis"), QStringLiteral("assumed_self_use"));
    result.insert(QStringLiteral("npv"), finance.calcNPV(cost, gain, opts));
    result.insert(QStringLiteral("payback"), finance.calcPayback(cost, gain, opts));
    result.insert(QStringLiteral("incentive"), finance.calcFrenchIncentive(peak));
    result.insert(QStringLiteral("savings"), std::round(gain));
}

static bool hasSavedResult(const QJsonObject& project, std::initializer_list<const char*> keys)
{
    for (const char* key : keys)
        if (!project.value(QLatin1String(key)).toObject().isEmpty())
            return true;
    return false;
}

AppController::AppController(QObject* parent) : QObject(parent)
{
    m_projects = new ose::ProjectStore(this);
    m_solar = new ose::SolarMath(this);
    m_finance = new ose::Finance(this);
    m_cable = new ose::CableCalc(this);
    m_sizing = new ose::SizingEngine(this);
    m_offgrid = new ose::OffgridSizing(this);
    m_enedis = new ose::EnedisImport(this);
    m_inverter = new ose::InverterSizing(this);
    m_weather = new ose::WeatherClient(this);
    m_news = new ose::NewsClient(this);
    m_history = new ose::SnapshotHistory(this);
    m_pdf = new ose::PdfExport(this);
    m_share = new ose::ProjectShare(this);
    connect(m_share, &ose::ProjectShare::projectObjectReceived, this, [this](const QJsonObject& project) {
        const bool ok = m_projects->importProjectObject(project);
        emit sharedProjectImportFinished(ok);
    });
    m_siteShade = new ose::SiteShade(this);
    m_hourly = new ose::HourlyAnalysis(this);
    m_horizon = new ose::HorizonEngine(this);
    m_catalog = new ose::CatalogStore(this);
    m_geocode = new ose::GeocodeClient(this);
    m_pvgis = new ose::PvgisClient(this);
    m_terrain = new ose::TerrainClient(this);
    m_locationPipeline = new ose::LocationValidationPipeline(m_weather, m_pvgis, m_terrain, this);
    m_pipeline = new ose::ProjectPipeline(this);
    m_layout3d = new ose::Layout3D(this);
    m_layoutRoofs = new ose::LayoutRoofs(this);
    m_shadingEngine = new ose::ShadingEngine(this);
    m_yearPv = new ose::YearPv(this);
    m_syncEngine = new ose::SyncEngine(this);
    m_syncLan = new ose::SyncLan(this);
    m_syncBluetooth = new ose::SyncBluetooth(this);
    m_syncLan->setSyncEngine(m_syncEngine);
    m_syncBluetooth->setSyncEngine(m_syncEngine);
    m_syncTransport = new ose::UsbFileTransport(this);
    m_deviceAttitude = new DeviceAttitude(this);
    m_syncEngine->setStores(m_projects, m_catalog, m_history);
    // Une révision monotone protège aussi les changements A → B → A et les
    // rechargements du modèle, sans sérialiser le projet sur le thread UI.
    connect(m_projects, &ose::ProjectStore::currentChanged, this, [this] {
        ++m_projectRevision;
        scheduleResultsDiagnosis();
    });
    connect(m_projects, &QAbstractItemModel::modelReset, this, [this] {
        ++m_projectRevision;
        ++m_projectCollectionRevision;
        scheduleResultsDiagnosis();
    });
    connect(m_projects, &QAbstractItemModel::dataChanged, this, [this] { ++m_projectCollectionRevision; });
    connect(m_projects, &QAbstractItemModel::rowsInserted, this, [this] { ++m_projectCollectionRevision; });
    connect(m_projects, &QAbstractItemModel::rowsRemoved, this, [this] { ++m_projectCollectionRevision; });
    connect(m_catalog, &ose::CatalogStore::panelsChanged, this, [this] { ++m_catalogRevision; });
    connect(m_catalog, &ose::CatalogStore::invertersChanged, this, [this] { ++m_catalogRevision; });
    connect(m_catalog, &ose::CatalogStore::batteriesChanged, this, [this] { ++m_catalogRevision; });
    connect(m_history, &ose::SnapshotHistory::operationPrepared, this,
            [this](int requestId, const QString& operation, const QString& projectId,
                   const QVariantMap& result) {
        bool ok = result.value(QStringLiteral("ok")).toBool();
        if (operation == QLatin1String("save") && !ok) {
            toast(QStringLiteral("Échec de la sauvegarde dans l’historique Git"), 4500);
            return;
        }
        if (requestId != m_historyTransitionRequest)
            return;
        if (ok && (operation == QLatin1String("switch") || operation == QLatin1String("restore"))) {
            if (m_projects->currentId() != projectId
                || m_projectRevision != m_historyTransitionRevision) {
                ok = false;
                toast(QStringLiteral("Chargement annulé : le projet a changé pendant l’opération"), 5000);
                if (operation == QLatin1String("switch") && m_projects->currentId() == projectId)
                    autoSave(QStringLiteral("Modifications conservées après changement de variante"));
            } else {
                const QVariant prepared = result.value(QStringLiteral("projectObject"));
                ok = prepared.metaType() == QMetaType::fromType<QJsonObject>()
                     && m_projects->importProjectObject(prepared.toJsonObject());
                if (ok && operation == QLatin1String("restore"))
                    autoSave(QStringLiteral("Restauration %1").arg(m_historyTransitionName.left(7)));
            }
        }
        if (ok) {
            if (operation == QLatin1String("create"))
                toast(QStringLiteral("Variante « %1 » créée").arg(m_historyTransitionName), 2800);
            else if (operation == QLatin1String("switch"))
                toast(QStringLiteral("Variante « %1 » chargée").arg(m_historyTransitionName), 2800);
            else
                toast(QStringLiteral("Version restaurée"), 2800);
        } else {
            toast(QStringLiteral("Opération d’historique non terminée ; vérifiez la variante active"), 4500);
        }
        m_historyTransitionRequest = 0;
        emit historyTransitionBusyChanged();
        emit historyTransitionFinished(ok);
    });
}

bool AppController::exportCurrentReport(bool openPreview)
{
    const QString id = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(id);
    if (m_exportReportBusy || id.isEmpty() || snapshot.isEmpty()
        || historyTransitionBusy() || m_projects->saveBlocked())
        return false;
    const quint64 revision = m_projectRevision;
    m_exportReportBusy = true;
    QPointer<AppController> guard(this);
    emit exportReportBusyChanged();
    if (!guard) return true;
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this,
            [this, watcher, id, revision, openPreview] {
        QVariantMap result;
        try {
            result = watcher->result();
        } catch (const std::exception& e) {
            result.insert(QStringLiteral("error"), QString::fromUtf8(e.what()));
        } catch (...) {
            result.insert(QStringLiteral("error"), QStringLiteral("Erreur inattendue lors de la création du rapport."));
        }
        watcher->deleteLater();
        QPointer<AppController> guard(this);
        const QString path = result.value(QStringLiteral("path")).toString();
        QString error = result.value(QStringLiteral("error")).toString();
        const bool ok = !path.isEmpty();
        bool attached = false;
        if (ok && m_projects->currentId() == id && m_projectRevision == revision
            && !historyTransitionBusy() && !m_projects->saveBlocked()) {
            attached = m_projects->setCurrentField(QStringLiteral("reportPdf"), path);
            if (!guard) return;
            if (attached && m_projects->currentId() == id && m_projectRevision == revision + 1
                && !historyTransitionBusy()) {
                autoSave(QStringLiteral("Rapport PDF %1").arg(QFileInfo(path).fileName()));
                if (!guard) return;
            } else {
                attached = false;
            }
        }
        if (ok && !attached)
            error = QStringLiteral("Le projet a changé ou ne peut pas être enregistré ; le PDF créé n’y a pas été associé.");
        if (!ok && error.isEmpty())
            error = QStringLiteral("Échec de la création du rapport PDF.");
        emit exportReportFinished(ok, path, error, openPreview, attached);
        if (!guard) return;
        m_exportReportBusy = false;
        emit exportReportBusyChanged();
    });
    watcher->setFuture(QtConcurrent::run([snapshot] {
        ose::PdfExport exporter;
        const QString path = exporter.exportSimulationReport(snapshot.toVariantMap());
        return QVariantMap{{QStringLiteral("path"), path}, {QStringLiteral("error"), exporter.lastError()}};
    }));
    return true;
}

void AppController::scheduleResultsDiagnosis()
{
    const bool notify = m_resultsDiagnosis.value(QStringLiteral("ready")).toBool()
                        || m_resultsDiagnosis.contains(QStringLiteral("error"));
    m_resultsDiagnosis = {{QStringLiteral("ready"), false}};
    if (!m_diagnosisRunning && !m_diagnosisScheduled) {
        m_diagnosisScheduled = true;
        QTimer::singleShot(0, this, &AppController::startResultsDiagnosis);
    }
    if (notify)
        emit resultsDiagnosisChanged();
}

void AppController::startResultsDiagnosis()
{
    m_diagnosisScheduled = false;
    if (m_diagnosisRunning) return;
    const QString id = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(id);
    if (id.isEmpty() || snapshot.isEmpty()) {
        m_resultsDiagnosis = {{QStringLiteral("ready"), true}, {QStringLiteral("stale"), false}};
        emit resultsDiagnosisChanged();
        return;
    }
    const quint64 revision = m_projectRevision;
    m_diagnosisRunning = true;
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, revision, id] {
        QVariantMap diagnosis;
        try {
            diagnosis = watcher->result();
        } catch (const std::exception& e) {
            diagnosis.insert(QStringLiteral("error"), QString::fromUtf8(e.what()));
        } catch (...) {
            diagnosis.insert(QStringLiteral("error"), QStringLiteral("Échec du diagnostic des résultats."));
        }
        watcher->deleteLater();
        m_diagnosisRunning = false;
        if (revision != m_projectRevision || id != m_projects->currentId()) {
            scheduleResultsDiagnosis();
            return;
        }
        diagnosis.insert(QStringLiteral("ready"), !diagnosis.contains(QStringLiteral("error")));
        m_resultsDiagnosis = diagnosis;
        emit resultsDiagnosisChanged();
    });
    watcher->setFuture(QtConcurrent::run([snapshot] {
        ose::ProjectPipeline pipeline;
        return pipeline.staleDiagnosis(snapshot.toVariantMap());
    }));
}

bool AppController::init()
{
    m_projects->load();
    m_catalog->load();
    m_news->refresh();
    // Pas de check MAJ automatique au démarrage (bruyant en dev ; bouton Hub / menu).
    return true;
}

void AppController::setCurrentTab(const QString& tab)
{
    if (m_currentTab == tab)
        return;
    m_currentTab = tab;
    emit currentTabChanged();
}

void AppController::openWorkspace()
{
    if (m_inWorkspace)
        return;
    m_inWorkspace = true;
    emit inWorkspaceChanged();
}

void AppController::closeWorkspace()
{
    // D’abord quitter le workspace (Loader détruit l’UI), puis fermer le projet.
    // Sinon currentChanged avec id vide pendant que ProjectBar / Pipeline sont encore montés.
    if (m_inWorkspace) {
        m_inWorkspace = false;
        emit inWorkspaceChanged();
    }
    m_projects->closeCurrent();
}

bool AppController::shareFile(const QString& filename, const QString& mime,
                              const QString& base64Data)
{
    const QByteArray raw = QByteArray::fromBase64(base64Data.toLatin1());
    if (raw.isEmpty() && !base64Data.isEmpty())
        return false;
    return platformShareFile(filename, mime, raw);
}

bool AppController::openPdf(const QString& filename, const QString& base64Data)
{
    const QByteArray raw = QByteArray::fromBase64(base64Data.toLatin1());
    if (raw.isEmpty())
        return false;
    return platformOpenPdf(filename, raw);
}

bool AppController::openPdfFromUrl(const QString& url)
{
    return platformOpenPdfFromUrl(url);
}

bool AppController::openLocalFile(const QString& path)
{
    if (path.isEmpty())
        return false;
    return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

QString AppController::tempExportPath(const QString& prefix, const QString& ext)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::TempLocation);
    QDir().mkpath(dir);
    const QString safePrefix = prefix.isEmpty() ? QStringLiteral("ose") : prefix;
    const QString safeExt = ext.isEmpty() ? QStringLiteral("png") : ext;
    return dir + QLatin1Char('/') + safePrefix + QLatin1Char('-')
           + QString::number(QDateTime::currentMSecsSinceEpoch()) + QLatin1Char('.') + safeExt;
}

bool AppController::pickImportFile()
{
    return platformPickImportFile();
}

QString AppController::pollImportResult()
{
    return platformPollImportResult();
}

bool AppController::requestCameraPermission()
{
    return platformRequestCameraPermission();
}

QString AppController::pollCameraPermission()
{
    return platformPollCameraPermission();
}

bool AppController::hasCameraPermission()
{
    return platformHasCameraPermission();
}

bool AppController::ensureInstallPermission()
{
    return platformEnsureInstallPermission();
}

QString AppController::openFileDialog(const QString& filter)
{
#ifdef OSE_HAS_WIDGETS
    return QFileDialog::getOpenFileName(
        nullptr, QStringLiteral("Ouvrir"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation),
        filter.isEmpty() ? QStringLiteral("Tous (*.*)") : filter);
#else
    Q_UNUSED(filter);
    return {};
#endif
}

bool AppController::saveTextFile(const QString& suggestedName, const QString& content)
{
#ifdef OSE_HAS_WIDGETS
    const QString path = QFileDialog::getSaveFileName(
        nullptr, QStringLiteral("Enregistrer"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QLatin1Char('/')
            + suggestedName,
        QStringLiteral("Tous (*.*)"));
    if (path.isEmpty())
        return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(content.toUtf8());
    return true;
#else
    Q_UNUSED(suggestedName);
    Q_UNUSED(content);
    return false;
#endif
}

bool AppController::saveBinaryFile(const QString& suggestedName, const QString& base64Data)
{
#ifdef OSE_HAS_WIDGETS
    const QString path = QFileDialog::getSaveFileName(
        nullptr, QStringLiteral("Enregistrer"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QLatin1Char('/')
            + suggestedName,
        QStringLiteral("Tous (*.*)"));
    if (path.isEmpty())
        return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(QByteArray::fromBase64(base64Data.toLatin1()));
    return true;
#else
    Q_UNUSED(suggestedName);
    Q_UNUSED(base64Data);
    return false;
#endif
}

void AppController::toast(const QString& message, int ms)
{
    emit toastRequested(message, ms);
}

void AppController::openMateriel()
{
    emit materielRequested();
}

bool AppController::autoSave(const QString& message)
{
    if (!m_projects || !m_history || m_projects->currentId().isEmpty())
        return false;
    const QString projectId = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(projectId);
    if (snapshot.isEmpty())
        return false;
    m_history->enqueue(QStringLiteral("save"), projectId,
                       {{QStringLiteral("projectSnapshot"), snapshot}, {QStringLiteral("message"), message}});
    return true; // acceptée dans la file ; l’échec éventuel est signalé à la fin
}

int AppController::calculateOffgridAsync(const QVariantMap& inputs)
{
    const QString id = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(id);
    if (id.isEmpty() || snapshot.isEmpty() || historyTransitionBusy() || m_projects->saveBlocked())
        return -1;
    QVariantMap values;
    for (const char* key : {"day", "night", "dod", "coverage", "deficit"})
        values.insert(QLatin1String(key), inputs.value(QLatin1String(key)).toDouble());
    for (const char* key : {"mode", "technology", "batteryId"})
        values.insert(QLatin1String(key), inputs.value(QLatin1String(key)).toString());
    const QJsonObject formSnapshot = snapshot.value(QStringLiteral("formState")).toObject();
    QString batteryId = formSnapshot.value(QStringLiteral("batteryId")).toString();
    if (batteryId.isEmpty()) batteryId = values.value(QStringLiteral("batteryId")).toString();
    const QVariantMap battery = m_catalog->getBattery(batteryId);
    const quint64 revision = m_projectRevision;
    const quint64 catalogRevision = m_catalogRevision;
    if (m_offgridRequestId == std::numeric_limits<int>::max()) m_offgridRequestId = 0;
    const int request = ++m_offgridRequestId;
    m_offgridPendingId = 0;
    m_offgridPendingProject = {};
    m_offgridPendingResult.clear();
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this,
            [this, watcher, id, revision, catalogRevision, request] {
        const QVariantMap response = watcher->result();
        watcher->deleteLater();
        if (request != m_offgridRequestId || m_projects->currentId() != id
            || revision != m_projectRevision || catalogRevision != m_catalogRevision
            || historyTransitionBusy() || m_projects->saveBlocked()) {
            emit offgridCalculationReady(request, false,
                QStringLiteral("Calcul annulé : le projet ou le catalogue a changé."), {});
            return;
        }
        if (!response.value(QStringLiteral("ok")).toBool()) {
            emit offgridCalculationReady(request, false, response.value(QStringLiteral("error")).toString(), {});
            return;
        }
        m_offgridPendingId = request;
        m_offgridPendingRevision = revision;
        m_offgridPendingCatalogRevision = catalogRevision;
        m_offgridPendingProjectId = id;
        m_offgridPendingProject = response.value(QStringLiteral("project")).toJsonObject();
        m_offgridPendingResult = response.value(QStringLiteral("result")).toMap();
        const QVariantMap result = m_offgridPendingResult;
        const QPointer<AppController> guard(this);
        emit offgridCalculationReady(request, true, {}, result);
        // Le destinataire valide pendant le signal ; sinon libérer l'instantané.
        if (guard && m_offgridPendingId == request) {
            m_offgridPendingId = 0;
            m_offgridPendingProject = {};
            m_offgridPendingResult.clear();
        }
    });
    watcher->setFuture(QtConcurrent::run([snapshot, values, battery] {
        QVariantMap project = snapshot.toVariantMap();
        const QVariantList weather = project.value(QStringLiteral("weatherData")).toList();
        // Le moteur valide la météo sélectionnée ; l’étude peut être horaire uniquement.
        QVariantMap form = project.value(QStringLiteral("formState")).toMap();
        const QVariantMap loc = project.value(QStringLiteral("location")).toMap();
        if (!validEnergyLocation(loc))
            return missingEnergyLocation();
        const QVariantMap site = project.value(QStringLiteral("siteSurvey")).toMap();
        const QVariantMap en = project.value(QStringLiteral("enedisImport")).toMap();
        const double day = values.value(QStringLiteral("day")).toDouble();
        const double night = values.value(QStringLiteral("night")).toDouble();
        if (day + night <= 0)
            return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"),
                QStringLiteral("Renseignez la conso jour et/ou nuit (kWh/j)")}};
        const double dailyWh = std::floor((day + night) * 1000 + 0.5);
        double fixedKwh = battery.value(QStringLiteral("energy_kwh")).toDouble();
        if (fixedKwh == 0 && !form.value(QStringLiteral("batteryId")).toString().isEmpty())
            fixedKwh = form.value(QStringLiteral("battKwh")).toDouble();
        const QString mode = form.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString();
        QVariantMap params{{QStringLiteral("lat"), loc.value(QStringLiteral("lat"))},
            {QStringLiteral("lon"), loc.value(QStringLiteral("lon"))},
            {QStringLiteral("weatherData"), weather}, {QStringLiteral("dayKwhPerDay"), day},
            {QStringLiteral("nightKwhPerDay"), night}, {QStringLiteral("dailyConsumptionWh"), dailyWh},
            {QStringLiteral("dod"), values.value(QStringLiteral("dod"))},
            {QStringLiteral("coverageTarget"), values.value(QStringLiteral("coverage"))},
            {QStringLiteral("tilt"), form.value(QStringLiteral("tilt"), 30)},
            {QStringLiteral("azimuth"), form.value(QStringLiteral("azimuth"), 0)},
            {QStringLiteral("battCostPerKwh"), 400}, {QStringLiteral("pvCostPerKwc"), 1000},
            {QStringLiteral("maxDeficitDaysPct"), values.value(QStringLiteral("deficit"))},
            {QStringLiteral("mode"), values.value(QStringLiteral("mode"))},
            {QStringLiteral("monthlyLoss"), site.value(QStringLiteral("monthlyLoss"))},
            {QStringLiteral("halfHourlyKeep"), site.value(QStringLiteral("halfHourlyKeep"))},
            {QStringLiteral("annualLossPct"), site.value(QStringLiteral("annualLossPct"), 0)},
            {QStringLiteral("energyMode"), mode},
            {QStringLiteral("hourlyWeatherData"), project.value(QStringLiteral("hourlyWeatherData"))},
            {QStringLiteral("losses"), form.value(QStringLiteral("losses"), 14)}};
        if (form.contains(QStringLiteral("lossTree"))) params.insert(QStringLiteral("lossTree"), form.value(QStringLiteral("lossTree")));
        params.insert(QStringLiteral("thermal"), energyThermal(form, mode));
        if (fixedKwh > 0) params.insert(QStringLiteral("battKwhFixed"), fixedKwh);
        const QVariantList profile = en.value(QStringLiteral("halfHourlyProfile")).toList();
        if (en.value(QStringLiteral("halfHourly")).toBool())
            params.insert(QStringLiteral("halfHourlyLoadProfile"), profile);
        const QVariantMap result = ose::OffgridSizing().run(params);
        if (result.contains(QStringLiteral("ok")) && !result.value(QStringLiteral("ok")).toBool())
            return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), result.value(QStringLiteral("error"))}};
        const QVariantMap best = result.value(QStringLiteral("best")).toMap();
        form.insert(QStringLiteral("Ppeak"), best.value(QStringLiteral("Ppeak")));
        form.insert(QStringLiteral("battKwh"), fixedKwh != 0 ? QVariant(fixedKwh) : best.value(QStringLiteral("battKwh")));
        const QString batteryId = battery.value(QStringLiteral("id")).toString();
        const QString batteryName = battery.value(QStringLiteral("name")).toString();
        if (!batteryId.isEmpty()) form.insert(QStringLiteral("batteryId"), batteryId);
        else if (!form.contains(QStringLiteral("batteryId"))) form.insert(QStringLiteral("batteryId"), QString());
        if (!batteryName.isEmpty()) form.insert(QStringLiteral("batteryModel"), batteryName);
        else if (!form.contains(QStringLiteral("batteryModel"))) form.insert(QStringLiteral("batteryModel"), QString());
        form.insert(QStringLiteral("dailyWh"), dailyWh);
        form.insert(QStringLiteral("loadDayKwh"), day);
        form.insert(QStringLiteral("loadNightKwh"), night);
        form.insert(QStringLiteral("battTech"), values.value(QStringLiteral("technology")));
        form.insert(QStringLiteral("dod"), values.value(QStringLiteral("dod")));
        form.insert(QStringLiteral("offgridCoverageTarget"), values.value(QStringLiteral("coverage")));
        form.insert(QStringLiteral("maxDeficitDaysPct"), values.value(QStringLiteral("deficit")));
        form.insert(QStringLiteral("offgridMode"), values.value(QStringLiteral("mode")));
        project.insert(QStringLiteral("formState"), form);
        project.insert(QStringLiteral("offgridResult"), result);
        const QVariantMap parts = ose::ProjectPipeline().fingerprintParts(project);
        const QByteArray json = QJsonDocument(QJsonObject::fromVariantMap(parts)).toJson(QJsonDocument::Compact);
        QJsonObject updated = snapshot;
        updated.insert(QStringLiteral("formState"), QJsonObject::fromVariantMap(form));
        updated.insert(QStringLiteral("offgridResult"), QJsonObject::fromVariantMap(result));
        if (!hasSavedResult(snapshot, {"sizingResult", "gridResult", "pvsystBalances"})) {
            updated.insert(QStringLiteral("resultsBasis"), QJsonObject::fromVariantMap(parts));
            updated.insert(QStringLiteral("resultsFingerprint"), QString::fromLatin1(QCryptographicHash::hash(json, QCryptographicHash::Sha1).toHex()));
        }
        updated.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        return QVariantMap{{QStringLiteral("ok"), true}, {QStringLiteral("project"), updated}, {QStringLiteral("result"), result}};
    }));
    return request;
}

bool AppController::commitOffgridCalculation(int requestId)
{
    if (requestId != m_offgridPendingId || requestId != m_offgridRequestId || requestId <= 0)
        return false;
    const quint64 revision = m_offgridPendingRevision;
    const quint64 catalogRevision = m_offgridPendingCatalogRevision;
    const QString id = m_offgridPendingProjectId;
    const QJsonObject project = m_offgridPendingProject;
    const QVariantMap best = m_offgridPendingResult.value(QStringLiteral("best")).toMap();
    m_offgridPendingId = 0;
    m_offgridPendingProject = {};
    m_offgridPendingResult.clear();
    if (m_projects->currentId() != id || m_projectRevision != revision
        || m_catalogRevision != catalogRevision || historyTransitionBusy() || m_projects->saveBlocked()
        || !m_projects->replaceProjectObject(project))
        return false;
    if (m_projects->currentId() != id || m_projectRevision != revision + 1
        || m_catalogRevision != catalogRevision || historyTransitionBusy() || requestId != m_offgridRequestId)
        return false;
    autoSave(QStringLiteral("Calcul hors-réseau — %1 kWc · %2 kWh batterie")
                 .arg(best.value(QStringLiteral("Ppeak")).toDouble())
                 .arg(best.value(QStringLiteral("battKwh")).toDouble()));
    return true;
}

int AppController::prepareSizingBasis(const QVariantMap& form, const QVariantList& monthly)
{
    const QString id = m_projects->currentId();
    QJsonObject snapshot = m_projects->projectObject(id);
    if (id.isEmpty() || snapshot.isEmpty() || historyTransitionBusy() || m_projects->saveBlocked())
        return -1;

    // Seuls le formulaire et les douze valeurs mensuelles traversent la frontière QML.
    // Les séries horaires/ombrages sont partagées avec le worker sous forme JSON native.
    snapshot.insert(QStringLiteral("formState"), QJsonObject::fromVariantMap(form));
    snapshot.insert(QStringLiteral("monthlyKwh"), QJsonArray::fromVariantList(monthly));
    const quint64 revision = m_projectRevision;
    const quint64 catalogRevision = m_catalogRevision;
    if (m_sizingBasisRequestId == std::numeric_limits<int>::max()) m_sizingBasisRequestId = 0;
    const int request = ++m_sizingBasisRequestId;
    using Basis = QPair<QString, QVariantMap>;
    auto* watcher = new QFutureWatcher<Basis>(this);
    connect(watcher, &QFutureWatcher<Basis>::finished, this,
            [this, watcher, id, revision, catalogRevision, request] {
        watcher->deleteLater();
        if (request != m_sizingBasisRequestId || id != m_projects->currentId()
            || revision != m_projectRevision || catalogRevision != m_catalogRevision
            || historyTransitionBusy() || m_projects->saveBlocked()) {
            emit sizingBasisReady(request, {}, {}, QStringLiteral("Les données ont changé — relancez le calcul."));
            return;
        }
        Basis result;
        try {
            result = watcher->result();
        } catch (...) {
            emit sizingBasisReady(request, {}, {}, QStringLiteral("Impossible de calculer l’empreinte du dimensionnement."));
            return;
        }
        emit sizingBasisReady(request, result.first, result.second, {});
    });
    watcher->setFuture(QtConcurrent::run([snapshot] {
        if (hasSavedResult(snapshot, {"gridResult", "offgridResult"}))
            return Basis{snapshot.value(QStringLiteral("resultsFingerprint")).toString(),
                         snapshot.value(QStringLiteral("resultsBasis")).toObject().toVariantMap()};
        const QVariantMap basis = ose::ProjectPipeline().fingerprintParts(snapshot.toVariantMap());
        const QByteArray json = QJsonDocument(QJsonObject::fromVariantMap(basis)).toJson(QJsonDocument::Compact);
        return Basis{QString::fromLatin1(QCryptographicHash::hash(json, QCryptographicHash::Sha1).toHex()), basis};
    }));
    return request;
}

int AppController::calculateGridAsync(const QVariantMap& inputs)
{
    const QString id = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(id);
    if (id.isEmpty() || snapshot.isEmpty() || historyTransitionBusy() || m_projects->saveBlocked())
        return -1;

    // Ne jamais transmettre un objet JS ou un QObject au worker.
    QVariantMap values;
    for (const char* key : {"Ppeak", "losses", "tilt", "azimuth", "systemCost", "kwhPrice"})
        values.insert(QLatin1String(key), inputs.value(QLatin1String(key)).toDouble());
    for (const char* key : {"panelId", "inverterId", "batteryId"})
        values.insert(QLatin1String(key), inputs.value(QLatin1String(key)).toString());
    const QVariantMap panel = m_catalog->getPanel(values.value(QStringLiteral("panelId")).toString());
    const QVariantMap inverter = m_catalog->getInverter(values.value(QStringLiteral("inverterId")).toString());
    const QVariantMap battery = m_catalog->getBattery(values.value(QStringLiteral("batteryId")).toString());
    const quint64 revision = m_projectRevision;
    const quint64 catalogRevision = m_catalogRevision;
    if (m_gridRequestId == std::numeric_limits<int>::max())
        m_gridRequestId = 0;
    const int request = ++m_gridRequestId;
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this,
            [this, watcher, id, revision, catalogRevision, request] {
        const QVariantMap response = watcher->result();
        watcher->deleteLater();
        if (request != m_gridRequestId || m_projects->currentId() != id
            || revision != m_projectRevision || catalogRevision != m_catalogRevision
            || historyTransitionBusy()) {
            emit gridCalculationFinished(request, false,
                QStringLiteral("Calcul annulé : le projet ou le catalogue a changé."), {});
            return;
        }
        if (!response.value(QStringLiteral("ok")).toBool()) {
            emit gridCalculationFinished(request, false, response.value(QStringLiteral("error")).toString(), {});
            return;
        }
        const QJsonObject project = response.value(QStringLiteral("project")).toJsonObject();
        if (!m_projects->replaceProjectObject(project)) {
            emit gridCalculationFinished(request, false, QStringLiteral("Impossible d’enregistrer le résultat."), {});
            return;
        }
        // Les signaux du modèle peuvent être réentrants (changement de projet ou
        // édition pendant replaceProjectObject). Ne pas publier un résultat ancien.
        if (request != m_gridRequestId || historyTransitionBusy()
            || m_projects->currentId() != id || m_projectRevision != revision + 1
            || catalogRevision != m_catalogRevision) {
            emit gridCalculationFinished(request, false,
                QStringLiteral("Résultat appliqué, mais le projet ou l’opération active a changé entre-temps."), {});
            return;
        }
        const QVariantMap result = response.value(QStringLiteral("result")).toMap();
        autoSave(QStringLiteral("Calcul réseau — %1 kWc · %2 kWh/an")
                     .arg(response.value(QStringLiteral("Ppeak")).toDouble())
                     .arg(result.value(QStringLiteral("E_annual")).toInt()));
        emit gridCalculationFinished(request, true, {}, result);
    });
    watcher->setFuture(QtConcurrent::run([snapshot, values, panel, inverter, battery] {
        QVariantMap project = snapshot.toVariantMap();
        const QVariantList weather = project.value(QStringLiteral("weatherData")).toList();
        QVariantMap form = project.value(QStringLiteral("formState")).toMap();
        const QVariantMap loc = project.value(QStringLiteral("location")).toMap();
        if (!validEnergyLocation(loc))
            return missingEnergyLocation();
        const QVariantMap site = project.value(QStringLiteral("siteSurvey")).toMap();
        const QString mode = form.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString();
        const double loss = values.value(QStringLiteral("losses")).toDouble();
        QVariantMap tree = form.value(QStringLiteral("lossTree")).toMap();
        // Une modification du pourcentage dans l'onglet réseau remplace l'arbre
        // précédent ; sinon conserver les pertes détaillées configurées.
        if (tree.isEmpty() || std::abs(loss - form.value(QStringLiteral("losses"), 14).toDouble()) > 1e-9)
            tree = ose::YearPv::defaultLossTree(loss);
        form.insert(QStringLiteral("losses"), loss);
        form.insert(QStringLiteral("lossTree"), tree);
        QVariantMap params = values;
        params.insert(QStringLiteral("lat"), loc.value(QStringLiteral("lat")));
        params.insert(QStringLiteral("lon"), loc.value(QStringLiteral("lon")));
        params.insert(QStringLiteral("weatherData"), weather);
        params.insert(QStringLiteral("lossTree"), tree);
        params.insert(QStringLiteral("monthlyLoss"), site.value(QStringLiteral("monthlyLoss")));
        params.insert(QStringLiteral("annualLossPct"), site.value(QStringLiteral("annualLossPct"), 0));
        params.insert(QStringLiteral("halfHourlyKeep"), site.value(QStringLiteral("halfHourlyKeep")));
        params.insert(QStringLiteral("energyMode"), mode);
        params.insert(QStringLiteral("hourlyWeatherData"), project.value(QStringLiteral("hourlyWeatherData")));
        params.insert(QStringLiteral("thermal"), energyThermal(form, mode));
        params.insert(QStringLiteral("useInverterModel"), form.value(QStringLiteral("useInverterModel"), false));
        if (form.value(QStringLiteral("pacNom")).toDouble() > 0)
            params.insert(QStringLiteral("pacNom"), form.value(QStringLiteral("pacNom")));
        params.insert(QStringLiteral("etaEuro"), form.value(QStringLiteral("etaEuro"), 0.97));
        QVariantMap result = ose::SolarMath().gridSystemAnnual(params);
        if (result.contains(QStringLiteral("ok")) && !result.value(QStringLiteral("ok")).toBool())
            return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), result.value(QStringLiteral("error"))}};
        const double ppeak = values.value(QStringLiteral("Ppeak")).toDouble();
        const double retail = values.value(QStringLiteral("kwhPrice")).toDouble();
        addGridFinance(result, ppeak, values.value(QStringLiteral("systemCost")).toDouble(), retail,
                       form.value(QStringLiteral("injectionPrice"), 0.04).toDouble());
        form.insert(QStringLiteral("gridKwhPrice"), retail);
        for (const char* key : {"Ppeak", "tilt", "azimuth", "systemCost", "panelId", "inverterId"})
            form.insert(QLatin1String(key), values.value(QLatin1String(key)));
        double wp = panel.value(QStringLiteral("wp")).toDouble();
        if (!wp) wp = panel.value(QStringLiteral("pmax")).toDouble();
        form.insert(QStringLiteral("panelWp"), wp ? wp : 400);
        const auto modelName = [](const QVariantMap& item, const QString& fallback) {
            QString brand = item.value(QStringLiteral("fabricant")).toString();
            if (brand.isEmpty()) brand = item.value(QStringLiteral("brand")).toString();
            QString model = item.value(QStringLiteral("model")).toString();
            if (model.isEmpty()) model = fallback;
            return brand + QLatin1Char(' ') + model;
        };
        form.insert(QStringLiteral("panelModel"), modelName(panel, QStringLiteral("Module")));
        form.insert(QStringLiteral("inverterModel"), modelName(inverter, QStringLiteral("Onduleur")));
        const QString batteryId = values.value(QStringLiteral("batteryId")).toString();
        if (!batteryId.isEmpty()) {
            form.insert(QStringLiteral("batteryId"), batteryId);
            form.insert(QStringLiteral("batteryModel"), battery.value(QStringLiteral("name")).toString());
        }
        QJsonObject updated = snapshot;
        updated.insert(QStringLiteral("formState"), QJsonObject::fromVariantMap(form));
        updated.insert(QStringLiteral("gridResult"), QJsonObject::fromVariantMap(result));
        updated.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
        project.insert(QStringLiteral("formState"), form);
        project.insert(QStringLiteral("gridResult"), result);
        ose::ProjectPipeline pipeline;
        const QVariantMap parts = pipeline.fingerprintParts(project);
        if (!hasSavedResult(snapshot, {"sizingResult", "offgridResult", "pvsystBalances"})) {
            updated.insert(QStringLiteral("resultsFingerprint"), pipeline.fingerprint(project));
            updated.insert(QStringLiteral("resultsBasis"), QJsonObject::fromVariantMap(parts));
        }
        return QVariantMap{{QStringLiteral("ok"), true}, {QStringLiteral("project"), updated},
                           {QStringLiteral("result"), result}, {QStringLiteral("Ppeak"), ppeak}};
    }));
    return request;
}

int AppController::refreshGitHistory()
{
    if (!m_projects || !m_history || m_projects->currentId().isEmpty())
        return -1;
    const QString projectId = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(projectId);
    if (snapshot.isEmpty())
        return -1;
    return m_history->enqueue(QStringLiteral("refresh"), projectId,
                              {{QStringLiteral("projectSnapshot"), snapshot}});
}

bool AppController::createGitBranch(const QString& branchName)
{
    if (!m_projects || !m_history || m_projects->currentId().isEmpty()
        || historyTransitionBusy() || branchName.trimmed().isEmpty())
        return false;
    const QString projectId = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(projectId);
    if (snapshot.isEmpty()) return false;
    m_historyTransitionRevision = m_projectRevision;
    m_historyTransitionName = branchName.trimmed();
    m_historyTransitionRequest = m_history->enqueue(QStringLiteral("create"), projectId,
        {{QStringLiteral("projectSnapshot"), snapshot}, {QStringLiteral("name"), m_historyTransitionName}});
    emit historyTransitionBusyChanged();
    return true;
}

bool AppController::switchGitBranch(const QString& branchName)
{
    if (!m_projects || !m_history || m_projects->currentId().isEmpty()
        || historyTransitionBusy() || branchName.trimmed().isEmpty())
        return false;
    const QString projectId = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(projectId);
    if (snapshot.isEmpty()) return false;
    m_historyTransitionRevision = m_projectRevision;
    m_historyTransitionName = branchName.trimmed();
    m_historyTransitionRequest = m_history->enqueue(QStringLiteral("switch"), projectId,
        {{QStringLiteral("projectSnapshot"), snapshot}, {QStringLiteral("name"), m_historyTransitionName}});
    emit historyTransitionBusyChanged();
    return true;
}

bool AppController::restoreGitCommit(const QString& hash)
{
    if (!m_projects || !m_history || m_projects->currentId().isEmpty()
        || historyTransitionBusy() || hash.isEmpty())
        return false;
    if (m_projects->projectObject(m_projects->currentId()).isEmpty()) return false;
    m_historyTransitionRevision = m_projectRevision;
    m_historyTransitionName = hash;
    m_historyTransitionRequest = m_history->enqueue(QStringLiteral("restore"), m_projects->currentId(),
                                                    {{QStringLiteral("name"), hash}});
    emit historyTransitionBusyChanged();
    return true;
}

static QVariantMap calculateStaleResults(const QJsonObject& snapshot)
{
    QVariantMap out{{QStringLiteral("ok"), false}};
    QVariantMap project = snapshot.toVariantMap();
    ose::SizingEngine sizingEngine;
    ose::OffgridSizing offgridEngine;
    ose::SolarMath solar;
    ose::ProjectPipeline pipeline;
    const QVariantList weather = project.value(QStringLiteral("weatherData")).toList();
    const QVariantMap loc = project.value(QStringLiteral("location")).toMap();
    QVariantMap form = project.value(QStringLiteral("formState")).toMap();
    const QVariantMap site = project.value(QStringLiteral("siteSurvey")).toMap();
    const QString install = project.value(QStringLiteral("installType")).toString();
    if (!validEnergyLocation(loc))
        return missingEnergyLocation();
    const double lat = loc.value(QStringLiteral("lat")).toDouble();
    const double lon = loc.value(QStringLiteral("lon")).toDouble();
    const double tilt = form.value(QStringLiteral("tilt"), 30).toDouble();
    const double azimuth = form.value(QStringLiteral("azimuth"), 0).toDouble();
    const QString energyMode = form.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString();
    const QVariantMap hourly = project.value(QStringLiteral("hourlyWeatherData")).toMap();
    const bool studyMode = energyMode == QLatin1String("study");
    if (studyMode && !hourly.isEmpty()) {
        if (!ose::YearPv::hasCompleteHourlyYear(hourly))
            return ose::YearPv::incompleteHourlyYearError();
    } else if (!ose::SolarMath::hasCompleteMonthlyWeather(weather)) {
        out.insert(QStringLiteral("error"), ose::SolarMath::incompleteMonthlyWeatherError().value(QStringLiteral("error")));
        out.insert(QStringLiteral("missingWeather"), true);
        return out;
    }
    const QVariantMap enedis = project.value(QStringLiteral("enedisImport")).toMap();
    const double dayLoad = form.value(QStringLiteral("loadDayKwh"), enedis.value(QStringLiteral("loadDayKwh"), 0)).toDouble();
    const double nightLoad = form.value(QStringLiteral("loadNightKwh"), enedis.value(QStringLiteral("loadNightKwh"), 0)).toDouble();
    const double dayShare = dayLoad + nightLoad > 0 ? dayLoad / (dayLoad + nightLoad) : 0.55;

    QVariantList monthly = project.value(QStringLiteral("monthlyKwh")).toList();
    const double annual = form.value(QStringLiteral("annualKwh"), 4500).toDouble();
    if (monthly.isEmpty()) {
        monthly.clear();
        const double v = annual / 12.0;
        for (int i = 0; i < 12; ++i)
            monthly.append(v);
    }

    const bool wantSizing = project.contains(QStringLiteral("sizingResult"))
                            || install == QLatin1String("grid")
                            || install == QLatin1String("hybrid");
    const bool wantOff = project.contains(QStringLiteral("offgridResult"))
                         || install == QLatin1String("offgrid")
                         || install == QLatin1String("hybrid");
    const bool wantGrid = project.contains(QStringLiteral("gridResult"))
                          || install == QLatin1String("grid")
                          || (install == QLatin1String("hybrid")
                              && project.contains(QStringLiteral("gridResult")));

    QStringList done;
    QVariantMap patch;

    if (wantSizing) {
        const auto tariff = form.value(QStringLiteral("tariff")).toString();
        const double sizingPrice = tariff == QLatin1String("hphc")
            ? 0.55 * form.value(QStringLiteral("priceHp"), 0.2516).toDouble()
                + 0.45 * form.value(QStringLiteral("priceHc"), 0.2516).toDouble()
            : form.value(QStringLiteral("priceBase"), 0.2516).toDouble();
        QVariantMap input{
            {QStringLiteral("lat"), lat}, {QStringLiteral("lon"), lon},
            {QStringLiteral("weatherData"), weather},
            {QStringLiteral("monthlyKwh"), monthly},
            {QStringLiteral("annualKwh"), annual},
            {QStringLiteral("energyMode"), energyMode},
            {QStringLiteral("hourlyWeatherData"), hourly},
            {QStringLiteral("thermal"), energyThermal(form, energyMode)},
            {QStringLiteral("halfHourlyKeep"), site.value(QStringLiteral("halfHourlyKeep"))},
            {QStringLiteral("lossTree"), form.value(QStringLiteral("lossTree"))},
            {QStringLiteral("priceBase"), sizingPrice},
            {QStringLiteral("electricityIncreasePct"), form.value(QStringLiteral("electricityIncreasePct"), 100 * ose::kElecEscalation)},
            {QStringLiteral("injectionPrice"), form.value(QStringLiteral("injectionPrice"), 0.04)},
            {QStringLiteral("tilt"), tilt},
            {QStringLiteral("azimuth"), azimuth},
            {QStringLiteral("strategy"), form.value(QStringLiteral("strategy"), QStringLiteral("roi"))},
            {QStringLiteral("installType"), install},
            {QStringLiteral("battKwh"), form.value(QStringLiteral("battKwh"), 0)},
            {QStringLiteral("dod"), form.value(QStringLiteral("battDod"),
                                               form.value(QStringLiteral("dod"), 80))},
            {QStringLiteral("dayShare"), dayShare},
            {QStringLiteral("losses"), form.value(QStringLiteral("losses"), 14)},
            {QStringLiteral("costPerKwc"), form.value(QStringLiteral("costPerKwc"), 1200)},
            {QStringLiteral("coverageTarget"), form.value(QStringLiteral("coverageTarget"), 70)},
            {QStringLiteral("limitMode"), form.value(QStringLiteral("limitMode"), QStringLiteral("none"))},
            {QStringLiteral("roofAreaM2"), form.value(QStringLiteral("roofAreaM2"), form.value(QStringLiteral("roofArea"), 40))},
            {QStringLiteral("panelAreaM2"), form.value(QStringLiteral("panelAreaM2"), 2.0)},
            {QStringLiteral("fixedPpeak"), form.value(QStringLiteral("fixedPpeak"), 0)},
            {QStringLiteral("panelWp"), form.value(QStringLiteral("panelWp"), 400)},
            {QStringLiteral("panelCount"), form.value(QStringLiteral("panelCount"), 1)},
            {QStringLiteral("monthlyLoss"), site.value(QStringLiteral("monthlyLoss"))},
            {QStringLiteral("annualLossPct"), site.value(QStringLiteral("annualLossPct"))},
        };
        input.insert(QStringLiteral("useInverterModel"), form.value(QStringLiteral("useInverterModel"), false));
        if (form.value(QStringLiteral("pacNom")).toDouble() > 0)
            input.insert(QStringLiteral("pacNom"), form.value(QStringLiteral("pacNom")));
        input.insert(QStringLiteral("etaEuro"), form.value(QStringLiteral("etaEuro"), 0.97));
        if (dayLoad + nightLoad > 0) {
            input.insert(QStringLiteral("loadDayKwh"), dayLoad);
            input.insert(QStringLiteral("loadNightKwh"), nightLoad);
        }
        if (form.value(QStringLiteral("limitMode")).toString() == QLatin1String("panels"))
            input.insert(QStringLiteral("systemCost"), form.value(QStringLiteral("systemCost")));
        const QVariantMap sizing = sizingEngine.run(input);
        if (sizing.contains(QStringLiteral("ok")) && !sizing.value(QStringLiteral("ok")).toBool()) {
            return sizing;
        }
        const QVariantMap best = sizing.value(QStringLiteral("best")).toMap();
        patch.insert(QStringLiteral("sizingResult"), sizing);
        if (best.value(QStringLiteral("Ppeak")).toDouble() > 0)
            form.insert(QStringLiteral("Ppeak"), best.value(QStringLiteral("Ppeak")));
        if (best.value(QStringLiteral("systemCost")).toDouble() > 0)
            form.insert(QStringLiteral("systemCost"), best.value(QStringLiteral("systemCost")));
        done.append(QStringLiteral("Dimensionnement"));
    }

    if (wantOff) {
        const double dayK = form.value(QStringLiteral("loadDayKwh"), 5).toDouble();
        const double nightK = form.value(QStringLiteral("loadNightKwh"), 3).toDouble();
        double dailyWh = form.value(QStringLiteral("dailyWh")).toDouble();
        if (dailyWh <= 0)
            dailyWh = (dayK + nightK) * 1000.0;
        // Les anciens résultats conservaient la cible hors réseau, mais pas le formulaire.
        const QVariantMap oldOffgrid = project.value(QStringLiteral("offgridResult")).toMap();
        const QVariant offgridTarget = form.value(QStringLiteral("offgridCoverageTarget"),
                                                 oldOffgrid.value(QStringLiteral("coverageTarget"), 95));
        form.insert(QStringLiteral("offgridCoverageTarget"), offgridTarget);
        QVariantMap input{
            {QStringLiteral("lat"), lat}, {QStringLiteral("lon"), lon},
            {QStringLiteral("weatherData"), weather},
            {QStringLiteral("energyMode"), energyMode},
            {QStringLiteral("hourlyWeatherData"), hourly},
            {QStringLiteral("thermal"), energyThermal(form, energyMode)},
            {QStringLiteral("losses"), form.value(QStringLiteral("losses"), 14)},
            {QStringLiteral("lossTree"), form.value(QStringLiteral("lossTree"))},
            {QStringLiteral("dayKwhPerDay"), dayK},
            {QStringLiteral("nightKwhPerDay"), nightK},
            {QStringLiteral("dailyConsumptionWh"), dailyWh},
            {QStringLiteral("dod"), form.value(QStringLiteral("dod"),
                                               form.value(QStringLiteral("battDod"), 80))},
            {QStringLiteral("coverageTarget"), offgridTarget},
            {QStringLiteral("maxDeficitDaysPct"), form.value(QStringLiteral("maxDeficitDaysPct"), 10)},
            {QStringLiteral("tilt"), tilt},
            {QStringLiteral("azimuth"), azimuth},
            {QStringLiteral("battCostPerKwh"), 400},
            {QStringLiteral("pvCostPerKwc"), 1000},
            {QStringLiteral("mode"), form.value(QStringLiteral("offgridMode"), QStringLiteral("autonomy"))},
            {QStringLiteral("monthlyLoss"), site.value(QStringLiteral("monthlyLoss"))},
            {QStringLiteral("halfHourlyKeep"), site.value(QStringLiteral("halfHourlyKeep"))},
            {QStringLiteral("annualLossPct"), site.value(QStringLiteral("annualLossPct"))},
        };
        const QVariantMap en = project.value(QStringLiteral("enedisImport")).toMap();
        if (en.value(QStringLiteral("halfHourly")).toBool())
            input.insert(QStringLiteral("halfHourlyLoadProfile"),
                         en.value(QStringLiteral("halfHourlyProfile")));

        if (!form.value(QStringLiteral("batteryId")).toString().isEmpty()
            && form.value(QStringLiteral("battKwh")).toDouble() > 0)
            input.insert(QStringLiteral("battKwhFixed"), form.value(QStringLiteral("battKwh")));
        const QVariantMap off = offgridEngine.run(input);
        if (off.contains(QStringLiteral("ok")) && !off.value(QStringLiteral("ok")).toBool()) {
            return off;
        }
        const QVariantMap best = off.value(QStringLiteral("best")).toMap();
        patch.insert(QStringLiteral("offgridResult"), off);
        if (best.value(QStringLiteral("Ppeak")).toDouble() > 0)
            form.insert(QStringLiteral("Ppeak"), best.value(QStringLiteral("Ppeak")));
        if (best.value(QStringLiteral("battKwh")).toDouble() > 0)
            form.insert(QStringLiteral("battKwh"), best.value(QStringLiteral("battKwh")));
        done.append(QStringLiteral("Hors réseau"));
    }

    if (wantGrid) {
        const double ppeak = form.value(QStringLiteral("Ppeak"), 3).toDouble();
        const QVariantMap site = project.value(QStringLiteral("siteSurvey")).toMap();
        QVariantMap gridIn{
            {QStringLiteral("lat"), lat}, {QStringLiteral("lon"), lon},
            {QStringLiteral("weatherData"), weather},
            {QStringLiteral("Ppeak"), ppeak},
            {QStringLiteral("losses"), form.value(QStringLiteral("losses"), 14)},
            {QStringLiteral("lossTree"), form.value(QStringLiteral("lossTree"))},
            {QStringLiteral("tilt"), tilt},
            {QStringLiteral("azimuth"), azimuth},
            {QStringLiteral("systemCost"), form.value(QStringLiteral("systemCost"), ppeak * 1200.0)},
            {QStringLiteral("kwhPrice"), form.value(QStringLiteral("gridKwhPrice"), form.value(QStringLiteral("priceBase"), 0.25))},
            {QStringLiteral("monthlyLoss"), site.value(QStringLiteral("monthlyLoss"))},
            {QStringLiteral("annualLossPct"), site.value(QStringLiteral("annualLossPct"), 0)},
            {QStringLiteral("halfHourlyKeep"), site.value(QStringLiteral("halfHourlyKeep"))},
            {QStringLiteral("energyMode"), energyMode},
            {QStringLiteral("hourlyWeatherData"), hourly},
            {QStringLiteral("thermal"), energyThermal(form, energyMode)},
            {QStringLiteral("useInverterModel"), form.value(QStringLiteral("useInverterModel"), false)},
            {QStringLiteral("pacNom"), form.value(QStringLiteral("pacNom")).toDouble() > 0
                                            ? form.value(QStringLiteral("pacNom")).toDouble() : ppeak * 0.9},
            {QStringLiteral("etaEuro"), form.value(QStringLiteral("etaEuro"), 0.97)},
        };
        QVariantMap grid = solar.gridSystemAnnual(gridIn);
        if (grid.contains(QStringLiteral("ok")) && !grid.value(QStringLiteral("ok")).toBool()) {
            return grid;
        }
        addGridFinance(grid, ppeak, gridIn.value(QStringLiteral("systemCost")).toDouble(),
                       gridIn.value(QStringLiteral("kwhPrice")).toDouble(),
                       form.value(QStringLiteral("injectionPrice"), 0.04).toDouble());
        patch.insert(QStringLiteral("gridResult"), grid);
        done.append(QStringLiteral("Système PV"));
    }

    if (done.isEmpty()) {
        out.insert(QStringLiteral("error"), QStringLiteral("Rien à recalculer — lancez d’abord un calcul dans Dim. / Hors réseau / PV"));
        return out;
    }

    // Le rapport réutilise le bilan enregistré : le régénérer avant de marquer
    // les résultats à jour, avec la puissance issue du recalcul courant.
    if (!project.value(QStringLiteral("pvsystBalances")).toMap().isEmpty()) {
        const double peak = form.value(QStringLiteral("Ppeak"), 3).toDouble();
        double pacNom = form.value(QStringLiteral("pacNom"), peak * 0.9).toDouble();
        if (pacNom <= 0)
            pacNom = peak * 0.9;
        const QVariantMap balanceParams{
            {QStringLiteral("lat"), lat}, {QStringLiteral("lon"), lon}, {QStringLiteral("tilt"), tilt},
            {QStringLiteral("azimuth"), azimuth}, {QStringLiteral("Ppeak"), peak},
            {QStringLiteral("weatherData"), weather}, {QStringLiteral("hourlyWeatherData"), hourly},
            {QStringLiteral("energyMode"), energyMode},
            {QStringLiteral("losses"), form.value(QStringLiteral("losses"), 14)},
            {QStringLiteral("lossTree"), form.value(QStringLiteral("lossTree"))},
            {QStringLiteral("thermal"), energyThermal(form, energyMode)},
            {QStringLiteral("halfHourlyKeep"), site.value(QStringLiteral("halfHourlyKeep"))},
            {QStringLiteral("monthlyLoss"), site.value(QStringLiteral("monthlyLoss"))},
            {QStringLiteral("annualLossPct"), site.value(QStringLiteral("annualLossPct"))},
            {QStringLiteral("useInverterModel"), form.value(QStringLiteral("useInverterModel"), false)},
            {QStringLiteral("pacNom"), pacNom},
            {QStringLiteral("etaEuro"), form.value(QStringLiteral("etaEuro"), 0.97)},
        };
        const QVariantMap balances = ose::YearPv::buildBalancesReport(balanceParams);
        if (!balances.value(QStringLiteral("ok")).toBool()) {
            return balances;
        }
        patch.insert(QStringLiteral("pvsystBalances"), balances);
        done.append(QStringLiteral("Bilans"));
    }

    patch.insert(QStringLiteral("formState"), form);
    patch.insert(QStringLiteral("monthlyKwh"), monthly);
    for (auto it = patch.cbegin(); it != patch.cend(); ++it)
        project.insert(it.key(), it.value());
    project.insert(QStringLiteral("resultsFingerprint"), pipeline.fingerprint(project));
    project.insert(QStringLiteral("resultsBasis"), pipeline.fingerprintParts(project));
    project.insert(QStringLiteral("updatedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    out.insert(QStringLiteral("ok"), true);
    out.insert(QStringLiteral("done"), done);
    out.insert(QStringLiteral("project"), QJsonObject::fromVariantMap(project));
    return out;
}

bool AppController::refreshStaleResults()
{
    const QString id = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(id);
    if (m_refreshResultsBusy || id.isEmpty() || snapshot.isEmpty()
        || historyTransitionBusy() || m_projects->saveBlocked())
        return false;
    const quint64 revision = m_projectRevision;
    m_refreshResultsBusy = true;
    QPointer<AppController> guard(this);
    emit refreshResultsBusyChanged();
    if (!guard) return true;
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, id, revision] {
        QVariantMap response;
        try {
            response = watcher->result();
        } catch (const std::exception& e) {
            response.insert(QStringLiteral("error"), QString::fromUtf8(e.what()));
        } catch (...) {
            response.insert(QStringLiteral("error"), QStringLiteral("Erreur inattendue pendant le recalcul."));
        }
        watcher->deleteLater();
        QPointer<AppController> guard(this);
        QString error = response.value(QStringLiteral("error")).toString();
        bool ok = response.value(QStringLiteral("ok")).toBool();
        if (m_projects->currentId() != id || m_projectRevision != revision || historyTransitionBusy()) {
            ok = false;
            error = QStringLiteral("Recalcul annulé : le projet a changé.");
        } else if (ok) {
            ok = m_projects->replaceProjectObject(response.value(QStringLiteral("project")).toJsonObject());
            if (!guard) return;
            if (!ok) {
                error = QStringLiteral("Impossible d’enregistrer le recalcul.");
            } else if (m_projects->currentId() != id || m_projectRevision != revision + 1 || historyTransitionBusy()) {
                ok = false;
                error = QStringLiteral("Résultat appliqué, mais le projet a changé entre-temps.");
            } else {
                const QString done = response.value(QStringLiteral("done")).toStringList().join(QStringLiteral(", "));
                autoSave(QStringLiteral("Recalcul — %1").arg(done));
                if (!guard) return;
                toast(QStringLiteral("Résultats mis à jour (%1)").arg(done), 3500);
                if (!guard) return;
            }
        }
        if (!ok) {
            if (error.isEmpty()) error = QStringLiteral("Le recalcul a échoué.");
            if (response.value(QStringLiteral("missingWeather")).toBool()
                && m_projects->currentId() == id && m_projectRevision == revision)
                setCurrentTab(QStringLiteral("location"));
            if (!guard) return;
            toast(error, 4000);
            if (!guard) return;
        }
        emit refreshResultsFinished(ok, error);
        if (!guard) return;
        m_refreshResultsBusy = false;
        emit refreshResultsBusyChanged();
    });
    watcher->setFuture(QtConcurrent::run([snapshot] { return calculateStaleResults(snapshot); }));
    return true;
}

namespace {
struct JsonImportResult {
    QJsonObject project;
    QString error;
};
}

bool AppController::importProjectJsonFile(const QString& path)
{
    if (m_importJsonBusy || !m_projects || path.isEmpty())
        return false;
    const quint64 projectRevision = m_projectRevision;
    const quint64 collectionRevision = m_projectCollectionRevision;
    m_importJsonBusy = true;
    QPointer<AppController> guard(this);
    emit importJsonBusyChanged();
    if (!guard)
        return true;

    auto* watcher = new QFutureWatcher<JsonImportResult>(this);
    connect(watcher, &QFutureWatcher<JsonImportResult>::finished, this,
            [this, watcher, projectRevision, collectionRevision] {
        JsonImportResult result;
        try {
            result = watcher->result();
        } catch (const std::exception& e) {
            result.error = QString::fromUtf8(e.what());
        } catch (...) {
            result.error = QStringLiteral("Erreur inattendue pendant l’import JSON");
        }
        watcher->deleteLater();
        if (result.error.isEmpty()
            && (projectRevision != m_projectRevision || collectionRevision != m_projectCollectionRevision))
            result.error = QStringLiteral("Import annulé : les projets ont changé pendant la lecture.");
        QPointer<AppController> guard(this);
        if (result.error.isEmpty() && !m_projects->importProjectObject(result.project))
            result.error = QStringLiteral("Impossible d’enregistrer le projet importé.");
        if (!guard)
            return;
        emit importJsonFinished(result.error.isEmpty(), result.error);
        if (!guard)
            return;
        m_importJsonBusy = false;
        emit importJsonBusyChanged();
    });
    watcher->setFuture(QtConcurrent::run([path] {
        JsonImportResult result;
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly)) {
            result.error = file.errorString();
            return result;
        }
        constexpr qint64 maxBytes = 64 * 1024 * 1024;
        const QByteArray json = file.read(maxBytes + 1);
        if (file.error() != QFileDevice::NoError) {
            result.error = file.errorString();
            return result;
        }
        if (json.size() > maxBytes) {
            result.error = QStringLiteral("Le fichier JSON dépasse la limite de 64 Mio.");
            return result;
        }
        QJsonParseError error;
        const QJsonDocument document = QJsonDocument::fromJson(json, &error);
        if (error.error != QJsonParseError::NoError || !document.isObject()) {
            result.error = QStringLiteral("JSON projet invalide");
            return result;
        }
        result.project = document.object();
        return result;
    }));
    return true;
}

bool AppController::publishCurrentProject()
{
    if (!m_projects || !m_share || m_share->busy())
        return false;
    const QString id = m_projects->currentId();
    const QJsonObject snapshot = m_projects->projectObject(id);
    if (snapshot.isEmpty())
        return false;
    QString title = snapshot.value(QStringLiteral("name")).toString();
    if (title.isEmpty())
        title = QStringLiteral("Projet");
    return m_share->publishSnapshot(id, snapshot, title);
}

bool AppController::exportProjectsJson(bool allProjects)
{
#ifdef OSE_HAS_WIDGETS
    if (m_exportJsonBusy || !m_projects)
        return false;
    const QJsonObject project = allProjects ? QJsonObject() : m_projects->projectObject(m_projects->currentId());
    if (!allProjects && project.isEmpty())
        return false;
    const QJsonDocument snapshot = allProjects ? QJsonDocument(m_projects->projectsSnapshot())
                                               : QJsonDocument(project);
    const QString name = allProjects ? QStringLiteral("ose-projets.json")
        : (project.value(QStringLiteral("name")).toString(QStringLiteral("projet")) + QStringLiteral(".json"));
    // La boîte de dialogue peut exécuter une boucle d'événements imbriquée :
    // réserver l'opération et conserver l'instantané avant de l'ouvrir.
    m_exportJsonBusy = true;
    emit exportJsonBusyChanged();
    const QString path = QFileDialog::getSaveFileName(
        nullptr, QStringLiteral("Exporter JSON"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QLatin1Char('/') + name,
        QStringLiteral("JSON (*.json);;Tous (*.*)"));
    if (path.isEmpty()) {
        m_exportJsonBusy = false;
        emit exportJsonBusyChanged();
        return false;
    }
    startJsonExport(path, snapshot);
    return true;
#else
    Q_UNUSED(allProjects);
    return false;
#endif
}

bool AppController::exportProjectsJsonToPath(const QString& path, bool allProjects)
{
    if (m_exportJsonBusy || !m_projects || path.isEmpty())
        return false;
    const QJsonObject project = allProjects ? QJsonObject() : m_projects->projectObject(m_projects->currentId());
    if (!allProjects && project.isEmpty())
        return false;
    const QJsonDocument snapshot = allProjects ? QJsonDocument(m_projects->projectsSnapshot())
                                               : QJsonDocument(project);
    m_exportJsonBusy = true;
    emit exportJsonBusyChanged();
    startJsonExport(path, snapshot);
    return true;
}

void AppController::startJsonExport(const QString& path, const QJsonDocument& snapshot)
{
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, path] {
        QString error;
        try {
            error = watcher->result();
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        } catch (...) {
            error = QStringLiteral("Erreur inattendue pendant l’export JSON");
        }
        watcher->deleteLater();
        const bool ok = error.isEmpty();
        toast(ok ? QStringLiteral("Export JSON enregistré")
                 : QStringLiteral("Export JSON impossible : %1").arg(error), ok ? 3000 : 5500);
        emit exportJsonFinished(ok, path, error);
        m_exportJsonBusy = false;
        emit exportJsonBusyChanged();
    });
    watcher->setFuture(QtConcurrent::run([snapshot, path] {
        const QByteArray json = snapshot.toJson(QJsonDocument::Indented);
        QSaveFile file(path);
        if (!file.open(QIODevice::WriteOnly))
            return file.errorString();
        if (file.write(json) != json.size())
            return file.errorString();
        if (!file.commit())
            return file.errorString();
        return QString();
    }));
    toast(QStringLiteral("Export JSON en cours…"), 2500);
}

bool AppController::exportProjectsZip(const QString& suggestedName)
{
#ifdef OSE_HAS_WIDGETS
    if (m_exportZipBusy || !m_projects)
        return false;
    const QJsonArray snapshot = m_projects->projectsSnapshot();
    m_exportZipBusy = true;
    emit exportZipBusyChanged();
    const QString name = suggestedName.isEmpty()
                             ? QStringLiteral("ose-projets.zip")
                             : suggestedName;
    const QString path = QFileDialog::getSaveFileName(
        nullptr, QStringLiteral("Exporter tous les projets"),
        QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation) + QLatin1Char('/')
            + name,
        QStringLiteral("ZIP (*.zip)"));
    if (path.isEmpty()) {
        m_exportZipBusy = false;
        emit exportZipBusyChanged();
        return false;
    }
    startZipExport(path, snapshot, QStringLiteral("zip"));
    return true;
#else
    Q_UNUSED(suggestedName);
    return false;
#endif
}

bool AppController::exportProjectsZipToPath(const QString& path, const QString& zipProgram)
{
    if (m_exportZipBusy || !m_projects || path.isEmpty())
        return false;
    const QJsonArray snapshot = m_projects->projectsSnapshot();
    m_exportZipBusy = true;
    emit exportZipBusyChanged();
    startZipExport(path, snapshot, zipProgram);
    return true;
}

void AppController::startZipExport(const QString& path, const QJsonArray& snapshot, const QString& zipProgram)
{
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher] {
        QVariantMap result;
        try {
            result = watcher->result();
        } catch (const std::exception& e) {
            result.insert(QStringLiteral("error"), QString::fromUtf8(e.what()));
        } catch (...) {
            result.insert(QStringLiteral("error"), QStringLiteral("Erreur inattendue pendant l’export ZIP"));
        }
        watcher->deleteLater();
        const QString error = result.value(QStringLiteral("error")).toString();
        const bool ok = error.isEmpty();
        const QString destination = result.value(QStringLiteral("path")).toString();
        const bool fallback = result.value(QStringLiteral("fallback")).toBool();
        QPointer<AppController> guard(this);
        toast(ok ? (fallback ? QStringLiteral("ZIP indisponible — export JSON enregistré : %1").arg(destination)
                             : QStringLiteral("Export ZIP enregistré"))
                 : QStringLiteral("Export impossible : %1").arg(error), 4000);
        if (!guard) return;
        emit exportZipFinished(ok, destination, error, fallback);
        if (!guard) return;
        m_exportZipBusy = false;
        emit exportZipBusyChanged();
    });
    watcher->setFuture(QtConcurrent::run([snapshot, path, zipProgram] {
        const QByteArray json = QJsonDocument(snapshot).toJson(QJsonDocument::Indented);
        QTemporaryDir temporary;
        if (!temporary.isValid())
            return QVariantMap{{QStringLiteral("error"), QStringLiteral("dossier temporaire inaccessible")}};
        const QString jsonPath = temporary.filePath(QStringLiteral("projects.json"));
        QFile input(jsonPath);
        if (!input.open(QIODevice::WriteOnly) || input.write(json) != json.size() || !input.flush())
            return QVariantMap{{QStringLiteral("error"), QStringLiteral("écriture temporaire échouée")}};
        input.close();
        const QString zipPath = temporary.filePath(QStringLiteral("projects.zip"));
        QProcess zip;
        zip.start(zipProgram, {QStringLiteral("-j"), zipPath, jsonPath});
        const bool finished = zip.waitForFinished(15000);
        if (!finished && zip.state() != QProcess::NotRunning) {
            zip.kill();
            zip.waitForFinished();
        }
        const bool zipped = finished && zip.exitStatus() == QProcess::NormalExit && zip.exitCode() == 0;
        const QString destination = zipped ? path
            : (path.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive)
                   ? path.left(path.size() - 4) + QStringLiteral(".json") : path + QStringLiteral(".json"));
        if (!zipped && QFile::exists(destination))
            return QVariantMap{{QStringLiteral("error"), QStringLiteral("ZIP indisponible : le fichier JSON de secours existe déjà")}};
        QFile source(zipped ? zipPath : jsonPath);
        QSaveFile output(destination);
        if (!source.open(QIODevice::ReadOnly) || !output.open(QIODevice::WriteOnly))
            return QVariantMap{{QStringLiteral("error"), QStringLiteral("fichier de destination inaccessible")}};
        while (!source.atEnd()) {
            const QByteArray chunk = source.read(1024 * 1024);
            if (chunk.isEmpty() || output.write(chunk) != chunk.size())
                return QVariantMap{{QStringLiteral("error"), QStringLiteral("erreur de lecture ou d’écriture")}};
        }
        if (!output.commit())
            return QVariantMap{{QStringLiteral("error"), QStringLiteral("enregistrement échoué")}};
        return QVariantMap{{QStringLiteral("path"), destination},
                           {QStringLiteral("fallback"), !zipped}};
    }));
    toast(QStringLiteral("Export des projets en cours…"), 2500);
}

int AppController::makeQrPngAsync(const QString& text)
{
    m_qrRequestId = m_qrRequestId == std::numeric_limits<int>::max() ? 1 : m_qrRequestId + 1;
    m_qrPendingId = m_qrRequestId;
    m_qrPendingText = text;
    if (!m_qrRunning)
        startPendingQr();
    return m_qrRequestId;
}

void AppController::startPendingQr()
{
    const int request = m_qrPendingId;
    const QString text = std::exchange(m_qrPendingText, {});
    m_qrPendingId = 0;
    m_qrRunning = true;
    auto* watcher = new QFutureWatcher<QString>(this);
    connect(watcher, &QFutureWatcher<QString>::finished, this, [this, watcher, request] {
        QString path;
        try {
            path = watcher->result();
        } catch (...) {
            // Les erreurs de génération sont signalées comme QR indisponible.
        }
        watcher->deleteLater();
        m_qrRunning = false;
        if (request == m_qrRequestId) {
            QPointer<AppController> guard(this);
            emit qrPngReady(request, path, path.isEmpty()
                ? QStringLiteral("QR indisponible — copiez l’invite ci-dessus.") : QString());
            if (!guard)
                return;
        } else if (!path.isEmpty()) {
            QThreadPool::globalInstance()->start([path] { QFile::remove(path); });
        }
        if (!m_qrRunning && m_qrPendingId)
            startPendingQr();
    });
    watcher->setFuture(QtConcurrent::run([text] { return makeQrPng(text); }));
}

QString AppController::makeQrPng(const QString& text)
{
    // Un QR ne peut contenir plusieurs mégaoctets ; éviter aussi les NUL tronqués
    // par l'API C du générateur ou interprétés différemment par le programme CLI.
    if (text.isEmpty() || text.size() > 8192 || text.contains(QChar::Null))
        return {};
    QTemporaryFile output(QDir::tempPath() + QStringLiteral("/ose-qr-XXXXXX.png"));
    if (!output.open())
        return {};
    const QString path = output.fileName();
    output.close();

    try {
        using qrcodegen::QrCode;
        const QrCode qr = QrCode::encodeText(text.toUtf8().constData(), QrCode::Ecc::MEDIUM);
        const int size = qr.getSize();
        const int scale = 6;
        const int border = 2;
        const int img = (size + border * 2) * scale;
        QImage image(img, img, QImage::Format_RGB32);
        image.fill(Qt::white);
        for (int y = 0; y < size; ++y) {
            for (int x = 0; x < size; ++x) {
                if (!qr.getModule(x, y))
                    continue;
                const int px = (x + border) * scale;
                const int py = (y + border) * scale;
                for (int dy = 0; dy < scale; ++dy)
                    for (int dx = 0; dx < scale; ++dx)
                        image.setPixel(px + dx, py + dy, qRgb(0, 0, 0));
            }
        }
        if (!image.save(path, "PNG"))
            return {};
        output.setAutoRemove(false);
        return path;
    } catch (...) {
        // Fallback CLI si le générateur embarqué échoue
        QProcess p;
        p.start(QStringLiteral("qrencode"),
                {QStringLiteral("-o"), path, QStringLiteral("-s"), QStringLiteral("6"),
                 QStringLiteral("-m"), QStringLiteral("1"), QStringLiteral("--"), text});
        if (!p.waitForFinished(8000)) {
            p.kill();
            p.waitForFinished(1000);
            return {};
        }
        if (p.exitStatus() != QProcess::NormalExit || p.exitCode() != 0 || QFileInfo(path).size() == 0)
            return {};
        output.setAutoRemove(false);
        return path;
    }
}

QString AppController::readTextFile(const QString& path) const
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {};
    return QString::fromUtf8(f.readAll());
}

bool AppController::handleBack()
{
    if (m_inWorkspace) {
        closeWorkspace();
        return true;
    }
    return false;
}

QVariantMap AppController::latLonToTile(double lat, double lon, int zoom) const
{
    const QVariantMap f = latLonToTileF(lat, lon, zoom);
    return {{QStringLiteral("x"), int(std::floor(f.value(QStringLiteral("x")).toDouble()))},
            {QStringLiteral("y"), int(std::floor(f.value(QStringLiteral("y")).toDouble()))},
            {QStringLiteral("z"), zoom}};
}

QVariantMap AppController::latLonToTileF(double lat, double lon, double zoom) const
{
    zoom = qBound(0.0, zoom, 22.0);
    lat = qBound(-85.05112878, lat, 85.05112878);
    lon = std::fmod(lon + 180.0, 360.0);
    if (lon < 0)
        lon += 360.0;
    lon -= 180.0;

    const double latRad = lat * M_PI / 180.0;
    const double n = std::pow(2.0, zoom);
    double x = (lon + 180.0) / 360.0 * n;
    double y = (1.0 - std::log(std::tan(latRad) + 1.0 / std::cos(latRad)) / M_PI) / 2.0 * n;
    x = std::fmod(x, n);
    if (x < 0)
        x += n;
    y = qBound(0.0, y, n);
    return {{QStringLiteral("x"), x}, {QStringLiteral("y"), y}, {QStringLiteral("z"), zoom}};
}

QVariantMap AppController::tileToLatLon(int x, int y, int zoom) const
{
    return tileFToLatLon(double(x), double(y), double(zoom));
}

QVariantMap AppController::tileFToLatLon(double x, double y, double zoom) const
{
    zoom = qBound(0.0, zoom, 22.0);
    const double n = std::pow(2.0, zoom);
    x = std::fmod(x, n);
    if (x < 0)
        x += n;
    y = qBound(0.0, y, n);
    const double lon = x / n * 360.0 - 180.0;
    const double latRad = std::atan(std::sinh(M_PI * (1.0 - 2.0 * y / n)));
    const double lat = latRad * 180.0 / M_PI;
    return {{QStringLiteral("lat"), lat}, {QStringLiteral("lon"), lon}};
}

QVariantMap AppController::panByPixels(double lat, double lon, double zoom, double dxPx,
                                       double dyPx, double tileSize) const
{
    if (tileSize < 1)
        tileSize = 256;
    const QVariantMap t0 = latLonToTileF(lat, lon, zoom);
    const double x = t0.value(QStringLiteral("x")).toDouble() - dxPx / tileSize;
    const double y = t0.value(QStringLiteral("y")).toDouble() - dyPx / tileSize;
    return tileFToLatLon(x, y, zoom);
}

QVariantMap AppController::bearingBetween(double lat1, double lon1, double lat2,
                                          double lon2) const
{
    const double rlat1 = lat1 * M_PI / 180.0;
    const double rlat2 = lat2 * M_PI / 180.0;
    const double dLon = (lon2 - lon1) * M_PI / 180.0;
    const double y = std::sin(dLon) * std::cos(rlat2);
    const double x = std::cos(rlat1) * std::sin(rlat2)
                     - std::sin(rlat1) * std::cos(rlat2) * std::cos(dLon);
    double bearing = std::atan2(y, x) * 180.0 / M_PI;
    bearing = std::fmod(bearing + 360.0, 360.0);
    // Convention app : 0 = Sud, +Ouest, −Est
    double pv = bearing - 180.0;
    while (pv > 180.0)
        pv -= 360.0;
    while (pv < -180.0)
        pv += 360.0;
    const double distM = 6371000.0 * 2.0
                         * std::asin(std::sqrt(
                               std::pow(std::sin((rlat2 - rlat1) / 2.0), 2)
                               + std::cos(rlat1) * std::cos(rlat2)
                                     * std::pow(std::sin(dLon / 2.0), 2)));
    return {{QStringLiteral("bearingNorth"), bearing},
            {QStringLiteral("pvAzimuth"), pv},
            {QStringLiteral("distanceM"), distM}};
}

QVariantList AppController::primaryTabFlow() const
{
    const QString type = m_projects->currentProject().value(QStringLiteral("installType")).toString();
    if (type == QLatin1String("offgrid")) {
        return {QStringLiteral("location"), QStringLiteral("site"), QStringLiteral("offgrid"),
                QStringLiteral("daily"),    QStringLiteral("layout"), QStringLiteral("cables"),
                QStringLiteral("report")};
    }
    return {QStringLiteral("location"), QStringLiteral("site"), QStringLiteral("sizing"),
            QStringLiteral("grid"),     QStringLiteral("daily"), QStringLiteral("layout"),
            QStringLiteral("cables"),   QStringLiteral("report")};
}

QString AppController::nextPrimaryTab() const
{
    const QVariantList flow = primaryTabFlow();
    const int i = flow.indexOf(m_currentTab);
    if (i < 0)
        return flow.isEmpty() ? QString() : flow.first().toString();
    if (i + 1 >= flow.size())
        return {};
    return flow.at(i + 1).toString();
}

QString AppController::goNextPrimaryTab()
{
    const QString next = nextPrimaryTab();
    if (!next.isEmpty())
        setCurrentTab(next);
    return next;
}

QString AppController::tabLabel(const QString& tabId) const
{
    static const QHash<QString, QString> labels{
        {QStringLiteral("location"), QStringLiteral("Lieu et météo")},
        {QStringLiteral("site"), QStringLiteral("Site et ombrage")},
        {QStringLiteral("sizing"), QStringLiteral("Dimensionnement")},
        {QStringLiteral("offgrid"), QStringLiteral("Hors réseau")},
        {QStringLiteral("grid"), QStringLiteral("Système PV")},
        {QStringLiteral("daily"), QStringLiteral("Analyse horaire")},
        {QStringLiteral("layout"), QStringLiteral("Implantation")},
        {QStringLiteral("cables"), QStringLiteral("Câbles")},
        {QStringLiteral("report"), QStringLiteral("Rapport d’étude")},
        {QStringLiteral("irradiation"), QStringLiteral("Météo mensuelle")},
        {QStringLiteral("optimizer"), QStringLiteral("Optimisation")},
        {QStringLiteral("tracker"), QStringLiteral("Suiveur PV")},
    };
    return labels.value(tabId, tabId);
}

QVariantMap AppController::runSelfTest()
{
    QStringList errors;
    auto fail = [&](const QString& msg) { errors.append(msg); };

    if (!m_catalog || m_catalog->catalogPanelCount() < 80)
        fail(QStringLiteral("catalogue Rexel panneaux manquant (<80)"));
    if (!m_catalog || m_catalog->catalogInverterCount() < 150)
        fail(QStringLiteral("catalogue Rexel onduleurs manquant (<150)"));

    m_weather->loadDemo(QStringLiteral("toulouse"));
    const QVariantList weather = m_weather->weatherData();
    if (weather.size() < 12)
        fail(QStringLiteral("weather demo < 12 mois"));

    const QString pid = m_projects->createProject(QStringLiteral("__selftest__"),
                                                  QStringLiteral("hybrid"),
                                                  QStringLiteral("SelfTest"));
    if (pid.isEmpty())
        fail(QStringLiteral("createProject failed"));

    QVariantList monthly;
    for (int i = 0; i < 12; ++i)
        monthly.append(375.0);

    // ── Site ombrage ──
    QVariantList horizon;
    horizon.append(QVariantMap{{QStringLiteral("az"), 160}, {QStringLiteral("elev"), 35}});
    horizon.append(QVariantMap{{QStringLiteral("az"), 180}, {QStringLiteral("elev"), 45}});
    horizon.append(QVariantMap{{QStringLiteral("az"), 200}, {QStringLiteral("elev"), 30}});
    const QVariantMap shade = m_siteShade->computeShading(43.6045, horizon, weather);
    const double shadeLoss = shade.value(QStringLiteral("annualLossPct")).toDouble();
    if (shadeLoss < 1.0)
        fail(QStringLiteral("shade annualLossPct too low for test horizon"));

    // ── ShadingEngine 3D (panneaux + obstacle) → sizing ──
    double shade3dLoss = 0;
    {
        const QVariantMap layoutRaw = m_layout3d->computeLayout({
            {QStringLiteral("roofW"), 10},
            {QStringLiteral("roofD"), 6},
            {QStringLiteral("nPanels"), 8},
            {QStringLiteral("rows"), 2},
            {QStringLiteral("tilt"), 30},
            {QStringLiteral("azimuth"), 0},
        });
        {
            // Grille 2×4 : centres espacés > largeur panneau (contrat rendu 3D m/100)
            const QVariantMap grid = m_layoutRoofs->generateGrid(
                m_layoutRoofs->migrate({}), 2, 4,
                {{QStringLiteral("roofW"), 10},
                 {QStringLiteral("roofD"), 6},
                 {QStringLiteral("panelW"), 1.13},
                 {QStringLiteral("panelH"), 1.76},
                 {QStringLiteral("gap"), 0.03},
                 {QStringLiteral("tilt"), 30}},
                {});
            const QVariantList gp =
                m_layoutRoofs->getActiveRoof(grid).value(QStringLiteral("positions")).toList();
            if (gp.size() != 8)
                fail(QStringLiteral("generateGrid expected 8 panels, got %1").arg(gp.size()));
            else {
                const double x0 = gp[0].toMap().value(QStringLiteral("x")).toDouble();
                const double x1 = gp[1].toMap().value(QStringLiteral("x")).toDouble();
                const double pw = gp[0].toMap().value(QStringLiteral("w")).toDouble();
                if (std::abs(x1 - x0) < pw * 0.9)
                    fail(QStringLiteral("generateGrid panels overlap in data (dx=%1 pw=%2)")
                             .arg(std::abs(x1 - x0))
                             .arg(pw));
            }
        }
        const QVariantMap migrated = m_layoutRoofs->migrate({
            {QStringLiteral("roofL"), 10},
            {QStringLiteral("roofW"), 6},
            {QStringLiteral("nPanels"), 8},
            {QStringLiteral("positions"), layoutRaw.value(QStringLiteral("positions"))},
            {QStringLiteral("tilt"), 30},
            {QStringLiteral("azimuth"), 0},
        });
        const QVariantMap clear3d = m_shadingEngine->computeFull({
            {QStringLiteral("lat"), 43.6045},
            {QStringLiteral("weatherData"), weather},
            {QStringLiteral("layout"), migrated},
            {QStringLiteral("obstacles"), QVariantList{}},
            {QStringLiteral("horizonPoints"), QVariantList{}},
        });
        const QVariantList boxObs{
            QVariantMap{{QStringLiteral("x"), 0},
                        {QStringLiteral("y"), 0},
                        {QStringLiteral("w"), 4},
                        {QStringLiteral("d"), 4},
                        {QStringLiteral("h"), 8},
                        {QStringLiteral("type"), QStringLiteral("box")}}};
        const QVariantMap box3d = m_shadingEngine->computeFull({
            {QStringLiteral("lat"), 43.6045},
            {QStringLiteral("weatherData"), weather},
            {QStringLiteral("layout"), migrated},
            {QStringLiteral("obstacles"), boxObs},
            {QStringLiteral("horizonPoints"), QVariantList{}},
        });
        shade3dLoss = box3d.value(QStringLiteral("annualLossPct")).toDouble();
        if (!(shade3dLoss > clear3d.value(QStringLiteral("annualLossPct")).toDouble() + 0.5))
            fail(QStringLiteral("3d obstacle should increase annualLossPct"));
        const QVariantMap sizing3d = m_sizing->run({
            {QStringLiteral("lat"), 43.6045},
            {QStringLiteral("weatherData"), weather},
            {QStringLiteral("monthlyKwh"), monthly},
            {QStringLiteral("tilt"), 30},
            {QStringLiteral("azimuth"), 0},
            {QStringLiteral("strategy"), QStringLiteral("roi")},
            {QStringLiteral("installType"), QStringLiteral("grid")},
            {QStringLiteral("monthlyLoss"), box3d.value(QStringLiteral("monthlyLoss"))},
            {QStringLiteral("annualLossPct"), shade3dLoss},
        });
        if (!sizing3d.value(QStringLiteral("shadeApplied")).toBool())
            fail(QStringLiteral("sizing from shading3d missing shadeApplied"));
    }

    const QString qrPath = makeQrPng(QStringLiteral("ose://selftest"));
    if (qrPath.isEmpty() || !QFile::exists(qrPath))
        fail(QStringLiteral("embedded QR generation failed"));

    m_projects->updateCurrent({
        {QStringLiteral("location"),
         QVariantMap{{QStringLiteral("name"), QStringLiteral("Toulouse")},
                     {QStringLiteral("lat"), 43.6045},
                     {QStringLiteral("lon"), 1.444}}},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("weatherMeta"), QVariantMap{{QStringLiteral("source"), QStringLiteral("demo")}}},
        {QStringLiteral("monthlyKwh"), monthly},
        {QStringLiteral("siteSurvey"),
         QVariantMap{{QStringLiteral("points"), horizon},
                     {QStringLiteral("monthlyLoss"), shade.value(QStringLiteral("monthly"))},
                     {QStringLiteral("halfHourlyKeep"), shade.value(QStringLiteral("halfHourlyKeep"))},
                     {QStringLiteral("annualLossPct"), shadeLoss}}},
        {QStringLiteral("formState"),
         QVariantMap{{QStringLiteral("tilt"), 30},
                     {QStringLiteral("azimuth"), 0},
                     {QStringLiteral("annualKwh"), 4500},
                     {QStringLiteral("battKwh"), 5},
                     {QStringLiteral("strategy"), QStringLiteral("roi")}}},
    });

    // ── Sizing clear vs shaded ──
    const QVariantMap sizingClear = m_sizing->run({
        {QStringLiteral("lat"), 43.6045},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("monthlyKwh"), monthly},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
        {QStringLiteral("strategy"), QStringLiteral("roi")},
        {QStringLiteral("installType"), QStringLiteral("grid")},
    });
    const QVariantMap sizingShade = m_sizing->run({
        {QStringLiteral("lat"), 43.6045},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("monthlyKwh"), monthly},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
        {QStringLiteral("strategy"), QStringLiteral("roi")},
        {QStringLiteral("installType"), QStringLiteral("grid")},
        {QStringLiteral("monthlyLoss"), shade.value(QStringLiteral("monthly"))},
        {QStringLiteral("annualLossPct"), shadeLoss},
    });
    const double pClear = sizingClear.value(QStringLiteral("best")).toMap().value(QStringLiteral("Ppeak")).toDouble();
    const double pShade = sizingShade.value(QStringLiteral("best")).toMap().value(QStringLiteral("Ppeak")).toDouble();
    if (pClear <= 0 || pShade <= 0)
        fail(QStringLiteral("sizing Ppeak invalid"));
    // Avec ombrage, pour même stratégie ROI, production baisse → souvent Ppeak plus élevé ou E plus bas
    const double eClear = sizingClear.value(QStringLiteral("best")).toMap().value(QStringLiteral("E_annual")).toDouble();
    const double eShade = sizingShade.value(QStringLiteral("best")).toMap().value(QStringLiteral("E_annual")).toDouble();
    if (!(eShade < eClear || pShade >= pClear))
        fail(QStringLiteral("shade should reduce E or increase Ppeak"));
    if (!sizingShade.value(QStringLiteral("shadeApplied")).toBool())
        fail(QStringLiteral("sizing shadeApplied flag missing"));

    // ── Hybrid battery improves autoconso vs same Ppeak clear ──
    const QVariantMap sizingHybrid = m_sizing->run({
        {QStringLiteral("lat"), 43.6045},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("monthlyKwh"), monthly},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
        {QStringLiteral("strategy"), QStringLiteral("autoconso")},
        {QStringLiteral("installType"), QStringLiteral("hybrid")},
        {QStringLiteral("battKwh"), 8},
        {QStringLiteral("dod"), 80},
        {QStringLiteral("dayShare"), 0.55},
        {QStringLiteral("monthlyLoss"), shade.value(QStringLiteral("monthly"))},
    });
    const QVariantMap bestHybrid = sizingHybrid.value(QStringLiteral("best")).toMap();
    if (!bestHybrid.value(QStringLiteral("hybrid")).toBool())
        fail(QStringLiteral("hybrid flag not set"));
    if (bestHybrid.value(QStringLiteral("savings")).toDouble() <= 0)
        fail(QStringLiteral("hybrid savings <= 0"));
    if (bestHybrid.value(QStringLiteral("battKwh")).toDouble() < 1)
        fail(QStringLiteral("hybrid battKwh missing"));

    // Persist sizing on project (parcours)
    const QVariantMap best = bestHybrid;
    m_projects->updateCurrent({
        {QStringLiteral("sizingResult"), sizingHybrid},
        {QStringLiteral("formState"),
         QVariantMap{{QStringLiteral("tilt"), 30},
                     {QStringLiteral("azimuth"), 0},
                     {QStringLiteral("Ppeak"), best.value(QStringLiteral("Ppeak"))},
                     {QStringLiteral("systemCost"), best.value(QStringLiteral("systemCost"))},
                     {QStringLiteral("battKwh"), 8},
                     {QStringLiteral("panelWp"), 400},
                     {QStringLiteral("panelModel"), QStringLiteral("Module 400 Wc")},
                     {QStringLiteral("inverterModel"), QStringLiteral("Onduleur 5 kVA")},
                     {QStringLiteral("annualKwh"), 4500}}},
    });
    m_projects->updateCurrent({
        {QStringLiteral("resultsFingerprint"), m_pipeline->fingerprint(m_projects->currentProject())},
        {QStringLiteral("resultsBasis"), m_pipeline->fingerprintParts(m_projects->currentProject())},
    });

    // ── Grid annual ──
    const QVariantMap grid = m_solar->gridSystemAnnual({
        {QStringLiteral("lat"), 43.6045},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("Ppeak"), best.value(QStringLiteral("Ppeak"))},
        {QStringLiteral("losses"), 14},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
        {QStringLiteral("systemCost"), best.value(QStringLiteral("systemCost"))},
        {QStringLiteral("kwhPrice"), 0.25},
    });
    if (grid.value(QStringLiteral("E_annual")).toDouble() <= 0)
        fail(QStringLiteral("grid E_annual <= 0"));
    m_projects->updateCurrent({{QStringLiteral("gridResult"), grid}});

    // ── Offgrid shade ──
    const QVariantMap offClear = m_offgrid->run({
        {QStringLiteral("lat"), 43.6045},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("dailyConsumptionWh"), 8000},
        {QStringLiteral("dod"), 80},
        {QStringLiteral("coverageTarget"), 90},
    });
    const QVariantMap offShade = m_offgrid->run({
        {QStringLiteral("lat"), 43.6045},
        {QStringLiteral("weatherData"), weather},
        {QStringLiteral("dailyConsumptionWh"), 8000},
        {QStringLiteral("dod"), 80},
        {QStringLiteral("coverageTarget"), 90},
        {QStringLiteral("annualLossPct"), shadeLoss},
        {QStringLiteral("monthlyLoss"), shade.value(QStringLiteral("monthly"))},
    });
    const double offPClear = offClear.value(QStringLiteral("best")).toMap().value(QStringLiteral("Ppeak")).toDouble();
    const double offPShade = offShade.value(QStringLiteral("best")).toMap().value(QStringLiteral("Ppeak")).toDouble();
    if (offPClear <= 0 || offPShade <= 0)
        fail(QStringLiteral("offgrid best empty"));
    if (offPShade < offPClear)
        fail(QStringLiteral("offgrid shaded Ppeak should be >= clear"));
    if (!offShade.value(QStringLiteral("shadeApplied")).toBool())
        fail(QStringLiteral("offgrid shadeApplied missing"));

    // ── Cable + inverter ──
    const QVariantMap cable = m_cable->calcSection({
        {QStringLiteral("I"), 10},
        {QStringLiteral("L"), 20},
        {QStringLiteral("U_system"), 400},
        {QStringLiteral("circuit"), QStringLiteral("dc")},
        {QStringLiteral("material"), QStringLiteral("Cu")},
    });
    if (cable.value(QStringLiteral("sectionRecommended")).toDouble() <= 0)
        fail(QStringLiteral("cable section missing"));

    const QVariantMap inv = m_inverter->calcStringing(
        {{QStringLiteral("voc"), 49.5},
         {QStringLiteral("vmp"), 41.0},
         {QStringLiteral("isc"), 10.5},
         {QStringLiteral("imp"), 9.8},
         {QStringLiteral("pmax"), 400}},
        {{QStringLiteral("maxInputV"), 600},
         {QStringLiteral("mpptMinV"), 120},
         {QStringLiteral("mpptMaxV"), 550},
         {QStringLiteral("maxInputI"), 20},
         {QStringLiteral("pac"), 5},
         {QStringLiteral("mpptCount"), 2}});
    if (inv.value(QStringLiteral("options")).toList().isEmpty())
        fail(QStringLiteral("inverter options empty"));

    // ── Hourly with shade mask ──
    const QVariantMap w0 = weather.value(5).toMap();
    const QVariantMap hourly = m_hourly->analyzeMonth({
        {QStringLiteral("lat"), 43.6045},
        {QStringLiteral("month"), 6},
        {QStringLiteral("GHI"), w0.value(QStringLiteral("GHI"))},
        {QStringLiteral("DHI"), w0.value(QStringLiteral("DHI"))},
        {QStringLiteral("T_avg"), w0.value(QStringLiteral("T_avg"), 20)},
        {QStringLiteral("Ppeak"), best.value(QStringLiteral("Ppeak"), 3)},
        {QStringLiteral("tilt"), 30},
        {QStringLiteral("azimuth"), 0},
        {QStringLiteral("losses"), 14},
        {QStringLiteral("dailyKwh"), 12},
        {QStringLiteral("dayShare"), 0.55},
        {QStringLiteral("battKwh"), 8},
        {QStringLiteral("dod"), 80},
        {QStringLiteral("halfHourlyKeep"), shade.value(QStringLiteral("halfHourlyKeep"))},
    });
    if (hourly.value(QStringLiteral("pvTotal")).toDouble() <= 0)
        fail(QStringLiteral("hourly pvTotal <= 0"));
    if (hourly.value(QStringLiteral("hours")).toList().size() != 24)
        fail(QStringLiteral("hourly hours != 24"));

    // ── Rapport d'étude (PDF) ──
    const int nPanels = m_pipeline->estimatePanelCount(best.value(QStringLiteral("Ppeak")).toDouble(), 400);
    if (nPanels < 2)
        fail(QStringLiteral("panel count too low"));
    if (best.value(QStringLiteral("Ppeak")).toDouble() < 1.0)
        fail(QStringLiteral("hybrid Ppeak too small"));

    const QVariantMap reportMeta = m_pipeline->buildReportMeta(m_projects->currentProject());
    if (reportMeta.value(QStringLiteral("projectName")).toString().isEmpty())
        fail(QStringLiteral("report meta projectName empty"));

    const QString pdf = m_pdf->exportSimulationReport(m_projects->currentProject());
    if (pdf.isEmpty() || !QFile::exists(pdf))
        fail(QStringLiteral("report export failed"));

    // ── Stale fingerprint ──
    if (m_pipeline->isStale(m_projects->currentProject()))
        fail(QStringLiteral("project should not be stale after fingerprint set"));
    m_projects->updateCurrent({
        {QStringLiteral("formState"),
         QVariantMap{{QStringLiteral("tilt"), 40},
                     {QStringLiteral("azimuth"), 0},
                     {QStringLiteral("Ppeak"), best.value(QStringLiteral("Ppeak"))},
                     {QStringLiteral("battKwh"), 8}}},
    });
    if (!m_pipeline->isStale(m_projects->currentProject()))
        fail(QStringLiteral("project should be stale after tilt change"));

    // ── Tab flow ──
    const QVariantList flow = primaryTabFlow();
    if (flow.size() < 7)
        fail(QStringLiteral("primary flow too short"));
    if (flow.first().toString() != QLatin1String("location")
        || flow.last().toString() != QLatin1String("report"))
        fail(QStringLiteral("primary flow ends malformed"));

    // ── Enedis ──
    const QVariantMap en = m_enedis->parse(QStringLiteral(
        "Date;Valeur\n2024-01-15;300\n2024-02-15;280\n2024-03-15;310\n2024-04-15;290\n"
        "2024-05-15;320\n2024-06-15;340\n2024-07-15;360\n2024-08-15;350\n"
        "2024-09-15;330\n2024-10-15;300\n2024-11-15;270\n2024-12-15;260\n"));
    if (!en.value(QStringLiteral("ok")).toBool())
        fail(QStringLiteral("enedis parse failed"));

    // ── Import/export JSON roundtrip ──
    const QString json = m_projects->exportCurrentJson();
    if (json.size() < 50)
        fail(QStringLiteral("export json too small"));

    m_projects->removeProject(pid);

    const bool ok = errors.isEmpty();
    return {{QStringLiteral("ok"), ok},
            {QStringLiteral("errors"), errors},
            {QStringLiteral("sizingPpeak"), best.value(QStringLiteral("Ppeak"))},
            {QStringLiteral("sizingPpeakClear"), pClear},
            {QStringLiteral("sizingPpeakShade"), pShade},
            {QStringLiteral("eClear"), eClear},
            {QStringLiteral("eShade"), eShade},
            {QStringLiteral("offgridPpeakClear"), offPClear},
            {QStringLiteral("offgridPpeakShade"), offPShade},
            {QStringLiteral("pdf"), pdf},
            {QStringLiteral("hourlyPv"), hourly.value(QStringLiteral("pvTotal"))},
            {QStringLiteral("shadeLoss"), shadeLoss},
            {QStringLiteral("shade3dLoss"), shade3dLoss},
            {QStringLiteral("qr"), qrPath},
            {QStringLiteral("nPanels"), nPanels},
            {QStringLiteral("hybrid"), true},
            {QStringLiteral("journey"), QStringLiteral("location>site>sizing>grid>daily>layout>cables>report")}};
}

bool AppController::isPhoneDevice() const
{
#ifdef Q_OS_ANDROID
    return true;
#else
    return false;
#endif
}

void AppController::setSyncBusy(bool v)
{
    if (m_syncBusy == v)
        return;
    m_syncBusy = v;
    emit syncBusyChanged();
}

void AppController::clearSyncConnections()
{
    for (const QMetaObject::Connection& c : m_syncConnections)
        QObject::disconnect(c);
    m_syncConnections.clear();
}

void AppController::finishSync(bool ok, const QString& message)
{
    clearSyncConnections();
    m_syncOp = SyncOp::None;
    m_pendingSyncSelection.clear();
    m_pendingSyncZip.clear();
    setSyncBusy(false);
    if (!message.isEmpty())
        toast(message, ok ? 4000 : 5500);
    emit syncFinished(ok, message);
}

void AppController::requestRemoteCatalog()
{
    if (m_syncBusy)
        return;
    if (!m_syncBluetooth && !m_syncLan) {
        emit remoteCatalogReady({});
        return;
    }
    setSyncBusy(true);
    m_syncOp = SyncOp::Catalog;
    clearSyncConnections();

    if (m_syncBluetooth && m_syncBluetooth->hosting())
        m_syncBluetooth->stopHosting();
    if (m_syncLan && m_syncLan->hosting())
        m_syncLan->stopHosting();

    if (m_syncLan) {
        m_syncConnections.append(QObject::connect(m_syncLan, &ose::SyncLan::scanFinished, this,
                                                  &AppController::onCatalogLanScanFinished));
        m_syncConnections.append(QObject::connect(m_syncLan, &ose::SyncLan::peersChanged, this,
                                                  &AppController::onCatalogLanPeersChanged));
        m_syncConnections.append(QObject::connect(m_syncLan, &ose::SyncLan::catalogFetched, this,
                                                  &AppController::onLanCatalogFetched));
        m_syncLan->startScan(3500);
        return;
    }
    startCatalogBluetooth();
}

void AppController::onCatalogLanPeersChanged()
{
    if (m_syncOp != SyncOp::Catalog || !m_syncLan)
        return;
    if (!m_syncLan->peers().isEmpty()) {
        m_syncLan->stopScan();
        continueCatalogAfterLanScan();
    }
}

void AppController::onCatalogLanScanFinished()
{
    if (m_syncOp != SyncOp::Catalog || !m_syncLan)
        return;
    continueCatalogAfterLanScan();
}

void AppController::continueCatalogAfterLanScan()
{
    if (m_syncOp != SyncOp::Catalog || !m_syncLan)
        return;
    if (!m_syncLan->peers().isEmpty()) {
        m_syncLan->fetchCatalogFromPeerAsync(m_syncLan->selectedPeerIndex());
        return;
    }
    startCatalogBluetooth();
}

void AppController::onLanCatalogFetched(const QVariantMap& tree)
{
    if (m_syncOp != SyncOp::Catalog)
        return;
    if (!tree.isEmpty()) {
        m_lastSyncViaLan = true;
        const int n = tree.value(QStringLiteral("projects")).toList().size();
        clearSyncConnections();
        setSyncBusy(false);
        m_syncOp = SyncOp::None;
        toast(QStringLiteral("%1 projet(s) via LAN sur le %2")
                  .arg(n)
                  .arg(isPhoneDevice() ? QStringLiteral("PC") : QStringLiteral("téléphone")),
              3500);
        emit remoteCatalogReady(tree);
        return;
    }
    // LAN échoué → BT
    startCatalogBluetooth();
}

void AppController::startCatalogBluetooth()
{
    if (!m_syncBluetooth) {
        finishSync(false, QStringLiteral("Aucun appareil LAN / Bluetooth"));
        emit remoteCatalogReady({});
        return;
    }
    if (!platformEnsureBluetoothPermissions()) {
        finishSync(false, QStringLiteral("Aucun appareil LAN — autorisez Bluetooth"));
        emit remoteCatalogReady({});
        return;
    }
    // BT scan bloquant = ANR : on limite et on laisse le timer Qt tourner sans QEventLoop.
    // Pour l’instant, toast + abandon si pas de LAN (chemin principal).
    // Relancer un scan BT non bloquant :
    m_syncBluetooth->prepareVisibility();
    m_syncConnections.append(QObject::connect(
        m_syncBluetooth, &ose::SyncBluetooth::scanFinished, this, [this]() {
            if (m_syncOp != SyncOp::Catalog)
                return;
            if (m_syncBluetooth->peers().isEmpty()) {
                finishSync(false,
                           QStringLiteral(
                               "Aucun appareil. Sur l’autre : Envoyer / Héberger (Wi‑Fi / USB / BT)."));
                emit remoteCatalogReady({});
                return;
            }
            const int idx = m_syncBluetooth->selectedPeerIndex();
            QTimer::singleShot(0, this, [this, idx]() {
                if (m_syncOp != SyncOp::Catalog)
                    return;
                if (!m_syncBluetooth->pairPeer(idx)) {
                    finishSync(false, m_syncBluetooth->lastError().isEmpty()
                                          ? QStringLiteral("Appairage refusé ou annulé")
                                          : m_syncBluetooth->lastError());
                    emit remoteCatalogReady({});
                    return;
                }
                const QVariantMap tree = m_syncBluetooth->fetchCatalogFromPeer(idx);
                if (tree.isEmpty()) {
                    finishSync(false, m_syncBluetooth->lastError().isEmpty()
                                          ? QStringLiteral("Liste distante inaccessible")
                                          : m_syncBluetooth->lastError());
                    emit remoteCatalogReady({});
                    return;
                }
                m_lastSyncViaLan = false;
                const int n = tree.value(QStringLiteral("projects")).toList().size();
                clearSyncConnections();
                setSyncBusy(false);
                m_syncOp = SyncOp::None;
                toast(QStringLiteral("%1 projet(s) via Bluetooth sur le %2")
                          .arg(n)
                          .arg(isPhoneDevice() ? QStringLiteral("PC") : QStringLiteral("téléphone")),
                      3500);
                emit remoteCatalogReady(tree);
            });
        }));
    m_syncBluetooth->startScan(8000);
}

void AppController::requestSyncReceive(const QVariantMap& selection)
{
    if (m_syncBusy || !m_syncEngine)
        return;
    setSyncBusy(true);
    m_syncOp = SyncOp::Receive;
    m_pendingSyncSelection = selection;
    clearSyncConnections();

    if (m_lastSyncViaLan && m_syncLan && !m_syncLan->peers().isEmpty()) {
        m_syncConnections.append(QObject::connect(m_syncLan, &ose::SyncLan::bundleFetched, this,
                                                  &AppController::onReceiveBundleFetched));
        int peerIndex = m_syncLan->lastPeerIndex();
        if (peerIndex < 0)
            peerIndex = m_syncLan->selectedPeerIndex();
        m_syncLan->fetchBundleFromPeerAsync(peerIndex, selection);
        return;
    }
    startReceiveBluetooth(selection);
}

void AppController::onReceiveBundleFetched(const QByteArray& zip)
{
    if (m_syncOp != SyncOp::Receive)
        return;
    if (zip.isEmpty()) {
        // fallback BT
        startReceiveBluetooth(m_pendingSyncSelection);
        return;
    }
    if (!m_syncEngine->applyBundle(zip, m_pendingSyncSelection)) {
        finishSync(false, m_syncEngine->lastError().isEmpty() ? QStringLiteral("Import sync échoué")
                                                              : m_syncEngine->lastError());
        return;
    }
    finishSync(true, QStringLiteral("Données importées via LAN"));
}

void AppController::startReceiveBluetooth(const QVariantMap& selection)
{
    if (!m_syncBluetooth) {
        finishSync(false, QStringLiteral("Réception échouée"));
        return;
    }
    if (!platformEnsureBluetoothPermissions()) {
        finishSync(false, QStringLiteral("Autorisez Bluetooth pour synchroniser"));
        return;
    }
    if (m_syncBluetooth->hosting())
        m_syncBluetooth->stopHosting();

    auto doFetch = [this, selection]() {
        if (m_syncOp != SyncOp::Receive)
            return;
        int peerIndex = m_syncBluetooth->lastPeerIndex();
        if (peerIndex < 0 || m_syncBluetooth->peers().isEmpty())
            peerIndex = 0;
        // Hors tick critique : download BT peut être long
        QTimer::singleShot(0, this, [this, selection, peerIndex]() {
            if (m_syncOp != SyncOp::Receive)
                return;
            const QByteArray zip = m_syncBluetooth->fetchBundleFromPeer(peerIndex, selection);
            if (zip.isEmpty()) {
                finishSync(false, m_syncBluetooth->lastError().isEmpty()
                                      ? QStringLiteral("Réception échouée")
                                      : m_syncBluetooth->lastError());
                return;
            }
            if (!m_syncEngine->applyBundle(zip, selection)) {
                finishSync(false, m_syncEngine->lastError().isEmpty()
                                      ? QStringLiteral("Import sync échoué")
                                      : m_syncEngine->lastError());
                return;
            }
            finishSync(true, QStringLiteral("Données importées via Bluetooth"));
        });
    };

    if (m_syncBluetooth->lastPeerIndex() >= 0 && !m_syncBluetooth->peers().isEmpty()) {
        doFetch();
        return;
    }
    m_syncConnections.append(QObject::connect(
        m_syncBluetooth, &ose::SyncBluetooth::scanFinished, this, [this, doFetch]() {
            if (m_syncOp != SyncOp::Receive)
                return;
            if (m_syncBluetooth->peers().isEmpty()) {
                finishSync(false, QStringLiteral("Aucun appareil. Sur l’émetteur : Envoyer / Héberger."));
                return;
            }
            doFetch();
        }));
    m_syncBluetooth->startScan(8000);
}

void AppController::requestSyncSend(const QVariantMap& selection)
{
    if (m_syncBusy)
        return;

#ifndef Q_OS_ANDROID
    // PC : hébergement immédiat (non bloquant)
    syncSend(selection);
    return;
#else
    if (!m_syncEngine || !m_syncBluetooth)
        return;
    setSyncBusy(true);
    m_syncOp = SyncOp::SendPhone;
    clearSyncConnections();

    QVariantMap sel = selection;
    if (sel.isEmpty())
        sel = m_syncEngine->selectionAll(false);
    const QByteArray zip = m_syncEngine->buildBundle(sel);
    if (zip.isEmpty()) {
        finishSync(false, m_syncEngine->lastError().isEmpty() ? QStringLiteral("Export sync échoué")
                                                              : m_syncEngine->lastError());
        return;
    }
    m_pendingSyncZip = zip;

    if (m_syncBluetooth->hosting())
        m_syncBluetooth->stopHosting();

    if (m_syncLan) {
        m_syncConnections.append(QObject::connect(m_syncLan, &ose::SyncLan::pushFinished, this,
                                                  &AppController::onSendLanPushFinished));
        m_syncConnections.append(QObject::connect(
            m_syncLan, &ose::SyncLan::scanFinished, this, [this]() {
                if (m_syncOp != SyncOp::SendPhone || !m_syncLan)
                    return;
                if (!m_syncLan->peers().isEmpty()) {
                    m_syncLan->pushBundleToPeerAsync(m_syncLan->selectedPeerIndex(), m_pendingSyncZip);
                    return;
                }
                startSendBluetooth(m_pendingSyncZip);
            }));
        m_syncConnections.append(QObject::connect(
            m_syncLan, &ose::SyncLan::peersChanged, this, [this]() {
                if (m_syncOp != SyncOp::SendPhone || !m_syncLan)
                    return;
                if (!m_syncLan->peers().isEmpty()) {
                    m_syncLan->stopScan();
                    m_syncLan->pushBundleToPeerAsync(m_syncLan->selectedPeerIndex(), m_pendingSyncZip);
                }
            }));
        m_syncLan->startScan(3000);
        return;
    }
    startSendBluetooth(zip);
#endif
}

void AppController::onSendLanPushFinished(bool ok)
{
    if (m_syncOp != SyncOp::SendPhone)
        return;
    if (ok) {
        finishSync(true, QStringLiteral("Données envoyées au PC via Wi‑Fi / USB (LAN)"));
        return;
    }
    startSendBluetooth(m_pendingSyncZip);
}

void AppController::startSendBluetooth(const QByteArray& zip)
{
#ifdef Q_OS_ANDROID
    if (!m_syncBluetooth) {
        finishSync(false, QStringLiteral("Envoi échoué"));
        return;
    }
    if (!platformEnsureBluetoothPermissions()) {
        finishSync(false, QStringLiteral("Autorisez Bluetooth (ou même Wi‑Fi / USB partage)"));
        return;
    }
    m_syncBluetooth->prepareVisibility();
    m_syncConnections.append(QObject::connect(
        m_syncBluetooth, &ose::SyncBluetooth::scanFinished, this,
        [this, zip]() {
            if (m_syncOp != SyncOp::SendPhone)
                return;
            if (m_syncBluetooth->peers().isEmpty()) {
                finishSync(false, QStringLiteral(
                                      "Aucun PC. Sur le PC : Envoyer / Héberger."));
                return;
            }
            QTimer::singleShot(0, this, [this, zip]() {
                if (m_syncOp != SyncOp::SendPhone)
                    return;
                if (!m_syncBluetooth->pairPeer(m_syncBluetooth->selectedPeerIndex())) {
                    finishSync(false, m_syncBluetooth->lastError().isEmpty()
                                          ? QStringLiteral("Appairage refusé")
                                          : m_syncBluetooth->lastError());
                    return;
                }
                if (!m_syncBluetooth->pushBundleToPeer(m_syncBluetooth->selectedPeerIndex(), zip)) {
                    finishSync(false, m_syncBluetooth->lastError().isEmpty()
                                          ? QStringLiteral("Envoi échoué")
                                          : m_syncBluetooth->lastError());
                    return;
                }
                finishSync(true, QStringLiteral("Données envoyées au PC via Bluetooth"));
            });
        }));
    m_syncBluetooth->startScan(8000);
#else
    Q_UNUSED(zip);
#endif
}

bool AppController::syncSend(const QVariantMap& selection)
{
    if (!m_syncEngine || !m_syncBluetooth)
        return false;

#ifdef Q_OS_ANDROID
    // Phone : pousse le bundle — LAN d’abord (Wi‑Fi / USB partage), sinon Bluetooth.
    QVariantMap sel = selection;
    if (sel.isEmpty())
        sel = m_syncEngine->selectionAll(false);
    const QByteArray zip = m_syncEngine->buildBundle(sel);
    if (zip.isEmpty()) {
        toast(m_syncEngine->lastError().isEmpty() ? QStringLiteral("Export sync échoué")
                                                  : m_syncEngine->lastError(),
              4000);
        return false;
    }

    if (m_syncBluetooth->hosting())
        m_syncBluetooth->stopHosting();

    // --- LAN rapide ---
    if (m_syncLan) {
        m_syncLan->startScan(3000);
        QEventLoop loop;
        QObject::connect(m_syncLan, &ose::SyncLan::peersChanged, &loop, [&]() {
            if (!m_syncLan->peers().isEmpty())
                loop.quit();
        });
        QObject::connect(m_syncLan, &ose::SyncLan::scanFinished, &loop, &QEventLoop::quit);
        loop.exec();
        if (!m_syncLan->peers().isEmpty()) {
            if (m_syncLan->pushBundleToPeer(m_syncLan->selectedPeerIndex(), zip)) {
                toast(QStringLiteral("Données envoyées au PC via Wi‑Fi / USB (LAN)"));
                return true;
            }
            // sinon bascule BT
        }
    }

    if (!platformEnsureBluetoothPermissions()) {
        toast(QStringLiteral("Autorisez Bluetooth (ou connectez-vous au même Wi‑Fi / USB partage)"), 5500);
        return false;
    }
    m_syncBluetooth->prepareVisibility();
    m_syncBluetooth->startScan(14000);
    {
        QEventLoop loop;
        QObject::connect(m_syncBluetooth, &ose::SyncBluetooth::peersChanged, &loop, [&]() {
            if (!m_syncBluetooth->peers().isEmpty())
                loop.quit();
        });
        QObject::connect(m_syncBluetooth, &ose::SyncBluetooth::scanFinished, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (m_syncBluetooth->peers().isEmpty()) {
        toast(QStringLiteral(
                  "Aucun PC. Sur le PC : Envoyer / Héberger. Même Wi‑Fi, USB partage, ou Bluetooth."),
              6500);
        return false;
    }
    if (!m_syncBluetooth->pairPeer(m_syncBluetooth->selectedPeerIndex())) {
        toast(m_syncBluetooth->lastError().isEmpty() ? QStringLiteral("Appairage refusé")
                                                     : m_syncBluetooth->lastError(),
              5000);
        return false;
    }
    if (!m_syncBluetooth->pushBundleToPeer(m_syncBluetooth->selectedPeerIndex(), zip)) {
        toast(m_syncBluetooth->lastError().isEmpty() ? QStringLiteral("Envoi échoué")
                                                     : m_syncBluetooth->lastError(),
              5000);
        return false;
    }
    toast(QStringLiteral("Données envoyées au PC via Bluetooth"));
    return true;
#else
    Q_UNUSED(selection);
    // PC : héberge LAN + Bluetooth en parallèle
    bool lanOk = false;
    if (m_syncLan)
        lanOk = m_syncLan->startInteractiveHosting();

    if (!platformEnsureBluetoothPermissions()) {
        if (lanOk) {
            toast(QStringLiteral("PC en écoute LAN (Wi‑Fi / USB). Bluetooth non autorisé."), 5500);
            return true;
        }
        toast(QStringLiteral("Autorisez Bluetooth ou utilisez le même Wi‑Fi / USB partage"), 5500);
        return false;
    }
    m_syncBluetooth->prepareVisibility();
    const bool btOk = m_syncBluetooth->startInteractiveHosting();
    if (!lanOk && !btOk) {
        toast(m_syncBluetooth->lastError().isEmpty() ? QStringLiteral("Hébergement impossible")
                                                     : m_syncBluetooth->lastError(),
              5000);
        return false;
    }
    if (lanOk && btOk) {
        toast(QStringLiteral(
                  "PC prêt (LAN + Bluetooth) — sur le téléphone : Récupérer ou Envoyer"),
              6500);
    } else if (lanOk) {
        toast(QStringLiteral("PC prêt en LAN — même Wi‑Fi ou USB partage de connexion"), 6000);
    } else {
        toast(QStringLiteral(
                  "PC visible en Bluetooth — sur le téléphone : Récupérer (appairage dans l’app)"),
              6500);
    }
    return true;
#endif
}

QVariantMap AppController::syncFetchRemoteCatalog()
{
    if (!m_syncBluetooth && !m_syncLan)
        return {};

    if (m_syncBluetooth && m_syncBluetooth->hosting())
        m_syncBluetooth->stopHosting();
    // Ne pas couper le LAN host sur le PC si on est en train d’héberger… mais ici on fetch.
    if (m_syncLan && m_syncLan->hosting())
        m_syncLan->stopHosting();

    // 1) LAN
    if (m_syncLan) {
        m_syncLan->startScan(3500);
        QEventLoop loop;
        QObject::connect(m_syncLan, &ose::SyncLan::peersChanged, &loop, [&]() {
            if (!m_syncLan->peers().isEmpty())
                loop.quit();
        });
        QObject::connect(m_syncLan, &ose::SyncLan::scanFinished, &loop, &QEventLoop::quit);
        loop.exec();
        if (!m_syncLan->peers().isEmpty()) {
            const int idx = m_syncLan->selectedPeerIndex();
            const QVariantMap tree = m_syncLan->fetchCatalogFromPeer(idx);
            if (!tree.isEmpty()) {
                m_lastSyncViaLan = true;
                const int n = tree.value(QStringLiteral("projects")).toList().size();
                toast(QStringLiteral("%1 projet(s) via LAN sur le %2")
                          .arg(n)
                          .arg(isPhoneDevice() ? QStringLiteral("PC") : QStringLiteral("téléphone")),
                      3500);
                return tree;
            }
        }
    }

    // 2) Bluetooth
    if (!m_syncBluetooth)
        return {};
    if (!platformEnsureBluetoothPermissions()) {
        toast(QStringLiteral("Aucun appareil LAN — autorisez Bluetooth"), 5000);
        return {};
    }
    m_syncBluetooth->prepareVisibility();
    m_syncBluetooth->startScan(14000);
    {
        QEventLoop loop;
        QObject::connect(m_syncBluetooth, &ose::SyncBluetooth::peersChanged, &loop, [&]() {
            if (!m_syncBluetooth->peers().isEmpty())
                loop.quit();
        });
        QObject::connect(m_syncBluetooth, &ose::SyncBluetooth::scanFinished, &loop, &QEventLoop::quit);
        loop.exec();
    }
    if (m_syncBluetooth->peers().isEmpty()) {
        toast(QStringLiteral(
                  "Aucun appareil. Sur l’autre : Envoyer / Héberger (même Wi‑Fi, USB partage ou BT)."),
              6500);
        return {};
    }
    const int idx = m_syncBluetooth->selectedPeerIndex();
    if (!m_syncBluetooth->pairPeer(idx)) {
        toast(m_syncBluetooth->lastError().isEmpty() ? QStringLiteral("Appairage refusé ou annulé")
                                                     : m_syncBluetooth->lastError(),
              5500);
        return {};
    }
    const QVariantMap tree = m_syncBluetooth->fetchCatalogFromPeer(idx);
    if (tree.isEmpty()) {
        toast(m_syncBluetooth->lastError().isEmpty() ? QStringLiteral("Liste distante inaccessible")
                                                     : m_syncBluetooth->lastError(),
              5000);
        return {};
    }
    m_lastSyncViaLan = false;
    const int n = tree.value(QStringLiteral("projects")).toList().size();
    toast(QStringLiteral("%1 projet(s) via Bluetooth sur le %2")
              .arg(n)
              .arg(isPhoneDevice() ? QStringLiteral("PC") : QStringLiteral("téléphone")),
          3500);
    return tree;
}

bool AppController::syncReceive(const QVariantMap& selection)
{
    if (!m_syncEngine)
        return false;

    // Reprendre le transport du catalogue si possible
    if (m_lastSyncViaLan && m_syncLan && !m_syncLan->peers().isEmpty()) {
        int peerIndex = m_syncLan->lastPeerIndex();
        if (peerIndex < 0)
            peerIndex = m_syncLan->selectedPeerIndex();
        const QByteArray zip = m_syncLan->fetchBundleFromPeer(peerIndex, selection);
        if (!zip.isEmpty() && m_syncEngine->applyBundle(zip, selection)) {
            toast(QStringLiteral("Données importées via LAN"));
            return true;
        }
        // fallback BT
    }

    if (!m_syncBluetooth)
        return false;
    if (!platformEnsureBluetoothPermissions()) {
        toast(QStringLiteral("Autorisez Bluetooth pour synchroniser"), 5000);
        return false;
    }

    if (m_syncBluetooth->hosting())
        m_syncBluetooth->stopHosting();

    int peerIndex = m_syncBluetooth->lastPeerIndex();
    if (peerIndex < 0 || m_syncBluetooth->peers().isEmpty()) {
        m_syncBluetooth->startScan(14000);
        QEventLoop loop;
        QObject::connect(m_syncBluetooth, &ose::SyncBluetooth::peersChanged, &loop, [&]() {
            if (!m_syncBluetooth->peers().isEmpty())
                loop.quit();
        });
        QObject::connect(m_syncBluetooth, &ose::SyncBluetooth::scanFinished, &loop, &QEventLoop::quit);
        loop.exec();
        if (m_syncBluetooth->peers().isEmpty()) {
            toast(QStringLiteral(
                      "Aucun appareil. Sur l’émetteur : Envoyer / Héberger."),
                  6000);
            return false;
        }
        peerIndex = 0;
    }

    const QByteArray zip = m_syncBluetooth->fetchBundleFromPeer(peerIndex, selection);
    if (zip.isEmpty()) {
        toast(m_syncBluetooth->lastError().isEmpty() ? QStringLiteral("Réception échouée")
                                                     : m_syncBluetooth->lastError(),
              5000);
        return false;
    }
    if (!m_syncEngine->applyBundle(zip, selection)) {
        toast(m_syncEngine->lastError().isEmpty() ? QStringLiteral("Import sync échoué")
                                                  : m_syncEngine->lastError(),
              4000);
        return false;
    }
    toast(QStringLiteral("Données importées via Bluetooth"));
    return true;
}

bool AppController::syncApplyFile(const QString& path, const QVariantMap& selection)
{
    if (!m_syncEngine || path.isEmpty())
        return false;
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        toast(QStringLiteral("Fichier illisible"));
        return false;
    }
    const QByteArray zip = f.readAll();
    if (!m_syncEngine->applyBundle(zip, selection)) {
        toast(m_syncEngine->lastError().isEmpty() ? QStringLiteral("Import échoué")
                                                  : m_syncEngine->lastError(),
              4000);
        return false;
    }
    toast(QStringLiteral("Bundle appliqué"));
    return true;
}

bool AppController::syncSaveBundleFile(const QString& suggestedName, const QVariantMap& selection)
{
    if (!m_syncEngine)
        return false;
    const QByteArray zip = m_syncEngine->buildBundle(selection);
    if (zip.isEmpty())
        return false;
    QString name = suggestedName;
    if (name.isEmpty())
        name = QStringLiteral("ose-sync.osebundle");
#ifdef OSE_HAS_WIDGETS
    const QString path = QFileDialog::getSaveFileName(
        nullptr, QStringLiteral("Enregistrer le bundle sync"), name,
        QStringLiteral("OSE Bundle (*.osebundle);;Tous (*.*)"));
    if (path.isEmpty())
        return false;
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(zip);
    toast(QStringLiteral("Bundle enregistré"));
    return true;
#else
    return shareFile(name, QStringLiteral("application/octet-stream"),
                     QString::fromLatin1(zip.toBase64()));
#endif
}

QString AppController::syncDirPath() const
{
    return m_syncTransport ? m_syncTransport->syncDir() : QString{};
}

void AppController::syncRefreshTransport()
{
    if (m_syncTransport)
        m_syncTransport->refresh();
}

} // namespace app
