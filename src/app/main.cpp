#include <QApplication>
#include <QGuiApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QDebug>
#include <QTimer>

#include "appcontroller.h"
#include "net/osm_tile_provider.h"
#include "platform.h"
#include "theme.h"

namespace {
// Aide au mode --screenshot : retrouve le Flickable principal (page la plus haute),
// via la propriété QML "contentHeight" (pas d'API privée QQuickFlickable).
QObject* findMainFlickable(QObject* obj, QObject* best = nullptr)
{
    const QMetaObject* mo = obj->metaObject();
    if (mo->indexOfProperty("contentHeight") >= 0) {
        if (!best
            || obj->property("contentHeight").toReal() > best->property("contentHeight").toReal())
            best = obj;
    }
    const QObjectList children = obj->children();
    for (QObject* c : children)
        best = findMainFlickable(c, best);
    return best;
}
} // namespace

int main(int argc, char* argv[])
{
    const bool selfTest = [&]() {
        for (int i = 1; i < argc; ++i) {
            if (QString::fromLocal8Bit(argv[i]) == QLatin1String("--self-test"))
                return true;
        }
        return false;
    }();
    const bool gridProof = [&]() {
        for (int i = 1; i < argc; ++i) {
            if (QString::fromLocal8Bit(argv[i]) == QLatin1String("--grid-proof"))
                return true;
        }
        return false;
    }();
    const bool btHost = [&]() {
        for (int i = 1; i < argc; ++i) {
            if (QString::fromLocal8Bit(argv[i]) == QLatin1String("--bt-host"))
                return true;
        }
        return false;
    }();
    const bool btCatalog = [&]() {
        for (int i = 1; i < argc; ++i) {
            if (QString::fromLocal8Bit(argv[i]) == QLatin1String("--bt-catalog"))
                return true;
        }
        return false;
    }();

    QApplication app(argc, argv);
    app.setOrganizationName(QStringLiteral("OpenSolarEnergy"));
    app.setApplicationName(QStringLiteral("OpenSolarEnergy"));
    app.setApplicationVersion(QStringLiteral(OSE_APP_VERSION));
    app.setWindowIcon(QIcon(QStringLiteral(":/packaging/open-solar-energy.png")));
    QQuickStyle::setStyle(QStringLiteral("Material"));

    app::initNotifications();

    app::Theme theme;
    app::AppController controller;
    if (!controller.init())
        return 1;

    if (selfTest) {
        const QVariantMap r = controller.runSelfTest();
        const bool ok = r.value(QStringLiteral("ok")).toBool();
        qInfo().noquote() << "[self-test]" << (ok ? "PASS" : "FAIL") << r;
        if (!ok) {
            const QVariantList errs = r.value(QStringLiteral("errors")).toList();
            for (const QVariant& e : errs)
                qCritical().noquote() << "  -" << e.toString();
        }
        return ok ? 0 : 2;
    }

    if (btHost || btCatalog) {
        auto* bt = controller.syncBluetooth();
        if (!bt) {
            qCritical() << "SyncBluetooth indisponible";
            return 3;
        }
        if (btHost) {
            if (!controller.syncSend({})) {
                qCritical().noquote() << "bt-host FAIL" << bt->lastError();
                return 4;
            }
            qInfo().noquote() << "bt-host OK — waiting 600s" << bt->status();
            QTimer::singleShot(600000, &app, &QCoreApplication::quit);
            return app.exec();
        }
        // --bt-catalog : scan + fetch remote tree
        const QVariantMap tree = controller.syncFetchRemoteCatalog();
        if (tree.isEmpty()) {
            qCritical().noquote() << "bt-catalog FAIL" << bt->lastError() << bt->status();
            return 5;
        }
        const QVariantList projects = tree.value(QStringLiteral("projects")).toList();
        qInfo().noquote() << "bt-catalog OK projects=" << projects.size();
        for (const QVariant& p : projects) {
            const QVariantMap m = p.toMap();
            qInfo().noquote() << " -" << m.value(QStringLiteral("id")).toString()
                              << m.value(QStringLiteral("name")).toString();
        }
        return 0;
    }

    QObject::connect(
        &app, &QGuiApplication::applicationStateChanged, &controller,
        [&controller](Qt::ApplicationState state) {
            // Best effort : déclenche l'écriture avant une éventuelle suspension mobile.
            if (state == Qt::ApplicationInactive || state == Qt::ApplicationSuspended)
                controller.projects()->requestFlush();
        });

    QQmlApplicationEngine engine;
    engine.addImageProvider(QStringLiteral("osm"), new ose::OsmTileProvider());

    engine.rootContext()->setContextProperty(QStringLiteral("AppController"), &controller);
    engine.rootContext()->setContextProperty(QStringLiteral("Theme"), &theme);
    engine.rootContext()->setContextProperty(QStringLiteral("Updater"), controller.updater());
    engine.rootContext()->setContextProperty(QStringLiteral("Projects"), controller.projects());
    engine.rootContext()->setContextProperty(QStringLiteral("SolarMath"), controller.solarMath());
    engine.rootContext()->setContextProperty(QStringLiteral("Finance"), controller.finance());
    engine.rootContext()->setContextProperty(QStringLiteral("CableCalc"), controller.cableCalc());
    engine.rootContext()->setContextProperty(QStringLiteral("Sizing"), controller.sizing());
    engine.rootContext()->setContextProperty(QStringLiteral("Offgrid"), controller.offgrid());
    engine.rootContext()->setContextProperty(QStringLiteral("Enedis"), controller.enedis());
    engine.rootContext()->setContextProperty(QStringLiteral("Inverter"), controller.inverter());
    engine.rootContext()->setContextProperty(QStringLiteral("Weather"), controller.weather());
    engine.rootContext()->setContextProperty(QStringLiteral("News"), controller.news());
    engine.rootContext()->setContextProperty(QStringLiteral("History"), controller.history());
    engine.rootContext()->setContextProperty(QStringLiteral("PdfExport"), controller.pdf());
    engine.rootContext()->setContextProperty(QStringLiteral("Share"), controller.share());
    engine.rootContext()->setContextProperty(QStringLiteral("SiteShade"), controller.siteShade());
    engine.rootContext()->setContextProperty(QStringLiteral("Hourly"), controller.hourly());
    engine.rootContext()->setContextProperty(QStringLiteral("Horizon"), controller.horizon());
    engine.rootContext()->setContextProperty(QStringLiteral("Catalog"), controller.catalog());
    engine.rootContext()->setContextProperty(QStringLiteral("Geocode"), controller.geocode());
    engine.rootContext()->setContextProperty(QStringLiteral("Pvgis"), controller.pvgis());
    engine.rootContext()->setContextProperty(QStringLiteral("Terrain"), controller.terrain());
    engine.rootContext()->setContextProperty(QStringLiteral("LocationPipeline"), controller.locationPipeline());
    engine.rootContext()->setContextProperty(QStringLiteral("Pipeline"), controller.pipeline());
    engine.rootContext()->setContextProperty(QStringLiteral("Layout3D"), controller.layout3d());
    engine.rootContext()->setContextProperty(QStringLiteral("LayoutRoofs"), controller.layoutRoofs());
    engine.rootContext()->setContextProperty(QStringLiteral("ShadingEngine"), controller.shadingEngine());
    engine.rootContext()->setContextProperty(QStringLiteral("YearPv"), controller.yearPv());
    engine.rootContext()->setContextProperty(QStringLiteral("SyncEngine"), controller.syncEngine());
    engine.rootContext()->setContextProperty(QStringLiteral("SyncLan"), controller.syncLan());
    engine.rootContext()->setContextProperty(QStringLiteral("SyncBluetooth"), controller.syncBluetooth());
    engine.rootContext()->setContextProperty(QStringLiteral("SyncTransport"), controller.syncTransport());
    engine.rootContext()->setContextProperty(QStringLiteral("DeviceAttitude"), controller.deviceAttitude());

    const QUrl url = gridProof
                         ? QUrl(QStringLiteral("qrc:/qt/qml/OpenSolarEnergy/qml/GridProof.qml"))
                         : QUrl(QStringLiteral("qrc:/qt/qml/OpenSolarEnergy/qml/Main.qml"));
    QObject::connect(
        &engine, &QQmlApplicationEngine::objectCreated, &app,
        [url](QObject* obj, const QUrl& objUrl) {
            if (!obj && url == objUrl)
                QCoreApplication::exit(-1);
        },
        Qt::QueuedConnection);

    engine.load(url);

    // Mode capture (validation visuelle) : --screenshot <path> [delayMs] [tab] [scrollFrac] [projectIdx]
    const int shotArg = [&]() {
        for (int i = 1; i < argc; ++i)
            if (QString::fromLocal8Bit(argv[i]) == QLatin1String("--screenshot"))
                return i;
        return -1;
    }();
    if (shotArg > 0 && shotArg + 1 < argc) {
        const QString shotPath = QString::fromLocal8Bit(argv[shotArg + 1]);
        int delayMs = 3500;
        if (shotArg + 2 < argc)
            delayMs = QString::fromLocal8Bit(argv[shotArg + 2]).toInt();
        QString tab = QStringLiteral("location");
        if (shotArg + 3 < argc)
            tab = QString::fromLocal8Bit(argv[shotArg + 3]);
        double scrollFrac = 0.0;
        if (shotArg + 4 < argc)
            scrollFrac = QString::fromLocal8Bit(argv[shotArg + 4]).toDouble();
        int projectIdx = 0;
        if (shotArg + 5 < argc)
            projectIdx = QString::fromLocal8Bit(argv[shotArg + 5]).toInt();
        bool validate = false;
        if (shotArg + 6 < argc)
            validate = QString::fromLocal8Bit(argv[shotArg + 6]) == QLatin1String("validate");

        controller.setCurrentTab(tab);
        const QStringList ids = controller.projects()->projectIds();
        if (!ids.isEmpty()) {
            const int idx = qBound(0, projectIdx, ids.size() - 1);
            controller.projects()->openProject(ids.at(idx));
        }
        if (validate) {
            const QVariantMap project = controller.projects()->currentProject();
            const QVariantMap loc = project.value(QStringLiteral("location")).toMap();
            const QVariantMap form = project.value(QStringLiteral("formState")).toMap();
            controller.locationPipeline()->start(
                loc.value(QStringLiteral("lat"), 43.6045).toDouble(),
                loc.value(QStringLiteral("lon"), 1.444).toDouble(),
                form.value(QStringLiteral("tilt"), 30).toDouble(),
                form.value(QStringLiteral("azimuth"), 0).toDouble(),
                form.value(QStringLiteral("Ppeak"), 3).toDouble(), 14);
        }

        QTimer::singleShot(delayMs, &app, [&engine, shotPath, scrollFrac]() {
            const QList<QObject*> roots = engine.rootObjects();
            for (QObject* o : roots) {
                if (auto* w = qobject_cast<QQuickWindow*>(o)) {
                    if (scrollFrac > 0.0) {
                        if (QObject* f = findMainFlickable(w)) {
                            const qreal contentH = f->property("contentHeight").toReal();
                            const qreal viewH = f->property("height").toReal();
                            const qreal maxY = qMax<qreal>(0, contentH - viewH);
                            f->setProperty("contentY", scrollFrac * maxY);
                            QCoreApplication::processEvents();
                        }
                    }
                    w->grabWindow().save(shotPath);
                    break;
                }
            }
            QCoreApplication::exit(0);
        });
    }

    return app.exec();
}
