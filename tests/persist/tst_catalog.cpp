#include <QtTest/QtTest>
#include <QStandardPaths>
#include <QVariantMap>

#include "persist/catalog_store.h"

/** Vérifie que les catalogues embarqués (EVShop + rack 48 V) sont bien chargés. */
class TstCatalog : public QObject {
    Q_OBJECT

private slots:
    void cachedListsFollowCatalogChanges()
    {
        QStandardPaths::setTestModeEnabled(true);
        ose::CatalogStore store;
        QVERIFY(store.panels().isEmpty());
        QVERIFY(store.inverters().isEmpty());
        QVERIFY(store.batteries().isEmpty());
        store.load();
        QVERIFY(!store.panels().isEmpty());
        QVERIFY(!store.inverters().isEmpty());
        QVERIFY(!store.batteries().isEmpty());

        const auto hasId = [](const QVariantList& list, const QString& id) {
            for (const auto& entry : list)
                if (entry.toMap().value(QStringLiteral("id")).toString() == id)
                    return true;
            return false;
        };
        const QString panel = store.savePanel({{QStringLiteral("model"), QStringLiteral("Cache test")},
                                               {QStringLiteral("wp"), 400}});
        const QString inverter = store.saveInverter({{QStringLiteral("model"), QStringLiteral("Cache test")},
                                                     {QStringLiteral("pac"), 5}});
        QVERIFY(hasId(store.panels(), panel));
        QVERIFY(hasId(store.inverters(), inverter));
        QVERIFY(store.removePanel(panel));
        QVERIFY(store.removeInverter(inverter));
        QVERIFY(!hasId(store.panels(), panel));
        QVERIFY(!hasId(store.inverters(), inverter));
    }

    void bundledCatalogsLoad()
    {
        ose::CatalogStore store;
        store.load();

        int evshop = 0;
        int rack = 0;
        for (const QVariant& v : store.batteries()) {
            const QVariantMap b = v.toMap();
            const QString source = b.value(QStringLiteral("source")).toString();
            if (source == QLatin1String("evshop"))
                ++evshop;
            else if (source == QLatin1String("rack"))
                ++rack;
        }
        QCOMPARE(rack, 20);
        QVERIFY(evshop >= 80);
        QCOMPARE(store.catalogBatteryCount(), evshop + rack);
    }

    void rackBatteryFields()
    {
        ose::CatalogStore store;
        store.load();

        const QVariantMap b = store.getBattery(QStringLiteral("rack_pylontech_us5000"));
        QVERIFY(!b.isEmpty());
        QCOMPARE(b.value(QStringLiteral("source")).toString(), QStringLiteral("rack"));
        QCOMPARE(b.value(QStringLiteral("topology")).toString(), QStringLiteral("15S"));
        QCOMPARE(b.value(QStringLiteral("voltage_nominal_v")).toDouble(), 48.0);
        QCOMPARE(b.value(QStringLiteral("energy_usable_kwh")).toDouble(), 4.56);
        QVERIFY(b.value(QStringLiteral("victron_cable")).toString().contains(QStringLiteral("Type A")));
        QCOMPARE(b.value(QStringLiteral("modules_min_5kva")).toInt(), 2);
        // Meilleure offre : Wattuneed 799,00 € HT (relevé 08/12/2026).
        QCOMPARE(b.value(QStringLiteral("price_eur")).toDouble(), 799.0);
        QCOMPARE(b.value(QStringLiteral("price_type")).toString(), QStringLiteral("HT"));
        QCOMPARE(b.value(QStringLiteral("price_source")).toString(), QStringLiteral("Wattuneed"));
        QCOMPARE(b.value(QStringLiteral("eur_per_kwh")).toDouble(), 166.5);
    }

    void rackSourcingExposed()
    {
        ose::CatalogStore store;
        store.load();

        const QVariantMap b = store.getBattery(QStringLiteral("rack_dyness_dl50c"));
        QVERIFY(!b.isEmpty());
        const QVariantMap sourcing = b.value(QStringLiteral("sourcing")).toMap();
        const QVariantList offers = sourcing.value(QStringLiteral("offres")).toList();
        QVERIFY(offers.size() >= 3);
        bool rexelOffer = false;
        for (const QVariant& v : offers) {
            const QVariantMap offer = v.toMap();
            if (offer.value(QStringLiteral("fournisseur")).toString() == QLatin1String("Rexel")) {
                rexelOffer = true;
                QCOMPARE(offer.value(QStringLiteral("sku")).toString(),
                         QStringLiteral("75070527"));
                QVERIFY(offer.value(QStringLiteral("prix_eur")).isNull());
            }
        }
        QVERIFY(rexelOffer);
        QVERIFY(sourcing.value(QStringLiteral("note_rexel")).toString().contains(
            QStringLiteral("OBSOLETE")));
        // Prix TTC public Frexolaire, jamais converti en HT ni inventé.
        QCOMPARE(b.value(QStringLiteral("price_eur")).toDouble(), 783.02);
        QCOMPARE(b.value(QStringLiteral("price_type")).toString(), QStringLiteral("TTC"));
    }

    void searchCoversRackFields()
    {
        ose::CatalogStore store;
        store.load();

        QVERIFY(store.searchBatteries(QStringLiteral("pylontech")).size() >= 4);
        QVERIFY(!store.searchBatteries(QStringLiteral("rexel")).isEmpty());
        QVERIFY(!store.searchBatteries(QStringLiteral("wattuneed")).isEmpty());
        QVERIFY(store.searchBatteries(QStringLiteral("16S")).size() >= 10);
    }
};

QTEST_MAIN(TstCatalog)
#include "tst_catalog.moc"
