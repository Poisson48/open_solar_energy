#include <QtTest/QtTest>
#include <QJsonObject>
#include <QJsonDocument>
#include <QJsonArray>
#include <QJSEngine>
#include <QFile>
#include <QFileInfo>
#include <QDir>
#include <QImage>
#include <QTemporaryDir>
#include <QSignalSpy>
#include <QScopeGuard>
#include <QStandardPaths>
#include <QProcess>
#include <QTimer>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <QUuid>
#include <limits>

#include "app/appcontroller.h"
#include "core/enedis_import.h"
#include "core/hourly.h"
#include "core/horizon_engine.h"
#include "core/layout_roofs.h"
#include "core/inverter.h"
#include "core/offgrid.h"
#include "core/project_pipeline.h"
#include "persist/catalog_store.h"
#include "core/sizing.h"
#include "core/solar_math.h"
#include "core/year_pv.h"
#include "persist/project_store.h"
#include "persist/pdf_export.h"
#include "persist/snapshot_history.h"

class TstResponsiveness : public QObject {
    Q_OBJECT
private slots:
    void projectCacheTracksChanges();
    void projectSavesAreOrderedAndRecoverable();
    void projectSaveFailuresAndCorruption();
    void jsonExportUsesSnapshotAndReportsFailures();
    void zipExportUsesSnapshotAndReportsFailures();
    void reportExportIsAsyncAndGuardsProject();
    void pdfPreviewRunsInBackground();
    void jsonImportRunsInBackgroundAndRejectsStaleData();
    void sharePublicationPreparationIsAsync();
    void shareLocalJoinIsAsyncAndCancellable();
    void relayMessagesAreDecodedInBackground();
    void qrGenerationRunsInBackground();
    void backgroundCalculationsReturnResults();
    void gridCalculationIsAsyncAndGuardsStaleProjects();
    void offgridCalculationIsAsyncAndGuardsStaleProjects();
    void inverterChoicesRunInBackground();
    void sizingRunsInBackground();
    void sizingBasisUsesConfirmedInputsAndRejectsStaleProject();
    void refreshUsesProjectEnergyModel();
    void refreshPreservesOffgridCriteria();
    void refreshIsAsyncAndRejectsStaleProject();
    void diagnosisIsAsyncAndTracksCurrentProject();
    void heatmapRunsInBackground();
    void optimalTiltRunsInBackground();
    void enedisImportRunsInBackground();
    void historyOperationsAreOrdered();
    void historyCapturesProjectAndGuardsTransitions();
};

void TstResponsiveness::qrGenerationRunsInBackground()
{
    app::AppController controller;
    QSignalSpy finished(&controller, &app::AppController::qrPngReady);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    const QString text = QStringLiteral("opensolar://join/1/reference");
    const int referenceId = controller.makeQrPngAsync(text);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
    QVERIFY(ticked);
    QCOMPARE(finished[0][0].toInt(), referenceId);
    const QString referencePath = finished[0][1].toString();
    QVERIFY(finished[0][2].toString().isEmpty());
    const QImage reference(referencePath);
    QVERIFY(!reference.isNull());
    QVERIFY(QFile::remove(referencePath));

    finished.clear();
    const int oldId = controller.makeQrPngAsync(QStringLiteral("old invite"));
    const int skippedId = controller.makeQrPngAsync(QStringLiteral("superseded invite"));
    const int latestId = controller.makeQrPngAsync(text);
    QVERIFY(oldId != skippedId && skippedId != latestId);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
    QCOMPARE(finished[0][0].toInt(), latestId);
    const QString latestPath = finished[0][1].toString();
    QCOMPARE(QImage(latestPath), reference);
    QVERIFY(QFile::remove(latestPath));

    finished.clear();
    const int invalidId = controller.makeQrPngAsync(QString(8193, QLatin1Char('x')));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
    QCOMPARE(finished[0][0].toInt(), invalidId);
    QVERIFY(finished[0][1].toString().isEmpty());
    QVERIFY(!finished[0][2].toString().isEmpty());

    // La tâche ne capture pas le contrôleur, qui peut disparaître avant sa fin.
    auto* ephemeral = new app::AppController;
    ephemeral->makeQrPngAsync(QString(2000, QLatin1Char('a')));
    delete ephemeral;
}

void TstResponsiveness::shareLocalJoinIsAsyncAndCancellable()
{
    const QJsonObject project{{QStringLiteral("id"), QStringLiteral("share-test")},
                              {QStringLiteral("name"), QStringLiteral("Projet partagé")},
                              {QStringLiteral("data"), QString(300000, QLatin1Char('x'))}};
    ose::ProjectShare codec(QStringList{});
    const QString invite = codec.makeInvitePayload(QString::fromUtf8(QJsonDocument(project).toJson(QJsonDocument::Compact)));
    app::AppController controller;
    auto* share = controller.share();
    QSignalSpy imported(&controller, &app::AppController::sharedProjectImportFinished);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    share->join(invite);
    QVERIFY(share->busy());
    QTRY_COMPARE_WITH_TIMEOUT(imported.size(), 1, 15000);
    QVERIFY(ticked);
    QVERIFY(imported.first().at(0).toBool());
    QVERIFY(!share->busy());
    QCOMPARE(controller.projects()->currentId(), QStringLiteral("share-test"));
    QCOMPARE(controller.projects()->projectObject(QStringLiteral("share-test")).value(QStringLiteral("data")),
             project.value(QStringLiteral("data")));

    imported.clear();
    share->join(invite);
    share->cancelJoin();
    QVERIFY(!share->busy());
    share->join(QStringLiteral("invitation invalide"));
    QTRY_VERIFY_WITH_TIMEOUT(!share->busy(), 15000);
    QCOMPARE(share->status(), QStringLiteral("Invite invalide"));
    QVERIFY(imported.isEmpty());

    ose::ProjectShare offline(QStringList{});
    offline.join(QStringLiteral("OSE-1234-5678-90AB-CDEF-1234"));
    QVERIFY(offline.busy());
    QTRY_VERIFY_WITH_TIMEOUT(!offline.busy(), 15000);
    QCOMPARE(offline.status(), QStringLiteral("Aucun relais configuré"));
    auto* ephemeral = new ose::ProjectShare(QStringList{});
    ephemeral->join(invite);
    delete ephemeral;
}

void TstResponsiveness::relayMessagesAreDecodedInBackground()
{
    ose::ProjectShare crypto(QStringList{});
    const auto material = crypto.deriveMaterial(QByteArray::fromHex("00112233445566778899"));
    const QJsonObject project{{QStringLiteral("name"), QStringLiteral("Chaîne ] et [")},
                              {QStringLiteral("data"), QString(300000, QLatin1Char('x'))}};
    const QByteArray wrapper = QJsonDocument(QJsonObject{{QStringLiteral("project"), project}})
                                   .toJson(QJsonDocument::Compact);
    const QString content = crypto.encryptPayload(material.aesRaw, material.channelTag, QString::fromUtf8(wrapper));
    QVERIFY(!content.isEmpty());
    const QByteArray message = QJsonDocument(QJsonArray{QStringLiteral("EVENT"), QStringLiteral("sub"),
                            QJsonObject{{QStringLiteral("content"), content}}}).toJson(QJsonDocument::Compact);
    auto frame = [](quint8 opcode, bool fin, const QByteArray& payload) {
        QByteArray result;
        result.append(char((fin ? 0x80 : 0) | opcode));
        const quint64 size = quint64(payload.size());
        if (size < 126) result.append(char(size));
        else if (size <= 65535) {
            result.append(char(126)); result.append(char(size >> 8)); result.append(char(size));
        } else {
            result.append(char(127));
            for (int shift = 56; shift >= 0; shift -= 8) result.append(char(size >> shift));
        }
        result.append(payload);
        return result;
    };
    const QByteArray handshake = "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
        "Sec-WebSocket-Accept: s3pPLMBiTxaQ9kYGzzhZRbK+xOo=\r\n\r\n";
    auto decoder = std::make_shared<ose::ProjectShare::RelayDecoder>();
    auto partial = ose::ProjectShare::decodeRelayChunk(decoder, material, handshake.left(13));
    QVERIFY(!partial.handshakeDone && !partial.failed);
    auto opened = ose::ProjectShare::decodeRelayChunk(decoder, material, handshake.mid(13));
    QVERIFY(opened.handshakeDone && !opened.failed);
    const qsizetype half = message.size() / 2;
    const QByteArray first = frame(1, false, message.left(half));
    const QByteArray second = frame(0, true, message.mid(half));
    const QByteArray ping = frame(9, true, QByteArrayLiteral("ping"));
    auto unfinished = ose::ProjectShare::decodeRelayChunk(decoder, material, first.left(9));
    QVERIFY(unfinished.project.isEmpty() && !unfinished.failed);
    QFutureWatcher<ose::ProjectShare::RelayResult> watcher;
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    watcher.setFuture(QtConcurrent::run([decoder, material, rest = first.mid(9) + ping + second] {
        return ose::ProjectShare::decodeRelayChunk(decoder, material, rest);
    }));
    QTRY_VERIFY_WITH_TIMEOUT(watcher.isFinished(), 15000);
    QVERIFY(ticked);
    const auto decoded = watcher.result();
    QVERIFY(!decoded.failed);
    QCOMPARE(decoded.project, project);
    QCOMPARE(decoded.responses.size(), 1);
    QCOMPARE(quint8(decoded.responses.first().at(0)), quint8(0x8a));
    QVERIFY(quint8(decoded.responses.first().at(1)) & 0x80);

    auto invalid = std::make_shared<ose::ProjectShare::RelayDecoder>();
    const auto badHandshake = ose::ProjectShare::decodeRelayChunk(invalid, material,
        QByteArrayLiteral("HTTP/1.1 200 OK\r\n\r\n"));
    QVERIFY(badHandshake.failed);
    auto oversized = std::make_shared<ose::ProjectShare::RelayDecoder>();
    oversized->handshakeDone = true;
    QByteArray hugeHeader;
    hugeHeader.append(char(0x81)); hugeHeader.append(char(127));
    const quint64 tooLarge = 33ULL * 1024 * 1024;
    for (int shift = 56; shift >= 0; shift -= 8) hugeHeader.append(char(tooLarge >> shift));
    QVERIFY(ose::ProjectShare::decodeRelayChunk(oversized, material, hugeHeader).failed);
}

void TstResponsiveness::sharePublicationPreparationIsAsync()
{
    const QString id = QStringLiteral("id-123");
    const QJsonObject snapshot{{QStringLiteral("name"), QStringLiteral("Original")},
                               {QStringLiteral("data"), QString(100000, QLatin1Char('x'))}};
    auto verifyFrame = [&](const QJsonObject& input, bool expectLarge) {
        const auto result = ose::ProjectShare::preparePublication(id, input, {}, QStringLiteral("Titre é"), false);
        QVERIFY2(result.error.isEmpty(), qPrintable(result.error));
        QVERIFY(result.frame.size() > 10);
        QCOMPARE(quint8(result.frame.at(0)), quint8(0x81));
        const quint8 marker = quint8(result.frame.at(1));
        QVERIFY(marker & 0x80);
        QCOMPARE(int(marker & 0x7f), expectLarge ? 127 : 126);
        const int lengthBytes = expectLarge ? 8 : 2;
        quint64 length = 0;
        for (int i = 0; i < lengthBytes; ++i)
            length = (length << 8) | quint8(result.frame.at(2 + i));
        const int maskOffset = 2 + lengthBytes;
        QCOMPARE(quint64(result.frame.size() - maskOffset - 4), length);
        QByteArray data = result.frame.mid(maskOffset + 4);
        for (qsizetype i = 0; i < data.size(); ++i)
            data[i] = char(quint8(data[i]) ^ quint8(result.frame.at(maskOffset + i % 4)));
        const QJsonArray message = QJsonDocument::fromJson(data).array();
        QCOMPARE(message.size(), 2);
        QCOMPARE(message.at(0).toString(), QStringLiteral("EVENT"));
        const QJsonObject event = message.at(1).toObject();
        QCOMPARE(event.value(QStringLiteral("kind")).toInt(), 30078);
        ose::ProjectShare crypto(QStringList{});
        const QVariantMap invite = crypto.parseInvitePayload(result.uri);
        QVERIFY(invite.value(QStringLiteral("ok")).toBool());
        const QByteArray key = QByteArray::fromHex(invite.value(QStringLiteral("keyHex")).toByteArray());
        QCOMPARE(crypto.decodeShortKey(result.shortKey), key);
        const auto mat = crypto.deriveMaterial(key);
        const QString json = crypto.decryptPayload(mat.aesRaw, mat.channelTag,
                                                   event.value(QStringLiteral("content")).toString());
        const QJsonObject decoded = QJsonDocument::fromJson(json.toUtf8()).object();
        QCOMPARE(decoded.value(QStringLiteral("projectId")).toString(), id);
        QCOMPARE(decoded.value(QStringLiteral("project")).toObject(), input);
        QCOMPARE(event.value(QStringLiteral("id")).toString(), QString::fromLatin1(crypto.sha256(
            QJsonDocument(QJsonArray{0, event.value(QStringLiteral("pubkey")),
                                     event.value(QStringLiteral("created_at")), event.value(QStringLiteral("kind")),
                                     event.value(QStringLiteral("tags")), event.value(QStringLiteral("content"))})
                .toJson(QJsonDocument::Compact)).toHex()));
    };
    verifyFrame(QJsonObject{{QStringLiteral("name"), QStringLiteral("Petit")}}, false);
    verifyFrame(snapshot, true);

    ose::ProjectShare share(QStringList{});
    QSignalSpy published(&share, &ose::ProjectShare::published);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    QJsonObject mutableSnapshot = snapshot;
    QVERIFY(share.publishSnapshot(id, mutableSnapshot, QStringLiteral("Titre")));
    QVERIFY(share.busy());
    QVERIFY(!share.publishSnapshot(id, mutableSnapshot, QStringLiteral("Double")));
    mutableSnapshot.insert(QStringLiteral("name"), QStringLiteral("Modifié"));
    QTRY_COMPARE_WITH_TIMEOUT(published.size(), 1, 15000);
    QVERIFY(ticked);
    QVERIFY(!share.busy());
    QVERIFY(share.lastInvite().contains(QStringLiteral("opensolar://join/1/")));
    QVERIFY(share.status().contains(QStringLiteral("hors ligne")));
}

void TstResponsiveness::jsonImportRunsInBackgroundAndRejectsStaleData()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.filePath(QStringLiteral("projet.json"));
    QJsonArray samples;
    for (int i = 0; i < 250000; ++i) samples.append(i);
    const QJsonObject project{{QStringLiteral("id"), QStringLiteral("import-id")},
                              {QStringLiteral("name"), QStringLiteral("Importé")},
                              {QStringLiteral("samples"), samples}};
    QFile file(path);
    QVERIFY(file.open(QIODevice::WriteOnly));
    QVERIFY(file.write(QJsonDocument(project).toJson()) > 0);
    file.close();
    app::AppController controller;
    auto* store = controller.projects();
    const QString existing = store->createProject(QStringLiteral("Original"), QStringLiteral("grid"));
    QVERIFY(!existing.isEmpty());
    QSignalSpy finished(&controller, &app::AppController::importJsonFinished);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    QVERIFY(controller.importProjectJsonFile(path));
    QVERIFY(controller.importJsonBusy());
    QVERIFY(!controller.importProjectJsonFile(path));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
    QVERIFY(ticked);
    QVERIFY(finished.last().at(0).toBool());
    QVERIFY(!controller.importJsonBusy());
    QCOMPARE(store->currentId(), QStringLiteral("import-id"));
    QCOMPARE(store->projectObject(QStringLiteral("import-id")).value(QStringLiteral("samples")).toArray().size(), 250000);

    QVERIFY(controller.importProjectJsonFile(path));
    QVERIFY(store->setCurrentField(QStringLiteral("name"), QStringLiteral("Modifié pendant l’import")));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 15000);
    QVERIFY(!finished.last().at(0).toBool());
    QVERIFY(finished.last().at(1).toString().contains(QStringLiteral("changé")));
    QCOMPARE(store->projectObject(QStringLiteral("import-id")).value(QStringLiteral("name")).toString(),
             QStringLiteral("Modifié pendant l’import"));

    QVERIFY(controller.importProjectJsonFile(tmp.filePath(QStringLiteral("absent.json"))));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, 15000);
    QVERIFY(!finished.last().at(0).toBool());
    QVERIFY(!finished.last().at(1).toString().isEmpty());
    QVERIFY(!controller.importJsonBusy());
    QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QCOMPARE(file.write("[]"), qint64(2));
    file.close();
    QVERIFY(controller.importProjectJsonFile(path));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 4, 15000);
    QVERIFY(!finished.last().at(0).toBool());
    QCOMPARE(finished.last().at(1).toString(), QStringLiteral("JSON projet invalide"));
}

void TstResponsiveness::pdfPreviewRunsInBackground()
{
    ose::PdfExport exporter;
    QSignalSpy finished(&exporter, &ose::PdfExport::previewPagesReady);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    const int first = exporter.previewPagesAsync(QStringLiteral("/missing/preview.pdf"), 20);
    const int second = exporter.previewPagesAsync(QStringLiteral("/missing/other.pdf"), 20);
    QVERIFY(first > 0);
    QVERIFY(second != first);
    QCOMPARE(finished.size(), 0);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 10000);
    QVERIFY(ticked);
    QSet<int> ids;
    for (const auto& args : finished) {
        ids.insert(args.at(0).toInt());
        QVERIFY(args.at(1).toList().isEmpty());
        exporter.discardPreviewPages(args.at(0).toInt());
    }
    QCOMPARE(ids, QSet<int>({first, second}));
#ifdef OSE_HAS_QPDFDOCUMENT
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString pdfPath = tmp.filePath(QStringLiteral("blank.pdf"));
    QByteArray pdf("%PDF-1.4\n");
    QList<qsizetype> offsets;
    const QList<QByteArray> objects = {
        "<< /Type /Catalog /Pages 2 0 R >>",
        "<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        "<< /Type /Page /Parent 2 0 R /MediaBox [0 0 100 100] /Contents 4 0 R >>",
        "<< /Length 0 >>\nstream\n\nendstream"
    };
    for (qsizetype i = 0; i < objects.size(); ++i) {
        offsets.append(pdf.size());
        pdf += QByteArray::number(i + 1) + " 0 obj\n" + objects.at(i) + "\nendobj\n";
    }
    const qsizetype xref = pdf.size();
    pdf += "xref\n0 5\n0000000000 65535 f \n";
    for (qsizetype offset : offsets)
        pdf += QByteArray::number(offset).rightJustified(10, '0') + " 00000 n \n";
    pdf += "trailer\n<< /Size 5 /Root 1 0 R >>\nstartxref\n" + QByteArray::number(xref) + "\n%%EOF\n";
    QFile input(pdfPath);
    QVERIFY(input.open(QIODevice::WriteOnly));
    QCOMPARE(input.write(pdf), pdf.size());
    input.close();
    const int rendered = exporter.previewPagesAsync(pdfPath, 20);
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, 10000);
    QCOMPARE(finished.last().at(0).toInt(), rendered);
    const QVariantList pages = finished.last().at(1).toList();
    QCOMPARE(pages.size(), 1);
    const QString pagePath = pages.first().toMap().value(QStringLiteral("path")).toString();
    QVERIFY(QFile::exists(pagePath));
    exporter.discardPreviewPages(rendered);
    QTRY_VERIFY_WITH_TIMEOUT(!QFile::exists(pagePath), 10000);
#endif
}

void TstResponsiveness::reportExportIsAsyncAndGuardsProject()
{
#if !defined(Q_OS_LINUX) || defined(Q_OS_ANDROID)
    QSKIP("Le scénario utilise un pdflatex factice sous Linux.");
#else
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    QFile fake(tmp.filePath(QStringLiteral("pdflatex")));
    QVERIFY(fake.open(QIODevice::WriteOnly));
    QVERIFY(fake.write("#!/bin/sh\n/bin/sleep 0.3\nfor source do :; done\nprintf '%s' fake-pdf > \"${source%.tex}.pdf\"\n") > 0);
    fake.close();
    QVERIFY(fake.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner));
    const QByteArray oldPath = qgetenv("PATH");
    const auto restorePath = qScopeGuard([&] { qputenv("PATH", oldPath); });
    qputenv("PATH", tmp.path().toLocal8Bit() + ':' + oldPath);

    app::AppController controller;
    auto* store = controller.projects();
    const QString id = store->createProject(QStringLiteral("Avant export PDF"), QStringLiteral("grid"));
    QVERIFY(!id.isEmpty());
    QSignalSpy finished(&controller, &app::AppController::exportReportFinished);
    bool ticked = false;
    bool busyAtCompletion = false;
    connect(&controller, &app::AppController::exportReportFinished, this,
            [&] { busyAtCompletion = controller.exportReportBusy(); });
    QTimer::singleShot(0, this, [&] { ticked = true; });
    QVERIFY(controller.exportCurrentReport(true));
    QVERIFY(controller.exportReportBusy());
    QVERIFY(!controller.exportCurrentReport(false));
    QVERIFY(store->setCurrentField(QStringLiteral("name"), QStringLiteral("Après export PDF")));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
    QVERIFY(ticked);
    QVERIFY(busyAtCompletion);
    QVERIFY(!controller.exportReportBusy());
    QVERIFY(finished.last().at(0).toBool());
    QVERIFY(finished.last().at(3).toBool());
    QVERIFY(!finished.last().at(4).toBool());
    QVERIFY(store->currentProject().value(QStringLiteral("reportPdf")).toString().isEmpty());
    const QString firstPdf = finished.last().at(1).toString();
    QVERIFY(QFile::exists(firstPdf));
    QFile tex(firstPdf.left(firstPdf.size() - 4) + QStringLiteral(".tex"));
    QVERIFY(tex.open(QIODevice::ReadOnly));
    QVERIFY(tex.readAll().contains("\\input{sections/projet.tex}"));
    tex.close();
    QFile projectSection(QFileInfo(firstPdf).dir().filePath(QStringLiteral("sections/projet.tex")));
    QVERIFY(projectSection.open(QIODevice::ReadOnly));
    QVERIFY(projectSection.readAll().contains("Avant export PDF"));

    QVERIFY(controller.exportCurrentReport(false));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 15000);
    QVERIFY(finished.last().at(0).toBool());
    QVERIFY(finished.last().at(4).toBool());
    QCOMPARE(store->currentProject().value(QStringLiteral("reportPdf")).toString(), finished.last().at(1).toString());

    QVERIFY(fake.open(QIODevice::WriteOnly | QIODevice::Truncate));
    QVERIFY(fake.write("#!/bin/sh\nexit 1\n") > 0);
    fake.close();
    QVERIFY(controller.exportCurrentReport(false));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, 15000);
    QVERIFY(!finished.last().at(0).toBool());
    QVERIFY(!finished.last().at(2).toString().isEmpty());
    QVERIFY(!controller.exportReportBusy());
#endif
}

void TstResponsiveness::jsonExportUsesSnapshotAndReportsFailures()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    app::AppController controller;
    auto* store = controller.projects();
    const QString id = store->createProject(QStringLiteral("Avant export"), QStringLiteral("grid"));
    QVERIFY(!id.isEmpty());
    QJsonArray samples;
    for (int i = 0; i < 150000; ++i)
        samples.append(i);
    QJsonObject project = store->projectObject(id);
    project.insert(QStringLiteral("samples"), samples);
    QVERIFY(store->replaceProjectObject(project));
    QSignalSpy finished(&controller, &app::AppController::exportJsonFinished);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    const QString single = tmp.filePath(QStringLiteral("single.json"));
    QVERIFY(controller.exportProjectsJsonToPath(single, false));
    QVERIFY(controller.exportJsonBusy());
    QVERIFY(!controller.exportProjectsJsonToPath(single, false));
    QVERIFY(store->setCurrentField(QStringLiteral("name"), QStringLiteral("Après export")));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
    QVERIFY(ticked);
    QVERIFY(!controller.exportJsonBusy());
    QVERIFY(finished.last().at(0).toBool());
    QCOMPARE(finished.last().at(1).toString(), single);
    QFile file(single);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonObject exported = QJsonDocument::fromJson(file.readAll()).object();
    QCOMPARE(exported.value(QStringLiteral("name")).toString(), QStringLiteral("Avant export"));
    QCOMPARE(exported.value(QStringLiteral("samples")).toArray().size(), 150000);

    const QString all = tmp.filePath(QStringLiteral("all.json"));
    QVERIFY(controller.exportProjectsJsonToPath(all, true));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 15000);
    QVERIFY(finished.last().at(0).toBool());
    QFile allFile(all);
    QVERIFY(allFile.open(QIODevice::ReadOnly));
    const QJsonArray exportedAll = QJsonDocument::fromJson(allFile.readAll()).array();
    bool found = false;
    for (const QJsonValue& value : exportedAll) {
        if (value.toObject().value(QStringLiteral("id")).toString() == id) {
            QCOMPARE(value.toObject().value(QStringLiteral("name")).toString(), QStringLiteral("Après export"));
            found = true;
        }
    }
    QVERIFY(found);
    const QString bad = tmp.filePath(QStringLiteral("missing/subfolder/file.json"));
    QVERIFY(controller.exportProjectsJsonToPath(bad, false));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, 15000);
    QVERIFY(!finished.last().at(0).toBool());
    QVERIFY(!finished.last().at(2).toString().isEmpty());
    QVERIFY(!controller.exportJsonBusy());
    QVERIFY(!QFile::exists(bad));
    QVERIFY(store->closeCurrent());
    QVERIFY(!controller.exportProjectsJsonToPath(single, false));
}

void TstResponsiveness::zipExportUsesSnapshotAndReportsFailures()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    app::AppController controller;
    auto* store = controller.projects();
    const QString id = store->createProject(QStringLiteral("Avant ZIP"), QStringLiteral("grid"));
    QVERIFY(!id.isEmpty());
    QJsonArray samples;
    for (int i = 0; i < 150000; ++i) samples.append(i);
    QJsonObject project = store->projectObject(id);
    project.insert(QStringLiteral("samples"), samples);
    QVERIFY(store->replaceProjectObject(project));
    QSignalSpy finished(&controller, &app::AppController::exportZipFinished);
    bool busyDuringFinish = false;
    connect(&controller, &app::AppController::exportZipFinished, this,
            [&](bool, const QString&, const QString&, bool) { busyDuringFinish = controller.exportZipBusy(); });
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    const QString fallbackZip = tmp.filePath(QStringLiteral("fallback.zip"));
    const QString missingZipProgram = tmp.filePath(QStringLiteral("zip-not-installed"));
    QVERIFY(controller.exportProjectsZipToPath(fallbackZip, missingZipProgram));
    QVERIFY(controller.exportZipBusy());
    QVERIFY(!controller.exportProjectsZipToPath(fallbackZip, missingZipProgram));
    QVERIFY(store->setCurrentField(QStringLiteral("name"), QStringLiteral("Après ZIP")));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
    QVERIFY(ticked);
    QVERIFY(busyDuringFinish);
    QVERIFY(!controller.exportZipBusy());
    QVERIFY(finished.last().at(0).toBool());
    QVERIFY(finished.last().at(3).toBool());
    const QString fallbackJson = tmp.filePath(QStringLiteral("fallback.json"));
    QCOMPARE(finished.last().at(1).toString(), fallbackJson);
    QFile file(fallbackJson);
    QVERIFY(file.open(QIODevice::ReadOnly));
    const QJsonArray exported = QJsonDocument::fromJson(file.readAll()).array();
    bool found = false;
    for (const auto& value : exported) {
        const QJsonObject item = value.toObject();
        if (item.value(QStringLiteral("id")).toString() == id) {
            found = true;
            QCOMPARE(item.value(QStringLiteral("name")).toString(), QStringLiteral("Avant ZIP"));
            QCOMPARE(item.value(QStringLiteral("samples")).toArray().size(), 150000);
        }
    }
    QVERIFY(found);
    file.close();
    QVERIFY(controller.exportProjectsZipToPath(fallbackZip, missingZipProgram));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 15000);
    QVERIFY(!finished.last().at(0).toBool());
    QVERIFY(!finished.last().at(2).toString().isEmpty());
    QVERIFY(QFile::exists(fallbackJson));
    const QString bad = tmp.filePath(QStringLiteral("missing/archive.zip"));
    QVERIFY(controller.exportProjectsZipToPath(bad, missingZipProgram));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 3, 15000);
    QVERIFY(!finished.last().at(0).toBool());
    QVERIFY(!finished.last().at(2).toString().isEmpty());
    if (!QStandardPaths::findExecutable(QStringLiteral("zip")).isEmpty()
        && !QStandardPaths::findExecutable(QStringLiteral("unzip")).isEmpty()) {
        const QString zipPath = tmp.filePath(QStringLiteral("success.zip"));
        QVERIFY(controller.exportProjectsZipToPath(zipPath));
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 4, 15000);
        QVERIFY(finished.last().at(0).toBool());
        QVERIFY(!finished.last().at(3).toBool());
        QCOMPARE(finished.last().at(1).toString(), zipPath);
        QProcess unzip;
        unzip.start(QStringLiteral("unzip"), {QStringLiteral("-p"), zipPath, QStringLiteral("projects.json")});
        QVERIFY(unzip.waitForFinished(15000));
        QCOMPARE(unzip.exitCode(), 0);
        const QJsonArray unzipped = QJsonDocument::fromJson(unzip.readAllStandardOutput()).array();
        bool foundUpdated = false;
        for (const auto& value : unzipped)
            if (value.toObject().value(QStringLiteral("id")).toString() == id)
                foundUpdated = value.toObject().value(QStringLiteral("name")).toString() == QStringLiteral("Après ZIP");
        QVERIFY(foundUpdated);
    }
}

void TstResponsiveness::inverterChoicesRunInBackground()
{
    ose::InverterSizing checker;
    const QVariantMap panel{{"voc", 1e-8}, {"vmp", 1.0}, {"imp", 1.0}, {"pmax", 400.0}};
    const QVariantMap extreme{{"maxInputV", 1000.0}, {"maxInputI", 100.0}, {"pac", 5.0}};
    QVERIFY(!checker.calcStringing(panel, extreme).value("error").toString().isEmpty());
    const QVariantMap compatibility = checker.checkCompatibility(panel, extreme, {}, 10, 0);
    QCOMPARE(compatibility.value("status").toString(), QStringLiteral("warning"));
    QVERIFY(!compatibility.value("warnings").toList().isEmpty());

    ose::CatalogStore catalog;
    catalog.load();
    const QVariantList panels = catalog.panels();
    QVERIFY(!panels.isEmpty());
    const QVariantMap chosen = panels.first().toMap();
    const QString panelId = chosen.value("id").toString();
    QSignalSpy spy(&catalog, &ose::CatalogStore::inverterChoicesReady);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    const int obsolete = catalog.inverterChoicesAsync(panelId, {}, 10, 3, 0, true, {});
    const int obsoleteSizing = catalog.sizingInverterChoicesAsync(panelId, {}, 10, 0, true);
    const int request = catalog.inverterChoicesAsync(panelId, {}, 10, 3, 0, false, {});
    const int sizingRequest = catalog.sizingInverterChoicesAsync(panelId, {}, 10, 0, false);
    QVERIFY(request != obsolete && sizingRequest != obsoleteSizing && request != sizingRequest);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 2, 15000);
    QVERIFY(ticked);
    QVariantList choices, sizingChoices;
    for (const auto& args : spy) {
        QVERIFY(args.at(2).toString().isEmpty());
        if (args.at(0).toInt() == request)
            choices = args.at(1).toList();
        else if (args.at(0).toInt() == sizingRequest)
            sizingChoices = args.at(1).toList();
        else
            QFAIL("Une réponse obsolète a été émise.");
    }
    QCOMPARE(sizingChoices.size(), choices.size());
    QVERIFY(!sizingChoices.isEmpty());
    QCOMPARE(sizingChoices.first().toMap().value("label").toString(), QStringLiteral("— Aucun —"));
    for (qsizetype i = 1; i < choices.size(); ++i) {
        QCOMPARE(sizingChoices.at(i).toMap().value("value"), choices.at(i).toMap().value("value"));
        QVERIFY(sizingChoices.at(i).toMap().value("label").toString().contains(QStringLiteral(" kW · ")));
    }
    QVERIFY(!choices.isEmpty());
    QCOMPARE(choices.first().toMap().value("value").toString(), QString());
    const QVariantList sorted = catalog.inverters();
    QSignalSpy recommendations(&catalog, &ose::CatalogStore::inverterRecommendationReady);
    bool recommendationTicked = false;
    QTimer::singleShot(0, this, [&] { recommendationTicked = true; });
    const int obsoleteRecommendation = catalog.recommendInverterAsync(2.0);
    const int recommendation = catalog.recommendInverterAsync(4.5);
    QVERIFY(recommendation != obsoleteRecommendation);
    QTRY_COMPARE_WITH_TIMEOUT(recommendations.size(), 1, 15000);
    QVERIFY(recommendationTicked);
    QCOMPARE(recommendations.first().at(0).toInt(), recommendation);
    QVERIFY(recommendations.first().at(2).toString().isEmpty());
    QVariantMap expected;
    double bestDiff = 1e9;
    for (const QVariant& value : sorted) {
        const QVariantMap inv = value.toMap();
        double pac = inv.value("pac").toDouble();
        if (pac == 0) pac = inv.value("pacKw").toDouble();
        if (pac <= 0) continue;
        const double diff = std::abs(pac - 4.5);
        if (diff < bestDiff) { bestDiff = diff; expected = inv; }
    }
    QCOMPARE(recommendations.first().at(1).toMap(), expected);
    catalog.recommendInverterAsync(3.0);
    catalog.cancelInverterRecommendation();
    QCoreApplication::processEvents();
    QCOMPARE(recommendations.size(), 1);
    int index = 1;
    for (qsizetype i = 0; i < std::min<qsizetype>(400, sorted.size()); ++i) {
        const QVariantMap inv = sorted.at(i).toMap();
        const QString status = checker.checkCompatibility(chosen, inv, {}, 10, 0).value("status").toString();
        if (status == QLatin1String("danger")) continue;
        QVERIFY(index < choices.size());
        QCOMPARE(choices.at(index++).toMap().value("value"), inv.value("id"));
    }
    QCOMPARE(index, choices.size());
    if (sorted.size() > 400) {
        const QString selected = sorted.at(400).toMap().value("id").toString();
        const int keep = catalog.inverterChoicesAsync(panelId, {}, 10, 3, 0, false, selected);
        QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 3, 15000);
        QCOMPARE(spy.last().at(0).toInt(), keep);
        bool found = false;
        for (const QVariant& choice : spy.last().at(1).toList())
            found |= choice.toMap().value("value").toString() == selected;
        QVERIFY(found);
    }
}

void TstResponsiveness::projectCacheTracksChanges()
{
    QStandardPaths::setTestModeEnabled(true);
    QCoreApplication::setOrganizationName("OSE-tests");
    QCoreApplication::setApplicationName("responsiveness");
    ose::ProjectStore store;
    const QString id = store.createProject("Avant", "grid");
    QCOMPARE(store.currentProject().value("name").toString(), QString("Avant"));
    QCOMPARE(store.currentProject().value("name").toString(), QString("Avant"));
    QVERIFY(store.setCurrentField("name", "Après"));
    QCOMPARE(store.currentProject().value("name").toString(), QString("Après"));
    QJsonObject replacement = store.projectObject(id);
    replacement.insert("name", "Synchronisé");
    QVERIFY(store.replaceProjectObject(replacement));
    QCOMPARE(store.currentProject().value("name").toString(), QString("Synchronisé"));
    QVERIFY(store.closeCurrent());
    QVERIFY(store.currentProject().isEmpty());
    QVERIFY(store.openProject(id));
    QCOMPARE(store.currentProject().value("name").toString(), QString("Synchronisé"));
    QVERIFY(store.removeProject(id));
    QVERIFY(store.currentProject().isEmpty());
}

void TstResponsiveness::projectSavesAreOrderedAndRecoverable()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString path = tmp.filePath("projects.json");
    QString id;
    {
        ose::ProjectStore store(nullptr, path);
        QVERIFY(store.load());
        id = store.createProject("Projet", "grid");
        QVERIFY(!id.isEmpty());
        QVERIFY(!store.load()); // une écriture en cours ne peut pas écraser un rechargement
        QJsonArray samples;
        for (int i = 0; i < 150000; ++i)
            samples.append(i);
        QJsonObject project = store.projectObject(id);
        project.insert("samples", samples);
        QVERIFY(store.replaceProjectObject(project));
        bool ticked = false;
        QTimer::singleShot(0, this, [&ticked] { ticked = true; });
        QTRY_VERIFY_WITH_TIMEOUT(!store.savePending(), 15000);
        QVERIFY(ticked);
        QVERIFY(!store.saveDirty());
        QFile saved(path);
        QVERIFY(saved.open(QIODevice::ReadOnly));
        QJsonArray persisted = QJsonDocument::fromJson(saved.readAll()).array();
        bool found = false;
        for (const auto& value : persisted) {
            if (value.toObject().value("id").toString() == id) {
                QCOMPARE(value.toObject().value("samples").toArray().size(), 150000);
                found = true;
            }
        }
        QVERIFY(found);
        // Même un flush réentrant avant scheduleSave ne doit pas perdre l'édition.
        bool reentered = false;
        connect(&store, &QAbstractItemModel::dataChanged, &store, [&] {
            if (!reentered) {
                reentered = true;
                store.requestFlush();
            }
        });
        QVERIFY(store.updateCurrent({{"name", "Dernière version"}}));
        QVERIFY(reentered);
        QTRY_VERIFY_WITH_TIMEOUT(!store.savePending(), 15000);
        QVERIFY(!store.saveDirty());
        // Aucune boucle d'événements avant destruction : le filet de sécurité persiste le dernier état.
        QVERIFY(store.updateCurrent({{"name", "Fermeture immédiate"}}));
    }
    QFile result(path);
    QVERIFY(result.open(QIODevice::ReadOnly));
    const QJsonArray data = QJsonDocument::fromJson(result.readAll()).array();
    bool found = false;
    for (const auto& value : data) {
        if (value.toObject().value("id").toString() == id) {
            QCOMPARE(value.toObject().value("name").toString(), QString("Fermeture immédiate"));
            found = true;
        }
    }
    QVERIFY(found);
}

void TstResponsiveness::projectSaveFailuresAndCorruption()
{
    QTemporaryDir tmp;
    QVERIFY(tmp.isValid());
    const QString blocker = tmp.filePath("blocker");
    {
        QFile f(blocker);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write("original"), qint64(8));
    }
    {
        ose::ProjectStore store(nullptr, blocker + "/projects.json");
        QSignalSpy settled(&store, &ose::ProjectStore::saveSettled);
        store.createProject("Erreur", "grid");
        QTRY_VERIFY_WITH_TIMEOUT(!settled.isEmpty(), 10000);
        QCOMPARE(settled.last().at(0).toBool(), false);
        QVERIFY(store.saveDirty());
        QVERIFY(!store.saveError().isEmpty());
        QFile original(blocker);
        QVERIFY(original.open(QIODevice::ReadOnly));
        QCOMPARE(original.readAll(), QByteArray("original"));
        original.close();
        QVERIFY(QFile::remove(blocker));
        QVERIFY(!store.requestFlush());
        QTRY_VERIFY_WITH_TIMEOUT(!store.savePending(), 10000);
        QVERIFY(!store.saveDirty());
        QVERIFY(store.saveError().isEmpty());
    }
    const QString corruptPath = tmp.filePath("corrupt.json");
    const QByteArray corrupt("{invalid json");
    {
        QFile f(corruptPath);
        QVERIFY(f.open(QIODevice::WriteOnly));
        QCOMPARE(f.write(corrupt), qint64(corrupt.size()));
    }
    {
        ose::ProjectStore store(nullptr, corruptPath);
        QVERIFY(!store.load());
        QVERIFY(!store.saveError().isEmpty());
        QVERIFY(store.createProject("Ne pas écraser", "grid").isEmpty());
        QVERIFY(!store.saveDirty());
        QVERIFY(!store.saveAll());
        QFile preserved(corruptPath);
        QVERIFY(preserved.open(QIODevice::ReadOnly));
        QCOMPARE(preserved.readAll(), corrupt);
        preserved.close();
        QFile repaired(corruptPath);
        QVERIFY(repaired.open(QIODevice::WriteOnly | QIODevice::Truncate));
        const QByteArray valid("[{\"id\":\"restored\",\"name\":\"Restaure\"}]");
        QCOMPARE(repaired.write(valid), qint64(valid.size()));
        repaired.close();
        QVERIFY(store.load());
        QVERIFY(!store.saveBlocked());
        QVERIFY(store.openProject("restored"));
        QCOMPARE(store.currentProject().value("name").toString(), QString("Restaure"));
    }
}

static QVariantMap waitForRefresh(app::AppController& controller)
{
    QSignalSpy finished(&controller, &app::AppController::refreshResultsFinished);
    if (!controller.refreshStaleResults())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("Recalcul refusé")}};
    if (finished.isEmpty() && !finished.wait(60000))
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("Délai de recalcul dépassé")}};
    return {{QStringLiteral("ok"), finished.last().at(0)}, {QStringLiteral("error"), finished.last().at(1)}};
}

void TstResponsiveness::refreshUsesProjectEnergyModel()
{
    app::AppController controller;
    auto* store = controller.projects();
    QVERIFY(!store->createProject("Recalcul", "grid").isEmpty());
    QVariantList weather;
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{"GHI", 100.0}, {"DHI", 40.0}, {"T_avg", 15.0}});
    QVariantList ghi, dhi, temp, monthly;
    for (int h = 0; h < 8760; ++h) {
        const bool daylight = h % 24 >= 8 && h % 24 < 17;
        ghi.append(daylight ? 650.0 : 0.0);
        dhi.append(daylight ? 120.0 : 0.0);
        temp.append(20.0);
    }
    for (int i = 0; i < 12; ++i) monthly.append(375.0);
    const QVariantMap hourly{{"year", 2021}, {"ghi", ghi}, {"dhi", dhi}, {"temp", temp}};
    const QVariantMap form{{"energyMode", "study"}, {"tilt", 30.0}, {"azimuth", 0.0},
                           {"losses", 14.0}, {"limitMode", "panels"}, {"panelCount", 8},
                           {"panelWp", 400.0}, {"systemCost", 5000.0}, {"annualKwh", 4500.0}};
    QVERIFY(store->updateCurrent({{"weatherData", weather}, {"hourlyWeatherData", hourly},
                                  {"location", QVariantMap{{"lat", 43.6}, {"lon", 0.0}}},
                                  {"monthlyKwh", monthly}, {"formState", form},
                                  {"pvsystBalances", QVariantMap{{"ok", true}, {"obsolete", true}}}}));
    const QVariantMap result = waitForRefresh(controller);
    QVERIFY2(result.value("ok").toBool(), qPrintable(result.value("error").toString()));
    const QVariantMap project = store->currentProject();
    const QVariantMap best = project.value("sizingResult").toMap().value("best").toMap();
    QCOMPARE(best.value("Ppeak").toDouble(), 3.2);
    QCOMPARE(best.value("systemCost").toDouble(), 5000.0);
    const double sizingEnergy = best.value("E_annual").toDouble();
    const double gridEnergy = project.value("gridResult").toMap().value("E_annual").toDouble();
    QVERIFY(sizingEnergy > 0);
    QVERIFY(qAbs(sizingEnergy - gridEnergy) < 1.0);
    const QVariantMap balances = project.value("pvsystBalances").toMap();
    QVERIFY(balances.value("ok").toBool());
    QVERIFY(balances.value("studyBalances").toBool());
    QVERIFY(!balances.contains("obsolete"));
    QCOMPARE(balances.value("kpi").toMap().value("Ppeak").toDouble(), 3.2);
    QVERIFY(qAbs(balances.value("kpi").toMap().value("E_Grid_y").toDouble() - gridEnergy) < 1.0);

    // Une perte globale élevée sans arbre explicite doit rester identique dans les moteurs.
    QVariantMap highLossForm = project.value("formState").toMap();
    highLossForm.insert("losses", 80.0);
    highLossForm.remove("lossTree");
    QVERIFY(store->updateCurrent({{"formState", highLossForm}}));
    const QVariantMap highLossRefresh = waitForRefresh(controller);
    QVERIFY2(highLossRefresh.value("ok").toBool(), qPrintable(highLossRefresh.value("error").toString()));
    const QVariantMap highLossProject = store->currentProject();
    const double highGrid = highLossProject.value("gridResult").toMap().value("E_annual").toDouble();
    const double highSizing = highLossProject.value("sizingResult").toMap().value("best").toMap().value("E_annual").toDouble();
    const double highBalance = highLossProject.value("pvsystBalances").toMap().value("kpi").toMap().value("E_Grid_y").toDouble();
    QVERIFY(highGrid > 0);
    QVERIFY(qAbs(highGrid - highSizing) < 1.0);
    QVERIFY(qAbs(highGrid - highBalance) < 1.0);

    // L'onduleur sous-dimensionné doit écrêter les trois résultats de la même façon.
    QVariantMap inverterForm = highLossProject.value("formState").toMap();
    inverterForm.insert("losses", 14.0);
    inverterForm.insert("useInverterModel", true);
    inverterForm.insert("pacNom", 0.5);
    inverterForm.insert("etaEuro", 0.95);
    QVERIFY(store->updateCurrent({{"formState", inverterForm}, {"weatherData", QVariantList{}}}));
    const QVariantMap inverterRefresh = waitForRefresh(controller);
    QVERIFY2(inverterRefresh.value("ok").toBool(), qPrintable(inverterRefresh.value("error").toString()));
    const QVariantMap inverterProject = store->currentProject();
    const double invGrid = inverterProject.value("gridResult").toMap().value("E_annual").toDouble();
    const double invSizing = inverterProject.value("sizingResult").toMap().value("best").toMap().value("E_annual").toDouble();
    const double invBalance = inverterProject.value("pvsystBalances").toMap().value("kpi").toMap().value("E_Grid_y").toDouble();
    QVERIFY(invGrid > 0 && invGrid < gridEnergy);
    QVERIFY(qAbs(invGrid - invSizing) < 1.0);
    QVERIFY(qAbs(invGrid - invBalance) < 1.0);
    const QVariant clippedPr = inverterProject.value("gridResult").toMap().value("PR");
    QCOMPARE(inverterProject.value("sizingResult").toMap().value("best").toMap().value("PR"), clippedPr);
    QCOMPARE(inverterProject.value("pvsystBalances").toMap().value("kpi").toMap().value("PR"), clippedPr);

    // Une météo horaire incomplète doit échouer sans remplacer les anciens résultats.
    QVariantMap invalidHourly = hourly;
    ghi.removeLast();
    invalidHourly.insert("ghi", ghi);
    QVERIFY(store->updateCurrent({{"hourlyWeatherData", invalidHourly}}));
    const QVariantMap before = store->currentProject();
    const QVariantMap failed = waitForRefresh(controller);
    QVERIFY(!failed.value("ok").toBool());
    QVERIFY(!failed.value("error").toString().isEmpty());
    QCOMPARE(store->currentProject().value("sizingResult"), before.value("sizingResult"));
    QCOMPARE(store->currentProject().value("gridResult"), before.value("gridResult"));
    QCOMPARE(store->currentProject().value("pvsystBalances"), before.value("pvsystBalances"));

    // Les mois absents restent à zéro, pas remplacés par l'annuel sauvegardé.
    QVERIFY(store->updateCurrent({{"hourlyWeatherData", hourly}, {"monthlyKwh", QVariantList{310.0}}}));
    const QVariantMap partialRefresh = waitForRefresh(controller);
    QVERIFY2(partialRefresh.value("ok").toBool(), qPrintable(partialRefresh.value("error").toString()));
    QCOMPARE(store->currentProject().value("sizingResult").toMap().value("annualLoad").toDouble(), 310.0);
    QVERIFY(store->updateCurrent({{"monthlyKwh", QVariantList{-1.0}}}));
    const QVariantMap beforeBadLoad = store->currentProject();
    const QVariantMap badLoadRefresh = waitForRefresh(controller);
    QVERIFY(!badLoadRefresh.value("ok").toBool());
    QCOMPARE(store->currentProject().value("sizingResult"), beforeBadLoad.value("sizingResult"));
}

void TstResponsiveness::refreshPreservesOffgridCriteria()
{
    app::AppController controller;
    auto* store = controller.projects();
    QVERIFY(!store->createProject("Autonomie", "offgrid").isEmpty());
    QVariantList weather;
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{"GHI", 100.0}, {"DHI", 40.0}, {"T_avg", 15.0}});
    QVariantMap form{{"energyMode", "fast"}, {"tilt", 30.0}, {"azimuth", 0.0},
                     {"loadDayKwh", 5.0}, {"loadNightKwh", 3.0}, {"dailyWh", 8000},
                     {"dod", 80.0}, {"losses", 14.0}, {"coverageTarget", 70.0},
                     {"offgridCoverageTarget", 98.0}, {"maxDeficitDaysPct", 0.0},
                     {"offgridMode", "economic"}, {"batteryId", "selected"}, {"battKwh", 8.0}};
    QVERIFY(store->updateCurrent({{"weatherData", weather}, {"location", QVariantMap{{"lat", 43.6}, {"lon", 0.0}}},
                                  {"formState", form}}));
    auto refresh = waitForRefresh(controller);
    QVERIFY2(refresh.value("ok").toBool(), qPrintable(refresh.value("error").toString()));
    QVariantMap project = store->currentProject();
    QVariantMap actual = project.value("offgridResult").toMap();
    QCOMPARE(actual.value("coverageTarget").toDouble(), 98.0);
    QCOMPARE(actual.value("maxDeficitDaysPct").toDouble(), 0.0);
    QCOMPARE(actual.value("mode").toString(), QStringLiteral("economic"));
    const QVariantMap direct{{"lat", 43.6}, {"weatherData", weather}, {"energyMode", "fast"},
                             {"dayKwhPerDay", 5.0}, {"nightKwhPerDay", 3.0},
                             {"dailyConsumptionWh", 8000}, {"dod", 80.0}, {"losses", 14.0},
                             {"tilt", 30.0}, {"azimuth", 0.0}, {"coverageTarget", 98.0},
                             {"maxDeficitDaysPct", 0.0}, {"mode", "economic"}, {"battKwhFixed", 8.0}};
    QCOMPARE(actual.value("best"), ose::OffgridSizing().run(direct).value("best"));
    QVERIFY(!ose::ProjectPipeline().isStale(project));

    // Les projets plus anciens n'avaient cette cible que dans le dernier résultat.
    form = project.value("formState").toMap();
    form.remove("offgridCoverageTarget");
    actual.insert("coverageTarget", 91.0);
    QVERIFY(store->updateCurrent({{"formState", form}, {"offgridResult", actual}}));
    refresh = waitForRefresh(controller);
    QVERIFY2(refresh.value("ok").toBool(), qPrintable(refresh.value("error").toString()));
    project = store->currentProject();
    QCOMPARE(project.value("formState").toMap().value("offgridCoverageTarget").toDouble(), 91.0);
    QCOMPARE(project.value("offgridResult").toMap().value("coverageTarget").toDouble(), 91.0);

    // Un profil annoncé mais incomplet ne doit jamais devenir une charge synthétique.
    const QVariantMap beforeOffgrid = project.value("offgridResult").toMap();
    const QVariantList invalidProfile{0.1, 0.2};
    for (const QVariantMap& en : {QVariantMap{{"halfHourly", true}},
                                  QVariantMap{{"halfHourly", true}, {"halfHourlyProfile", invalidProfile}}}) {
        QVERIFY(store->updateCurrent({{"enedisImport", en}}));
        refresh = waitForRefresh(controller);
        QVERIFY(!refresh.value("ok").toBool());
        QVERIFY(refresh.value("error").toString().contains(QStringLiteral("48")));
        QCOMPARE(store->currentProject().value("offgridResult").toMap(), beforeOffgrid);
        QSignalSpy finished(&controller, &app::AppController::offgridCalculationReady);
        const int request = controller.calculateOffgridAsync({{"day", 5.0}, {"night", 3.0},
            {"dod", 80.0}, {"coverage", 95.0}, {"deficit", 10.0}, {"mode", "autonomy"}});
        QVERIFY(request > 0);
        QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 15000);
        QCOMPARE(finished.at(0).at(0).toInt(), request);
        QVERIFY(!finished.at(0).at(1).toBool());
        QVERIFY(finished.at(0).at(2).toString().contains(QStringLiteral("48")));
        QCOMPARE(store->currentProject().value("offgridResult").toMap(), beforeOffgrid);
    }
    QVariantList validProfile;
    for (int i = 0; i < 48; ++i) validProfile.append(0.125);
    QVERIFY(store->updateCurrent({{"enedisImport", QVariantMap{{"halfHourly", true}, {"halfHourlyProfile", validProfile}}}}));
    refresh = waitForRefresh(controller);
    QVERIFY2(refresh.value("ok").toBool(), qPrintable(refresh.value("error").toString()));
    QCOMPARE(store->currentProject().value("offgridResult").toMap().value("loadSource").toString(),
             QStringLiteral("enedis_halfhourly"));
}

void TstResponsiveness::diagnosisIsAsyncAndTracksCurrentProject()
{
    app::AppController controller;
    auto* store = controller.projects();
    const QString first = store->createProject(QStringLiteral("Premier"), QStringLiteral("grid"));
    QVERIFY(!first.isEmpty());
    QVariantList samples;
    for (int i = 0; i < 25000; ++i)
        samples.append(QVariantMap{{QStringLiteral("value"), i}});
    QVERIFY(store->updateCurrent({{"hourlyWeatherData", QVariantMap{{"samples", samples}}},
                                  {"gridResult", QVariantMap{{"production", 1}}}}));
    QVERIFY(!controller.resultsDiagnosis().value(QStringLiteral("ready")).toBool());
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    QTRY_VERIFY_WITH_TIMEOUT(controller.resultsDiagnosis().value(QStringLiteral("ready")).toBool(), 30000);
    QVERIFY(ticked);
    ose::ProjectPipeline pipeline;
    QVariantMap expected = pipeline.staleDiagnosis(store->currentProject());
    expected.insert(QStringLiteral("ready"), true);
    QCOMPARE(controller.resultsDiagnosis(), expected);
    QVERIFY(expected.value(QStringLiteral("stale")).toBool());

    QVERIFY(store->setCurrentField(QStringLiteral("formState"), QVariantMap{{"tilt", 18}}));
    QVERIFY(!controller.resultsDiagnosis().value(QStringLiteral("ready")).toBool());
    // Lancer le premier travail puis changer plusieurs fois de projet et de données.
    QCoreApplication::processEvents();
    const QString second = store->createProject(QStringLiteral("Second"), QStringLiteral("offgrid"));
    QVERIFY(!second.isEmpty());
    QVERIFY(store->setCurrentField(QStringLiteral("offgridResult"), QVariantMap{{"ok", true}}));
    QVERIFY(store->openProject(first));
    QVERIFY(store->setCurrentField(QStringLiteral("formState"), QVariantMap{{"tilt", 52}}));
    QTRY_VERIFY_WITH_TIMEOUT(controller.resultsDiagnosis().value(QStringLiteral("ready")).toBool(), 30000);
    expected = pipeline.staleDiagnosis(store->currentProject());
    expected.insert(QStringLiteral("ready"), true);
    QCOMPARE(controller.resultsDiagnosis(), expected);
    QVERIFY(store->openProject(second));
    QVERIFY(!controller.resultsDiagnosis().value(QStringLiteral("ready")).toBool());
    QTRY_VERIFY_WITH_TIMEOUT(controller.resultsDiagnosis().value(QStringLiteral("ready")).toBool(), 30000);
    expected = pipeline.staleDiagnosis(store->currentProject());
    expected.insert(QStringLiteral("ready"), true);
    QCOMPARE(controller.resultsDiagnosis(), expected);
    QVERIFY(store->closeCurrent());
    QTRY_VERIFY_WITH_TIMEOUT(controller.resultsDiagnosis().value(QStringLiteral("ready")).toBool(), 30000);
    QVERIFY(!controller.resultsDiagnosis().value(QStringLiteral("stale")).toBool());
}

void TstResponsiveness::refreshIsAsyncAndRejectsStaleProject()
{
    app::AppController controller;
    auto* store = controller.projects();
    QVERIFY(!store->createProject(QStringLiteral("Réactivité"), QStringLiteral("grid")).isEmpty());
    QVariantList weather;
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{"GHI", 100.0}, {"DHI", 40.0}, {"T_avg", 15.0}});
    QVERIFY(store->updateCurrent({{"weatherData", weather},
                                  {"formState", QVariantMap{{"energyMode", "fast"}}}}));
    QSignalSpy finished(&controller, &app::AppController::refreshResultsFinished);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    bool busyAtFinish = false;
    connect(&controller, &app::AppController::refreshResultsFinished, this,
            [&](bool, const QString&) { busyAtFinish = controller.refreshResultsBusy(); });
    QVERIFY(controller.refreshStaleResults());
    QVERIFY(controller.refreshResultsBusy());
    QVERIFY(!controller.refreshStaleResults());
    QVERIFY(store->setCurrentField(QStringLiteral("name"), QStringLiteral("Modifié pendant le recalcul")));
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 1, 60000);
    QVERIFY(ticked);
    QVERIFY(busyAtFinish);
    QVERIFY(!controller.refreshResultsBusy());
    QVERIFY(!finished.last().at(0).toBool());
    QVERIFY(!finished.last().at(1).toString().isEmpty());
    QCOMPARE(store->currentProject().value(QStringLiteral("name")).toString(), QStringLiteral("Modifié pendant le recalcul"));
    QVERIFY(!store->currentProject().contains(QStringLiteral("gridResult")));

    QVERIFY(store->setCurrentField(QStringLiteral("weatherData"), QVariantList{}));
    QVERIFY(controller.refreshStaleResults());
    QTRY_COMPARE_WITH_TIMEOUT(finished.size(), 2, 60000);
    QVERIFY(!finished.last().at(0).toBool());
    QVERIFY(!finished.last().at(1).toString().isEmpty());
    QCOMPARE(controller.currentTab(), QStringLiteral("location"));
}

void TstResponsiveness::sizingBasisUsesConfirmedInputsAndRejectsStaleProject()
{
    app::AppController controller;
    auto* store = controller.projects();
    QVERIFY(!store->createProject("Dimensionnement", "grid").isEmpty());
    QVariantList hourly;
    hourly.reserve(8760);
    for (int i = 0; i < 8760; ++i)
        hourly.append(i);
    QVERIFY(store->updateCurrent({{"hourlyWeatherData", QVariantMap{{"ghi", hourly}}}}));
    const QVariantMap form{{"Ppeak", 4.8}, {"panelCount", 12}, {"tilt", 35}};
    const QVariantList monthly{10, 20, 30, 40, 50, 60, 70, 80, 90, 100, 110, 120};
    QSignalSpy spy(&controller, &app::AppController::sizingBasisReady);
    const int stale = controller.prepareSizingBasis(form, monthly);
    QVERIFY(stale > 0);
    QVERIFY(store->setCurrentField("name", "Modifié"));
    QTRY_COMPARE(spy.size(), 1);
    QCOMPARE(spy.first().at(0).toInt(), stale);
    QVERIFY(spy.first().at(1).toString().isEmpty());
    QVERIFY(!spy.first().at(3).toString().isEmpty());

    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    const int valid = controller.prepareSizingBasis(form, monthly);
    QVERIFY(valid > stale);
    QCOMPARE(spy.size(), 1);
    QTRY_COMPARE(spy.size(), 2);
    QVERIFY(ticked);
    QCOMPARE(spy.last().at(0).toInt(), valid);
    QVERIFY(spy.last().at(3).toString().isEmpty());
    auto expected = store->currentProject();
    QVERIFY(!expected.contains("resultsFingerprint"));
    expected.insert("formState", form);
    expected.insert("monthlyKwh", monthly);
    const ose::ProjectPipeline pipeline;
    QCOMPARE(spy.last().at(1).toString(), pipeline.fingerprint(expected));
    QCOMPARE(spy.last().at(2).toMap(), pipeline.fingerprintParts(expected));
}

void TstResponsiveness::offgridCalculationIsAsyncAndGuardsStaleProjects()
{
    app::AppController controller;
    auto* store = controller.projects();
    const QString id = store->createProject("Autonomie", "offgrid");
    QVariantList weather;
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{"GHI", 100.0}, {"DHI", 40.0}, {"T_avg", 15.0}});
    QVERIFY(store->updateCurrent({{"weatherData", weather}, {"location", QVariantMap{{"lat", 43.6}, {"lon", 0.0}}},
                                  {"formState", QVariantMap{{"energyMode", "fast"}}}}));
    const QVariantMap inputs{{"day", 5.0}, {"night", 3.0}, {"dod", 80.0}, {"coverage", 95.0},
                             {"deficit", 10.0}, {"mode", "autonomy"}, {"technology", "NMC"}};
    QSignalSpy spy(&controller, &app::AppController::offgridCalculationReady);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    const int first = controller.calculateOffgridAsync(inputs);
    QVERIFY(first > 0);
    QVERIFY(store->closeCurrent());
    QVERIFY(store->openProject(id));
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 1, 20000);
    QVERIFY(ticked);
    QVERIFY(!spy.at(0).at(1).toBool());
    QVERIFY(!store->currentProject().contains("offgridResult"));
    bool committed = false;
    const auto connection = connect(&controller, &app::AppController::offgridCalculationReady, &controller,
        [&](int request, bool ok, const QString&, const QVariantMap&) {
            if (ok) committed = controller.commitOffgridCalculation(request);
        });
    const int second = controller.calculateOffgridAsync(inputs);
    QVERIFY(second > first);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 2, 20000);
    disconnect(connection);
    QVERIFY2(spy.at(1).at(1).toBool(), qPrintable(spy.at(1).at(2).toString()));
    QVERIFY(committed);
    const QVariantMap result = spy.at(1).at(3).toMap();
    const QVariantMap direct{{"weatherData", weather}, {"lat", 43.6}, {"dayKwhPerDay", 5.0},
        {"nightKwhPerDay", 3.0}, {"dailyConsumptionWh", 8000.0}, {"dod", 80.0},
        {"coverageTarget", 95.0}, {"maxDeficitDaysPct", 10.0}, {"mode", "autonomy"},
        {"energyMode", "fast"}};
    QCOMPARE(result.value("best"), ose::OffgridSizing().run(direct).value("best"));
    const QVariantMap project = store->currentProject();
    QCOMPARE(project.value("offgridResult").toMap().value("best"), result.value("best"));
    QCOMPARE(project.value("resultsFingerprint").toString(), ose::ProjectPipeline().fingerprint(project));
    QCOMPARE(project.value("resultsBasis").toMap(), ose::ProjectPipeline().fingerprintParts(project));
    QVERIFY(!controller.commitOffgridCalculation(second));
    QVERIFY(store->updateCurrent({{"weatherData", QVariantList{}}}));
    const int missing = controller.calculateOffgridAsync(inputs);
    QVERIFY(missing > second);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 3, 20000);
    QVERIFY(!spy.at(2).at(1).toBool());
    QVERIFY(spy.at(2).at(2).toString().contains("météo"));
}

void TstResponsiveness::gridCalculationIsAsyncAndGuardsStaleProjects()
{
    app::AppController controller;
    auto* store = controller.projects();
    const QString id = store->createProject("Réseau", "grid");
    QVariantList weather;
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{"GHI", 100.0}, {"DHI", 40.0}, {"T_avg", 15.0}});
    QVERIFY(store->updateCurrent({{"weatherData", weather}, {"location", QVariantMap{{"lat", 43.6}, {"lon", 0.0}}},
                                  {"formState", QVariantMap{{"energyMode", "fast"}}}}));
    const QVariantMap inputs{{"Ppeak", 3.0}, {"losses", 14.0}, {"tilt", 30.0}, {"azimuth", 0.0},
                             {"systemCost", 3600.0}, {"kwhPrice", 0.25}};
    QSignalSpy spy(&controller, &app::AppController::gridCalculationFinished);
    bool ticked = false;
    QTimer::singleShot(0, this, [&] { ticked = true; });
    const int first = controller.calculateGridAsync(inputs);
    QVERIFY(first > 0);
    // Même un aller-retour vers le même projet invalide le résultat capturé.
    QVERIFY(store->closeCurrent());
    QVERIFY(store->openProject(id));
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 1, 15000);
    QCOMPARE(spy.at(0).at(0).toInt(), first);
    QVERIFY(!spy.at(0).at(1).toBool());
    QVERIFY(!store->currentProject().contains("gridResult"));
    QVERIFY(ticked);
    const int second = controller.calculateGridAsync(inputs);
    QVERIFY(second > first);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 2, 15000);
    QCOMPARE(spy.at(1).at(0).toInt(), second);
    QVERIFY2(spy.at(1).at(1).toBool(), qPrintable(spy.at(1).at(2).toString()));
    const QVariantMap result = spy.at(1).at(3).toMap();
    QVariantMap direct = inputs;
    direct.insert("lat", 43.6);
    direct.insert("weatherData", weather);
    direct.insert("energyMode", "fast");
    direct.insert("lossTree", ose::YearPv::defaultLossTree(14));
    const QVariantMap expected = ose::SolarMath().gridSystemAnnual(direct);
    QCOMPARE(result.value("E_annual"), expected.value("E_annual"));
    QCOMPARE(result.value("monthly"), expected.value("monthly"));
    const QVariantMap project = store->currentProject();
    QCOMPARE(project.value("gridResult").toMap().value("E_annual"), result.value("E_annual"));
    QCOMPARE(project.value("resultsFingerprint").toString(), ose::ProjectPipeline().fingerprint(project));

    // Le champ réseau doit remplacer un arbre précédent si son pourcentage change,
    // y compris à zéro, et sauvegarder le modèle réellement utilisé.
    QVariantMap changed = inputs;
    changed.insert("losses", 0.0);
    const int zeroRequest = controller.calculateGridAsync(changed);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 3, 15000);
    QCOMPARE(spy.at(2).at(0).toInt(), zeroRequest);
    QVERIFY2(spy.at(2).at(1).toBool(), qPrintable(spy.at(2).at(2).toString()));
    const QVariantMap zeroForm = store->currentProject().value("formState").toMap();
    QCOMPARE(zeroForm.value("losses").toDouble(), 0.0);
    direct.insert("losses", 0.0);
    direct.insert("lossTree", zeroForm.value("lossTree"));
    QCOMPARE(spy.at(2).at(3).toMap().value("E_annual"),
             ose::SolarMath().gridSystemAnnual(direct).value("E_annual"));
    QVERIFY(spy.at(2).at(3).toMap().value("E_annual").toDouble()
            > result.value("E_annual").toDouble());

    // Une nouvelle demande émise par un signal du modèle ne doit pas laisser
    // l'ancienne publier un succès après sa supersession.
    int nested = -1;
    bool started = false;
    const auto connection = connect(store, &QAbstractItemModel::dataChanged, store, [&] {
        if (!started) {
            started = true;
            nested = controller.calculateGridAsync(inputs);
        }
    });
    const int third = controller.calculateGridAsync(inputs);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 5, 15000);
    disconnect(connection);
    QVERIFY(started);
    QVERIFY(nested > third);
    QCOMPARE(spy.at(3).at(0).toInt(), third);
    QVERIFY(!spy.at(3).at(1).toBool());
    QCOMPARE(spy.at(4).at(0).toInt(), nested);
    QVERIFY(!spy.at(4).at(1).toBool());

    const auto oldBasis = store->currentProject().value("resultsFingerprint");
    QVERIFY(store->updateCurrent({{"location", QVariantMap{{"lat", 0.0}, {"lon", 0.0}}},
                                  {"sizingResult", QVariantMap{{"best", QVariantMap{{"Ppeak", 3.0}, {"savings", 99999}}}}}}));
    auto newInputs = inputs;
    newInputs.insert("kwhPrice", 0.40);
    controller.calculateGridAsync(newInputs);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 6, 15000);
    QVERIFY2(spy.at(5).at(1).toBool(), qPrintable(spy.at(5).at(2).toString()));
    const auto grid = spy.at(5).at(3).toMap();
    QCOMPARE(grid.value("financeBasis").toString(), QStringLiteral("assumed_self_use"));
    const double energy = grid.value("prBasis").toMap().value("energy").toDouble();
    QCOMPARE(grid.value("savings").toDouble(), qRound(energy * (0.55 * 0.40 + 0.45 * 0.04)));
    QCOMPARE(store->currentProject().value("formState").toMap().value("gridKwhPrice").toDouble(), 0.40);
    QCOMPARE(store->currentProject().value("resultsFingerprint"), oldBasis);
    QVERIFY(ose::ProjectPipeline().isStale(store->currentProject()));

    QVERIFY(store->updateCurrent({{"location", QVariantMap{}}}));
    controller.calculateGridAsync(newInputs);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 7, 15000);
    QVERIFY(!spy.at(6).at(1).toBool());
    QCOMPARE(store->currentProject().value("gridResult").toMap().value("prBasis"), grid.value("prBasis"));
}

void TstResponsiveness::backgroundCalculationsReturnResults()
{
    ose::HourlyAnalysis hourly;
    ose::HorizonEngine horizon;
    QSignalSpy yearSpy(&hourly, &ose::HourlyAnalysis::yearReady);
    QSignalSpy horizonSpy(&horizon, &ose::HorizonEngine::simulationReady);
    QVariantList weather;
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{"GHI", 100.0}, {"DHI", 40.0}, {"T_avg", 15.0}});
    const QVariantMap params{{"weatherData", weather}, {"lat", 43.6}, {"Ppeak", 3.0},
                             {"dailyKwh", 10.0}, {"years", 1}, {"stepMin", 30}};
    const int yearId = hourly.analyzeYearAsync(params);
    const int horizonId = horizon.simulateAsync(params);
    QTRY_COMPARE_WITH_TIMEOUT(yearSpy.size(), 1, 10000);
    QTRY_COMPARE_WITH_TIMEOUT(horizonSpy.size(), 1, 10000);
    QCOMPARE(yearSpy.at(0).at(0).toInt(), yearId);
    QCOMPARE(horizonSpy.at(0).at(0).toInt(), horizonId);
    const QVariantMap year = yearSpy.at(0).at(1).toMap();
    const QVariantMap longTerm = horizonSpy.at(0).at(1).toMap();
    QCOMPARE(year.value("pvYear"), hourly.analyzeYear(params).value("pvYear"));
    QCOMPARE(longTerm.value("steps"), horizon.simulate(params).value("steps"));
}

void TstResponsiveness::sizingRunsInBackground()
{
    ose::SizingEngine sizing;
    QSignalSpy spy(&sizing, &ose::SizingEngine::sizingReady);
    QVariantList weather;
    for (int i = 0; i < 12; ++i)
        weather.append(QVariantMap{{"GHI", 100.0}, {"DHI", 40.0}, {"T_avg", 15.0}});
    const QVariantMap input{{"weatherData", weather}, {"lat", 43.6}, {"annualKwh", 4500},
                            {"limitMode", "panels"}, {"fixedPpeak", 3.0}, {"panelCount", 8}};
    const QVariantMap balance{{"weatherData", weather}, {"lat", 43.6}, {"Ppeak", 3.2},
                              {"pacNom", 0.0}};
    ose::LayoutRoofs roofs;
    const QVariantMap roof = roofs.defaultRoof({{"id", "test-roof"}});
    const QVariantMap layout{{"activeId", "test-roof"}, {"roofs", QVariantList{roof}}};
    const QVariantMap dims{{"tilt", 30.0}, {"azimuth", 0.0}, {"panelWp", 400.0}};
    const QVariantMap layoutRequest{{"panelCount", 8}, {"layout", layout}, {"dims", dims}};
    bool ticked = false;
    QTimer::singleShot(0, this, [&ticked] { ticked = true; });
    const int estimate = sizing.runAsync(input);
    const int confirm = sizing.runAsync(input, balance, layoutRequest);
    const int invalid = sizing.runAsync(input, balance, {{"panelCount", 2001}, {"layout", layout}});
    QVariantMap partialInput = input;
    partialInput.insert("energyMode", "study");
    partialInput.insert("hourlyWeatherData", QVariantMap{{"year", 2021}, {"ghi", QVariantList{100.0}}});
    const int invalidWeather = sizing.runAsync(partialInput, balance, layoutRequest);
    QVariantMap partialBalance = balance;
    partialBalance.insert("energyMode", "study");
    partialBalance.insert("hourlyWeatherData", partialInput.value("hourlyWeatherData"));
    const int competingBalance = sizing.runAsync(input, partialBalance, layoutRequest);
    QVariantMap incompleteMonthly = input;
    QVariantList elevenMonths = weather;
    elevenMonths.removeLast();
    incompleteMonthly.insert("weatherData", elevenMonths);
    const int invalidMonthly = sizing.runAsync(incompleteMonthly, balance, layoutRequest);
    QJSEngine engine;
    QJSEngine::setObjectOwnership(&sizing, QJSEngine::CppOwnership);
    engine.globalObject().setProperty("sizing", engine.newQObject(&sizing));
    const QJSValue jsId = engine.evaluate(QStringLiteral(
        "sizing.runAsync({lat: 43.6, annualKwh: 4500, limitMode: 'panels', "
        "fixedPpeak: 3.0, panelCount: 8, weatherData: Array.from({length: 12}, "
        "() => ({GHI: 100, DHI: 40, T_avg: 15}))}, {}, "
        "{panelCount: 8, layout: {activeId: 'js-roof', roofs: [{id: 'js-roof'}]}, "
        "dims: {tilt: 30, azimuth: 0, panelWp: 400}})"));
    QVERIFY2(!jsId.isError(), qPrintable(jsId.toString()));
    const int fromJs = jsId.toInt();
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 7, 20000);
    QVERIFY(ticked);
    const QVariantMap expected = sizing.run(input);
    for (const auto& args : spy) {
        const int id = args.at(0).toInt();
        const QVariantMap result = args.at(1).toMap();
        if (id == invalidWeather || id == invalidMonthly) {
            QVERIFY(!result.value("ok").toBool());
            QVERIFY(result.value("error").toString().contains(QStringLiteral("Météo")));
            QVERIFY(!result.contains("sizing"));
            QVERIFY(!result.contains("layout"));
            continue;
        }
        if (id == invalid) {
            QVERIFY(!result.value("ok").toBool());
            QVERIFY(result.value("error").toString().contains("2000"));
            QVERIFY(!result.contains("layout"));
            continue;
        }
        QVERIFY(result.value("ok").toBool());
        QCOMPARE(result.value("sizing").toMap(), expected);
        if (id == confirm || id == competingBalance) {
            QCOMPARE(result.value("layout").toMap(),
                     roofs.generateGrid(roofs.migrate(layout), 1, 8, dims));
            QVariantMap expectedBalance = input;
            expectedBalance.insert("Ppeak", expected.value("best").toMap().value("Ppeak"));
            QCOMPARE(result.value("balances").toMap(), ose::YearPv::buildBalancesReport(expectedBalance));
        } else {
            QVERIFY(id == estimate || id == fromJs);
            QVERIFY(!result.contains("balances"));
            if (id == fromJs) {
                const QVariantMap jsLayout = result.value("layout").toMap();
                QCOMPARE(roofs.totalPanels(jsLayout), 8);
                QCOMPARE(jsLayout.value("activeId").toString(), QStringLiteral("js-roof"));
            } else {
                QVERIFY(!result.contains("layout"));
            }
        }
    }
}

void TstResponsiveness::heatmapRunsInBackground()
{
    ose::SolarMath solar;
    QSignalSpy spy(&solar, &ose::SolarMath::heatmapReady);
    QVariantList weather;
    QVariantList halfKeep;
    for (int i = 0; i < 12; ++i) {
        weather.append(QVariantMap{{"GHI", 100.0 + i}, {"DHI", 40.0}});
        QVariantList row;
        for (int j = 0; j < 48; ++j)
            row.append(0.7);
        halfKeep.append(QVariant(row));
    }
    const QVariantMap annual{{"annualLossPct", 15.0}};
    const QVariantMap monthly{{"monthlyLoss", QVariantList{0.1, 25.0, 0.3}}, {"annualLossPct", 12.0}};
    const QVariantMap hourly{{"halfHourlyKeep", halfKeep}, {"monthlyLoss", QVariantList{0.9}},
                             {"annualLossPct", 90.0}};
    QVariantList partialRows = halfKeep;
    partialRows[0] = QVariantList{0.2};
    const QVariantMap partialHourly{{"halfHourlyKeep", partialRows}};
    const QVariantList expectedPlain = solar.tiltAzimuthHeatmap(0.0, weather);
    const QVariantList expectedAnnual = solar.tiltAzimuthHeatmap(43.6, weather, annual);
    const QVariantList expectedMonthly = solar.tiltAzimuthHeatmap(43.6, weather, monthly);
    const QVariantList expectedHourly = solar.tiltAzimuthHeatmap(43.6, weather, hourly);
    const QVariantList expectedPartial = solar.tiltAzimuthHeatmap(43.6, weather, partialHourly);
    QCOMPARE(expectedPlain.size(), 130);
    QVERIFY(expectedPlain != solar.tiltAzimuthHeatmap(43.6, weather));

    QHash<int, QVariantList> expected;
    bool ticked = false;
    QTimer::singleShot(0, this, [&ticked] { ticked = true; });
    expected.insert(solar.heatmapAsync(0.0, weather), expectedPlain);
    expected.insert(solar.heatmapAsync(43.6, weather, annual), expectedAnnual);
    expected.insert(solar.heatmapAsync(43.6, weather, monthly), expectedMonthly);
    expected.insert(solar.heatmapAsync(43.6, weather, hourly), expectedHourly);
    expected.insert(solar.heatmapAsync(43.6, weather, partialHourly), expectedPartial);
    QVariantList shortWeather = weather;
    shortWeather.removeLast();
    QVariantList longWeather = weather;
    longWeather.append(weather.first());
    QVariantList badWeather = weather;
    badWeather[0] = QVariantMap{{"GHI", std::numeric_limits<double>::quiet_NaN()}, {"DHI", 40.0}};
    QVariantList hugeWeather = weather;
    hugeWeather[0] = QVariantMap{{"GHI", 1e100}, {"DHI", 40.0}};
    QSet<int> invalid{solar.heatmapAsync(43.6, shortWeather),
                      solar.heatmapAsync(43.6, longWeather, hourly),
                      solar.heatmapAsync(43.6, badWeather),
                      solar.heatmapAsync(43.6, hugeWeather),
                      solar.heatmapAsync(std::numeric_limits<double>::infinity(), weather)};
    QVERIFY(solar.tiltAzimuthHeatmap(43.6, longWeather, hourly).isEmpty());
    QVERIFY(solar.optimalTilt(43.6, longWeather, true, hourly).isEmpty());

    QJSEngine engine;
    QJSEngine::setObjectOwnership(&solar, QJSEngine::CppOwnership);
    engine.globalObject().setProperty("solar", engine.newQObject(&solar));
    const QJSValue jsId = engine.evaluate(QStringLiteral(
        "solar.heatmapAsync(43.6, Array.from({length: 12}, (_, i) => "
        "({GHI: 100 + i, DHI: 40})), {halfHourlyKeep: Array.from({length: 12}, "
        "() => Array(48).fill(0.7)), monthlyLoss: [0.9], annualLossPct: 90})"));
    QVERIFY2(!jsId.isError(), qPrintable(jsId.toString()));
    expected.insert(jsId.toInt(), expectedHourly);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), expected.size() + invalid.size(), 30000);
    QVERIFY(ticked);
    for (const auto& args : spy) {
        const int id = args.at(0).toInt();
        const QVariantMap result = args.at(1).toMap();
        if (invalid.contains(id)) {
            QVERIFY(!result.value("ok").toBool());
            QVERIFY(!result.value("error").toString().isEmpty());
            QVERIFY(!result.contains("heat"));
        } else {
            QVERIFY(expected.contains(id));
            QVERIFY(result.value("ok").toBool());
            QCOMPARE(result.value("heat").toList(), expected.value(id));
        }
    }
}

void TstResponsiveness::optimalTiltRunsInBackground()
{
    ose::SolarMath solar;
    QSignalSpy spy(&solar, &ose::SolarMath::optimalTiltReady);
    QVariantList weather;
    QVariantList halfKeep;
    for (int i = 0; i < 12; ++i) {
        weather.append(QVariantMap{{"GHI", 80.0 + i * 5}, {"DHI", 32.0}});
        QVariantList row;
        for (int j = 0; j < 48; ++j)
            row.append(j < 24 ? 0.6 : 0.9);
        halfKeep.append(QVariant(row));
    }
    const QVariantMap shade{{"halfHourlyKeep", halfKeep}, {"monthlyLoss", QVariantList{0.95}},
                            {"annualLossPct", 80.0}};
    const QVariantMap monthly{{"monthlyLoss", QVariantList{0.1, 25.0}}, {"annualLossPct", 12.0}};
    const QVariantMap expectedPlain = solar.optimalTilt(0.0, weather, false);
    const QVariantMap expectedShaded = solar.optimalTilt(43.6, weather, true, shade);
    const QVariantMap expectedMonthly = solar.optimalTilt(43.6, weather, true, monthly);
    QVERIFY(!expectedPlain.value("shadeApplied").toBool());
    QVERIFY(expectedShaded.value("shadeApplied").toBool());

    QHash<int, QVariantMap> expected;
    bool ticked = false;
    QTimer::singleShot(0, this, [&ticked] { ticked = true; });
    expected.insert(solar.optimalTiltAsync(0.0, weather, false), expectedPlain);
    expected.insert(solar.optimalTiltAsync(43.6, weather, true, shade), expectedShaded);
    expected.insert(solar.optimalTiltAsync(43.6, weather, true, monthly), expectedMonthly);
    QVariantList shortWeather = weather;
    shortWeather.removeLast();
    QVariantList longWeather = weather;
    longWeather.append(weather.first());
    QVariantList badWeather = weather;
    badWeather[0] = QVariantMap{{"GHI", std::numeric_limits<double>::quiet_NaN()}, {"DHI", 32.0}};
    QSet<int> invalid{solar.optimalTiltAsync(43.6, shortWeather, true),
                      solar.optimalTiltAsync(43.6, longWeather, true),
                      solar.optimalTiltAsync(43.6, badWeather, true),
                      solar.optimalTiltAsync(91.0, weather, true)};
    QJSEngine engine;
    QJSEngine::setObjectOwnership(&solar, QJSEngine::CppOwnership);
    engine.globalObject().setProperty("solar", engine.newQObject(&solar));
    const QJSValue jsId = engine.evaluate(QStringLiteral(
        "solar.optimalTiltAsync(43.6, Array.from({length: 12}, (_, i) => "
        "({GHI: 80 + i * 5, DHI: 32})), true, {halfHourlyKeep: Array.from({length: 12}, "
        "() => Array.from({length: 48}, (_, j) => j < 24 ? 0.6 : 0.9)), "
        "monthlyLoss: [0.95], annualLossPct: 80})"));
    QVERIFY2(!jsId.isError(), qPrintable(jsId.toString()));
    expected.insert(jsId.toInt(), expectedShaded);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), expected.size() + invalid.size(), 30000);
    QVERIFY(ticked);
    for (const auto& args : spy) {
        const int id = args.at(0).toInt();
        const QVariantMap result = args.at(1).toMap();
        if (invalid.contains(id)) {
            QVERIFY(!result.value("ok").toBool());
            QVERIFY(!result.value("error").toString().isEmpty());
            QVERIFY(!result.contains("optimum"));
        } else {
            QVERIFY(expected.contains(id));
            QVERIFY(result.value("ok").toBool());
            QCOMPARE(result.value("optimum").toMap(), expected.value(id));
        }
    }
}

void TstResponsiveness::enedisImportRunsInBackground()
{
    QTemporaryFile file;
    QVERIFY(file.open());
    file.write("Date;kWh\n2024-01-01;10\n2024-02-01;20\n");
    file.flush();
    ose::EnedisImport importer;
    QSignalSpy spy(&importer, &ose::EnedisImport::fileParsed);
    QTemporaryFile oversized;
    QVERIFY(oversized.open());
    QVERIFY(oversized.resize(64 * 1024 * 1024 + 1));
    const int first = importer.parseFileAsync(file.fileName());
    const int second = importer.parseFileAsync(file.fileName() + ".missing");
    const int third = importer.parseFileAsync(oversized.fileName());
    QVERIFY(first != second && second != third);
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 3, 10000);
    for (const auto& args : spy) {
        const int id = args.at(0).toInt();
        const QVariantMap result = args.at(1).toMap();
        if (id == first) {
            QVERIFY(result.value("ok").toBool());
            QCOMPARE(result.value("annualKwh").toInt(), 30);
        } else {
            QVERIFY(id == second || id == third);
            QVERIFY(!result.value("ok").toBool());
            if (id == third)
                QVERIFY(result.value("error").toString().contains("volumineux"));
        }
    }
}

void TstResponsiveness::historyOperationsAreOrdered()
{
    ose::SnapshotHistory history;
    if (!history.gitAvailable())
        QSKIP("Git non disponible");
    const QString projectId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString firstJson = QStringLiteral("{\"value\":1}");
    const QString secondJson = QStringLiteral("{\"value\":2}");
    QSignalSpy spy(&history, &ose::SnapshotHistory::operationFinished);
    QSignalSpy prepared(&history, &ose::SnapshotHistory::operationPrepared);
    bool uiTurn = false;
    QTimer::singleShot(0, [&uiTurn] { uiTurn = true; });
    const int first = history.enqueue("save", projectId, {{"json", firstJson}, {"message", "premier"}});
    const int create = history.enqueue("create", projectId, {{"json", firstJson}, {"name", "variante"}});
    const int save = history.enqueue("save", projectId, {{"json", secondJson}, {"message", "second"}});
    const int change = history.enqueue("switch", projectId, {{"json", secondJson}, {"name", "main"}});
    QVERIFY(history.busy());
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 4, 30000);
    QVERIFY(uiTurn);
    QVERIFY(!history.busy());
    QCOMPARE(spy.at(0).at(0).toInt(), first);
    QCOMPARE(spy.at(1).at(0).toInt(), create);
    QCOMPARE(spy.at(2).at(0).toInt(), save);
    QCOMPARE(spy.at(3).at(0).toInt(), change);
    for (const auto& event : spy)
        QVERIFY(event.at(3).toMap().value("ok").toBool());
    QCOMPARE(spy.at(3).at(3).toMap().value("json").toString(), firstJson);
    QVERIFY(!spy.at(3).at(3).toMap().contains("projectObject"));
    const QVariant object = prepared.at(3).at(3).toMap().value("projectObject");
    QCOMPARE(object.metaType(), QMetaType::fromType<QJsonObject>());
    QCOMPARE(object.toJsonObject().value("value").toInt(), 1);
    QCOMPARE(object.toJsonObject().value("id").toString(), projectId);
    const int restore = history.enqueue("restore", projectId, {{"name", "HEAD"}});
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 5, 30000);
    QCOMPARE(spy.last().at(0).toInt(), restore);
    QVERIFY(spy.last().at(3).toMap().value("ok").toBool());
    QCOMPARE(prepared.last().at(3).toMap().value("projectObject").toJsonObject(), object.toJsonObject());

    QTemporaryDir temporary;
    QVERIFY(temporary.isValid());
    const QString validBundle = temporary.filePath("valid.bundle");
    const QString invalidBundle = temporary.filePath("invalid.bundle");
    QVERIFY(history.exportGitBundle(projectId, validBundle));
    QFile invalid(invalidBundle);
    QVERIFY(invalid.open(QIODevice::WriteOnly));
    QCOMPARE(invalid.write("not a git bundle"), qint64(16));
    invalid.close();
    QVERIFY(!history.importGitBundle(projectId, invalidBundle));
    QCOMPARE(history.loadSnapshot(projectId, "HEAD"), firstJson);
    QVERIFY(history.importGitBundle(projectId, validBundle));
    QCOMPARE(history.loadSnapshot(projectId, "HEAD"), firstJson);
    history.enqueue("save", projectId, {{"json", "[1,2]"}, {"message", "invalide"}});
    history.enqueue("restore", projectId, {{"name", "HEAD"}});
    QTRY_COMPARE_WITH_TIMEOUT(spy.size(), 7, 30000);
    QVERIFY(spy.at(5).at(3).toMap().value("ok").toBool());
    QVERIFY(!spy.at(6).at(3).toMap().value("ok").toBool());
    QVERIFY(!prepared.at(6).at(3).toMap().contains("projectObject"));
}

void TstResponsiveness::historyCapturesProjectAndGuardsTransitions()
{
    app::AppController controller;
    auto* const history = controller.history();
    auto* const projects = controller.projects();
    if (!history->gitAvailable())
        QSKIP("Git non disponible");
    QCOMPARE(controller.refreshGitHistory(), -1);
    const QString projectId = projects->createProject("Historique initial", "grid");
    QVERIFY(!projectId.isEmpty());
    QJsonArray series;
    for (int i = 0; i < 25000; ++i)
        series.append(i * 0.25);
    QJsonObject largeProject = projects->projectObject(projectId);
    largeProject.insert("series", series);
    QVERIFY(projects->replaceProjectObject(largeProject));
    const QJsonObject expected = projects->projectObject(projectId);
    QSignalSpy operations(history, &ose::SnapshotHistory::operationFinished);
    bool uiTurn = false;
    QTimer::singleShot(0, [&uiTurn] { uiTurn = true; });
    QVERIFY(controller.autoSave("instantané initial"));
    QVERIFY(projects->setCurrentField("name", "Modifié après capture"));
    QTRY_VERIFY_WITH_TIMEOUT(!history->busy(), 30000);
    QVERIFY(uiTurn);
    QVERIFY(!operations.isEmpty());
    QVERIFY(operations.last().at(3).toMap().value("ok").toBool());
    QCOMPARE(QJsonDocument::fromJson(history->loadSnapshot(projectId, "HEAD").toUtf8()).object(), expected);

    const int refresh = controller.refreshGitHistory();
    QVERIFY(refresh > 0);
    QTRY_VERIFY_WITH_TIMEOUT(!history->busy(), 30000);
    QCOMPARE(operations.last().at(0).toInt(), refresh);
    QVERIFY(operations.last().at(3).toMap().value("ok").toBool());
    QSignalSpy transitions(&controller, &app::AppController::historyTransitionFinished);
    QVERIFY(controller.createGitBranch("essai"));
    QTRY_COMPARE_WITH_TIMEOUT(transitions.size(), 1, 30000);
    QVERIFY(transitions.last().at(0).toBool());
    QVERIFY(controller.switchGitBranch("main"));
    // Les modifications postérieures ne doivent jamais être écrasées par le résultat Git.
    QVERIFY(projects->setCurrentField("name", "Édition pendant changement"));
    QTRY_COMPARE_WITH_TIMEOUT(transitions.size(), 2, 30000);
    QVERIFY(!transitions.last().at(0).toBool());
    QTRY_VERIFY_WITH_TIMEOUT(!history->busy(), 30000);
    QCOMPARE(projects->currentProject().value("name").toString(), QString("Édition pendant changement"));
    QCOMPARE(QJsonDocument::fromJson(history->loadSnapshot(projectId, "HEAD").toUtf8())
                 .object().value("name").toString(), QString("Édition pendant changement"));
    QVERIFY(projects->setCurrentField("name", "Avant restauration"));
    bool restoreUiTurn = false;
    QTimer::singleShot(0, [&restoreUiTurn] { restoreUiTurn = true; });
    QVERIFY(controller.restoreGitCommit("HEAD"));
    QTRY_COMPARE_WITH_TIMEOUT(transitions.size(), 3, 30000);
    QVERIFY(restoreUiTurn);
    QVERIFY(transitions.last().at(0).toBool());
    QCOMPARE(projects->projectObject(projectId).value("name").toString(), QString("Édition pendant changement"));
    QCOMPARE(projects->projectObject(projectId).value("series").toArray(), series);
    QTRY_VERIFY_WITH_TIMEOUT(!history->busy(), 30000);
}

QTEST_GUILESS_MAIN(TstResponsiveness)
#include "tst_responsiveness.moc"
