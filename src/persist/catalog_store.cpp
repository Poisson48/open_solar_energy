#include "catalog_store.h"
#include "core/inverter.h"

#include <QFutureWatcher>
#include <QtConcurrentRun>

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <limits>

namespace ose {
namespace {

QString makeId(const QString& prefix)
{
    return QStringLiteral("%1_%2_%3")
        .arg(prefix)
        .arg(QDateTime::currentMSecsSinceEpoch())
        .arg(QRandomGenerator::global()->bounded(0x10000), 4, 16, QLatin1Char('0'));
}

QVariantList mergeInverterSnapshots(const QJsonArray& user, const QJsonArray& catalog)
{
    QVariantList out;
    out.reserve(user.size() + catalog.size());
    for (const QJsonValue& value : user)
        out.append(value.toObject().toVariantMap());
    for (const QJsonValue& value : catalog)
        out.append(value.toObject().toVariantMap());
    std::sort(out.begin(), out.end(), [](const QVariant& a, const QVariant& b) {
        const QVariantMap ma = a.toMap();
        const QVariantMap mb = b.toMap();
        const bool au = ma.value(QStringLiteral("source")).toString() == QLatin1String("rexel");
        const bool bu = mb.value(QStringLiteral("source")).toString() == QLatin1String("rexel");
        if (au != bu)
            return !au;
        auto pnom = [](const QVariantMap& m) {
            const double p = m.value(QStringLiteral("pnom")).toDouble();
            return p > 0 ? p : m.value(QStringLiteral("pac")).toDouble();
        };
        const double pa = pnom(ma), pb = pnom(mb);
        if (pa != pb)
            return pa > pb;
        return QStringLiteral("%1 %2")
                   .arg(ma.value(QStringLiteral("brand")).toString(), ma.value(QStringLiteral("model")).toString())
             < QStringLiteral("%1 %2")
                   .arg(mb.value(QStringLiteral("brand")).toString(), mb.value(QStringLiteral("model")).toString());
    });
    return out;
}

QVariantMap findInSnapshots(const QJsonArray& first, const QJsonArray& second, const QString& id)
{
    if (id.isEmpty())
        return {};
    for (const QJsonArray* array : {&first, &second}) {
        for (const QJsonValue& value : *array) {
            const QJsonObject object = value.toObject();
            if (object.value(QStringLiteral("id")).toString() == id)
                return object.toVariantMap();
        }
    }
    return {};
}

} // namespace

CatalogStore::CatalogStore(QObject* parent) : QObject(parent)
{
    // QML sequence properties call their getter again for each indexed access.
    // Invalidate before any external observer can read the changed catalog.
    connect(this, &CatalogStore::panelsChanged, this, [this] { m_panelsCache.reset(); });
    connect(this, &CatalogStore::invertersChanged, this, [this] { m_invertersCache.reset(); });
    connect(this, &CatalogStore::batteriesChanged, this, [this] { m_batteriesCache.reset(); });
}

QString CatalogStore::panelsPath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/ose_panels_v1.json");
}

QString CatalogStore::invertersPath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/ose_inverters_v1.json");
}

QJsonArray CatalogStore::readArray(const QString& path) const
{
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly))
        return {};
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    return doc.isArray() ? doc.array() : QJsonArray{};
}

bool CatalogStore::writeArray(const QString& path, const QJsonArray& arr) const
{
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    f.write(QJsonDocument(arr).toJson(QJsonDocument::Compact));
    return true;
}

QJsonObject CatalogStore::normalizePanel(const QJsonObject& raw)
{
    QJsonObject o = raw;
    const QString sku = raw.value(QStringLiteral("sku")).toString();
    QString id = raw.value(QStringLiteral("id")).toString();
    if (id.isEmpty() && !sku.isEmpty())
        id = QStringLiteral("rexel_panel_") + sku;
    if (!id.isEmpty())
        o.insert(QStringLiteral("id"), id);

    if (!o.contains(QStringLiteral("fabricant")) && o.contains(QStringLiteral("brand")))
        o.insert(QStringLiteral("fabricant"), o.value(QStringLiteral("brand")));
    if (!o.contains(QStringLiteral("brand")) && o.contains(QStringLiteral("fabricant")))
        o.insert(QStringLiteral("brand"), o.value(QStringLiteral("fabricant")));

    const double wp = o.value(QStringLiteral("wp")).toDouble(o.value(QStringLiteral("pmax")).toDouble());
    o.insert(QStringLiteral("wp"), wp);
    o.insert(QStringLiteral("pmax"), wp);

    double largeur = o.value(QStringLiteral("largeur")).toDouble();
    double hauteur = o.value(QStringLiteral("hauteur")).toDouble();
    if (largeur <= 0)
        largeur = o.value(QStringLiteral("widthM")).toDouble();
    if (hauteur <= 0)
        hauteur = o.value(QStringLiteral("lengthM")).toDouble();
    // mm → m si besoin
    if (largeur > 20)
        largeur /= 1000.0;
    if (hauteur > 20)
        hauteur /= 1000.0;
    if (largeur > 0)
        o.insert(QStringLiteral("largeur"), largeur);
    if (hauteur > 0)
        o.insert(QStringLiteral("hauteur"), hauteur);
    o.insert(QStringLiteral("widthM"), largeur > 0 ? largeur : 1.134);
    o.insert(QStringLiteral("lengthM"), hauteur > 0 ? hauteur : 1.722);

    double m2 = o.value(QStringLiteral("m2")).toDouble();
    if (m2 <= 0 && largeur > 0 && hauteur > 0)
        m2 = std::round(largeur * hauteur * 10000) / 10000.0;
    if (m2 > 0)
        o.insert(QStringLiteral("m2"), m2);

    if (wp > 0 && m2 > 0 && !o.contains(QStringLiteral("rendement")))
        o.insert(QStringLiteral("rendement"), std::round(wp / (m2 * 1000.0) * 1000) / 10.0);

    if (o.value(QStringLiteral("model")).toString().isEmpty())
        o.insert(QStringLiteral("model"),
                 raw.value(QStringLiteral("name")).toString());

    if (!o.contains(QStringLiteral("datasheet")) && o.contains(QStringLiteral("datasheetUrl")))
        o.insert(QStringLiteral("datasheet"), o.value(QStringLiteral("datasheetUrl")));

    return o;
}

bool CatalogStore::isRealInverter(const QJsonObject& inv)
{
    const QString blob = QStringLiteral("%1 %2 %3 %4")
                             .arg(inv.value(QStringLiteral("name")).toString(),
                                  inv.value(QStringLiteral("model")).toString(),
                                  inv.value(QStringLiteral("brand")).toString(),
                                  inv.value(QStringLiteral("fabricant")).toString());
    static const QRegularExpression junk(
        QStringLiteral("passerelle|gateway|\\bECU[- ]|câble|cable|bouchon|borne de recharge|"
                       "compteur(?!.*onduleur)|coffret de|optimiseur|q-seal|q cable"),
        QRegularExpression::CaseInsensitiveOption);
    if (junk.match(blob).hasMatch())
        return false;
    if (inv.value(QStringLiteral("type")).toString() == QLatin1String("micro"))
        return true;
    return inv.value(QStringLiteral("pnom")).toDouble() > 0
           || inv.value(QStringLiteral("pac")).toDouble() > 0;
}

QJsonObject CatalogStore::normalizeInverter(const QJsonObject& raw)
{
    QJsonObject o = raw;
    const QString sku = raw.value(QStringLiteral("sku")).toString();
    QString id = raw.value(QStringLiteral("id")).toString();
    if (id.isEmpty() && !sku.isEmpty())
        id = QStringLiteral("rexel_inv_") + sku;
    if (!id.isEmpty())
        o.insert(QStringLiteral("id"), id);

    if (!o.contains(QStringLiteral("brand")) && o.contains(QStringLiteral("fabricant")))
        o.insert(QStringLiteral("brand"), o.value(QStringLiteral("fabricant")));
    if (!o.contains(QStringLiteral("fabricant")) && o.contains(QStringLiteral("brand")))
        o.insert(QStringLiteral("fabricant"), o.value(QStringLiteral("brand")));

    if (o.value(QStringLiteral("model")).toString().isEmpty())
        o.insert(QStringLiteral("model"), raw.value(QStringLiteral("name")).toString());

    const double pnom = o.value(QStringLiteral("pnom")).toDouble(o.value(QStringLiteral("pac")).toDouble());
    if (pnom > 0) {
        o.insert(QStringLiteral("pnom"), pnom);
        o.insert(QStringLiteral("pac"), pnom);
    }

    if (o.contains(QStringLiteral("nMppt")) && !o.contains(QStringLiteral("mpptCount")))
        o.insert(QStringLiteral("mpptCount"), o.value(QStringLiteral("nMppt")));
    if (o.contains(QStringLiteral("mpptCount")) && !o.contains(QStringLiteral("nMppt")))
        o.insert(QStringLiteral("nMppt"), o.value(QStringLiteral("mpptCount")));

    if (o.contains(QStringLiteral("maxVocInput")) && !o.contains(QStringLiteral("maxInputV")))
        o.insert(QStringLiteral("maxInputV"), o.value(QStringLiteral("maxVocInput")));
    if (o.contains(QStringLiteral("maxInputV")) && !o.contains(QStringLiteral("maxVocInput")))
        o.insert(QStringLiteral("maxVocInput"), o.value(QStringLiteral("maxInputV")));

    if (!o.contains(QStringLiteral("datasheet")) && o.contains(QStringLiteral("datasheetUrl")))
        o.insert(QStringLiteral("datasheet"), o.value(QStringLiteral("datasheetUrl")));

    if (o.value(QStringLiteral("type")).toString().isEmpty())
        o.insert(QStringLiteral("type"), QStringLiteral("string"));

    return o;
}

void CatalogStore::loadBundledRexel()
{
    m_catalogPanels = QJsonArray{};
    m_catalogInverters = QJsonArray{};
    QFile f(QStringLiteral(":/data/rexel_catalog/catalog.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
    if (!doc.isObject())
        return;
    const QJsonObject root = doc.object();
    for (const QJsonValue& v : root.value(QStringLiteral("panels")).toArray()) {
        const QJsonObject raw = v.toObject();
        if (raw.value(QStringLiteral("active")).isBool()
            && !raw.value(QStringLiteral("active")).toBool())
            continue;
        if (raw.value(QStringLiteral("wp")).toDouble() <= 0)
            continue;
        QJsonObject p = normalizePanel(raw);
        p.insert(QStringLiteral("source"), QStringLiteral("rexel"));
        p.insert(QStringLiteral("seeded"), true);
        if (!p.contains(QStringLiteral("notes")))
            p.insert(QStringLiteral("notes"), QStringLiteral("Catalogue Rexel"));
        m_catalogPanels.append(p);
    }
    for (const QJsonValue& v : root.value(QStringLiteral("inverters")).toArray()) {
        const QJsonObject raw = v.toObject();
        if (raw.value(QStringLiteral("active")).isBool()
            && !raw.value(QStringLiteral("active")).toBool())
            continue;
        if (!isRealInverter(raw))
            continue;
        QJsonObject inv = normalizeInverter(raw);
        inv.insert(QStringLiteral("source"), QStringLiteral("rexel"));
        inv.insert(QStringLiteral("seeded"), true);
        if (!inv.contains(QStringLiteral("notes")))
            inv.insert(QStringLiteral("notes"), QStringLiteral("Catalogue Rexel"));
        m_catalogInverters.append(inv);
    }
}

QJsonObject CatalogStore::normalizeRackBattery(const QJsonObject& raw)
{
    QJsonObject o = raw;
    if (o.value(QStringLiteral("id")).toString().isEmpty()) {
        QString slug = QStringLiteral("%1_%2")
                           .arg(o.value(QStringLiteral("brand")).toString(),
                                o.value(QStringLiteral("model")).toString())
                           .toLower();
        slug.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("_"));
        o.insert(QStringLiteral("id"), QStringLiteral("rack_") + slug);
    }
    o.insert(QStringLiteral("source"), QStringLiteral("rack"));

    if (!o.contains(QStringLiteral("energy_usable_kwh"))) {
        const double kwh = o.value(QStringLiteral("energy_kwh")).toDouble();
        const double dod = o.value(QStringLiteral("dod_pct")).toDouble();
        if (kwh > 0.0 && dod > 0.0)
            o.insert(QStringLiteral("energy_usable_kwh"),
                     std::round(kwh * dod / 100.0 * 100.0) / 100.0);
    }

    // Meilleure offre chiffrée : HT d'abord, sinon TTC, au prix le plus bas.
    const QJsonArray offers = o.value(QStringLiteral("sourcing")).toObject()
                                  .value(QStringLiteral("offres")).toArray();
    QJsonObject bestHt, bestTtc, firstWithUrl;
    auto better = [](const QJsonObject& candidate, const QJsonObject& current) {
        if (current.isEmpty())
            return true;
        return candidate.value(QStringLiteral("prix_eur")).toDouble()
               < current.value(QStringLiteral("prix_eur")).toDouble();
    };
    for (const QJsonValue& v : offers) {
        const QJsonObject offer = v.toObject();
        if (firstWithUrl.isEmpty()
            && !offer.value(QStringLiteral("url")).toString().isEmpty())
            firstWithUrl = offer;
        const double price = offer.value(QStringLiteral("prix_eur")).toDouble();
        if (price <= 0.0)
            continue;
        const QString type = offer.value(QStringLiteral("type_prix")).toString();
        if (type == QLatin1String("HT")) {
            if (better(offer, bestHt))
                bestHt = offer;
        } else if (type == QLatin1String("TTC")) {
            if (better(offer, bestTtc))
                bestTtc = offer;
        }
    }
    const QJsonObject best = !bestHt.isEmpty() ? bestHt : bestTtc;
    const double price = best.value(QStringLiteral("prix_eur")).toDouble();
    if (price > 0.0) {
        o.insert(QStringLiteral("price_eur"), price);
        o.insert(QStringLiteral("price_type"), best.value(QStringLiteral("type_prix")));
        o.insert(QStringLiteral("price_source"), best.value(QStringLiteral("fournisseur")));
        o.insert(QStringLiteral("url"), best.value(QStringLiteral("url")));
        const double kwh = o.value(QStringLiteral("energy_kwh")).toDouble();
        if (kwh > 0.0)
            o.insert(QStringLiteral("eur_per_kwh"), std::round(price / kwh * 10.0) / 10.0);
        const double usable = o.value(QStringLiteral("energy_usable_kwh")).toDouble();
        if (usable > 0.0)
            o.insert(QStringLiteral("eur_per_kwh_usable"),
                     std::round(price / usable * 10.0) / 10.0);
    } else if (!firstWithUrl.isEmpty()) {
        o.insert(QStringLiteral("url"), firstWithUrl.value(QStringLiteral("url")));
    }
    const QString dispo = best.value(QStringLiteral("disponibilite")).toString();
    o.insert(QStringLiteral("stock_status"),
             dispo.isEmpty()
                 ? (price > 0.0 ? QStringLiteral("prix pro relevé") : QStringLiteral("sur devis"))
                 : dispo);
    o.insert(QStringLiteral("offres_count"), offers.size());

    QStringList protocols;
    for (const QJsonValue& v : o.value(QStringLiteral("bus_protocols")).toArray())
        protocols << v.toString();
    if (!protocols.isEmpty())
        o.insert(QStringLiteral("bus_protocols_label"), protocols.join(QStringLiteral(" / ")));
    return o;
}

void CatalogStore::loadBundledBatteries()
{
    m_catalogBatteries = QJsonArray{};
    struct Bundle {
        QString path;
        QString source;
        bool rack;
    };
    const QList<Bundle> bundles = {
        {QStringLiteral(":/data/evshop_batteries/catalog.json"),
         QStringLiteral("evshop"), false},
        {QStringLiteral(":/data/rack_batteries/catalog.json"),
         QStringLiteral("rack"), true},
    };
    for (const Bundle& bundle : bundles) {
        QFile f(bundle.path);
        if (!f.open(QIODevice::ReadOnly))
            continue;
        const QJsonDocument doc = QJsonDocument::fromJson(f.readAll());
        if (!doc.isObject())
            continue;
        const QJsonArray items = doc.object().value(QStringLiteral("items")).toArray();
        for (const QJsonValue& v : items) {
            QJsonObject o = bundle.rack ? normalizeRackBattery(v.toObject()) : v.toObject();
            if (o.value(QStringLiteral("active")).isBool()
                && !o.value(QStringLiteral("active")).toBool())
                continue;
            if (o.value(QStringLiteral("name")).toString().isEmpty())
                continue;
            if (!bundle.rack)
                o.insert(QStringLiteral("source"), bundle.source);
            m_catalogBatteries.append(o);
        }
    }
}

void CatalogStore::ensureDemoSeeds()
{
    auto hasModel = [&](const QString& needle) {
        for (const QJsonValue& v : m_userPanels) {
            if (v.toObject().value(QStringLiteral("model")).toString().contains(needle))
                return true;
        }
        return false;
    };

    const QList<QJsonObject> demos = {
        QJsonObject{{QStringLiteral("model"), QStringLiteral("Jinko Tiger Neo N-type 425W")},
                    {QStringLiteral("fabricant"), QStringLiteral("JinkoSolar")},
                    {QStringLiteral("brand"), QStringLiteral("JinkoSolar")},
                    {QStringLiteral("wp"), 425},
                    {QStringLiteral("largeur"), 1.134},
                    {QStringLiteral("hauteur"), 1.762},
                    {QStringLiteral("tech"), QStringLiteral("mono")},
                    {QStringLiteral("coef_temp"), -0.29},
                    {QStringLiteral("voc"), 31.79},
                    {QStringLiteral("isc"), 17.02},
                    {QStringLiteral("vmp"), 26.63},
                    {QStringLiteral("imp"), 15.96},
                    {QStringLiteral("garantie_p"), 30},
                    {QStringLiteral("seeded"), true},
                    {QStringLiteral("notes"), QStringLiteral("Panneau démo Open Solar Energy")}},
        QJsonObject{{QStringLiteral("model"), QStringLiteral("Longi Hi-MO 6 430W")},
                    {QStringLiteral("fabricant"), QStringLiteral("LONGi")},
                    {QStringLiteral("brand"), QStringLiteral("LONGi")},
                    {QStringLiteral("wp"), 430},
                    {QStringLiteral("largeur"), 1.134},
                    {QStringLiteral("hauteur"), 1.722},
                    {QStringLiteral("tech"), QStringLiteral("mono")},
                    {QStringLiteral("voc"), 41.9},
                    {QStringLiteral("isc"), 13.31},
                    {QStringLiteral("vmp"), 34.9},
                    {QStringLiteral("imp"), 12.32},
                    {QStringLiteral("garantie_p"), 25},
                    {QStringLiteral("seeded"), true}},
        QJsonObject{{QStringLiteral("model"), QStringLiteral("DualSun Flash 440W")},
                    {QStringLiteral("fabricant"), QStringLiteral("DualSun")},
                    {QStringLiteral("brand"), QStringLiteral("DualSun")},
                    {QStringLiteral("wp"), 440},
                    {QStringLiteral("largeur"), 1.134},
                    {QStringLiteral("hauteur"), 1.762},
                    {QStringLiteral("tech"), QStringLiteral("bifacial")},
                    {QStringLiteral("bifacial"), true},
                    {QStringLiteral("voc"), 33.9},
                    {QStringLiteral("isc"), 16.68},
                    {QStringLiteral("vmp"), 28.4},
                    {QStringLiteral("imp"), 15.5},
                    {QStringLiteral("garantie_p"), 25},
                    {QStringLiteral("seeded"), true}},
        QJsonObject{{QStringLiteral("model"), QStringLiteral("Trina Solar Vertex S+ 425W")},
                    {QStringLiteral("fabricant"), QStringLiteral("Trina Solar")},
                    {QStringLiteral("brand"), QStringLiteral("Trina Solar")},
                    {QStringLiteral("wp"), 425},
                    {QStringLiteral("largeur"), 1.134},
                    {QStringLiteral("hauteur"), 1.762},
                    {QStringLiteral("voc"), 32.1},
                    {QStringLiteral("isc"), 16.9},
                    {QStringLiteral("vmp"), 26.9},
                    {QStringLiteral("imp"), 15.8},
                    {QStringLiteral("garantie_p"), 25},
                    {QStringLiteral("seeded"), true}},
        QJsonObject{{QStringLiteral("model"), QStringLiteral("REC Alpha Pure-R 430W")},
                    {QStringLiteral("fabricant"), QStringLiteral("REC Group")},
                    {QStringLiteral("brand"), QStringLiteral("REC Group")},
                    {QStringLiteral("wp"), 430},
                    {QStringLiteral("largeur"), 1.134},
                    {QStringLiteral("hauteur"), 1.721},
                    {QStringLiteral("voc"), 44.9},
                    {QStringLiteral("isc"), 12.24},
                    {QStringLiteral("vmp"), 37.5},
                    {QStringLiteral("imp"), 11.47},
                    {QStringLiteral("garantie_p"), 25},
                    {QStringLiteral("seeded"), true}},
        QJsonObject{{QStringLiteral("model"), QStringLiteral("Qcells Q.TRON 420W")},
                    {QStringLiteral("fabricant"), QStringLiteral("Qcells")},
                    {QStringLiteral("brand"), QStringLiteral("Qcells")},
                    {QStringLiteral("wp"), 420},
                    {QStringLiteral("largeur"), 1.134},
                    {QStringLiteral("hauteur"), 1.879},
                    {QStringLiteral("voc"), 34.35},
                    {QStringLiteral("isc"), 15.7},
                    {QStringLiteral("vmp"), 28.9},
                    {QStringLiteral("imp"), 14.53},
                    {QStringLiteral("garantie_p"), 25},
                    {QStringLiteral("seeded"), true}},
    };

    bool changed = false;
    for (QJsonObject d : demos) {
        const QString model = d.value(QStringLiteral("model")).toString();
        const QString needle = model.section(QLatin1Char(' '), -2); // last tokens approx
        Q_UNUSED(needle);
        bool found = false;
        for (const QString& key : {QStringLiteral("Tiger Neo"), QStringLiteral("Hi-MO 6"),
                                   QStringLiteral("DualSun Flash"), QStringLiteral("Vertex S+"),
                                   QStringLiteral("Alpha Pure-R"), QStringLiteral("Q.TRON")}) {
            if (model.contains(key) && hasModel(key)) {
                found = true;
                break;
            }
        }
        if (found)
            continue;
        d.insert(QStringLiteral("id"), makeId(QStringLiteral("panel")));
        m_userPanels.prepend(normalizePanel(d));
        changed = true;
    }

    if (m_userInverters.isEmpty()) {
        m_userInverters = QJsonArray{
            normalizeInverter(QJsonObject{
                {QStringLiteral("id"), QStringLiteral("inv_seed_3k")},
                {QStringLiteral("brand"), QStringLiteral("Générique")},
                {QStringLiteral("model"), QStringLiteral("Onduleur 3 kVA")},
                {QStringLiteral("type"), QStringLiteral("string")},
                {QStringLiteral("phase"), 1},
                {QStringLiteral("pnom"), 3.0},
                {QStringLiteral("mpptCount"), 2},
                {QStringLiteral("maxInputV"), 600},
                {QStringLiteral("mpptMinV"), 120},
                {QStringLiteral("mpptMaxV"), 520},
                {QStringLiteral("maxInputI"), 12},
                {QStringLiteral("seeded"), true}}),
            normalizeInverter(QJsonObject{
                {QStringLiteral("id"), QStringLiteral("inv_seed_5k")},
                {QStringLiteral("brand"), QStringLiteral("Générique")},
                {QStringLiteral("model"), QStringLiteral("Hybride 5 kVA")},
                {QStringLiteral("type"), QStringLiteral("hybrid")},
                {QStringLiteral("phase"), 1},
                {QStringLiteral("pnom"), 5.0},
                {QStringLiteral("mpptCount"), 2},
                {QStringLiteral("maxInputV"), 600},
                {QStringLiteral("mpptMinV"), 150},
                {QStringLiteral("mpptMaxV"), 550},
                {QStringLiteral("maxInputI"), 15},
                {QStringLiteral("seeded"), true}}),
        };
        changed = true;
    }

    if (changed) {
        writeArray(panelsPath(), m_userPanels);
        writeArray(invertersPath(), m_userInverters);
    }
}

void CatalogStore::load()
{
    m_userPanels = readArray(panelsPath());
    m_userInverters = readArray(invertersPath());
    // Purge d’anciennes copies Rexel persistées (le catalogue est en mémoire)
    QJsonArray cleanP;
    for (const QJsonValue& v : m_userPanels) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        if (id.startsWith(QLatin1String("rexel_panel_"))
            || o.value(QStringLiteral("source")).toString() == QLatin1String("rexel"))
            continue;
        cleanP.append(normalizePanel(o));
    }
    m_userPanels = cleanP;
    QJsonArray cleanI;
    for (const QJsonValue& v : m_userInverters) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        if (id.startsWith(QLatin1String("rexel_inv_"))
            || o.value(QStringLiteral("source")).toString() == QLatin1String("rexel"))
            continue;
        cleanI.append(normalizeInverter(o));
    }
    m_userInverters = cleanI;

    loadBundledRexel();
    loadBundledBatteries();
    ensureDemoSeeds();
    writeArray(panelsPath(), m_userPanels);
    writeArray(invertersPath(), m_userInverters);
    emit panelsChanged();
    emit invertersChanged();
    emit batteriesChanged();
}

void CatalogStore::seedDefaults()
{
    ensureDemoSeeds();
    if (m_catalogPanels.isEmpty())
        loadBundledRexel();
    if (m_catalogBatteries.isEmpty())
        loadBundledBatteries();
    emit panelsChanged();
    emit invertersChanged();
    emit batteriesChanged();
}

QVariantList CatalogStore::mergePanels() const
{
    QVariantList out;
    for (const QJsonValue& v : m_userPanels)
        out.append(v.toObject().toVariantMap());
    for (const QJsonValue& v : m_catalogPanels)
        out.append(v.toObject().toVariantMap());
    std::sort(out.begin(), out.end(), [](const QVariant& a, const QVariant& b) {
        const QVariantMap ma = a.toMap();
        const QVariantMap mb = b.toMap();
        const bool au = ma.value(QStringLiteral("source")).toString() == QLatin1String("rexel");
        const bool bu = mb.value(QStringLiteral("source")).toString() == QLatin1String("rexel");
        if (au != bu)
            return !au; // perso d’abord
        const double wa = ma.value(QStringLiteral("wp")).toDouble();
        const double wb = mb.value(QStringLiteral("wp")).toDouble();
        if (wa != wb)
            return wa > wb;
        return ma.value(QStringLiteral("model")).toString()
            < mb.value(QStringLiteral("model")).toString();
    });
    return out;
}

QVariantList CatalogStore::mergeInverters() const
{
    return mergeInverterSnapshots(m_userInverters, m_catalogInverters);
}

int CatalogStore::inverterChoicesAsync(const QString& panelId, const QString& batteryId,
                                       double panelCount, double ppeak, double batteryKwh,
                                       bool showAll, const QString& selectedId)
{
    return startInverterChoices(panelId, batteryId, panelCount, ppeak, batteryKwh, showAll, selectedId, false);
}

int CatalogStore::sizingInverterChoicesAsync(const QString& panelId, const QString& batteryId,
                                             double panelCount, double batteryKwh, bool showAll)
{
    return startInverterChoices(panelId, batteryId, panelCount, 0, batteryKwh, showAll, {}, true);
}

int CatalogStore::startInverterChoices(const QString& panelId, const QString& batteryId,
                                       double panelCount, double ppeak, double batteryKwh,
                                       bool showAll, const QString& selectedId, bool sizing)
{
    m_inverterChoicesRequest = m_inverterChoicesRequest == std::numeric_limits<int>::max()
                                   ? 1 : m_inverterChoicesRequest + 1;
    const int request = m_inverterChoicesRequest;
    const auto epoch = sizing ? m_sizingInverterChoicesEpoch : m_inverterChoicesEpoch;
    const quint64 generation = ++*epoch;
    const QJsonArray userPanels = m_userPanels, panels = m_catalogPanels;
    const QJsonArray batteries = m_catalogBatteries;
    const QJsonArray userInverters = m_userInverters, inverters = m_catalogInverters;
    auto* watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcher<QVariantList>::finished, this, [this, watcher, request, epoch, generation] {
        QVariantList result;
        QString error;
        try {
            result = watcher->result();
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        } catch (...) {
            error = QStringLiteral("Erreur lors de la vérification des onduleurs.");
        }
        watcher->deleteLater();
        if (epoch->load() == generation)
            emit inverterChoicesReady(request, result, error);
    });
    watcher->setFuture(QtConcurrent::run([=] {
        QVariantList result{QVariantMap{{QStringLiteral("label"), sizing ? QStringLiteral("— Aucun —")
                                                                         : QStringLiteral("Générique 5 kVA")},
                                        {QStringLiteral("value"), QString()}}};
        if (epoch->load() != generation)
            return result;
        const QVariantMap panel = findInSnapshots(userPanels, panels, panelId);
        const QVariantMap battery = findInSnapshots(batteries, {}, batteryId);
        const bool hasContext = !panel.value(QStringLiteral("id")).toString().isEmpty()
                                || !battery.value(QStringLiteral("id")).toString().isEmpty();
        double power = panel.value(QStringLiteral("pmax")).toDouble();
        if (power == 0) power = panel.value(QStringLiteral("wp")).toDouble();
        if (power == 0) power = 400;
        const double count = sizing ? std::max(1.0, std::round(panelCount))
            : panelCount > 0 ? panelCount : std::max(1.0, std::round((ppeak != 0 ? ppeak : 3) * 1000 / power));
        const int n = std::isfinite(count) && count > 0 && count <= std::numeric_limits<int>::max()
                          ? int(count) : 0;
        const double kwh = (sizing || batteryKwh != 0) ? batteryKwh : battery.value(QStringLiteral("energy_kwh")).toDouble();
        const QVariantList sorted = mergeInverterSnapshots(userInverters, inverters);
        InverterSizing checker;
        for (qsizetype i = 0; i < sorted.size(); ++i) {
            if (epoch->load() != generation)
                return QVariantList{};
            const QVariantMap inv = sorted.at(i).toMap();
            const bool selected = !selectedId.isEmpty()
                                  && inv.value(QStringLiteral("id")).toString() == selectedId;
            if (i >= 400 && !selected)
                continue;
            QString badge;
            if (hasContext) {
                const QString status = checker.checkCompatibility(panel, inv, battery, n, kwh)
                                           .value(QStringLiteral("status")).toString();
                if (status == QLatin1String("danger") && !showAll && !selected)
                    continue;
                badge = status == QLatin1String("danger") ? QStringLiteral("⛔ ")
                      : status == QLatin1String("warning") ? QStringLiteral("⚠️ ") : QStringLiteral("✅ ");
            }
            QString brand = inv.value(QStringLiteral("brand")).toString();
            const QVariant pac = inv.value(QStringLiteral("pac"));
            const QVariant pnom = inv.value(QStringLiteral("pnom"));
            QString powerLabel = (pac.toDouble() != 0 ? pac : pnom).toString();
            QString suffix;
            if (sizing) {
                if (brand.isEmpty()) brand = inv.value(QStringLiteral("fabricant")).toString();
                if (pac.toDouble() == 0 && pnom.toDouble() == 0) powerLabel = QStringLiteral("?");
                const QString type = inv.value(QStringLiteral("type")).toString();
                suffix = QStringLiteral(" · ") + (type == QLatin1String("hybrid") ? QStringLiteral("hybride")
                    : type == QLatin1String("micro") ? QStringLiteral("micro") : QStringLiteral("string"));
            }
            result.append(QVariantMap{{QStringLiteral("label"), badge + brand + QLatin1Char(' ')
                                      + inv.value(QStringLiteral("model")).toString() + QStringLiteral(" · ")
                                      + powerLabel + QStringLiteral(" kW") + suffix},
                                     {QStringLiteral("value"), inv.value(QStringLiteral("id"))}});
        }
        return result;
    }));
    return request;
}

int CatalogStore::recommendInverterAsync(double ppeak)
{
    m_inverterRecommendationRequest = m_inverterRecommendationRequest == std::numeric_limits<int>::max()
                                          ? 1 : m_inverterRecommendationRequest + 1;
    const int request = m_inverterRecommendationRequest;
    const auto epoch = m_inverterRecommendationEpoch;
    const quint64 generation = ++*epoch;
    const QJsonArray user = m_userInverters, catalog = m_catalogInverters;
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, epoch, generation, request] {
        QVariantMap result;
        QString error;
        try {
            result = watcher->result();
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        } catch (...) {
            error = QStringLiteral("Erreur lors de la recherche d’un onduleur.");
        }
        watcher->deleteLater();
        if (epoch->load() == generation)
            emit inverterRecommendationReady(request, result, error);
    });
    watcher->setFuture(QtConcurrent::run([user, catalog, ppeak, epoch, generation] {
        QVariantMap best;
        double bestDiff = 1e9;
        // Le même ordre que Catalog.inverters conserve le comportement en cas d'égalité.
        const QVariantList sorted = mergeInverterSnapshots(user, catalog);
        for (const QVariant& value : sorted) {
            if (epoch->load() != generation)
                return QVariantMap{};
            const QVariantMap inv = value.toMap();
            double pac = inv.value(QStringLiteral("pac")).toDouble();
            if (pac == 0)
                pac = inv.value(QStringLiteral("pacKw")).toDouble();
            if (pac <= 0)
                continue;
            const double diff = std::abs(pac - ppeak);
            if (diff < bestDiff) {
                bestDiff = diff;
                best = inv;
            }
        }
        return best;
    }));
    return request;
}

void CatalogStore::cancelInverterRecommendation()
{
    ++*m_inverterRecommendationEpoch;
}

QVariantList CatalogStore::panels() const
{
    if (!m_panelsCache)
        m_panelsCache = mergePanels();
    return *m_panelsCache;
}

QVariantList CatalogStore::inverters() const
{
    if (!m_invertersCache)
        m_invertersCache = mergeInverters();
    return *m_invertersCache;
}

QVariantList CatalogStore::batteries() const
{
    if (m_batteriesCache)
        return *m_batteriesCache;
    QVariantList out;
    out.reserve(m_catalogBatteries.size());
    for (const QJsonValue& v : m_catalogBatteries)
        out.append(v.toObject().toVariantMap());
    std::sort(out.begin(), out.end(), [](const QVariant& a, const QVariant& b) {
        const QVariantMap ma = a.toMap();
        const QVariantMap mb = b.toMap();
        const double pa = ma.value(QStringLiteral("eur_per_kwh")).toDouble();
        const double pb = mb.value(QStringLiteral("eur_per_kwh")).toDouble();
        const double sa = pa > 0.0 ? pa : 1e9;
        const double sb = pb > 0.0 ? pb : 1e9;
        if (sa != sb)
            return sa < sb;
        return ma.value(QStringLiteral("name")).toString()
            < mb.value(QStringLiteral("name")).toString();
    });
    m_batteriesCache = std::move(out);
    return *m_batteriesCache;
}

bool CatalogStore::matchTokens(const QString& hay, const QString& query)
{
    if (query.trimmed().isEmpty())
        return true;
    const QStringList tokens = query.toLower().split(QRegularExpression(QStringLiteral("\\s+")),
                                                     Qt::SkipEmptyParts);
    const QString h = hay.toLower();
    for (const QString& t : tokens) {
        if (!h.contains(t))
            return false;
    }
    return true;
}

QVariantList CatalogStore::searchPanels(const QString& query) const
{
    QVariantList out;
    for (const QVariant& v : mergePanels()) {
        const QVariantMap p = v.toMap();
        const QString hay = QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10")
                                .arg(p.value(QStringLiteral("model")).toString(),
                                     p.value(QStringLiteral("fabricant")).toString(),
                                     p.value(QStringLiteral("brand")).toString(),
                                     p.value(QStringLiteral("tech")).toString(),
                                     p.value(QStringLiteral("wp")).toString(),
                                     p.value(QStringLiteral("notes")).toString(),
                                     p.value(QStringLiteral("sku")).toString(),
                                     p.value(QStringLiteral("rexelPartNumber")).toString(),
                                     p.value(QStringLiteral("name")).toString(),
                                     p.value(QStringLiteral("id")).toString());
        if (matchTokens(hay, query))
            out.append(p);
    }
    return out;
}

QVariantList CatalogStore::searchInverters(const QString& query) const
{
    QVariantList out;
    for (const QVariant& v : mergeInverters()) {
        const QVariantMap i = v.toMap();
        const QString hay = QStringLiteral("%1 %2 %3 %4 %5 %6 %7 %8 %9 %10")
                                .arg(i.value(QStringLiteral("brand")).toString(),
                                     i.value(QStringLiteral("model")).toString(),
                                     i.value(QStringLiteral("type")).toString(),
                                     i.value(QStringLiteral("pnom")).toString(),
                                     i.value(QStringLiteral("phase")).toString(),
                                     i.value(QStringLiteral("notes")).toString(),
                                     i.value(QStringLiteral("sku")).toString(),
                                     i.value(QStringLiteral("rexelPartNumber")).toString(),
                                     i.value(QStringLiteral("name")).toString(),
                                     i.value(QStringLiteral("id")).toString());
        if (matchTokens(hay, query))
            out.append(i);
    }
    return out;
}

QVariantList CatalogStore::searchBatteries(const QString& query) const
{
    QVariantList out;
    for (const QVariant& v : batteries()) {
        const QVariantMap b = v.toMap();
        QStringList notes;
        for (const QVariant& n : b.value(QStringLiteral("notes")).toList())
            notes << n.toString();
        QStringList protocols;
        for (const QVariant& p : b.value(QStringLiteral("bus_protocols")).toList())
            protocols << p.toString();
        QStringList suppliers;
        const QVariantMap sourcing = b.value(QStringLiteral("sourcing")).toMap();
        for (const QVariant& offer : sourcing.value(QStringLiteral("offres")).toList()) {
            const QVariantMap om = offer.toMap();
            suppliers << om.value(QStringLiteral("fournisseur")).toString()
                      << om.value(QStringLiteral("note")).toString();
        }
        const QString hay = QStringList{
            b.value(QStringLiteral("name")).toString(),
            b.value(QStringLiteral("brand")).toString(),
            b.value(QStringLiteral("model")).toString(),
            b.value(QStringLiteral("family")).toString(),
            b.value(QStringLiteral("form")).toString(),
            b.value(QStringLiteral("chemistry")).toString(),
            b.value(QStringLiteral("configuration")).toString(),
            b.value(QStringLiteral("architecture")).toString(),
            b.value(QStringLiteral("verdict")).toString(),
            b.value(QStringLiteral("charger")).toString(),
            b.value(QStringLiteral("inverter")).toString(),
            b.value(QStringLiteral("battery_emulator")).toString(),
            b.value(QStringLiteral("topology")).toString(),
            b.value(QStringLiteral("victron_compat")).toString(),
            b.value(QStringLiteral("price_type")).toString(),
            b.value(QStringLiteral("price_source")).toString(),
            protocols.join(QLatin1Char(' ')),
            suppliers.join(QLatin1Char(' ')),
            notes.join(QLatin1Char(' ')),
        }.join(QLatin1Char(' '));
        if (matchTokens(hay, query))
            out.append(b);
    }
    return out;
}

bool CatalogStore::isCatalogId(const QString& id) const
{
    return id.startsWith(QLatin1String("rexel_"));
}

QString CatalogStore::savePanel(const QVariantMap& data)
{
    QJsonObject o = normalizePanel(QJsonObject::fromVariantMap(data));
    QString id = o.value(QStringLiteral("id")).toString();
    if (id.isEmpty() || id.startsWith(QLatin1String("rexel_"))) {
        id = makeId(QStringLiteral("panel"));
        o.insert(QStringLiteral("id"), id);
    }
    o.remove(QStringLiteral("source")); // perso
    o.insert(QStringLiteral("savedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    int idx = -1;
    for (int i = 0; i < m_userPanels.size(); ++i) {
        if (m_userPanels[i].toObject().value(QStringLiteral("id")).toString() == id) {
            idx = i;
            break;
        }
    }
    if (idx >= 0)
        m_userPanels.replace(idx, o);
    else
        m_userPanels.prepend(o);
    writeArray(panelsPath(), m_userPanels);
    emit panelsChanged();
    return id;
}

bool CatalogStore::removePanel(const QString& id)
{
    if (isCatalogId(id))
        return false;
    for (int i = 0; i < m_userPanels.size(); ++i) {
        if (m_userPanels[i].toObject().value(QStringLiteral("id")).toString() == id) {
            m_userPanels.removeAt(i);
            writeArray(panelsPath(), m_userPanels);
            emit panelsChanged();
            return true;
        }
    }
    return false;
}

QString CatalogStore::saveInverter(const QVariantMap& data)
{
    QJsonObject o = normalizeInverter(QJsonObject::fromVariantMap(data));
    QString id = o.value(QStringLiteral("id")).toString();
    if (id.isEmpty() || id.startsWith(QLatin1String("rexel_"))) {
        id = makeId(QStringLiteral("inv"));
        o.insert(QStringLiteral("id"), id);
    }
    o.remove(QStringLiteral("source"));
    o.insert(QStringLiteral("savedAt"), QDateTime::currentDateTimeUtc().toString(Qt::ISODate));
    int idx = -1;
    for (int i = 0; i < m_userInverters.size(); ++i) {
        if (m_userInverters[i].toObject().value(QStringLiteral("id")).toString() == id) {
            idx = i;
            break;
        }
    }
    if (idx >= 0)
        m_userInverters.replace(idx, o);
    else
        m_userInverters.prepend(o);
    writeArray(invertersPath(), m_userInverters);
    emit invertersChanged();
    return id;
}

bool CatalogStore::removeInverter(const QString& id)
{
    if (isCatalogId(id))
        return false;
    for (int i = 0; i < m_userInverters.size(); ++i) {
        if (m_userInverters[i].toObject().value(QStringLiteral("id")).toString() == id) {
            m_userInverters.removeAt(i);
            writeArray(invertersPath(), m_userInverters);
            emit invertersChanged();
            return true;
        }
    }
    return false;
}

QVariantMap CatalogStore::getPanel(const QString& id) const
{
    if (id.isEmpty())
        return {};
    for (const QJsonValue& v : m_userPanels) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("id")).toString() == id)
            return o.toVariantMap();
    }
    for (const QJsonValue& v : m_catalogPanels) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("id")).toString() == id)
            return o.toVariantMap();
    }
    return {};
}

QVariantMap CatalogStore::getInverter(const QString& id) const
{
    if (id.isEmpty())
        return {};
    for (const QJsonValue& v : m_userInverters) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("id")).toString() == id)
            return o.toVariantMap();
    }
    for (const QJsonValue& v : m_catalogInverters) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("id")).toString() == id)
            return o.toVariantMap();
    }
    return {};
}

QVariantMap CatalogStore::getBattery(const QString& id) const
{
    if (id.isEmpty())
        return {};
    for (const QJsonValue& v : m_catalogBatteries) {
        const QJsonObject o = v.toObject();
        if (o.value(QStringLiteral("id")).toString() == id)
            return o.toVariantMap();
    }
    return {};
}

bool CatalogStore::upsertUserPanels(const QJsonArray& arr)
{
    for (const QJsonValue& v : arr) {
        if (!v.isObject())
            continue;
        QJsonObject o = normalizePanel(v.toObject());
        QString id = o.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || id.startsWith(QLatin1String("rexel_")))
            continue;
        o.remove(QStringLiteral("source"));
        int idx = -1;
        for (int i = 0; i < m_userPanels.size(); ++i) {
            if (m_userPanels[i].toObject().value(QStringLiteral("id")).toString() == id) {
                idx = i;
                break;
            }
        }
        if (idx >= 0)
            m_userPanels.replace(idx, o);
        else
            m_userPanels.prepend(o);
    }
    writeArray(panelsPath(), m_userPanels);
    emit panelsChanged();
    return true;
}

bool CatalogStore::upsertUserInverters(const QJsonArray& arr)
{
    for (const QJsonValue& v : arr) {
        if (!v.isObject())
            continue;
        QJsonObject o = normalizeInverter(v.toObject());
        QString id = o.value(QStringLiteral("id")).toString();
        if (id.isEmpty() || id.startsWith(QLatin1String("rexel_")))
            continue;
        o.remove(QStringLiteral("source"));
        int idx = -1;
        for (int i = 0; i < m_userInverters.size(); ++i) {
            if (m_userInverters[i].toObject().value(QStringLiteral("id")).toString() == id) {
                idx = i;
                break;
            }
        }
        if (idx >= 0)
            m_userInverters.replace(idx, o);
        else
            m_userInverters.prepend(o);
    }
    writeArray(invertersPath(), m_userInverters);
    emit invertersChanged();
    return true;
}

} // namespace ose
