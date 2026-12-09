#include "pdf_export.h"

#include "core/year_pv.h"
#include "core/finance.h"
#include "core/constants.h"
#include "core/project_pipeline.h"
#include "core/site_shade.h"

#include <QDate>
#include <QDateTime>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFutureWatcher>
#include <QThreadPool>
#include <QtConcurrentRun>
#include <QFont>
#include <QHash>
#include <QImage>
#include <QLocale>
#include <QMetaType>
#include <QPageSize>
#include <QPainter>
#include <QPainterPath>
#include <QPair>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QProcess>
#include <QTemporaryDir>
#include <QDebug>
#include <QTextLayout>
#include <QTextOption>
#include <QUrl>
#include <QUuid>
#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>

#ifdef OSE_HAS_QPDFDOCUMENT
#  include <QPdfDocument>
#endif

// Une ressource compilée dans une bibliothèque statique doit être liée explicitement.
static void initNativeAssets()
{
    static const bool initialized = []() {
        Q_INIT_RESOURCE(native_assets);
        return true;
    }();
    Q_UNUSED(initialized);
}

namespace ose {
namespace {

const QColor kPrimary(0x1a, 0x6b, 0x3c);
const QColor kAccent(0xf5, 0xa6, 0x23);
const QColor kText(0x1a, 0x2e, 0x23);
const QColor kMuted(0x4d, 0x5f, 0x56);
const QColor kLine(0xd0, 0xdb, 0xd5);
const QColor kHeaderBg(0xe9, 0xf3, 0xed);
// Style rapport type PVsyst (technique, dense)
const QColor kPvNavy(0x1e, 0x3a, 0x5f);
const QColor kPvBlue(0x2c, 0x5f, 0x8a);
const QColor kPvRow(0xf4, 0xf7, 0xfa);
const QColor kPvLoss(0xa9, 0x32, 0x26);
const QColor kPvBar(0x3d, 0x7e, 0xa6);

// La phase est facultative dans les anciens projets et lors de certains recalculs.
// Ne pas transformer une absence en confirmation implicite.
QString sizingPhaseNotice(const QVariantMap& root)
{
    const QString phase = root.value(QStringLiteral("phase")).toString();
    if (phase == QLatin1String("estimate"))
        return QStringLiteral("Dimensionnement en phase d'estimation : suggestion non confirmée dans l'application ; les résultats associés restent provisoires.");
    if (phase == QLatin1String("confirm"))
        return QStringLiteral("Dimensionnement confirmé dans l'application ; cette indication ne vaut pas validation technique du projet.");
    return QStringLiteral("Phase du dimensionnement non enregistrée ou non reconnue : son caractère estimé ou confirmé ne peut pas être vérifié.");
}

// Vérifie la structure et les totaux, sans prétendre établir la provenance du calcul.
[[maybe_unused]] bool reportBalancesCoherent(const QVariantMap& balances, const QVariantMap& form)
{
    const QVariantList months = balances.value(QStringLiteral("balancesMonthly")).toList();
    const QVariantMap kpi = balances.value(QStringLiteral("kpi")).toMap();
    if (!balances.contains(QStringLiteral("studyBalances")) || months.size() != 12)
        return false;
    auto number = [](const QVariantMap& map, const char* key, double* out) {
        bool ok = false;
        const QVariant v = map.value(QString::fromLatin1(key));
        *out = v.toDouble(&ok);
        return v.isValid() && !v.isNull() && ok && std::isfinite(*out);
    };
    double sum = 0, sumGlobHor = 0, sumDiffHor = 0, sumGlobInc = 0, sumTemp = 0;
    for (int i = 0; i < months.size(); ++i) {
        const QVariantMap row = months[i].toMap();
        bool monthOk = false;
        const int month = row.value(QStringLiteral("month")).toInt(&monthOk);
        if (!monthOk || month != i + 1 || row.value(QStringLiteral("name")).toString().trimmed().isEmpty())
            return false;
        for (const char* key : {"E_Grid", "PR", "GlobHor", "DiffHor", "GlobInc", "T_Amb"}) {
            double v = 0;
            if (!number(row, key, &v) || (v < 0 && qstrcmp(key, "T_Amb") != 0))
                return false;
            if (qstrcmp(key, "E_Grid") == 0) sum += v;
            else if (qstrcmp(key, "GlobHor") == 0) sumGlobHor += v;
            else if (qstrcmp(key, "DiffHor") == 0) sumDiffHor += v;
            else if (qstrcmp(key, "GlobInc") == 0) sumGlobInc += v;
            else if (qstrcmp(key, "T_Amb") == 0) sumTemp += v;
        }
    }
    double annual = 0;
    if (!number(kpi, "E_Grid_y", &annual) || annual < 0 || std::abs(sum - annual) > 1.1)
        return false; // 12 arrondis au dixième et un total arrondi à l'unité.
    // Les indicateurs optionnels, s'ils existent, doivent correspondre aux lignes
    // mensuelles arrondies. Une absence reste affichée « non renseigné ».
    const auto matchesOptional = [&](const char* key, double expected, double tolerance) {
        double actual = 0;
        return !kpi.contains(QString::fromLatin1(key))
            || (number(kpi, key, &actual) && std::abs(actual - expected) <= tolerance);
    };
    if (!matchesOptional("GlobHor_y", sumGlobHor, 0.71)
        || !matchesOptional("DiffHor_y", sumDiffHor, 0.71)
        || !matchesOptional("GlobInc_y", sumGlobInc, 0.71)
        || !matchesOptional("T_Amb_avg", sumTemp / 12.0, 0.11))
        return false;
    for (const QVariant& item : balances.value(QStringLiteral("lossDiagram")).toList()) {
        const QVariantMap node = item.toMap();
        const QString id = node.value(QStringLiteral("id")).toString();
        if (id == QLatin1String("E_Grid") || id == QLatin1String("StudyAC")) {
            double energy = 0;
            if (!number(node, "energy", &energy) || energy < 0 || std::abs(energy - annual) > 0.61)
                return false;
        }
    }
    double peak = 0, formPeak = 0;
    if (!number(kpi, "Ppeak", &peak) || peak < 0
        || (number(form, "Ppeak", &formPeak) && std::abs(peak - formPeak) > 0.01))
        return false;
    const QVariantMap basis = balances.value(QStringLiteral("prBasis")).toMap();
    const auto prMatches = [&](double energy, double irradiation, double energyErr, double irradiationErr) {
        const double lower = peak > 0 && irradiation + irradiationErr > 0
            ? std::max(0.0, energy - energyErr) / (peak * (irradiation + irradiationErr)) : 0;
        const double upper = peak <= 0 ? 0 : (irradiation > irradiationErr
            ? (energy + energyErr) / (peak * (irradiation - irradiationErr))
            : (irradiationErr > 0 ? std::numeric_limits<double>::infinity() : 0));
        double pct = 0, ratio = 0;
        const auto check = [&](double v) { return v >= lower - 0.000501 && v <= upper + 0.000501; };
        return number(kpi, "PR_pct", &pct) && pct >= 0 && check(pct / 100)
            && (!kpi.contains(QStringLiteral("PR")) || (number(kpi, "PR", &ratio)
                && std::abs(ratio - pct / 100) < 1e-6));
    };
    if (basis.isEmpty())
        return prMatches(annual, sumGlobInc, 0.500001, 0.600001);
    double exactEnergy = 0, irradiation = 0, exactPeak = 0;
    return number(basis, "energy", &exactEnergy) && exactEnergy >= 0
        && number(basis, "irradiation", &irradiation) && irradiation >= 0
        && number(basis, "power", &exactPeak) && exactPeak == peak
        && std::abs(exactEnergy - annual) <= 0.500001
        && std::abs(irradiation - sumGlobInc) <= 0.600001
        && prMatches(exactEnergy, irradiation, 0, 0);
}

QLocale fr() { return QLocale(QLocale::French, QLocale::France); }

QString num(double v, int d = 0)
{
    return fr().toString(v, 'f', d);
}

QString docsDir()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::DocumentsLocation)
                        + QStringLiteral("/OpenSolarEnergy");
    QDir().mkpath(dir);
    return dir;
}

QString clientName(const QVariantMap& project)
{
    const QVariant c = project.value(QStringLiteral("client"));
    if (c.typeId() == QMetaType::QVariantMap) {
        const QString n = c.toMap().value(QStringLiteral("name")).toString();
        if (!n.isEmpty())
            return n;
    }
    return c.toString();
}

QVariantMap clientMap(const QVariantMap& project)
{
    const QVariant c = project.value(QStringLiteral("client"));
    if (c.typeId() == QMetaType::QVariantMap)
        return c.toMap();
    QVariantMap m;
    if (c.typeId() == QMetaType::QString)
        m.insert(QStringLiteral("name"), c.toString());
    return m;
}

QString installLabel(const QString& t)
{
    if (t == QLatin1String("hybrid"))
        return QStringLiteral("Hybride (réseau + batterie)");
    if (t == QLatin1String("offgrid"))
        return QStringLiteral("Autonome hors réseau");
    return QStringLiteral("Raccordé au réseau");
}

struct PdfCtx {
    QPdfWriter* writer = nullptr;
    QPainter* p = nullptr;
    int margin = 48;
    int y = 48;
    int pageW = 0;
    int pageH = 0;
    int contentW = 0;
    std::function<void()> beforeNewPage;

    void begin(QPdfWriter* w, QPainter* painter)
    {
        writer = w;
        p = painter;
        pageW = writer->width();
        pageH = writer->height();
        contentW = pageW - 2 * margin;
        y = margin;
    }

    void newPage()
    {
        if (beforeNewPage)
            beforeNewPage();
        writer->newPage();
        y = margin;
    }

    void ensure(int need)
    {
        if (y + need > pageH - margin)
            newPage();
    }

    void setFont(int pt, bool bold = false)
    {
        QFont f = p->font();
        // Liberation / DejaVu si dispo (Linux) — sinon Qt choisit un sans correct
        f.setFamilies({QStringLiteral("Liberation Sans"), QStringLiteral("DejaVu Sans"),
                       QStringLiteral("Sans Serif")});
        f.setPointSize(pt);
        f.setBold(bold);
        p->setFont(f);
    }

    void drawText(int x, const QString& t, const QColor& c = kText)
    {
        p->setPen(c);
        p->drawText(x, y, t);
    }

    int textHeight() const { return p->fontMetrics().height(); }

    void para(const QString& t, int pt = 9, const QColor& c = kText, int maxW = -1)
    {
        setFont(pt);
        p->setPen(c);
        const int w = maxW > 0 ? maxW : contentW;
        const QRect r(margin, y, w, 400);
        const QRect br = p->boundingRect(r, Qt::TextWordWrap, t);
        ensure(br.height() + 4);
        p->drawText(QRect(margin, y, w, br.height()), Qt::TextWordWrap, t);
        y += br.height() + 6;
    }

    void h1(const QString& t)
    {
        ensure(36);
        setFont(16, true);
        p->setPen(kPrimary);
        p->drawText(margin, y + 16, t);
        y += 28;
        p->setPen(QPen(kPrimary, 2));
        p->drawLine(margin, y, margin + contentW, y);
        y += 14;
    }

    void h2(const QString& t)
    {
        ensure(30);
        setFont(12, true);
        p->setPen(kPrimary);
        p->drawText(margin, y + 12, t);
        y += 20;
        p->setPen(QPen(kLine, 1));
        p->drawLine(margin, y, margin + contentW, y);
        y += 10;
    }

    void kv(const QString& k, const QString& v)
    {
        ensure(16);
        setFont(9);
        p->setPen(kMuted);
        p->drawText(margin, y, k);
        p->setPen(kText);
        setFont(9, true);
        p->drawText(margin + contentW / 2, y, v);
        y += 15;
    }

    void boxHeader(const QString& title, int x, int w)
    {
        p->fillRect(QRect(x, y, w, 18), kHeaderBg);
        p->setPen(kLine);
        p->drawRect(QRect(x, y, w, 18));
        setFont(8, true);
        p->setPen(kPrimary);
        p->drawText(x + 6, y + 13, title);
    }
};

void drawFooter(PdfCtx& c, const QString& label, int pageNo)
{
    c.setFont(7);
    c.p->setPen(kMuted);
    const QString left = QStringLiteral("Open Solar Energy — %1").arg(label);
    const QString right = QStringLiteral("Page %1").arg(pageNo);
    c.p->drawText(c.margin, c.pageH - 22, left);
    const int rw = c.p->fontMetrics().horizontalAdvance(right);
    c.p->drawText(c.pageW - c.margin - rw, c.pageH - 22, right);
}

QString makeRef()
{
    return QStringLiteral("RAP-%1-%2")
        .arg(QDate::currentDate().toString(QStringLiteral("yyMM")))
        .arg(QString::number(QDateTime::currentMSecsSinceEpoch() % 100000, 36).toUpper());
}

QString frLossLabel(const QString& id, const QString& fallback)
{
    static const QHash<QString, QString> map{
        {QStringLiteral("GlobHor"), QStringLiteral("Irradiation globale horizontale")},
        {QStringLiteral("GlobInc"), QStringLiteral("Irradiation globale plan collecteur")},
        {QStringLiteral("Shade"), QStringLiteral("Ombrages proches / lointains")},
        {QStringLiteral("Soiling"), QStringLiteral("Salissure (soiling)")},
        {QStringLiteral("IAM"), QStringLiteral("Facteur IAM")},
        {QStringLiteral("EArrNom"), QStringLiteral("Énergie nominale champ (STC)")},
        {QStringLiteral("IrrLoss"), QStringLiteral("Pertes bas flux")},
        {QStringLiteral("TempLoss"), QStringLiteral("Pertes température")},
        {QStringLiteral("ModQual"), QStringLiteral("Qualité modules")},
        {QStringLiteral("LID"), QStringLiteral("Pertes LID")},
        {QStringLiteral("Mismatch"), QStringLiteral("Mismatch modules / strings")},
        {QStringLiteral("OhmDC"), QStringLiteral("Pertes ohmiques DC")},
        {QStringLiteral("Other"), QStringLiteral("Autres pertes champ")},
        {QStringLiteral("EArrMPP"), QStringLiteral("Énergie virtuelle MPP")},
        {QStringLiteral("EffectiveArray"), QStringLiteral("Énergie effective avant onduleur")},
        {QStringLiteral("StudyInv"), QStringLiteral("Onduleur : rendement et écrêtage")},
        {QStringLiteral("StudyAC"), QStringLiteral("Énergie AC disponible")},
        {QStringLiteral("Inv"), QStringLiteral("Pertes onduleur (η)")},
        {QStringLiteral("OhmAC"), QStringLiteral("Pertes ohmiques AC")},
        {QStringLiteral("Availability"), QStringLiteral("Pertes de disponibilité")},
        {QStringLiteral("E_Grid"), QStringLiteral("Énergie AC disponible (écrêtage non simulé)")},
    };
    return map.value(id, fallback);
}

void drawPvBand(PdfCtx& c, const QString& title, const QString& right = {})
{
    c.p->fillRect(QRect(0, 0, c.pageW, 44), kPvNavy);
    c.setFont(10, true);
    c.p->setPen(Qt::white);
    c.p->drawText(c.margin, 28, title);
    if (!right.isEmpty()) {
        c.setFont(7);
        const int rw = c.p->fontMetrics().horizontalAdvance(right);
        c.p->drawText(c.pageW - c.margin - rw, 28, right);
    }
    c.y = 58;
}

void drawPvH1(PdfCtx& c, const QString& t)
{
    c.ensure(34);
    c.setFont(13, true);
    c.p->setPen(kPvNavy);
    c.p->drawText(c.margin, c.y + 14, t);
    c.y += 20;
    c.p->setPen(QPen(kPvBlue, 1.8));
    c.p->drawLine(c.margin, c.y, c.margin + c.contentW, c.y);
    c.y += 12;
}

void drawPvH2(PdfCtx& c, const QString& t)
{
    c.ensure(32);
    c.setFont(10, true);
    c.p->setPen(kPvBlue);
    c.p->drawText(c.margin, c.y + 10, t);
    c.y += 24;
}

void drawKvGrid(PdfCtx& c, const QList<QPair<QString, QString>>& rows, int cols = 2)
{
    const int colW = c.contentW / std::max(1, cols);
    const int halfW = colW / 2 - 8;
    for (int i = 0; i < rows.size(); ++i) {
        const int col = i % cols;
        if (col == 0)
            c.ensure(17);
        const int x = c.margin + col * colW;
        c.setFont(7);
        c.p->setPen(kMuted);
        const QFontMetrics lm(c.p->fontMetrics());
        c.p->drawText(QRect(x, c.y - 8, halfW, 16), Qt::AlignLeft | Qt::AlignVCenter,
                      lm.elidedText(rows[i].first, Qt::ElideRight, halfW));
        c.setFont(8, true);
        c.p->setPen(kText);
        const QFontMetrics vm(c.p->fontMetrics());
        c.p->drawText(QRect(x + colW / 2, c.y - 8, halfW, 16),
                      Qt::AlignRight | Qt::AlignVCenter,
                      vm.elidedText(rows[i].second, Qt::ElideRight, halfW));
        if (col == cols - 1 || i == rows.size() - 1)
            c.y += 17;
    }
}

void drawBalancesTable(PdfCtx& c, const QVariantList& months, const QVariantMap& kpi)
{
    if (months.isEmpty())
        return;
    drawPvH2(c, QStringLiteral("Bilans mensuels et résultats"));
    c.ensure(18);
    // Colonnes proportionnelles (contenu dense façon PVsyst)
    const double fracs[] = {0.09, 0.11, 0.11, 0.09, 0.11, 0.11, 0.13, 0.13, 0.12};
    int xs[9];
    int acc = c.margin;
    for (int i = 0; i < 9; ++i) {
        xs[i] = acc;
        acc += int(c.contentW * fracs[i]);
    }
    const char* hdrs[] = {"", "GlobHor", "DiffHor", "TAmb", "GlobInc", "GlobEff",
                          "EArray", "E_Grid", "PR"};
    const int rowH = 12;
    c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH + 2), kPvNavy);
    c.setFont(6, true);
    c.p->setPen(Qt::white);
    for (int i = 0; i < 9; ++i)
        c.p->drawText(xs[i] + 2, c.y + 10, QString::fromUtf8(hdrs[i]));
    c.y += rowH + 2;

    auto cell = [&](int i, const QString& t, bool bold = false) {
        c.setFont(6, bold);
        c.p->setPen(kText);
        c.p->drawText(xs[i] + 2, c.y + 9, t);
    };

    for (int m = 0; m < months.size() && m < 12; ++m) {
        c.ensure(rowH);
        if (m % 2 == 0)
            c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH), kPvRow);
        const QVariantMap row = months[m].toMap();
        cell(0, row.value(QStringLiteral("name")).toString().left(3));
        cell(1, num(row.value(QStringLiteral("GlobHor")).toDouble(), 1));
        cell(2, num(row.value(QStringLiteral("DiffHor")).toDouble(), 1));
        cell(3, num(row.value(QStringLiteral("T_Amb")).toDouble(), 1));
        cell(4, num(row.value(QStringLiteral("GlobInc")).toDouble(), 1));
        cell(5, num(row.value(QStringLiteral("GlobEff")).toDouble(), 1));
        cell(6, num(row.value(QStringLiteral("EArray")).toDouble(), 0));
        cell(7, num(row.value(QStringLiteral("E_Grid")).toDouble(), 0));
        cell(8, num(row.value(QStringLiteral("PR")).toDouble(), 3));
        c.y += rowH;
    }
    c.ensure(rowH + 4);
    c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH), QColor(0xe0, 0xe8, 0xf0));
    cell(0, QStringLiteral("Année"), true);
    cell(1, num(kpi.value(QStringLiteral("GlobHor_y")).toDouble(), 0), true);
    cell(2, num(kpi.value(QStringLiteral("DiffHor_y")).toDouble(), 0), true);
    cell(3, num(kpi.value(QStringLiteral("T_Amb_avg")).toDouble(), 1), true);
    cell(4, num(kpi.value(QStringLiteral("GlobInc_y")).toDouble(), 0), true);
    cell(5, num(kpi.value(QStringLiteral("GlobEff_y")).toDouble(), 0), true);
    cell(6, num(kpi.value(QStringLiteral("EArray_y")).toDouble(), 0), true);
    cell(7, num(kpi.value(QStringLiteral("E_Grid_y")).toDouble(), 0), true);
    cell(8, num(kpi.value(QStringLiteral("PR")).toDouble(), 3), true);
    c.y += rowH + 8;
    c.setFont(6);
    c.p->setPen(kMuted);
    c.p->drawText(c.margin, c.y,
                  QStringLiteral("Unités : Glob* / DiffHor en kWh/m² ; TAmb °C ; EArray / E_Grid en kWh ; PR = E_Grid / (GlobInc × Pnom)"));
    c.y += 12;
}

void drawNormalizedYields(PdfCtx& c, const QVariantMap& kpi)
{
    const double Yr = kpi.value(QStringLiteral("Yr_d")).toDouble();
    const double Ya = kpi.value(QStringLiteral("Ya_d")).toDouble();
    const double Yf = kpi.value(QStringLiteral("Yf_d")).toDouble();
    const double Lc = kpi.value(QStringLiteral("Lc_d")).toDouble();
    const double Ls = kpi.value(QStringLiteral("Ls_d")).toDouble();
    if (Yr <= 0 && Yf <= 0)
        return;
    drawPvH2(c, QStringLiteral("Indices de performance normalisés (IEC 61724)"));
    c.ensure(110);
    const double vmax = std::max({Yr, Ya, Yf, 0.1});
    const int chartH = 70;
    const int baseY = c.y + chartH;
    const int barW = 48;
    const int gap = 36;
    const int startX = c.margin + 40;
    struct Bar {
        QString label;
        double v;
        QColor col;
    };
    const Bar bars[] = {{QStringLiteral("Yr"), Yr, kPvNavy},
                        {QStringLiteral("Ya"), Ya, kPvBlue},
                        {QStringLiteral("Yf"), Yf, kPvBar}};
    for (int i = 0; i < 3; ++i) {
        const int bh = int(std::round(bars[i].v / vmax * chartH));
        const int x = startX + i * (barW + gap);
        c.p->fillRect(QRect(x, baseY - bh, barW, bh), bars[i].col);
        c.setFont(7, true);
        c.p->setPen(kText);
        c.p->drawText(x, baseY + 12, bars[i].label);
        c.setFont(7);
        c.p->setPen(kMuted);
        c.p->drawText(x, baseY + 24, num(bars[i].v, 2));
    }
    c.y = baseY + 36;
    drawKvGrid(c,
               {{QStringLiteral("Yr (référence)"), QStringLiteral("%1 kWh/kWc/j").arg(num(Yr, 2))},
                {QStringLiteral("Ya (champ)"), QStringLiteral("%1 kWh/kWc/j").arg(num(Ya, 2))},
                {QStringLiteral("Yf (final)"), QStringLiteral("%1 kWh/kWc/j").arg(num(Yf, 2))},
                {QStringLiteral("Lc = Yr−Ya"), QStringLiteral("%1").arg(num(Lc, 2))},
                {QStringLiteral("Ls = Ya−Yf"), QStringLiteral("%1").arg(num(Ls, 2))},
                {QStringLiteral("PR = Yf/Yr"),
                 QStringLiteral("%1 %").arg(num(kpi.value(QStringLiteral("PR_pct")).toDouble(), 1))}},
               2);
}

void drawLossDiagramVisual(PdfCtx& c, const QVariantList& lossDiag)
{
    if (lossDiag.isEmpty())
        return;
    c.para(QStringLiteral("Chaîne énergétique (pourcentages relatifs à l’étape précédente) — style PVsyst."),
           7, kMuted);

    double eMax = 1;
    for (const QVariant& v : lossDiag) {
        const QVariantMap n = v.toMap();
        if (n.value(QStringLiteral("unit")).toString() == QLatin1String("kWh"))
            eMax = std::max(eMax, n.value(QStringLiteral("energy")).toDouble());
    }

    const int barMaxW = int(c.contentW * 0.42);
    const int labelX = c.margin;
    const int barX = c.margin + int(c.contentW * 0.48);
    const int pctX = c.margin + int(c.contentW * 0.92);

    for (const QVariant& v : lossDiag) {
        const QVariantMap n = v.toMap();
        c.ensure(16);
        const QString id = n.value(QStringLiteral("id")).toString();
        const QString label = frLossLabel(id, n.value(QStringLiteral("label")).toString());
        const double energy = n.value(QStringLiteral("energy")).toDouble();
        const QString unit = n.value(QStringLiteral("unit")).toString();
        const double d = n.value(QStringLiteral("deltaPct")).toDouble();
        const bool isLoss = n.value(QStringLiteral("isLoss")).toBool();
        const bool isKwh = unit == QLatin1String("kWh");

        c.setFont(6);
        c.p->setPen(kText);
        const QString left = QStringLiteral("%1  %2 %3")
                                 .arg(label.left(42))
                                 .arg(num(energy, isKwh ? 0 : 1))
                                 .arg(unit);
        c.p->drawText(QRect(labelX, c.y, barX - labelX - 6, 12),
                      Qt::AlignLeft | Qt::AlignVCenter | Qt::TextSingleLine, left);

        if (isKwh) {
            const int bw = int(std::round(energy / eMax * barMaxW));
            c.p->fillRect(QRect(barX, c.y + 2, std::max(2, bw), 9),
                          isLoss ? QColor(0xc0, 0x70, 0x60) : kPvBar);
        }

        if (std::abs(d) > 1e-6) {
            c.setFont(6, true);
            c.p->setPen(isLoss && d < 0 ? kPvLoss : kPvNavy);
            const QString dp = (d >= 0 ? QStringLiteral("+") : QString()) + num(d, 1)
                               + QStringLiteral("%");
            c.p->drawText(pctX + 4, c.y + 10, dp);
        }
        c.y += 14;
    }
    c.y += 4;
}

void drawMonthlyBarsDual(PdfCtx& c, const QVariantList& balMonths, const QVariantList& monthlyKwh)
{
    if (balMonths.isEmpty())
        return;
    drawPvH2(c, QStringLiteral("Production mensuelle E_Grid"));
    c.ensure(100);
    double vmax = 1;
    for (const QVariant& v : balMonths)
        vmax = std::max(vmax, v.toMap().value(QStringLiteral("E_Grid")).toDouble());
    for (const QVariant& v : monthlyKwh)
        vmax = std::max(vmax, v.toDouble());
    const int chartH = 72;
    const int baseY = c.y + chartH;
    const int slot = std::max(12, c.contentW / 13);
    const int barW = std::max(5, slot / 2 - 2);
    // Axe Y : graduation minimale (0 → max)
    c.p->setPen(QPen(kLine, 1));
    c.p->drawLine(c.margin - 1, c.y, c.margin - 1, baseY);
    c.p->drawLine(c.margin - 1, baseY, c.margin + c.contentW, baseY);
    c.setFont(5);
    c.p->setPen(kMuted);
    c.p->drawText(QRect(c.margin - 34, c.y - 4, 30, 8), Qt::AlignRight, num(vmax, 0));
    c.p->drawText(QRect(c.margin - 34, baseY - 4, 30, 8), Qt::AlignRight, QStringLiteral("0"));
    for (int i = 0; i < balMonths.size() && i < 12; ++i) {
        const double e = balMonths[i].toMap().value(QStringLiteral("E_Grid")).toDouble();
        const int bh = int(std::round(e / vmax * chartH));
        const int x = c.margin + i * slot;
        c.p->fillRect(QRect(x, baseY - bh, barW, bh), kPvBar);
        if (i < monthlyKwh.size()) {
            const double load = monthlyKwh[i].toDouble();
            const int lh = int(std::round(load / vmax * chartH));
            c.p->fillRect(QRect(x + barW + 1, baseY - lh, barW, lh), QColor(0x90, 0xa8, 0x90));
        }
        c.setFont(5);
        c.p->setPen(kMuted);
        c.p->drawText(x, baseY + 10,
                      balMonths[i].toMap().value(QStringLiteral("name")).toString().left(3));
    }
    c.y = baseY + 18;
    c.setFont(6);
    c.p->setPen(kPvBar);
    c.p->drawText(c.margin, c.y, QStringLiteral("■ E_Grid"));
    c.p->setPen(QColor(0x90, 0xa8, 0x90));
    c.p->drawText(c.margin + 70, c.y, QStringLiteral("■ Consommation"));
    c.y += 14;
}

/** Accepte le format client (aplati) ou le JSON brut PVcalc (inputs/outputs). */
QVariantMap normalizePvgisPvcalc(const QVariantMap& raw)
{
    if (raw.value(QStringLiteral("ok")).toBool() && raw.contains(QStringLiteral("E_y")))
        return raw;
    if (raw.contains(QStringLiteral("E_y")) && raw.contains(QStringLiteral("monthly")))
        return raw;

    const QVariantMap inputs = raw.value(QStringLiteral("inputs")).toMap();
    const QVariantMap outputs = raw.value(QStringLiteral("outputs")).toMap();
    if (outputs.isEmpty())
        return raw;

    QVariantMap totals = outputs.value(QStringLiteral("totals")).toMap();
    if (totals.contains(QStringLiteral("fixed")))
        totals = totals.value(QStringLiteral("fixed")).toMap();

    QVariantList monthlySrc;
    const QVariant monthlyVal = outputs.value(QStringLiteral("monthly"));
    if (monthlyVal.typeId() == QMetaType::QVariantMap) {
        const QVariant fixed = monthlyVal.toMap().value(QStringLiteral("fixed"));
        if (fixed.typeId() == QMetaType::QVariantList)
            monthlySrc = fixed.toList();
    } else if (monthlyVal.typeId() == QMetaType::QVariantList) {
        monthlySrc = monthlyVal.toList();
    }

    static const char* months[] = {"Jan", "Fév", "Mar", "Avr", "Mai", "Jun",
                                   "Jul", "Aoû", "Sep", "Oct", "Nov", "Déc"};
    QVariantList monthly;
    for (int i = 0; i < monthlySrc.size(); ++i) {
        const QVariantMap row = monthlySrc[i].toMap();
        const int month = row.value(QStringLiteral("month"), i + 1).toInt();
        monthly.append(QVariantMap{
            {QStringLiteral("month"), month},
            {QStringLiteral("name"), QString::fromUtf8(months[std::clamp(month - 1, 0, 11)])},
            {QStringLiteral("E_d"), row.value(QStringLiteral("E_d")).toDouble()},
            {QStringLiteral("E_m"), row.value(QStringLiteral("E_m")).toDouble()},
            {QStringLiteral("H_i_d"),
             row.value(QStringLiteral("H_i_d"), row.value(QStringLiteral("H(i)_d"))).toDouble()},
            {QStringLiteral("H_i_m"),
             row.value(QStringLiteral("H_i_m"), row.value(QStringLiteral("H(i)_m"))).toDouble()},
            {QStringLiteral("SD_m"), row.value(QStringLiteral("SD_m")).toDouble()},
        });
    }

    const QVariantMap loc = inputs.value(QStringLiteral("location")).toMap();
    const QVariantMap meteo = inputs.value(QStringLiteral("meteo_data")).toMap();
    const QVariantMap mount = inputs.value(QStringLiteral("mounting_system")).toMap()
                                  .value(QStringLiteral("fixed")).toMap();
    const QVariantMap mod = inputs.value(QStringLiteral("pv_module")).toMap();
    const double eY = totals.value(QStringLiteral("E_y")).toDouble();

    return {
        {QStringLiteral("ok"), eY > 0},
        {QStringLiteral("E_y"), eY},
        {QStringLiteral("E_d"), totals.value(QStringLiteral("E_d")).toDouble()},
        {QStringLiteral("E_m"), totals.value(QStringLiteral("E_m")).toDouble()},
        {QStringLiteral("H_i_y"),
         totals.value(QStringLiteral("H_i_y"), totals.value(QStringLiteral("H(i)_y"))).toDouble()},
        {QStringLiteral("H_i_d"),
         totals.value(QStringLiteral("H_i_d"), totals.value(QStringLiteral("H(i)_d"))).toDouble()},
        {QStringLiteral("H_i_m"),
         totals.value(QStringLiteral("H_i_m"), totals.value(QStringLiteral("H(i)_m"))).toDouble()},
        {QStringLiteral("SD_y"), totals.value(QStringLiteral("SD_y")).toDouble()},
        {QStringLiteral("SD_m"), totals.value(QStringLiteral("SD_m")).toDouble()},
        {QStringLiteral("l_aoi"), totals.value(QStringLiteral("l_aoi")).toDouble()},
        {QStringLiteral("l_spec"), totals.value(QStringLiteral("l_spec"))},
        {QStringLiteral("l_tg"), totals.value(QStringLiteral("l_tg")).toDouble()},
        {QStringLiteral("l_total"), totals.value(QStringLiteral("l_total")).toDouble()},
        {QStringLiteral("peakpower"), mod.value(QStringLiteral("peak_power")).toDouble()},
        {QStringLiteral("tilt"), mount.value(QStringLiteral("slope")).toMap()
                                     .value(QStringLiteral("value")).toDouble()},
        {QStringLiteral("azimuth"), mount.value(QStringLiteral("azimuth")).toMap()
                                        .value(QStringLiteral("value")).toDouble()},
        {QStringLiteral("loss"), mod.value(QStringLiteral("system_loss")).toDouble()},
        {QStringLiteral("monthly"), monthly},
        {QStringLiteral("elevation"), loc.value(QStringLiteral("elevation")).toDouble()},
        {QStringLiteral("radiation_db"), meteo.value(QStringLiteral("radiation_db")).toString()},
        {QStringLiteral("meteo_db"), meteo.value(QStringLiteral("meteo_db")).toString()},
        {QStringLiteral("year_min"), meteo.value(QStringLiteral("year_min")).toInt()},
        {QStringLiteral("year_max"), meteo.value(QStringLiteral("year_max")).toInt()},
        {QStringLiteral("use_horizon"), meteo.value(QStringLiteral("use_horizon")).toBool()},
        {QStringLiteral("horizon_db"), meteo.value(QStringLiteral("horizon_db")).toString()},
        {QStringLiteral("mounting"),
         mount.value(QStringLiteral("type")).toString().isEmpty()
             ? QStringLiteral("free-standing")
             : mount.value(QStringLiteral("type")).toString()},
        {QStringLiteral("tech"), mod.value(QStringLiteral("technology")).toString()},
        {QStringLiteral("source"), QStringLiteral("pvgis-pvcalc")},
    };
}

void drawPvgisMonthlyTable(PdfCtx& c, const QVariantList& months, const QVariantMap& totals)
{
    if (months.isEmpty())
        return;
    drawPvH2(c, QStringLiteral("Production mensuelle (PVGIS PVcalc)"));
    c.ensure(20);
    const double fracs[] = {0.10, 0.14, 0.16, 0.16, 0.18, 0.14, 0.12};
    int xs[7];
    int acc = c.margin;
    for (int i = 0; i < 7; ++i) {
        xs[i] = acc;
        acc += int(c.contentW * fracs[i]);
    }
    const char* hdrs[] = {"Mois", "E_d", "E_m", "H(i)_d", "H(i)_m", "SD_m", ""};
    const int rowH = 12;
    c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH + 2), kPvNavy);
    c.setFont(6, true);
    c.p->setPen(Qt::white);
    for (int i = 0; i < 6; ++i)
        c.p->drawText(xs[i] + 2, c.y + 10, QString::fromUtf8(hdrs[i]));
    c.y += rowH + 2;

    auto cell = [&](int i, const QString& t, bool bold = false) {
        c.setFont(6, bold);
        c.p->setPen(kText);
        c.p->drawText(xs[i] + 2, c.y + 9, t);
    };

    for (int i = 0; i < months.size() && i < 12; ++i) {
        c.ensure(rowH);
        if (i % 2 == 0)
            c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH), kPvRow);
        const QVariantMap m = months[i].toMap();
        cell(0, m.value(QStringLiteral("name")).toString().left(3));
        cell(1, num(m.value(QStringLiteral("E_d")).toDouble(), 2));
        cell(2, num(m.value(QStringLiteral("E_m")).toDouble(), 1));
        cell(3, num(m.value(QStringLiteral("H_i_d")).toDouble(), 2));
        cell(4, num(m.value(QStringLiteral("H_i_m")).toDouble(), 1));
        cell(5, num(m.value(QStringLiteral("SD_m")).toDouble(), 1));
        c.y += rowH;
    }
    c.ensure(rowH + 4);
    c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH), QColor(0xe0, 0xe8, 0xf0));
    cell(0, QStringLiteral("Année"), true);
    cell(1, num(totals.value(QStringLiteral("E_d")).toDouble(), 2), true);
    cell(2, num(totals.value(QStringLiteral("E_m"),
                             totals.value(QStringLiteral("E_y")).toDouble() / 12.0)
                    .toDouble(),
                1),
         true);
    cell(3, num(totals.value(QStringLiteral("H_i_d")).toDouble(), 2), true);
    cell(4, num(totals.value(QStringLiteral("H_i_m"),
                             totals.value(QStringLiteral("H_i_y")).toDouble() / 12.0)
                    .toDouble(),
                1),
         true);
    cell(5, num(totals.value(QStringLiteral("SD_y")).toDouble(), 1), true);
    c.y += rowH + 6;
    c.setFont(6);
    c.p->setPen(kMuted);
    c.p->drawText(c.margin, c.y,
                  QStringLiteral("E_d kWh/j · E_m kWh/mois · H(i)_* kWh/m² · SD_m / Year=SD_y (variabilité interannuelle)"));
    c.y += 12;
}

void drawSimpleMonthlyBars(PdfCtx& c, const QVariantList& months, const QString& key,
                           const QString& title, const QColor& color)
{
    if (months.isEmpty())
        return;
    drawPvH2(c, title);
    c.ensure(95);
    double vmax = 1;
    for (const QVariant& v : months)
        vmax = std::max(vmax, v.toMap().value(key).toDouble());
    const int chartH = 68;
    const int baseY = c.y + chartH;
    const int slot = std::max(14, c.contentW / 13);
    const int barW = std::max(8, slot - 4);
    for (int i = 0; i < months.size() && i < 12; ++i) {
        const double val = months[i].toMap().value(key).toDouble();
        const int bh = int(std::round(val / vmax * chartH));
        const int x = c.margin + i * slot;
        c.p->fillRect(QRect(x, baseY - bh, barW, bh), color);
        c.setFont(5);
        c.p->setPen(kMuted);
        c.p->drawText(x, baseY + 10,
                      months[i].toMap().value(QStringLiteral("name")).toString().left(3));
    }
    c.y = baseY + 16;
}

void drawOsePvgisStyleTable(PdfCtx& c, const QVariantList& balMonths, double annualPr)
{
    if (balMonths.isEmpty())
        return;
    drawPvH2(c, QStringLiteral("Production et irradiation mensuelles OSE"));
    c.para(QStringLiteral("E_m : énergie AC disponible ; H(i)_m : irradiation incidente sur le plan des modules. Les moyennes journalières ne sont pas affichées sans calendrier associé aux balances."), 7, kMuted);
    c.ensure(20);
    // Le calendrier effectif n'est pas enregistré avec les anciennes balances.
    // Ne pas inventer des moyennes journalières avec un diviseur de 365 jours.
    const double fracs[] = {0.18, 0.28, 0.36, 0.18};
    int xs[4];
    int acc = c.margin;
    for (int i = 0; i < 4; ++i) {
        xs[i] = acc;
        acc += int(c.contentW * fracs[i]);
    }
    const char* hdrs[] = {"Mois", "E_m (kWh)", "H(i)_m (kWh/m²)", "PR"};
    const int rowH = 12;
    c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH + 2), kPvNavy);
    c.setFont(6, true);
    c.p->setPen(Qt::white);
    for (int i = 0; i < 4; ++i)
        c.p->drawText(xs[i] + 2, c.y + 10, QString::fromUtf8(hdrs[i]));
    c.y += rowH + 2;

    double sumE = 0, sumHi = 0;
    for (int i = 0; i < balMonths.size() && i < 12; ++i) {
        c.ensure(rowH);
        if (i % 2 == 0)
            c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH), kPvRow);
        const QVariantMap m = balMonths[i].toMap();
        const double Em = m.value(QStringLiteral("E_Grid")).toDouble();
        const double Him = m.value(QStringLiteral("GlobInc")).toDouble();
        sumE += Em;
        sumHi += Him;
        c.setFont(6);
        c.p->setPen(kText);
        c.p->drawText(xs[0] + 2, c.y + 9, m.value(QStringLiteral("name")).toString().left(3));
        c.p->drawText(xs[1] + 2, c.y + 9, num(Em, 1));
        c.p->drawText(xs[2] + 2, c.y + 9, num(Him, 1));
        c.p->drawText(xs[3] + 2, c.y + 9, num(m.value(QStringLiteral("PR")).toDouble(), 3));
        c.y += rowH;
    }
    if (balMonths.size() == 12) {
        c.ensure(rowH + 4);
        c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH), QColor(0xe0, 0xe8, 0xf0));
        c.setFont(6, true);
        c.p->setPen(kText);
        c.p->drawText(xs[0] + 2, c.y + 9, QStringLiteral("Année"));
        c.p->drawText(xs[1] + 2, c.y + 9, num(sumE, 0));
        c.p->drawText(xs[2] + 2, c.y + 9, num(sumHi, 0));
        c.p->drawText(xs[3] + 2, c.y + 9, num(annualPr / 100.0, 3));
        c.y += rowH + 10;
    } else {
        c.para(QStringLiteral("Total annuel indisponible : balances mensuelles incomplètes."), 7, kMuted);
    }
}


// ────────────────────────────────────────────────────────────────────────
// Aides style PV*SOL : schémas et liste des pièces
// ────────────────────────────────────────────────────────────────────────

void drawArrow(QPainter* p, const QPoint& a, const QPoint& b, const QColor& col = kText)
{
    p->setPen(QPen(col, 1.4));
    p->drawLine(a, b);
    const double ang = std::atan2(b.y() - a.y(), b.x() - a.x());
    const int L = 7;
    const QPointF tip(b.x(), b.y());
    const QPointF p1 = tip - QPointF(int(L * std::cos(ang - 0.4)), int(L * std::sin(ang - 0.4)));
    const QPointF p2 = tip - QPointF(int(L * std::cos(ang + 0.4)), int(L * std::sin(ang + 0.4)));
    p->drawLine(tip, p1.toPoint());
    p->drawLine(tip, p2.toPoint());
}

int figureTop(PdfCtx& c, int boxH, const QString& caption)
{
    c.ensure(boxH + 28);
    const int top = c.y;
    c.p->save();
    c.p->fillRect(QRect(c.margin, top, c.contentW, boxH), QColor(0xf4, 0xf6, 0xf8));
    c.p->setBrush(Qt::NoBrush);
    c.p->setPen(kLine);
    c.p->drawRect(QRect(c.margin, top, c.contentW, boxH));
    c.p->restore();
    c.setFont(8);
    c.p->setPen(kMuted);
    const QString cap = QStringLiteral("Figure : %1").arg(caption);
    const int cw = c.p->fontMetrics().horizontalAdvance(cap);
    c.p->drawText(c.margin + (c.contentW - cw) / 2, top + boxH + 14, cap);
    c.y = top + boxH + 22;
    return top;
}

QRect drawBox(PdfCtx& c, int x, int y, int w, int h, const QString& label,
              const QColor& fill, const QColor& txt = Qt::white)
{
    c.p->save();
    c.p->fillRect(QRect(x, y, w, h), fill);
    c.p->setBrush(Qt::NoBrush);
    c.p->setPen(kLine);
    c.p->drawRect(QRect(x, y, w, h));
    c.setFont(7, true);
    c.p->setPen(txt);
    c.p->drawText(QRect(x, y, w, h), Qt::AlignCenter, label);
    c.p->restore();
    return QRect(x, y, w, h);
}

void drawPrincipleSchema(PdfCtx& c, bool hasBattery, const QString& destLabel)
{
    const int boxH = 200;
    const int top = figureTop(c, boxH, QStringLiteral("Schéma de principe"));
    const int inset = 24;
    const int gap = 30;
    const int n = 3;
    const int boxW = (c.contentW - 2 * inset - (n - 1) * gap) / n;
    const int by = top + 60;
    const int bh = 46;
    const QStringList labels{QStringLiteral("Champ PV"), QStringLiteral("Onduleur"), destLabel};
    QList<QRect> boxes;
    for (int i = 0; i < n; ++i) {
        const int x = c.margin + inset + i * (boxW + gap);
        boxes.append(drawBox(c, x, by, boxW, bh, labels[i],
                             i == n - 1 ? kPvNavy : kPrimary, Qt::white));
    }
    for (int i = 0; i + 1 < n; ++i)
        drawArrow(c.p, QPoint(boxes[i].right() + 4, boxes[i].center().y()),
                  QPoint(boxes[i + 1].left() - 4, boxes[i + 1].center().y()));
    if (hasBattery) {
        const QRect& inv = boxes[1];
        const int bty = by + bh + 34;
        const int bth = 34;
        const QRect b = drawBox(c, inv.left(), bty, boxW, bth, QStringLiteral("Batterie"),
                                kAccent, kPvNavy);
        drawArrow(c.p, QPoint(inv.center().x(), inv.bottom() + 2),
                  QPoint(inv.center().x(), b.top() - 2));
    }
}

void drawOverviewFigure(PdfCtx& c, double ppeak)
{
    const double pi = 3.14159265358979323846;
    const int boxH = 150;
    const int top = figureTop(c, boxH, QStringLiteral("Aperçu du système"));
    const int x0 = c.margin + 30;
    const int w = c.contentW - 60;
    // soleil
    const int sunX = x0 + w - 70, sunY = top + 30, sunR = 16;
    c.p->setPen(QPen(kAccent, 1.6));
    c.p->setBrush(kAccent);
    c.p->drawEllipse(QPoint(sunX, sunY), sunR, sunR);
    c.p->setPen(QPen(kAccent, 1.4));
    c.p->setBrush(Qt::NoBrush);
    for (int i = 0; i < 8; ++i) {
        const double a = i * pi / 4.0;
        const QPointF p1(sunX + int((sunR + 4) * std::cos(a)), sunY + int((sunR + 4) * std::sin(a)));
        const QPointF p2(sunX + int((sunR + 9) * std::cos(a)), sunY + int((sunR + 9) * std::sin(a)));
        c.p->drawLine(p1, p2);
    }
    // maison + toit photovoltaïque
    const int hx = x0 + 30, hw = 220, hy = top + 76, hh = 46;
    const QPoint roofL(hx, hy), roofR(hx + hw, hy), roofApex(hx + hw / 2, hy - 34);
    c.p->setPen(QPen(kPvNavy, 1.4));
    c.p->setBrush(QColor(0xd8, 0xe6, 0xf0));
    c.p->drawPolygon(QPolygon({roofL, roofApex, roofR}));
    c.p->setBrush(QColor(0xf2, 0xf5, 0xf7));
    c.p->drawRect(QRect(hx, hy, hw, hh));
    c.p->setPen(QPen(QColor(0x5a, 0x7a, 0x9a), 1));
    for (int i = 1; i <= 4; ++i) {
        const int xa = hx + i * hw / 5;
        c.p->drawLine(QPoint(xa, hy - 8), QPoint(xa, hy));
    }
    c.p->drawLine(QPoint(hx + 4, hy - 26), QPoint(hx + hw - 4, hy - 26));
    c.p->drawLine(QPoint(hx + 8, hy - 18), QPoint(hx + hw - 8, hy - 18));
    c.setFont(8, true);
    c.p->setPen(kPvNavy);
    const QString cap = QStringLiteral("%1 kWc").arg(num(ppeak, 2));
    c.p->drawText(hx + hw / 2 - c.p->fontMetrics().horizontalAdvance(cap) / 2,
                  hy + hh + 16, cap);
}

void drawCircuitDiagram(PdfCtx& c, bool hasBattery, const QString& destLabel)
{
    const int boxH = 232;
    const int top = figureTop(c, boxH, QStringLiteral("Schéma de principe indicatif — non unifilaire"));
    const int boxW = int(c.contentW * 0.52);
    const int x = c.margin + (c.contentW - boxW) / 2;
    const int bh = 30;
    const int step = bh + 12;
    const int y0 = top + 16;
    const QStringList items{
        QStringLiteral("Modules PV (strings)"),
        QStringLiteral("Coffret DC — parafoudre + sectionneur"),
        QStringLiteral("Onduleur"),
        QStringLiteral("Coffret AC — disjoncteur différentiel"),
        destLabel};
    const QColor cols[] = {kPrimary, kPrimary, kPvNavy, kPrimary, kPvNavy};
    QList<QRect> boxes;
    for (int i = 0; i < items.size(); ++i) {
        const int y = y0 + i * step;
        boxes.append(drawBox(c, x, y, boxW, bh, items[i], cols[i]));
    }
    for (int i = 0; i + 1 < items.size(); ++i)
        drawArrow(c.p, QPoint(boxes[i].center().x(), boxes[i].bottom() + 2),
                  QPoint(boxes[i + 1].center().x(), boxes[i + 1].top() - 2));
    if (hasBattery) {
        const int bx = x + boxW + 28;
        const int bw = int(c.contentW * 0.22);
        const QRect inv = boxes[2];
        const QRect battery = drawBox(c, bx, inv.top(), bw, bh, QStringLiteral("Batterie"),
                                      kAccent, kPvNavy);
        c.p->setPen(QPen(kMuted, 1.2));
        c.p->drawLine(QPoint(inv.right(), inv.center().y()), QPoint(battery.left(), battery.center().y()));
    }
}

void drawPartsList(PdfCtx& c, const QVariantMap& form, int nPanels)
{
    drawPvH2(c, QStringLiteral("Matériel renseigné ou dimensionné"));
    c.para(QStringLiteral("Seul le matériel identifié est listé ; quantités estimées ou indicatives, à confirmer."), 7, kMuted);
    const double fracs[] = {0.04, 0.16, 0.18, 0.36, 0.10, 0.16};
    int xs[6];
    int acc = c.margin;
    for (int i = 0; i < 6; ++i) {
        xs[i] = acc;
        acc += int(c.contentW * fracs[i]);
    }
    const char* hdrs[] = {"#", "Type", "Fabricant", "Nom", "Qté", "Unité"};
    const int rowH = 15;
    c.ensure(rowH + 2);
    c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH + 2), kPvNavy);
    c.setFont(6, true);
    c.p->setPen(Qt::white);
    for (int i = 0; i < 6; ++i)
        c.p->drawText(xs[i] + 3, c.y + 11, QString::fromUtf8(hdrs[i]));
    c.y += rowH + 2;

    struct Part {
        QString type, mfr, name;
        int qty;
        QString unit;
    };
    QList<Part> parts;
    const QString pm = form.value(QStringLiteral("panelModel")).toString();
    const QString pmfr = form.value(QStringLiteral("panelManufacturer")).toString();
    const QString im = form.value(QStringLiteral("inverterModel")).toString();
    const QString imfr = form.value(QStringLiteral("inverterManufacturer")).toString();
    const QString bm = form.value(QStringLiteral("batteryModel")).toString();
    const QString bmfr = form.value(QStringLiteral("batteryManufacturer")).toString();
    if (!pm.isEmpty() || !pmfr.isEmpty())
        parts.append({QStringLiteral("Module PV"), pmfr, pm, nPanels, QStringLiteral("Pièce")});
    if (!im.isEmpty() || !imfr.isEmpty())
        parts.append({QStringLiteral("Onduleur"), imfr, im, 1, QStringLiteral("Pièce")});
    if (!bm.isEmpty() || !bmfr.isEmpty())
        parts.append({QStringLiteral("Batterie"), bmfr, bm, 1, QStringLiteral("Pièce")});

    int idx = 1;
    for (const Part& p : parts) {
        c.ensure(rowH + 2);
        if ((idx - 1) % 2 == 0)
            c.p->fillRect(QRect(c.margin, c.y, c.contentW, rowH + 2), kPvRow);
        auto cell = [&](int i, const QString& t) {
            const int cellX = xs[i] + 3;
            const int cellW = (i == 5 ? (c.margin + c.contentW) : xs[i + 1]) - xs[i] - 6;
            c.setFont(6, false);
            c.p->setPen(kText);
            c.p->drawText(QRect(cellX, c.y, cellW, rowH + 2),
                          Qt::AlignLeft | Qt::AlignVCenter, t);
        };
        cell(0, QString::number(idx));
        cell(1, p.type);
        cell(2, p.mfr.isEmpty() ? QStringLiteral("—") : p.mfr);
        cell(3, p.name.isEmpty() ? QStringLiteral("—") : p.name);
        cell(4, QString::number(p.qty));
        cell(5, p.unit);
        c.y += rowH + 2;
        ++idx;
    }
}


#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
// Le texte du projet ne doit jamais devenir une commande TeX.
QString latexText(const QString& text, bool preserveLines = false)
{
    QString out;
    for (QChar ch : text) {
        switch (ch.unicode()) {
        case '\\': out += QStringLiteral("\\textbackslash{}"); break;
        case '{': out += QStringLiteral("\\{"); break;
        case '}': out += QStringLiteral("\\}"); break;
        case '$': out += QStringLiteral("\\$"); break;
        case '&': out += QStringLiteral("\\&"); break;
        case '#': out += QStringLiteral("\\#"); break;
        case '%': out += QStringLiteral("\\%"); break;
        case '_': out += QStringLiteral("\\_"); break;
        case '~': out += QStringLiteral("\\textasciitilde{}"); break;
        case '^': out += QStringLiteral("\\textasciicircum{}"); break;
        case 0x20ac: out += QStringLiteral("\\texteuro{}"); break;
        case 0x03b7: out += QStringLiteral("\\ensuremath{\\eta}"); break;
        case 0x2019: out += QStringLiteral("\\textquoteright{}"); break;
        case 0x2018: out += QStringLiteral("\\textquoteleft{}"); break;
        case 0x201c: out += QStringLiteral("\\textquotedblleft{}"); break;
        case 0x201d: out += QStringLiteral("\\textquotedblright{}"); break;
        case 0x2013: out += QStringLiteral("\\textendash{}"); break;
        case 0x2014: out += QStringLiteral("\\textemdash{}"); break;
        case 0x2022: out += QStringLiteral("\\textbullet{}"); break;
        case 0x00a0: case 0x202f: out += QLatin1Char('~'); break;
        case '\n': out += preserveLines ? QLatin1Char('\n') : QLatin1Char(' '); break;
        case '\r': break;
        default: out += ch.isPrint() ? ch : QLatin1Char(' '); break;
        }
    }
    return out;
}

QString reportValue(const QVariantMap& map, const QString& key, const QString& unit = {}, int precision = 2)
{
    const QVariant v = map.value(key);
    if (!v.isValid() || v.isNull() || v.toString().trimmed().isEmpty())
        return QStringLiteral("non renseigné");
    if (v.metaType().id() != QMetaType::QString && v.canConvert<double>()) {
        bool ok = false;
        const double n = v.toDouble(&ok);
        if (!ok || !std::isfinite(n)) return QStringLiteral("non renseigné");
        return num(n, precision) + (unit.isEmpty() ? QString() : QStringLiteral(" ") + unit);
    }
    return v.toString() + (unit.isEmpty() ? QString() : QStringLiteral(" ") + unit);
}

QString reportRow(const QString& label, const QString& value)
{
    return QStringLiteral("\\kv{%1}{%2}\n").arg(latexText(label), latexText(value));
}

// Diagramme solaire : trajectoires été/équinoxe/hiver et horizon du site.
// Même convention que TabSite.qml : azimut boussole 0°=Nord, affichage 0..360.
bool renderSunDiagramPng(const QString& path, double lat, const QVariantList& points)
{
    if (!std::isfinite(lat) || lat < -89.0 || lat > 89.0)
        return false;
    const int w = 1000;
    const int h = 620;
    QImage image(w, h, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);

    const auto mapX = [w](double az) { return (az / 360.0) * w; };
    const auto mapY = [h](double elev) { return h * 0.88 - (elev / 90.0) * h * 0.72; };

    QLinearGradient background(0, 0, 0, h);
    background.setColorAt(0.0, QColor(0xdc, 0xee, 0xf8));
    background.setColorAt(0.55, QColor(0xf3, 0xf7, 0xf4));
    background.setColorAt(1.0, QColor(0xe7, 0xee, 0xe9));
    p.fillRect(0, 0, w, h, background);

    p.setPen(QPen(QColor(0xc5, 0xd2, 0xcb), 1));
    for (int elev = 0; elev <= 90; elev += 15)
        p.drawLine(QPointF(0, mapY(elev)), QPointF(w, mapY(elev)));
    for (int az = 0; az <= 360; az += 45)
        p.drawLine(QPointF(mapX(az), 0), QPointF(mapX(az), h));

    const SiteShade shade;
    const auto sunPaths = [&](int day, const QColor& color, double widthPx) {
        p.setPen(QPen(color, widthPx));
        QPainterPath path;
        bool started = false;
        for (double hh = 3.5; hh <= 20.5; hh += 0.35) {
            const QVariantMap sun = shade.sunPos(lat, day, hh);
            const double elev = sun.value(QStringLiteral("elev")).toDouble();
            if (elev <= 0) {
                started = false;
                continue;
            }
            const QPointF pt(mapX(sun.value(QStringLiteral("az")).toDouble()), mapY(elev));
            if (!started) {
                path.moveTo(pt);
                started = true;
            } else {
                path.lineTo(pt);
            }
        }
        p.drawPath(path);
    };
    sunPaths(172, QColor(0xe8, 0xa3, 0x17), 2.5); // Été
    sunPaths(80, QColor(0x5b, 0x8d, 0xef), 2.0);  // Équinoxe
    sunPaths(355, QColor(0x7a, 0x5c, 0xff), 2.0); // Hiver

    if (!points.isEmpty()) {
        const auto ptOf = [&](const QVariantMap& m) {
            return QPointF(mapX(std::clamp(m.value(QStringLiteral("az")).toDouble(), 0.0, 360.0)),
                           mapY(std::clamp(m.value(QStringLiteral("elev")).toDouble(), 0.0, 90.0)));
        };
        QPainterPath filled;
        filled.moveTo(0, h);
        for (const QVariant& v : points)
            filled.lineTo(ptOf(v.toMap()));
        filled.lineTo(w, h);
        filled.closeSubpath();
        p.fillPath(filled, QColor(0x2f, 0x6b, 0x4f, 85));

        p.setPen(QPen(QColor(0x17, 0x67, 0x3f), 2));
        QPainterPath curve;
        bool first = true;
        for (const QVariant& v : points) {
            const QPointF pt = ptOf(v.toMap());
            if (first) {
                curve.moveTo(pt);
                first = false;
            } else {
                curve.lineTo(pt);
            }
        }
        p.drawPath(curve);

        int index = 0;
        for (const QVariant& v : points) {
            const QPointF pt = ptOf(v.toMap());
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawEllipse(pt, 12, 12);
            p.setBrush(QColor(0x17, 0x67, 0x3f));
            p.drawEllipse(pt, 10, 10);
            QFont marker = p.font();
            marker.setPixelSize(14);
            marker.setBold(true);
            p.setFont(marker);
            p.setPen(Qt::white);
            p.drawText(QRectF(pt.x() - 10, pt.y() - 10, 20, 20), Qt::AlignCenter,
                       QString::number(++index));
        }
    }

    QFont compass = p.font();
    compass.setPixelSize(16);
    compass.setBold(true);
    p.setFont(compass);
    p.setPen(QColor(0x1a, 0x2e, 0x23));
    p.drawText(QPointF(8, h - 10), QStringLiteral("N"));
    p.drawText(QPointF(w * 0.25 - 8, h - 10), QStringLiteral("E"));
    p.drawText(QPointF(w * 0.5 - 8, h - 10), QStringLiteral("S"));
    p.drawText(QPointF(w * 0.75 - 8, h - 10), QStringLiteral("O"));
    p.drawText(QPointF(w - 18, h - 10), QStringLiteral("N"));

    QFont legend = p.font();
    legend.setPixelSize(15);
    legend.setBold(false);
    p.setFont(legend);
    p.setPen(QColor(0xe8, 0xa3, 0x17));
    p.drawText(QPointF(10, 24), QStringLiteral("Été"));
    p.setPen(QColor(0x5b, 0x8d, 0xef));
    p.drawText(QPointF(52, 24), QStringLiteral("Équinoxe"));
    p.setPen(QColor(0x7a, 0x5c, 0xff));
    p.drawText(QPointF(136, 24), QStringLiteral("Hiver"));

    p.end();
    return image.save(path, "PNG");
}

QString exportLatexReport(const QVariantMap& project, QString& error)
{
    initNativeAssets();
    auto fail = [&](const QString& message) -> QString { error = message; qWarning().noquote() << message; return {}; };
    const QString executable = QStandardPaths::findExecutable(QStringLiteral("pdflatex"));
    if (executable.isEmpty())
        return fail(QStringLiteral("pdflatex introuvable : installez TeX Live et vérifiez le PATH, puis réessayez."));
    QFile cgv(QStringLiteral(":/data/cgv/cb4tech.txt"));
    if (!cgv.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("CGV introuvables ; réinstallez l'application."));
    const QString cgvText = QString::fromUtf8(cgv.readAll());
    if (cgv.error() != QFileDevice::NoError || cgvText.trimmed().isEmpty())
        return fail(QStringLiteral("Impossible de lire intégralement les CGV."));
    QTemporaryDir tmp;
    if (!tmp.isValid()) return fail(QStringLiteral("Impossible de créer le dossier temporaire du rapport."));
    const QString id = QUuid::createUuid().toString(QUuid::Id128);
    const QString base = QStringLiteral("rapport_") + id;
    const QString logoName = QStringLiteral("logo.png");
    QString sunDiagramName;
    const QString tempLogo = tmp.filePath(logoName);
    if (!QFile::copy(QStringLiteral(":/data/branding/cb4tech-logo.png"), tempLogo))
        return fail(QStringLiteral("Impossible de copier le logo CB4TECH dans le dossier temporaire."));

    const QVariantMap form = project.value(QStringLiteral("formState")).toMap();
    const QVariantMap loc = project.value(QStringLiteral("location")).toMap();
    const QVariantMap client = clientMap(project);
    const QVariantMap sizingRoot = project.value(QStringLiteral("sizingResult")).toMap();
    const QVariantMap sizing = sizingRoot.value(QStringLiteral("best")).toMap();
    const QVariantMap balances = project.value(QStringLiteral("pvsystBalances")).toMap();
    const QVariantMap kpi = balances.value(QStringLiteral("kpi")).toMap();
    const QVariantMap weather = project.value(QStringLiteral("weatherMeta")).toMap();
    const QVariantMap pvgis = project.value(QStringLiteral("pvgisPvcalc")).toMap();
    auto value = [](const QVariantMap& map, const char* key, const char* unit = "") {
        return reportValue(map, QString::fromLatin1(key), QString::fromUtf8(unit));
    };
    auto clientValue = [&](const char* key) { return value(client, key); };
    QString config;
    config += reportRow(QStringLiteral("Adresse client"), clientValue("address"));
    config += reportRow(QStringLiteral("Code postal"), clientValue("zip"));
    config += reportRow(QStringLiteral("Ville client"), clientValue("city"));
    config += reportRow(QStringLiteral("Téléphone"), clientValue("phone"));
    config += reportRow(QStringLiteral("Courriel"), clientValue("email"));
    config += reportRow(QStringLiteral("Latitude"), value(loc, "lat", "°"));
    config += reportRow(QStringLiteral("Longitude"), value(loc, "lon", "°"));
    const QString install = project.value(QStringLiteral("installType")).toString();
    config += reportRow(QStringLiteral("Type d'installation"), install.isEmpty() ? QStringLiteral("non renseigné") : (install == QLatin1String("hybrid") || install == QLatin1String("offgrid") || install == QLatin1String("grid") ? installLabel(install) : install));
    config += reportRow(QStringLiteral("Puissance crête — formulaire"), value(form, "Ppeak", "kWc"));
    config += reportRow(QStringLiteral("Module — fabricant"), value(form, "panelManufacturer"));
    config += reportRow(QStringLiteral("Module — modèle"), value(form, "panelModel"));
    config += reportRow(QStringLiteral("Puissance unitaire"), value(form, "panelWp", "Wc"));
    config += reportRow(QStringLiteral("Nombre de modules"), value(form, "panelCount"));
    config += reportRow(QStringLiteral("Onduleur — fabricant"), value(form, "inverterManufacturer"));
    config += reportRow(QStringLiteral("Onduleur — modèle"), value(form, "inverterModel"));
    config += reportRow(QStringLiteral("Puissance AC nominale"), value(form, "pacNom", "kW"));
    config += reportRow(QStringLiteral("Batterie — modèle"), value(form, "batteryModel"));
    config += reportRow(QStringLiteral("Capacité batterie"), value(form, "battKwh", "kWh"));
    config += reportRow(QStringLiteral("Inclinaison"), value(form, "tilt", "°"));
    config += reportRow(QStringLiteral("Azimut"), value(form, "azimuth", "°"));
    QString indicators;
    const QString mode = form.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString();
    const QVariantMap hourly = project.value(QStringLiteral("hourlyWeatherData")).toMap();
    const bool expectedStudy = mode == QLatin1String("study") && !hourly.isEmpty();
    const bool validBalances = balances.value(QStringLiteral("ok")).toBool()
        && reportBalancesCoherent(balances, form)
        && balances.value(QStringLiteral("studyBalances")).toBool() == expectedStudy
        && (!expectedStudy || YearPv::hasCompleteHourlyYear(hourly));
    if (!balances.isEmpty() && !validBalances)
        indicators += reportRow(QStringLiteral("Balances"), QStringLiteral("Non affichées : calcul incomplet, incohérent ou incompatible avec les paramètres actuels. Recalcul nécessaire."));
    const QVariantMap validKpi = validBalances ? kpi : QVariantMap();
    indicators += reportRow(QStringLiteral("Puissance crête — dimensionnement"), value(sizing, "Ppeak", "kWc"));
    indicators += reportRow(QStringLiteral("Énergie annuelle E_Grid (balances)"), value(validKpi, "E_Grid_y", "kWh/an"));
    indicators += reportRow(QStringLiteral("Productible spécifique"), value(validKpi, "specificYield", "kWh/kWc/an"));
    indicators += reportRow(QStringLiteral("Indice de performance"), value(validKpi, "PR_pct", "%"));
    // Les flux ci-dessous proviennent exclusivement du dimensionnement enregistré,
    // sans compléter les valeurs manquantes ni les mélanger aux balances.
    // Les flux sont arrondis au kWh séparément (écart cumulé de 1,5 kWh).
    // La batterie raccordée au réseau démarre sans énergie solaire stockée.
    const auto recordedNumber = [](const QVariantMap& map, const char* key) {
        const QVariant v = map.value(QString::fromLatin1(key));
        bool ok = false;
        const double n = v.toDouble(&ok);
        return ok && !v.isNull() && std::isfinite(n) ? n : std::numeric_limits<double>::quiet_NaN();
    };
    const double production = recordedNumber(sizing, "E_annual");
    const double localUse = recordedNumber(sizing, "autoconso");
    const double surplus = recordedNumber(sizing, "injected");
    const double load = recordedNumber(sizingRoot, "annualLoad");
    const double ownUseRate = recordedNumber(sizing, "autoconsoRate");
    const double coverageRate = recordedNumber(sizing, "coverage");
    const bool inconsistentFlows = production < 0 || localUse < 0 || surplus < 0 || load < 0
        || ownUseRate < 0 || coverageRate < 0 || coverageRate > 100
        || localUse > load + 1.0 || surplus > production + 1.0
        || ownUseRate > 100 || localUse > production + 1.0
        || localUse + surplus > production + 1.5;
    const auto flowValue = [](double n, const QString& unit) {
        return std::isfinite(n) ? num(n, 2) + QLatin1Char(' ') + unit : QStringLiteral("non renseigné");
    };
    QString energyFlow;
    if (inconsistentFlows) {
        energyFlow = QStringLiteral("{\\bfseries Bilan énergétique non affiché : les flux ou les taux enregistrés sont incohérents. Recalcul nécessaire.}\\par\n");
    } else if (sizing.isEmpty()) {
        energyFlow = QStringLiteral("Bilan énergétique du dimensionnement non renseigné.");
    } else {
        energyFlow = latexText(sizingPhaseNotice(sizingRoot)) + QStringLiteral("\\par\n\\textbf{Production et utilisation}\\par\n\\begin{longtable}{@{}p{0.43\\textwidth}p{0.52\\textwidth}@{}}\n");
        const auto kwh = QStringLiteral("kWh/an");
        const auto percent = QStringLiteral("%");
        energyFlow += reportRow(QStringLiteral("Production photovoltaïque annuelle"), flowValue(production, kwh));
        energyFlow += reportRow(QStringLiteral("Énergie autoconsommée"), flowValue(localUse, kwh));
        energyFlow += reportRow(QStringLiteral("Surplus injecté"), flowValue(surplus, kwh));
        energyFlow += reportRow(QStringLiteral("Autoconsommation — part de la production"), flowValue(ownUseRate, percent));
        energyFlow += QStringLiteral("\\end{longtable}\n\\Needspace{5\\baselineskip}\\textbf{Consommation et couverture}\\par\n\\begin{longtable}{@{}p{0.43\\textwidth}p{0.52\\textwidth}@{}}\n");
        energyFlow += reportRow(QStringLiteral("Consommation annuelle considérée"), flowValue(load, kwh));
        energyFlow += reportRow(QStringLiteral("Énergie autoconsommée"), flowValue(localUse, kwh));
        energyFlow += reportRow(QStringLiteral("Couverture — part de la consommation"), flowValue(coverageRate, percent));
        energyFlow += QStringLiteral("\\end{longtable}\n");
    }
    const QVariantList months = validBalances ? balances.value(QStringLiteral("balancesMonthly")).toList() : QVariantList();
    QString monthly;
    if (months.isEmpty()) monthly = QStringLiteral("Production mensuelle : non renseigné.");
    else {
        monthly = QStringLiteral("\\begin{longtable}{@{}p{0.35\\textwidth}p{0.3\\textwidth}p{0.3\\textwidth}@{}}\\textbf{Mois} & \\textbf{E\\_Grid (kWh)} & \\textbf{PR (\\%)}\\\\\\hline\\endhead\n");
        for (const QVariant& v : months) {
            const QVariantMap m = v.toMap();
            // PR est enregistré sous forme de ratio, arrondi à trois décimales.
            const QString prPercent = num(m.value(QStringLiteral("PR")).toDouble() * 100.0, 1);
            monthly += latexText(value(m, "name")) + QStringLiteral(" & ") + latexText(value(m, "E_Grid")) + QStringLiteral(" & ") + latexText(prPercent) + QStringLiteral("\\\\\n");
        }
        monthly += QStringLiteral("\\hline\\textbf{Année} & ") + latexText(value(validKpi, "E_Grid_y"))
            + QStringLiteral(" & ") + latexText(value(validKpi, "PR_pct")) + QStringLiteral("\\\\\n\\end{longtable}");
    }
    QString weatherMonthly;
    if (months.isEmpty()) {
        weatherMonthly = QStringLiteral("Données mensuelles : non renseignées.");
    } else {
        weatherMonthly = QStringLiteral("{\\setlength{\\tabcolsep}{3pt}\\begin{longtable}{@{}p{0.20\\textwidth}p{0.19\\textwidth}p{0.19\\textwidth}p{0.19\\textwidth}p{0.13\\textwidth}@{}}\\textbf{Mois} & \\textbf{Globale horizontale} & \\textbf{Diffuse horizontale} & \\textbf{Plan modules} & \\textbf{Temp.}\\\\\\hline\\endhead\n");
        for (const QVariant& v : months) {
            const QVariantMap m = v.toMap();
            weatherMonthly += latexText(value(m, "name")) + QStringLiteral(" & ") + latexText(value(m, "GlobHor"))
                + QStringLiteral(" & ") + latexText(value(m, "DiffHor")) + QStringLiteral(" & ") + latexText(value(m, "GlobInc"))
                + QStringLiteral(" & ") + latexText(value(m, "T_Amb")) + QStringLiteral("\\\\\n");
        }
        weatherMonthly += QStringLiteral("\\end{longtable}}");
    }
    // Graphique construit uniquement à partir des bilans mensuels enregistrés.
    QString productionChart;
    double maxProduction = 0.0;
    bool chartValid = months.size() == 12;
    for (const QVariant& v : months) {
        bool ok = false;
        const double energy = v.toMap().value(QStringLiteral("E_Grid")).toDouble(&ok);
        if (!ok || !std::isfinite(energy) || energy < 0.0)
            chartValid = false;
        else
            maxProduction = std::max(maxProduction, energy);
    }
    if (chartValid && maxProduction > 0) {
        const double magnitude = std::pow(10.0, std::floor(std::log10(maxProduction)));
        const double step = (maxProduction / magnitude < 2.5 ? 0.5 : maxProduction / magnitude < 5 ? 1.0 : 2.0) * magnitude;
        const int ticks = int(std::ceil(maxProduction / step));
        const double axisMax = ticks * step;
        productionChart = QStringLiteral("\\begin{center}\\begin{minipage}{\\linewidth}\\centering\\setlength{\\unitlength}{0.96pt}\\begin{picture}(480,159)\n");
        for (int i = 0; i <= ticks; ++i) {
            const int y = 18 + int(std::round(125.0 * i / ticks));
            productionChart += QStringLiteral("\\put(29,%1){\\color{%2}\\line(1,0){428}}\\put(-4,%3){\\makebox(28,8)[r]{\\scriptsize %4}}\n")
                .arg(y).arg(i == 0 ? QStringLiteral("black") : QStringLiteral("gray!30")).arg(y - 4).arg(latexText(num(i * step, step < 1 ? 1 : 0)));
        }
        const QStringList shortMonths{QStringLiteral("Jan"), QStringLiteral("Fév"), QStringLiteral("Mar"),
            QStringLiteral("Avr"), QStringLiteral("Mai"), QStringLiteral("Juin"), QStringLiteral("Juil"),
            QStringLiteral("Août"), QStringLiteral("Sep"), QStringLiteral("Oct"), QStringLiteral("Nov"), QStringLiteral("Déc")};
        for (int i = 0; i < months.size(); ++i) {
            const double energy = months.at(i).toMap().value(QStringLiteral("E_Grid")).toDouble();
            const int height = int(std::round(energy / axisMax * 125.0));
            const int x = 35 + i * 35;
            productionChart += QStringLiteral("\\put(%1,18){\\color{osegreen}\\rule{20\\unitlength}{%2\\unitlength}}\\put(%1,2){\\makebox(20,12){\\tiny %3}}\\put(%1,%4){\\makebox(20,9){\\tiny %5}}\n")
                .arg(x).arg(height).arg(latexText(shortMonths.at(i))).arg(19 + height).arg(latexText(num(energy, 0)));
        }
        productionChart += QStringLiteral("\\end{picture}\\par{\\small Production mensuelle simulée (kWh)}\\end{minipage}\\end{center}\n");
    }
    QString resource;
    resource += reportRow(QStringLiteral("Irradiation globale horizontale"), value(validKpi, "GlobHor_y", "kWh/m²/an"));
    resource += reportRow(QStringLiteral("Irradiation incidente sur le plan des modules"), value(validKpi, "GlobInc_y", "kWh/m²/an"));
    resource += reportRow(QStringLiteral("Irradiation diffuse horizontale"), value(validKpi, "DiffHor_y", "kWh/m²/an"));
    resource += reportRow(QStringLiteral("Température ambiante moyenne"), value(validKpi, "T_Amb_avg", "°C"));
    if (validBalances && expectedStudy)
        resource += reportRow(QStringLiteral("Référence du PR"), QStringLiteral("Irradiation horaire dans le plan des modules, sans ombrage"));
    QString losses;
    const QVariantList lossNodes = validBalances ? balances.value(QStringLiteral("lossDiagram")).toList() : QVariantList();
    if (lossNodes.isEmpty()) {
        losses = QStringLiteral("Chaîne énergétique détaillée : non renseignée.");
    } else {
        if (expectedStudy)
            losses += QStringLiteral("En mode étude, les pertes du champ sont regroupées dans l'énergie effective ; le détail par poste n'est pas disponible.\\par\n");
        losses += QStringLiteral("\\begin{longtable}{@{}p{0.43\\textwidth}p{0.27\\textwidth}p{0.18\\textwidth}@{}}\\textbf{Étape} & \\textbf{Résultat} & \\textbf{Variation}\\\\\\hline\\endhead\n");
        for (const QVariant& node : lossNodes) {
            const QVariantMap n = node.toMap();
            const QString id = n.value(QStringLiteral("id")).toString();
            const QString label = id == QLatin1String("E_Grid") ? QStringLiteral("Énergie AC disponible")
                : frLossLabel(id, n.value(QStringLiteral("label")).toString());
            const QString unit = n.value(QStringLiteral("unit")).toString();
            const QString amount = reportValue(n, QStringLiteral("energy"), unit);
            const QString delta = n.value(QStringLiteral("isLoss")).toBool()
                ? reportValue(n, QStringLiteral("deltaPct"), QStringLiteral("%")) : QStringLiteral("—");
            losses += latexText(label) + QStringLiteral(" & ") + latexText(amount) + QStringLiteral(" & ") + latexText(delta) + QStringLiteral("\\\\\n");
        }
        losses += QStringLiteral("\\end{longtable}");
    }
    QString assumptions;
    assumptions += reportRow(QStringLiteral("Mode énergétique"), value(form, "energyMode"));
    assumptions += reportRow(QStringLiteral("Source météorologique"), value(weather, "source"));
    assumptions += reportRow(QStringLiteral("Pertes système enregistrées"), value(form, "losses", "%"));
    assumptions += reportRow(QStringLiteral("Rendement européen onduleur"), value(form, "etaEuro"));
    assumptions += reportRow(QStringLiteral("Pertes d'ombrage annuelles"), value(project.value(QStringLiteral("siteSurvey")).toMap(), "annualLossPct", "%"));
    assumptions += reportRow(QStringLiteral("Base de rayonnement PVGIS"), value(pvgis, "radiation_db"));
    auto weatherYear = [&](const char* key) {
        bool ok = false;
        const double year = pvgis.value(QString::fromLatin1(key)).toDouble(&ok);
        return ok && std::isfinite(year) && year >= 1 && year <= 9999 && std::floor(year) == year
            ? QString::number(static_cast<int>(year)) : QStringLiteral("non renseigné");
    };
    assumptions += reportRow(QStringLiteral("PVGIS — début de période"), weatherYear("year_min"));
    assumptions += reportRow(QStringLiteral("PVGIS — fin de période"), weatherYear("year_max"));
    QString finance = QStringLiteral("Bilan financier non renseigné : aucun résultat de dimensionnement enregistré.");
    if (!sizing.isEmpty()) {
        const QVariantMap financeInputs = sizingRoot.value(QStringLiteral("financeInputs")).toMap();
        const bool inputsRecorded = financeInputs.value(QStringLiteral("version")).toInt() == 1;
        finance = latexText(sizingPhaseNotice(sizingRoot)) + QStringLiteral("\\par\nRésultats du dimensionnement enregistré : le gain annuel réunit économies sur l'électricité autoconsommée et recette du surplus ; il est enregistré arrondi à l'euro. Le temps de retour est une estimation dépendant des hypothèses du modèle.\\par\n");
        if (!inputsRecorded)
            finance += QStringLiteral("Les tarifs effectivement utilisés par ce calcul ne sont pas enregistrés : les valeurs actuelles du formulaire ne permettent pas de les établir. Recalculer pour les tracer.\\par\n");
        finance += QStringLiteral("\\begin{longtable}{@{}p{0.43\\textwidth}p{0.52\\textwidth}@{}}\n");
        finance += reportRow(QStringLiteral("Gain annuel total simulé"), reportValue(sizing, QStringLiteral("savings"), QStringLiteral("€/an"), 0));
        finance += reportRow(QStringLiteral("Économies sur la facture"), value(sizing, "selfUseSavings", "€/an"));
        finance += reportRow(QStringLiteral("Recettes de vente du surplus"), value(sizing, "surplusRevenue", "€/an"));
        auto inputPrice = [&](const char* key, const char* defaultKey) {
            if (!inputsRecorded) return QStringLiteral("non enregistré");
            QString result = reportValue(financeInputs, QString::fromLatin1(key), QStringLiteral("€/kWh"), 4);
            if (financeInputs.value(QString::fromLatin1(defaultKey)).toBool())
                result += QStringLiteral(" (valeur par défaut du moteur)");
            return result;
        };
        finance += reportRow(QStringLiteral("Prix d'électricité utilisé"), inputPrice("priceBase", "priceBaseDefault"));
        finance += reportRow(QStringLiteral("Prix du surplus utilisé"), inputPrice("injectionPrice", "injectionPriceDefault"));
        finance += reportRow(QStringLiteral("Consommation annuelle considérée"), value(sizingRoot, "annualLoad", "kWh/an"));
        const QVariantMap paybackInputs = sizingRoot.value(QStringLiteral("paybackAssumptions")).toMap();
        const bool paybackInputsRecorded = paybackInputs.value(QStringLiteral("version")).toInt() == 1;
        QString payback = value(sizing, "payback", "ans");
        if (paybackInputsRecorded && sizing.value(QStringLiteral("paybackStatus")).toString() == QLatin1String("not_reached"))
            payback = QStringLiteral("non atteint sur l'horizon simulé");
        else if (paybackInputsRecorded && sizing.value(QStringLiteral("paybackStatus")).toString() == QLatin1String("not_computable"))
            payback = QStringLiteral("non calculable avec les données disponibles");
        finance += reportRow(QStringLiteral("Temps de retour simulé"), payback);
        finance += QStringLiteral("\\end{longtable}");
        if (!paybackInputsRecorded) {
            finance += QStringLiteral("Les hypothèses du temps de retour ne sont pas enregistrées avec ce résultat ; elles ne peuvent pas être reconstituées.\\par\n");
        } else {
            const bool purchaseOnly = paybackInputs.value(QStringLiteral("purchaseOnly")).toBool();
            finance += purchaseOnly
                ? QStringLiteral("Hypothèses enregistrées : la hausse du tarif d’achat affecte les économies sur la facture uniquement ; la dégradation affecte les deux postes. Le modèle tient compte de charges et d’un remplacement forfaitaires, sans intégrer d'aide.\\par\n")
                : QStringLiteral("Hypothèses enregistrées pour le temps de retour : l'évolution et la dégradation s'appliquent au gain annuel total, y compris le surplus. Le modèle prend en compte des charges et un remplacement forfaitaires, sans intégrer d'aide.\\par\n");
            finance += QStringLiteral("\\begin{longtable}{@{}p{0.56\\textwidth}p{0.39\\textwidth}@{}}\n");
            auto percentage = [&](const char* key) {
                bool ok = false;
                const double n = paybackInputs.value(QString::fromLatin1(key)).toDouble(&ok);
                return ok && std::isfinite(n) ? num(n * 100.0, 2) + QStringLiteral(" %") : QStringLiteral("non renseigné");
            };
            finance += reportRow(QStringLiteral("Horizon de calcul"), value(paybackInputs, "lifetimeYears", "ans"));
            finance += reportRow(purchaseOnly ? QStringLiteral("Hausse annuelle du prix d’achat du kWh")
                                            : QStringLiteral("Évolution annuelle du gain total"), percentage("gainEscalation"));
            finance += reportRow(QStringLiteral("Dégradation annuelle appliquée au gain"), percentage("panelDegradation"));
            finance += reportRow(QStringLiteral("Taux d'actualisation annuel"), percentage("discountRate"));
            finance += reportRow(QStringLiteral("Année du remplacement"), value(paybackInputs, "replacementYear", "an"));
            finance += QStringLiteral("\\end{longtable}");
        }
    }
    // L'empreinte est globale au projet : une correspondance ne valide pas
    // individuellement chaque simulation ou balance qu'il contient.
    const ProjectPipeline pipeline;
    const QString fingerprint = project.value(QStringLiteral("resultsFingerprint")).toString();
    const bool stale = !fingerprint.isEmpty() && pipeline.isStale(project);
    QString coverStatus;
    if (stale)
        coverStatus = QStringLiteral("Résultats périmés — recalcul nécessaire avant utilisation");
    else if (fingerprint.isEmpty())
        coverStatus = QStringLiteral("Traçabilité non vérifiable — recalcul recommandé");
    else if (!validBalances || inconsistentFlows)
        coverStatus = QStringLiteral("Résultats incomplets ou incohérents — contrôle nécessaire");
    else if (sizingRoot.value(QStringLiteral("phase")).toString() == QLatin1String("estimate"))
        coverStatus = QStringLiteral("Dimensionnement provisoire — estimation non confirmée");
    else
        coverStatus = QStringLiteral("Étude indicative — résultats à vérifier avant utilisation");
    QString freshness;
    if (fingerprint.isEmpty()) {
        freshness = QStringLiteral("Traçabilité non vérifiable : aucune empreinte des paramètres de calcul n'est enregistrée. Recalculer les résultats avant utilisation.");
    } else if (stale) {
        const QVariantMap diagnosis = pipeline.staleDiagnosis(project);
        freshness = QStringLiteral("Attention : les résultats enregistrés ne correspondent plus aux paramètres actuels. ")
                    + diagnosis.value(QStringLiteral("summary")).toString();
    } else {
        freshness = QStringLiteral("L'empreinte globale des paramètres correspond au projet enregistré. Cette vérification ne garantit pas la fraîcheur ni la cohérence de chaque résultat ; contrôler les calculs avant utilisation.");
    }
    if (inconsistentFlows)
        finance.prepend(QStringLiteral("{\\bfseries Attention : le bilan énergétique du dimensionnement est incohérent ; recalculer avant d'utiliser les résultats financiers.}\\par\n"));
    if (!sizing.isEmpty() && (fingerprint.isEmpty() || stale)) {
        const QString warning = fingerprint.isEmpty()
            ? QStringLiteral("Attention : traçabilité du dimensionnement non vérifiable ; recalculer avant utilisation.")
            : QStringLiteral("Attention : dimensionnement périmé ; les gains et temps de retour ci-dessous doivent être recalculés avant utilisation.");
        finance.prepend(QStringLiteral("{\\bfseries ") + latexText(warning) + QStringLiteral("}\\par\n"));
        const QString energyWarning = fingerprint.isEmpty()
            ? QStringLiteral("Attention : traçabilité du dimensionnement non vérifiable ; recalculer avant utilisation.")
            : QStringLiteral("Attention : dimensionnement périmé ; les flux ci-dessous doivent être recalculés avant utilisation.");
        if (!inconsistentFlows)
            energyFlow.prepend(QStringLiteral("{\\bfseries ") + latexText(energyWarning) + QStringLiteral("}\\par\n"));
    }
    const double peak = recordedNumber(sizing, "Ppeak");
    const double gain = recordedNumber(sizing, "savings");
    const double billSavings = recordedNumber(sizing, "selfUseSavings");
    const double saleRevenue = recordedNumber(sizing, "surplusRevenue");
    // Le format client ne présente que des chiffres réconciliés. Le brouillon
    // technique reste disponible pour expliquer pourquoi un recalcul est requis.
    const bool customerReport = (install == QLatin1String("grid") || install == QLatin1String("hybrid"))
        && !stale && !fingerprint.isEmpty() && validBalances && !inconsistentFlows
        && sizingRoot.value(QStringLiteral("phase")).toString() != QLatin1String("estimate")
        && peak > 0 && std::abs(peak - recordedNumber(form, "Ppeak")) <= 0.001
        && production > 0 && std::abs(production - recordedNumber(kpi, "E_Grid_y")) <= 1.0
        && localUse >= 0 && surplus >= 0 && load > 0 && coverageRate >= 0
        && gain >= 0 && billSavings >= 0 && saleRevenue >= 0
        && std::abs(gain - billSavings - saleRevenue) <= 0.51 && !productionChart.isEmpty();
    QFile templ(customerReport ? QStringLiteral(":/src/persist/report_client.tex")
                                : QStringLiteral(":/src/persist/report_template.tex"));
    if (!templ.open(QIODevice::ReadOnly))
        return fail(QStringLiteral("Modèle de rapport introuvable ; réinstallez l'application."));
    const QString templateText = QString::fromUtf8(templ.readAll());
    if (templateText.isEmpty() || templ.error() != QFileDevice::NoError)
        return fail(QStringLiteral("Impossible de lire intégralement le modèle de rapport."));

    QString contact, summary, customerOverview, customerConfig, customerInputs,
        customerMonthly, customerChain, customerFinance, customerFlows, notes, projectionSource;
    if (customerReport) {
        const QString name = clientName(project).trimmed();
        const QString site = loc.value(QStringLiteral("name"), loc.value(QStringLiteral("label"))).toString().trimmed();
        if (!name.isEmpty()) contact += latexText(QStringLiteral("Préparée pour %1").arg(name)) + QStringLiteral("\\par\n");
        if (!site.isEmpty()) contact += latexText(QStringLiteral("Site étudié : %1").arg(site)) + QStringLiteral("\\par\n");
        auto metric = [](const QString& number, const QString& label) {
            return QStringLiteral("\\metric{%1}{%2}").arg(latexText(number), latexText(label));
        };
        summary = metric(num(peak, 2) + QStringLiteral(" kWc"), QStringLiteral("Puissance étudiée")) + QStringLiteral("\\hfill\n")
            + metric(num(production, 0) + QStringLiteral(" kWh/an"), QStringLiteral("Production solaire simulée")) + QStringLiteral("\\hfill\n")
            + metric(num(gain, 0) + QStringLiteral(" €/an"), QStringLiteral("Gain annuel estimé"))
            + QStringLiteral("\\par\\vspace{3mm}\\datanote{Les chiffres de ce dossier sont des estimations issues d'une simulation fondée sur des hypothèses (météo, profil de consommation, tarifs). Ils ne constituent pas une promesse de rentabilité, ni un engagement contractuel ou une garantie de résultat.}\n");
        const auto startTable = QStringLiteral("\\begin{reporttable}\n");
        const auto endTable = QStringLiteral("\\end{reporttable}\n");
        auto knownRow = [](const QString& label, const QString& text) {
            return text.trimmed().isEmpty() || text == QStringLiteral("non renseigné") ? QString() : reportRow(label, text);
        };
        auto numberUnit = [](double n, int digits, const QString& unit) {
            return num(n, digits) + QStringLiteral(" ") + unit;
        };
        const auto annualKwh = QStringLiteral("kWh/an");
        const auto irradiation = QStringLiteral("kWh/m²");
        const double horizontal = recordedNumber(kpi, "GlobHor_y");
        const double collector = recordedNumber(kpi, "GlobInc_y");
        const double ac = recordedNumber(kpi, "E_Grid_y");
        const double reference = peak * collector;
        customerOverview = startTable
            + reportRow(QStringLiteral("Productible spécifique"), numberUnit(ac / peak, 0, QStringLiteral("kWh/kWc/an")));
        if (reference > 0)
            customerOverview += reportRow(QStringLiteral("Ratio de performance (PR)"), numberUnit(recordedNumber(kpi, "PR_pct"), 1, QStringLiteral("%")));
        customerOverview += reportRow(QStringLiteral("Part de la consommation couverte par le solaire"), numberUnit(coverageRate, 0, QStringLiteral("%")))
            + reportRow(QStringLiteral("Économies sur la facture"), numberUnit(billSavings, 2, QStringLiteral("€/an")))
            + reportRow(QStringLiteral("Recettes de vente du surplus"), numberUnit(saleRevenue, 2, QStringLiteral("€/an"))) + endTable;
        customerConfig = startTable + reportRow(QStringLiteral("Type d'installation"), installLabel(install))
            + reportRow(QStringLiteral("Puissance photovoltaïque étudiée"), numberUnit(peak, 2, QStringLiteral("kWc")))
            + knownRow(QStringLiteral("Latitude du site"), value(loc, "lat", "°"))
            + knownRow(QStringLiteral("Longitude du site"), value(loc, "lon", "°"));
        const double tilt = recordedNumber(form, "tilt");
        const double azimuth = recordedNumber(form, "azimuth");
        if (tilt >= 0 && tilt <= 90)
            customerConfig += knownRow(QStringLiteral("Inclinaison de référence"), value(form, "tilt", "°"));
        if (std::abs(azimuth) <= 180)
            customerConfig += knownRow(QStringLiteral("Azimut de référence (0° = sud, +90° = ouest)"), value(form, "azimuth", "°"));
        const double count = recordedNumber(form, "panelCount");
        const double panelWp = recordedNumber(form, "panelWp");
        // Une référence du catalogue n'est pas à elle seule une nomenclature.
        if (count > 0 && std::floor(count) == count && panelWp > 0 && std::abs(count * panelWp / 1000.0 - peak) <= 0.001) {
            customerConfig += reportRow(QStringLiteral("Nombre de panneaux"), num(count, 0));
            customerConfig += knownRow(QStringLiteral("Référence des panneaux"), value(form, "panelModel"));
            customerConfig += reportRow(QStringLiteral("Puissance par panneau"), num(panelWp, 0) + QStringLiteral(" Wc"));
            customerConfig += knownRow(QStringLiteral("Référence de l'onduleur"), value(form, "inverterModel"));
        }
        if (install == QLatin1String("hybrid") && recordedNumber(form, "battKwh") > 0)
            customerConfig += knownRow(QStringLiteral("Capacité de stockage"), value(form, "battKwh", "kWh"));
        customerConfig += endTable;
        const auto terrain = project.value(QStringLiteral("terrain")).toMap();
        const double groundTilt = recordedNumber(terrain, "tilt");
        if (std::isfinite(tilt) && std::isfinite(groundTilt) && std::abs(tilt - groundTilt) < 0.05)
            customerConfig += latexText(QStringLiteral("L'inclinaison simulée coïncide avec la pente du terrain. Confirmer l'inclinaison des panneaux sur site avant de retenir le productible.")) + QStringLiteral("\\par\n");
        if (tilt >= 0 && tilt <= 90 && std::abs(azimuth) <= 180) {
            // Vues de l'angle de référence, sans inventer un plan de toiture.
            const double northBearing = (azimuth + 180) * std::acos(-1.0) / 180;
            const double radians = tilt * std::acos(-1.0) / 180;
            customerConfig += QStringLiteral(R"tex(\panel{\begin{minipage}{0.47\linewidth}\centering
{\small\bfseries Orientation de référence}\par
\setlength{\unitlength}{0.9pt}\begin{picture}(142,98)
\put(68,49){\color{osegray}\circle{58}}
\put(68,20){\color{osegray}\line(0,1){58}}\put(39,49){\color{osegray}\line(1,0){58}}
\put(68,49){\color{osegreen}\circle*{5}}\put(%1,%2){\color{osegreen}\circle*{9}}
\put(58,81){\makebox(20,12){\small N}}\put(58,5){\makebox(20,12){\small S}}
\put(97,43){\makebox(20,12){\small E}}\put(19,43){\makebox(20,12){\small O}}
\end{picture}\end{minipage}\hfill\begin{minipage}{0.47\linewidth}\centering
{\small\bfseries Inclinaison de référence}\par
\setlength{\unitlength}{0.9pt}\begin{picture}(142,98)
\put(22,22){\color{osegray}\line(1,0){98}}
\qbezier[160](22,22)(%3,%4)(%5,%6)
\put(22,22){\color{osegreen}\circle*{5}}\put(%5,%6){\color{osegreen}\circle*{5}}
\put(25,4){\makebox(90,14){\small Référence horizontale}}
\end{picture}\end{minipage}}
)tex").arg(68 + int(std::round(29 * std::sin(northBearing))))
                .arg(49 + int(std::round(29 * std::cos(northBearing))))
                .arg(22 + int(std::round(34 * std::cos(radians))))
                .arg(22 + int(std::round(34 * std::sin(radians))))
                .arg(22 + int(std::round(68 * std::cos(radians))))
                .arg(22 + int(std::round(68 * std::sin(radians))));
        }
        const QVariantList horizonPoints = project.value(QStringLiteral("siteSurvey")).toMap()
                                               .value(QStringLiteral("points")).toList();
        const double siteLat = loc.value(QStringLiteral("lat")).toDouble();
        if (std::isfinite(siteLat)) {
            sunDiagramName = QStringLiteral("diagramme-solaire.png");
            if (renderSunDiagramPng(tmp.filePath(sunDiagramName), siteLat, horizonPoints)) {
                customerConfig += QStringLiteral(
                    "\\panel{\\centering{\\small\\bfseries Diagramme solaire et horizon du site}\\par"
                    "\\includegraphics[width=0.96\\linewidth,keepaspectratio]{%1}\\par"
                    "{\\small Trajectoires du soleil (été, équinoxe, hiver). Zone verte : obstacles à l'horizon.}}\n")
                    .arg(sunDiagramName);
            } else {
                sunDiagramName.clear();
            }
        }
        customerInputs = startTable
            + reportRow(QStringLiteral("Méthode de calcul énergétique"), expectedStudy
                ? QStringLiteral("Simulation sur série météorologique horaire")
                : QStringLiteral("Simulation sur données météorologiques mensuelles"));
        QString source = weather.value(QStringLiteral("source")).toString().trimmed();
        if (source.compare(QStringLiteral("open-meteo"), Qt::CaseInsensitive) == 0)
            source = QStringLiteral("Open-Meteo");
        customerInputs += knownRow(QStringLiteral("Source météorologique"), source);
        const double year = recordedNumber(hourly, "year");
        if (expectedStudy && year >= 1900 && year <= 2100 && std::floor(year) == year)
            customerInputs += reportRow(QStringLiteral("Année météorologique simulée"), QString::number(int(year)));
        customerInputs += reportRow(QStringLiteral("Consommation annuelle considérée"), numberUnit(load, 0, annualKwh)) + endTable;
        customerInputs += QStringLiteral("\\datanote{Le bilan associe la ressource solaire du site, la configuration étudiée et le profil de consommation. Le productible spécifique rapporte la production annuelle à la puissance installée.}\n");

        // Un seul tableau aligne météo et énergie : aucune interpolation de flux mensuels.
        customerMonthly = QStringLiteral(R"tex({\small\setlength{\tabcolsep}{6pt}
\rowcolors{2}{oselight}{white}
\begin{longtable}{@{\hspace{6pt}}p{0.20\linewidth}rrrrr}
\rowcolor{osedark}\datahead{Mois}&\datahead{Horiz.}&\datahead{Diffuse}&\datahead{Plan PV}&\datahead{Temp.}&\datahead{Production AC}\\
\rowcolor{oselight}& kWh/m\textsuperscript{2}& kWh/m\textsuperscript{2}& kWh/m\textsuperscript{2}& \textdegree C & kWh\\\endhead
)tex");
        double sumHor = 0, sumDif = 0, sumPlane = 0, sumTemp = 0;
        const QLocale french(QLocale::French, QLocale::France);
        for (int i = 0; i < months.size(); ++i) {
            const auto m = months.at(i).toMap();
            QString monthName = french.standaloneMonthName(i + 1, QLocale::LongFormat);
            monthName[0] = monthName.at(0).toUpper();
            const double hor = recordedNumber(m, "GlobHor"), dif = recordedNumber(m, "DiffHor");
            const double plane = recordedNumber(m, "GlobInc"), temp = recordedNumber(m, "T_Amb");
            sumHor += hor; sumDif += dif; sumPlane += plane; sumTemp += temp;
            customerMonthly += QStringLiteral("%1 & %2 & %3 & %4 & %5 & %6 \\\\\n")
                .arg(latexText(monthName), latexText(num(hor, 1)), latexText(num(dif, 1)),
                     latexText(num(plane, 1)), latexText(num(temp, 1)), latexText(num(recordedNumber(m, "E_Grid"), 1)));
        }
        customerMonthly += QStringLiteral("\\rowcolor{osedark}\\datahead{Année} & \\datahead{%1} & \\datahead{%2} & \\datahead{%3} & \\datahead{%4} & \\datahead{%5} \\\\\n\\end{longtable}\\rowcolors{1}{}{}}\n")
            .arg(latexText(num(std::isfinite(horizontal) ? horizontal : sumHor, 1)),
                 latexText(num(std::isfinite(recordedNumber(kpi, "DiffHor_y")) ? recordedNumber(kpi, "DiffHor_y") : sumDif, 1)),
                 latexText(num(std::isfinite(collector) ? collector : sumPlane, 1)),
                 latexText(num(sumTemp / months.size(), 1)), latexText(num(ac, 0)));
        customerMonthly += QStringLiteral("\\datanote{Température : moyenne des douze mois sur la ligne annuelle. Les totaux peuvent différer de la somme des valeurs affichées en raison des arrondis.}\n");

        auto stage = [](const QString& id, const QString& label, const QString& result) {
            return QStringLiteral("\\chainstage{%1}{%2}{%3}\n").arg(latexText(id), latexText(label), latexText(result));
        };
        const auto arrow = QStringLiteral("\\chainarrow\n");
        customerChain = stage(QStringLiteral("RESSOURCE SOLAIRE"), QStringLiteral("Irradiation globale horizontale"),
                              numberUnit(std::isfinite(horizontal) ? horizontal : sumHor, 1, irradiation)) + arrow
            + stage(QStringLiteral("PLAN DES MODULES"), QStringLiteral("Irradiation incidente sur le plan PV"),
                    numberUnit(std::isfinite(collector) ? collector : sumPlane, 1, irradiation)) + arrow;
        const double energyRef = peak * (std::isfinite(collector) ? collector : sumPlane);
        if (energyRef > 0) {
            customerChain += stage(QStringLiteral("REPÈRE THÉORIQUE"), QStringLiteral("Énergie de référence à puissance nominale"),
                                   numberUnit(energyRef, 0, annualKwh)) + arrow;
        }
        if (expectedStudy) {
            for (const QVariant& node : lossNodes) {
                const auto n = node.toMap();
                const double effective = recordedNumber(n, "energy");
                if (n.value(QStringLiteral("id")).toString() != QLatin1String("EffectiveArray") || !(effective >= 0))
                    continue;
                customerChain += stage(QStringLiteral("CHAMP PHOTOVOLTAÏQUE"), QStringLiteral("Énergie effective avant onduleur"),
                                       numberUnit(effective, 0, annualKwh)) + arrow;
                break;
            }
        }
        customerChain += stage(QStringLiteral("RÉSULTAT DE SIMULATION"), QStringLiteral("Électricité photovoltaïque disponible (AC)"),
                               numberUnit(ac, 0, annualKwh));
        if (energyRef > 0)
            customerChain += QStringLiteral("\\datanote{Le ratio de performance (%1) compare la production AC à l’énergie de référence. Ce repère multiplie l’irradiation dans le plan des modules par la puissance crête, avec un éclairement de référence de 1 kW/m\\textsuperscript{2}.}\n")
                .arg(latexText(numberUnit(100 * ac / energyRef, 1, QStringLiteral("%"))));
        QString lossRows;
        for (const QVariant& node : lossNodes) {
            const auto n = node.toMap();
            const QString id = n.value(QStringLiteral("id")).toString();
            const double delta = recordedNumber(n, "deltaPct");
            const QString label = frLossLabel(id, {});
            if (!label.isEmpty() && n.value(QStringLiteral("isLoss")).toBool() && std::isfinite(delta) && std::abs(delta) >= 0.05)
                lossRows += reportRow(label, (delta > 0 ? QStringLiteral("+") : QString()) + numberUnit(delta, 1, QStringLiteral("%")));
        }
        if (!lossRows.isEmpty())
            customerChain += QStringLiteral("\\reportsection{detail-pertes}{Étapes du modèle}\n") + startTable + lossRows + endTable;
        customerChain += expectedStudy
            ? QStringLiteral("\\datanote{La simulation horaire regroupe les effets sur le champ dans l’énergie effective, plutôt que d’attribuer un pourcentage séparé à chaque poste. Les variations par étape, lorsqu’elles sont affichées, ne s’additionnent pas.}\n")
            : QStringLiteral("\\datanote{Les variations par étape sont calculées par rapport à l’étape précédente ; elles ne s’additionnent pas.}\n");

        customerFinance = startTable
            + reportRow(QStringLiteral("Économies sur la facture"), value(sizing, "selfUseSavings", "€/an"))
            + reportRow(QStringLiteral("Recettes de vente du surplus"), value(sizing, "surplusRevenue", "€/an"));
        customerFinance += reportRow(QStringLiteral("Total annuel estimé"), numberUnit(billSavings + saleRevenue, 2, QStringLiteral("€/an"))) + endTable;
        const auto financeInputs = sizingRoot.value(QStringLiteral("financeInputs")).toMap();
        if (financeInputs.value(QStringLiteral("version")).toInt() == 1) {
            auto tariff = [&](const char* key) { return reportValue(financeInputs, QString::fromLatin1(key), QStringLiteral("€/kWh"), 4); };
            if (recordedNumber(financeInputs, "priceBase") >= 0 && recordedNumber(financeInputs, "injectionPrice") >= 0)
                customerFinance += QStringLiteral("{\\small Tarifs retenus pour la simulation : %1 pour l’électricité achetée et %2 pour le surplus vendu.\\par}\n")
                    .arg(latexText(tariff("priceBase")), latexText(tariff("injectionPrice")));
        }
        const double ratePct = financeInputs.value(QStringLiteral("electricityIncreasePct"), 100 * ose::kElecEscalation).toDouble();
        const auto projection = ose::Finance().benefitProjection(billSavings, saleRevenue, ratePct / 100, 30);
        const auto annual = projection.value(QStringLiteral("annual")).toList();
        const double totalSavings = projection.value(QStringLiteral("cumulativeSavings")).toDouble();
        const double totalRevenue = projection.value(QStringLiteral("cumulativeRevenue")).toDouble();
        const auto euro = QStringLiteral("€");
        projectionSource = QStringLiteral("\\panel{\\textbf{Économies et recettes cumulées sur 30 ans}\\hfill{\\Large\\bfseries %1}}\n")
            .arg(latexText(numberUnit(totalSavings + totalRevenue, 0, euro)))
            + startTable
            + reportRow(QStringLiteral("Économies sur la facture"), numberUnit(totalSavings, 0, euro))
            + reportRow(QStringLiteral("Recettes de vente du surplus"), numberUnit(totalRevenue, 0, euro))
            + endTable
            + QStringLiteral("\\reportsection{projection-reperes}{Repères par année}\n"
                             "{\\rowcolors{2}{oselight}{white}\\begin{tabular*}{\\linewidth}{@{\\extracolsep{\\fill}}lrrr@{}}\n"
                             "\\textbf{Année} & \\textbf{Économies} & \\textbf{Vente du surplus} & \\textbf{Total}\\\\\n");
        for (const int year : {1, 5, 10, 15, 20, 25, 30}) {
            const auto v = annual.at(year - 1).toMap();
            const double savings = v.value(QStringLiteral("savings")).toDouble();
            const double revenue = v.value(QStringLiteral("revenue")).toDouble();
            projectionSource += QStringLiteral("%1 & %2 & %3 & %4\\\\\n")
                .arg(QString::number(year), latexText(numberUnit(savings, 0, euro)),
                     latexText(numberUnit(revenue, 0, euro)), latexText(numberUnit(savings + revenue, 0, euro)));
        }
        projectionSource += QStringLiteral("\\end{tabular*}}\\par\n"
            "\\datanote{Scénario en euros courants, non actualisés. Le prix d’achat du kWh augmente de %1 par an à partir de la deuxième année. Le tarif de vente du surplus est supposé constant sur la période ; ce maintien n’est pas garanti. La production valorisée diminue de %2 par an, à répartition des usages constante. Les montants sont arrondis indépendamment.}\n")
            .arg(latexText(numberUnit(ratePct, 2, QStringLiteral("%"))),
                 latexText(numberUnit(projection.value(QStringLiteral("degradationPct")).toDouble(), 2, QStringLiteral("%"))));
        customerFlows = startTable
            + reportRow(QStringLiteral("Production photovoltaïque"), numberUnit(production, 0, annualKwh))
            + reportRow(QStringLiteral("Consommation du site"), numberUnit(load, 0, annualKwh))
            + reportRow(QStringLiteral("Électricité solaire consommée sur place"), numberUnit(localUse, 0, annualKwh))
            + reportRow(QStringLiteral("Surplus envoyé vers le réseau"), numberUnit(surplus, 0, annualKwh))
            + endTable;
        auto share = [](double rate, const QString& label) {
            return QStringLiteral("\\sharebar{%1}{%2}\n")
                .arg(QString::number(rate / 100, 'f', 4), latexText(num(rate, 0) + QStringLiteral(" % — ") + label));
        };
        customerFlows += share(coverageRate, QStringLiteral("part de la consommation couverte par le solaire"));
        if (ownUseRate >= 0 && ownUseRate <= 100)
            customerFlows += share(ownUseRate, QStringLiteral("part de la production solaire consommée sur place"));
        notes = QStringLiteral("Les résultats sont estimés à partir de la météo, de votre profil de consommation et des tarifs retenus. Ces chiffres ne constituent pas une promesse de rentabilité ni une garantie de résultat : la production et les économies réelles peuvent différer des valeurs simulées. Le devis est un document séparé.\\par\n"
                               "\\href{https://entreprendre.service-public.gouv.fr/vosdroits/R2028}{Ressource administrative officielle (Service Public)}.\\par\n");
    }
    QString cgvSource;
    static const QRegularExpression articleHeading(QStringLiteral("^Article [1-9]\\s"));
    for (const QString& line : cgvText.split(QLatin1Char('\n'))) {
        const QString text = line.trimmed();
        if (articleHeading.match(text).hasMatch()) {
            cgvSource += QStringLiteral("\\par\\Needspace{4\\baselineskip}\\noindent\\textbf{%1}\\par\\nopagebreak\n")
                             .arg(latexText(text));
        } else {
            cgvSource += latexText(line) + QLatin1Char('\n');
        }
    }
    auto nonempty = [](const QString& s) { return s.trimmed().isEmpty() ? QStringLiteral("non renseigné") : s; };
    QHash<QString, QString> replacements{
        {QStringLiteral("PROJECT"), latexText(nonempty(project.value(QStringLiteral("name")).toString()))},
        {QStringLiteral("CLIENT"), latexText(nonempty(clientName(project)))},
        {QStringLiteral("ADDRESS"), latexText(clientValue("address"))},
        {QStringLiteral("SITE"), latexText(nonempty(loc.value(QStringLiteral("name"), loc.value(QStringLiteral("label"))).toString()))},
        {QStringLiteral("DATE"), latexText(QLocale(QLocale::French, QLocale::France).toString(QDate::currentDate(), QLocale::LongFormat))},
        {QStringLiteral("COVERSTATUS"), latexText(coverStatus)},
        {QStringLiteral("FRESHNESS"), latexText(freshness)},
        {QStringLiteral("CONFIG"), config}, {QStringLiteral("INDICATORS"), indicators},
        {QStringLiteral("ENERGYFLOW"), energyFlow}, {QStringLiteral("MONTHLY"), monthly}, {QStringLiteral("PRODCHART"), productionChart},
        {QStringLiteral("WEATHERMONTHLY"), weatherMonthly},
        {QStringLiteral("RESOURCE"), resource}, {QStringLiteral("LOSSES"), losses},
        {QStringLiteral("ASSUMPTIONS"), assumptions},
        {QStringLiteral("FINANCE"), finance}, {QStringLiteral("CGV"), cgvSource},
        {QStringLiteral("CONTACT"), contact}, {QStringLiteral("SUMMARY"), summary},
        {QStringLiteral("CUSTOMERFINANCE"), customerFinance}, {QStringLiteral("CUSTOMERCONFIG"), customerConfig},
        {QStringLiteral("PROJECTION"), projectionSource},
        {QStringLiteral("CUSTOMERFLOWS"), customerFlows}, {QStringLiteral("NOTES"), notes},
        {QStringLiteral("CUSTOMEROVERVIEW"), customerOverview}, {QStringLiteral("CUSTOMERINPUTS"), customerInputs},
        {QStringLiteral("CUSTOMERMONTHLY"), customerMonthly}, {QStringLiteral("CUSTOMERCHAIN"), customerChain},
        {QStringLiteral("MATERIEL"), QStringLiteral(
            "% Décommentez et adaptez cet exemple. Indiquez références et quantités, sans prix.\n"
            "% \\reportsection{materiel}{Matériel prévu}\n"
            "% \\begin{itemize}\n"
            "% \\item Modules : quantité, fabricant, référence et puissance unitaire.\n"
            "% \\item Onduleur : quantité, fabricant et référence.\n"
            "% \\item Autres équipements : stockage, fixations, protections et accessoires.\n"
            "% \\end{itemize}\n")}
    };
    const QHash<QString, QString> sectionNames{
        {"PROJECT", "projet"}, {"CLIENT", "client"}, {"ADDRESS", "adresse"}, {"SITE", "site"},
        {"DATE", "date"}, {"COVERSTATUS", "statut-couverture"}, {"FRESHNESS", "statut"},
        {"CONFIG", "configuration"}, {"INDICATORS", "indicateurs"}, {"ENERGYFLOW", "bilan-energetique"},
        {"MONTHLY", "production-mensuelle"}, {"PRODCHART", "graphique-production"},
        {"WEATHERMONTHLY", "meteo-mensuelle"}, {"RESOURCE", "ressource"}, {"LOSSES", "pertes"},
        {"ASSUMPTIONS", "hypotheses"}, {"FINANCE", "bilan-financier"}, {"CGV", "cgv"}, {"MATERIEL", "materiel"},
        {"CONTACT", "destinataire"}, {"SUMMARY", "chiffres-cles"}, {"CUSTOMERFINANCE", "bilan-financier"},
        {"CUSTOMERCONFIG", "configuration"}, {"CUSTOMERFLOWS", "bilan-energetique"}, {"NOTES", "demarches"},
        {"CUSTOMEROVERVIEW", "synthese"}, {"CUSTOMERINPUTS", "hypotheses"},
        {"CUSTOMERMONTHLY", "bilan-mensuel"}, {"CUSTOMERCHAIN", "chaine-energetique"},
        {"PROJECTION", "projection-30-ans"}
    };
    auto writeSource = [&](const QString& name, const QString& text) {
        QFile file(tmp.filePath(name));
        const QByteArray bytes = text.toUtf8();
        return file.open(QIODevice::WriteOnly) && file.write(bytes) == bytes.size() && file.flush();
    };
    if (!QDir(tmp.path()).mkdir(QStringLiteral("sections")))
        return fail(QStringLiteral("Impossible de créer le dossier des sections LaTeX."));
    QStringList sourceFiles{base + QStringLiteral(".tex"), logoName};
    if (!sunDiagramName.isEmpty())
        sourceFiles.append(sunDiagramName);
    // Les données éditables sont des fichiers séparés, jamais rescannés comme modèle.
    const QRegularExpression marker(QStringLiteral("@@([A-Z]+)@@"));
    auto matches = marker.globalMatch(templateText);
    QString tex; qsizetype pos = 0;
    while (matches.hasNext()) {
        const auto m = matches.next();
        const QString key = m.captured(1);
        if (!replacements.contains(key) || !sectionNames.contains(key))
            return fail(QStringLiteral("Section LaTeX inconnue : %1").arg(key));
        const QString name = QStringLiteral("sections/%1.tex").arg(sectionNames.value(key));
        if (!sourceFiles.contains(name)) {
            if (!writeSource(name, replacements.value(key) + QStringLiteral("%\n")))
                return fail(QStringLiteral("Impossible d'écrire la section LaTeX %1.").arg(name));
            sourceFiles.append(name);
        }
        tex += templateText.mid(pos, m.capturedStart() - pos) + QStringLiteral("\\input{%1}").arg(name);
        pos = m.capturedEnd();
    }
    tex += templateText.mid(pos);
    if (!writeSource(sourceFiles.first(), tex) || !writeSource(QStringLiteral("LISEZ-MOI.txt"),
            QStringLiteral("Modifiez les fichiers de sections/ (ex. sections/materiel.tex pour ajouter des références et quantités sans prix).\n"
                           "Le devis reste un PDF distinct.\n"
                           "Dans la version client, les CGV professionnelles sont exclues par défaut. Si elles s'appliquent, suivez le commentaire dans le fichier principal pour les activer.\n"
                           "Conservez ensemble le fichier principal, les sections, logo.png et, le cas échéant, diagramme-solaire.png.\n"
                           "Depuis ce dossier, exécutez deux fois : pdflatex -no-shell-escape -halt-on-error %1\n")
                .arg(sourceFiles.first())))
        return fail(QStringLiteral("Impossible d'écrire le fichier LaTeX principal ou sa notice."));
    sourceFiles.append(QStringLiteral("LISEZ-MOI.txt"));
    const QString pdfName = base + QStringLiteral(".pdf");
    // La deuxième passe rend les signets hyperref disponibles dans le PDF.
    for (int pass = 0; pass < 2; ++pass) {
        QProcess process;
        process.setWorkingDirectory(tmp.path());
        process.setProcessChannelMode(QProcess::MergedChannels);
        process.start(executable, {QStringLiteral("-no-shell-escape"), QStringLiteral("-interaction=nonstopmode"), QStringLiteral("-halt-on-error"), QStringLiteral("-file-line-error"), sourceFiles.first()});
        if (!process.waitForStarted(5000)) return fail(QStringLiteral("Impossible de lancer pdflatex : %1").arg(process.errorString()));
        if (!process.waitForFinished(60000)) {
            process.kill(); process.waitForFinished(5000);
            return fail(QStringLiteral("pdflatex a dépassé 60 secondes ; vérifiez l'installation TeX et les données du projet."));
        }
        if (process.exitStatus() != QProcess::NormalExit || process.exitCode() != 0 || !QFileInfo::exists(tmp.filePath(pdfName)))
            return fail(QStringLiteral("Échec de pdflatex. Vérifiez les paquets TeX et les caractères du projet : %1").arg(QString::fromUtf8(process.readAll()).right(2000)));
    }
    const QString dir = docsDir();
    QTemporaryDir staging(QDir(dir).filePath(QStringLiteral(".rapport-XXXXXX")));
    const QString outputDir = QDir(dir).filePath(base);
    const auto writeError = [&] { return fail(QStringLiteral("Impossible d'enregistrer le PDF et les sources LaTeX dans %1 ; vérifiez les permissions et l'espace disque.").arg(dir)); };
    if (!staging.isValid() || !QDir(staging.path()).mkdir(QStringLiteral("sections")))
        return writeError();
    sourceFiles.append(pdfName);
    for (const QString& file : std::as_const(sourceFiles)) {
        if (!QFile::copy(tmp.filePath(file), staging.filePath(file)))
            return writeError();
    }
    if (!QDir(dir).rename(QFileInfo(staging.path()).fileName(), base))
        return writeError();
    staging.setAutoRemove(false);
    return QDir(outputDir).filePath(pdfName);
}
#endif

} // namespace

PdfExport::PdfExport(QObject* parent) : QObject(parent) {}

QString euro0(double v)
{
    return fr().toString(v, 'f', 0) + QStringLiteral(" €");
}

QString paybackLabel(const QVariantMap& sizing, const QVariantMap& root)
{
    if (root.value(QStringLiteral("paybackAssumptions")).toMap().value(QStringLiteral("version")).toInt() == 1) {
        const QString status = sizing.value(QStringLiteral("paybackStatus")).toString();
        if (status == QLatin1String("not_reached"))
            return QStringLiteral("non atteint sur l'horizon simulé");
        if (status == QLatin1String("not_computable"))
            return QStringLiteral("non calculable avec les données disponibles");
    }
    const QVariant pb = sizing.value(QStringLiteral("paybackYears"), sizing.value(QStringLiteral("payback")));
    bool ok = false;
    const double y = pb.toDouble(&ok);
    if (!pb.isValid() || pb.isNull() || !ok || !std::isfinite(y) || y <= 0)
        return QStringLiteral("non renseigné");
    return QStringLiteral("%1 ans").arg(fr().toString(y, 'f', y >= 10 ? 0 : 1));
}

QString PdfExport::exportSimulationReport(const QVariantMap& project)
{
    m_lastError.clear();
    const QVariantMap form = project.value(QStringLiteral("formState")).toMap();
    const QString mode = form.value(QStringLiteral("energyMode"), QStringLiteral("study")).toString();
    const QVariantMap hourly = project.value(QStringLiteral("hourlyWeatherData")).toMap();
    const bool studyBalances = mode == QLatin1String("study") && !hourly.isEmpty();
    if (studyBalances && !YearPv::hasCompleteHourlyYear(hourly)) {
        m_lastError = YearPv::incompleteHourlyYearError().value(QStringLiteral("error")).toString();
        return {};
    }
    const QVariantMap savedBalances = project.value(QStringLiteral("pvsystBalances")).toMap();
    if (savedBalances.value(QStringLiteral("ok")).toBool()
        && savedBalances.value(QStringLiteral("studyBalances")).toBool() != studyBalances
        && project.value(QStringLiteral("weatherData")).toList().isEmpty()) {
        m_lastError = QStringLiteral("Les balances enregistrées ne correspondent pas au mode choisi : rechargez la météo et recalculez.");
        return {};
    }
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    return exportLatexReport(project, m_lastError);
#endif
    // Le moteur natif ne doit pas produire un nouveau calcul implicite à l'export.
    // Une empreinte globale valide ne certifie toutefois pas chaque résultat.
    const ProjectPipeline pipeline;
    if (project.value(QStringLiteral("resultsFingerprint")).toString().isEmpty()
        || pipeline.isStale(project)) {
        m_lastError = QStringLiteral("Résultats périmés ou traçabilité non vérifiable : recalculez le projet avant l'export PDF natif.");
        return {};
    }
    if (!savedBalances.value(QStringLiteral("ok")).toBool()
        || !reportBalancesCoherent(savedBalances, form)
        || savedBalances.value(QStringLiteral("studyBalances")).toBool() != studyBalances) {
        m_lastError = QStringLiteral("Balances absentes, incohérentes ou incompatibles avec les paramètres actuels : recalculez le projet avant l'export PDF natif.");
        return {};
    }
    const QVariantMap loc = project.value(QStringLiteral("location")).toMap();
    const QVariantMap weatherMeta = project.value(QStringLiteral("weatherMeta")).toMap();
    const QVariantMap site = project.value(QStringLiteral("siteSurvey")).toMap();
    const QVariantMap sizingRoot = project.value(QStringLiteral("sizingResult")).toMap();
    const QVariantMap sizing = sizingRoot.value(QStringLiteral("best")).toMap();
    const QVariantMap grid = project.value(QStringLiteral("gridResult")).toMap();
    const QVariantMap offRoot = project.value(QStringLiteral("offgridResult")).toMap();
    const QVariantMap off = offRoot.value(QStringLiteral("best")).toMap();
    const QVariantMap cable = project.value(QStringLiteral("cableResult")).toMap();
    const QVariantMap pvgis = normalizePvgisPvcalc(
        project.value(QStringLiteral("pvgisPvcalc")).toMap());
    const QVariantMap bill = project.value(QStringLiteral("bill")).toMap();
    const QVariantMap layout = project.value(QStringLiteral("layout")).toMap();
    const QVariantList roofs = layout.value(QStringLiteral("roofs")).toList();
    const QString name = project.value(QStringLiteral("name")).toString().isEmpty()
                             ? QStringLiteral("Projet PV")
                             : project.value(QStringLiteral("name")).toString();
    const QString install = project.value(QStringLiteral("installType")).toString();
    const QString variant = form.value(QStringLiteral("variantName"),
                                       QStringLiteral("Simulation principale"))
                                .toString();

    const double ppeak = form.value(QStringLiteral("Ppeak"),
                                    sizing.value(QStringLiteral("Ppeak"),
                                                 off.value(QStringLiteral("Ppeak"), 3)))
                             .toDouble();
    const double panelWp = form.value(QStringLiteral("panelWp"), 400).toDouble();
    const int nPanels = panelWp > 0 ? int(std::lround(ppeak * 1000.0 / panelWp)) : 0;
    const double panelArea = form.value(QStringLiteral("panelArea"), 2.0).toDouble();
    const double tilt = form.value(QStringLiteral("tilt"), 30).toDouble();
    const double azimuth = form.value(QStringLiteral("azimuth"), 0).toDouble();

    const auto sizingNumber = [&](const char* key, const QString& unit, int precision) {
        const QVariant v = sizing.value(QString::fromLatin1(key));
        bool ok = false;
        const double n = v.toDouble(&ok);
        return v.isValid() && !v.isNull() && ok && std::isfinite(n)
            ? num(n, precision) + QStringLiteral(" ") + unit
            : QStringLiteral("non renseigné");
    };
    const QString autoconsoRate = sizingNumber("autoconsoRate", QStringLiteral("%"), 1);
    const QString coverage = sizingNumber("coverage", QStringLiteral("%"), 1);
    const QString autoconsoKwh = sizingNumber("autoconso", QStringLiteral("kWh/an"), 0);
    const QString injectedKwh = sizingNumber("injected", QStringLiteral("kWh/an"), 0);
    const double annualBill = sizingRoot.value(QStringLiteral("annualBill")).toDouble();
    const bool hasFinance = !sizing.isEmpty();

    const QVariantMap balances = savedBalances;
    const QVariantMap kpi = balances.value(QStringLiteral("kpi")).toMap();
    double eAnnual = kpi.value(QStringLiteral("E_Grid_y")).toDouble();
    if (eAnnual <= 0)
        eAnnual = sizing.value(QStringLiteral("E_annual")).toDouble();
    if (eAnnual <= 0)
        eAnnual = grid.value(QStringLiteral("E_annual")).toDouble();
    const QVariantList balMonths = balances.value(QStringLiteral("balancesMonthly")).toList();
    const QVariantList lossDiag = balances.value(QStringLiteral("lossDiagram")).toList();
    const QVariantMap lossTree = balances.value(QStringLiteral("lossTree")).toMap().isEmpty()
                                     ? form.value(QStringLiteral("lossTree")).toMap()
                                     : balances.value(QStringLiteral("lossTree")).toMap();
    const double eGrid = kpi.value(QStringLiteral("E_Grid_y"), eAnnual).toDouble();
    const double specific = kpi.value(QStringLiteral("specificYield"),
                                      ppeak > 0 ? eGrid / ppeak : 0)
                                .toDouble();
    const double prPct = kpi.value(QStringLiteral("PR_pct")).toDouble();

    const QVariantList monthlyKwh = project.value(QStringLiteral("monthlyKwh")).toList().isEmpty()
                                        ? bill.value(QStringLiteral("monthlyKwh")).toList()
                                        : project.value(QStringLiteral("monthlyKwh")).toList();

    const QString locName = loc.value(QStringLiteral("name")).toString().isEmpty()
                                ? (loc.value(QStringLiteral("label")).toString().isEmpty()
                                       ? QStringLiteral("—")
                                       : loc.value(QStringLiteral("label")).toString())
                                : loc.value(QStringLiteral("name")).toString();
    const double lat = loc.value(QStringLiteral("lat")).toDouble();
    const double lon = loc.value(QStringLiteral("lon")).toDouble();
    const double pac = form.value(QStringLiteral("pacNom"), ppeak * 0.9).toDouble();
    const QString meteoSrc = weatherMeta.value(QStringLiteral("source")).toString().trimmed().isEmpty()
                                 ? QStringLiteral("non renseignée")
                                 : weatherMeta.value(QStringLiteral("source")).toString();

    // — valeurs complémentaires du rapport PV*SOL —
    const double battKwh = form.value(QStringLiteral("battKwh"),
                                      off.value(QStringLiteral("battKwh"), 0)).toDouble();
    const QString client = clientName(project);
    const QVariantMap clientM = clientMap(project);
    const QString ref = makeRef();
    const bool isOffgrid = (install == QLatin1String("offgrid"));
    const bool hasBattery = battKwh > 0 || install == QLatin1String("hybrid")
                            || install == QLatin1String("offgrid");
    const QString destLabel = isOffgrid ? QStringLiteral("Consommation")
                                        : QStringLiteral("Réseau");
    const double co2Kg = (eGrid > 0 ? eGrid : eAnnual) * 0.052;
    double totalLoad = 0.0;
    for (const QVariant& v : monthlyKwh)
        totalLoad += v.toDouble();

    initNativeAssets();
    const QImage logo(QStringLiteral(":/data/branding/cb4tech-logo.png"));
    if (logo.isNull()) {
        m_lastError = QStringLiteral("Impossible de charger le logo CB4TECH.");
        return {};
    }
    QFile cgvFile(QStringLiteral(":/data/cgv/cb4tech.txt"));
    if (!cgvFile.open(QIODevice::ReadOnly))
        return {};
    const QString cgvText = QString::fromUtf8(cgvFile.readAll());
    if (cgvFile.error() != QFileDevice::NoError || cgvText.trimmed().isEmpty())
        return {};

    const QString path = docsDir() + QStringLiteral("/rapport_")
                         + name.toLower()
                               .replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")),
                                        QStringLiteral("_"))
                               .left(40)
                         + QStringLiteral("_")
                         + QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd_HHmmss_zzz"))
                         + QStringLiteral("_")
                         + QUuid::createUuid().toString(QUuid::Id128).left(8)
                         + QStringLiteral(".pdf");

    QPdfWriter writer(path);
    writer.setTitle(QStringLiteral("Rapport d'étude photovoltaïque — %1").arg(name));
    writer.setCreator(QStringLiteral("Open Solar Energy %1").arg(QStringLiteral(OSE_APP_VERSION)));
    writer.setPageSize(QPageSize(QPageSize::A4));
    writer.setResolution(120);

    QPainter painter(&writer);
    if (!painter.isActive()) {
        m_lastError = QStringLiteral("Impossible de créer le fichier PDF.");
        return {};
    }

    PdfCtx c;
    c.begin(&writer, &painter);
    int pageNo = 1;
    c.beforeNewPage = [&]() {
        painter.save();
        drawFooter(c, name, pageNo++);
        painter.restore();
    };
    auto endPage = [&]() { c.newPage(); };
    const QString headerLeft = QStringLiteral("%1 / %2 / Réf. %3")
                                   .arg(name,
                                        client.isEmpty() ? QStringLiteral("—") : client,
                                        ref);
    auto startSection = [&](const QString& title) {
        drawPvBand(c, headerLeft, title);
        drawPvH1(c, title);
    };

    // ═══════════════ COUVERTURE ═══════════════
    c.setFont(15, true);
    c.p->setPen(kPrimary);
    c.p->drawText(c.margin, c.y + 12,
                  QStringLiteral("Open Solar Energy"));
    c.y += 26;

    const int blockTop = c.y;
    const int rightX = c.margin + c.contentW / 2;
    const QSize logoSize = logo.size().scaled(QSize(c.contentW / 2 - 16, 85),
                                               Qt::KeepAspectRatio);
    const QRect logoRect(QPoint(c.margin, blockTop + 6), logoSize);
    c.p->save();
    c.p->setRenderHint(QPainter::SmoothPixmapTransform);
    c.p->drawImage(logoRect, logo);
    c.p->restore();
    QStringList clientLines;
    clientLines << (client.isEmpty() ? QStringLiteral("—") : client);
    if (!clientM.value(QStringLiteral("address")).toString().isEmpty())
        clientLines << clientM.value(QStringLiteral("address")).toString();
    const QString zipCity = QStringLiteral("%1 %2")
                                .arg(clientM.value(QStringLiteral("zip")).toString(),
                                     clientM.value(QStringLiteral("city")).toString())
                                .trimmed();
    if (!zipCity.isEmpty())
        clientLines << zipCity;
    if (!clientM.value(QStringLiteral("phone")).toString().isEmpty())
        clientLines << clientM.value(QStringLiteral("phone")).toString();
    if (!clientM.value(QStringLiteral("email")).toString().isEmpty())
        clientLines << clientM.value(QStringLiteral("email")).toString();
    clientLines << QStringLiteral("Réf. : %1").arg(ref);

    c.setFont(8);
    c.p->setPen(kMuted);
    c.p->drawText(rightX, blockTop, QStringLiteral("CLIENT"));
    c.p->setPen(kText);
    int rb = blockTop + 14;
    for (const QString& l : clientLines) {
        c.p->drawText(rightX, rb, l);
        rb += 13;
    }
    c.y = std::max(rb, logoRect.bottom() + 1) + 16;

    c.p->setPen(QPen(kPrimary, 2.5));
    c.p->drawLine(c.margin, c.y, c.margin + c.contentW, c.y);
    c.y += 30;

    c.setFont(22, true);
    c.p->setPen(kPvNavy);
    c.p->drawText(c.margin, c.y, name);
    c.y += 28;
    c.setFont(10);
    c.p->setPen(kMuted);
    c.p->drawText(c.margin, c.y,
                  QStringLiteral("Votre installation photovoltaïque — %1").arg(installLabel(install)));
    c.y += 20;

    c.setFont(10);
    c.p->setPen(kText);
    c.para(QStringLiteral("Adresse de l'installation : %1%2")
               .arg(locName)
               .arg((std::abs(lat) + std::abs(lon) > 0.01)
                        ? QStringLiteral(" (%1° N, %2° E)")
                              .arg(lat, 0, 'f', 4)
                              .arg(lon, 0, 'f', 4)
                        : QString()),
           10);
    c.para(QStringLiteral("Description du projet : %1, %2 modules de %3 Wc, %4, "
                          "production simulée d'environ %5 kWh/an.")
               .arg(installLabel(install))
               .arg(nPanels)
               .arg(num(panelWp, 0))
               .arg(hasBattery ? QStringLiteral("avec batterie")
                               : QStringLiteral("sans batterie"))
               .arg(num(eGrid > 0 ? eGrid : eAnnual, 0)),
           9);
    c.para(QStringLiteral("Date : %1").arg(fr().toString(QDate::currentDate(), QLocale::LongFormat)), 9);
    c.para(QStringLiteral("Référence : %1").arg(ref), 9);

    c.y += 30;
    c.para(QStringLiteral("Créé avec Open Solar Energy %1").arg(QStringLiteral(OSE_APP_VERSION)),
           8, kMuted);
    endPage();

    // ═══════════════ 1. APERÇU DU PROJET ═══════════════
    startSection(QStringLiteral("1. Aperçu du projet"));
    c.para(QStringLiteral("L'empreinte globale des paramètres correspond au projet enregistré ; elle ne garantit pas la provenance ou la fraîcheur propre à chaque résultat. Vérifiez les calculs avant utilisation."), 8, kMuted);
    drawOverviewFigure(c, ppeak);
    drawPvH2(c, QStringLiteral("Système PV"));
    drawKvGrid(c,
               {{QStringLiteral("Type de système"), installLabel(install)},
                {QStringLiteral("Source météo enregistrée"), meteoSrc},
                {QStringLiteral("Puissance du générateur PV"),
                 QStringLiteral("%1 kWc").arg(num(ppeak, 2))},
                {QStringLiteral("Surface du générateur PV"),
                 QStringLiteral("%1 m²").arg(num(nPanels * panelArea, 1))},
                {QStringLiteral("Nombre de modules"), QString::number(nPanels)},
                {QStringLiteral("Onduleurs (quantité)"), QStringLiteral("Non renseignée")},
                {QStringLiteral("Batteries (quantité)"), QStringLiteral("Non renseignée")}},
               2);
    endPage();

    // ═══════════════ 2. PRODUCTION PRÉVISIONNELLE ═══════════════
    startSection(QStringLiteral("2. Production prévisionnelle"));
    drawPrincipleSchema(c, hasBattery, destLabel);
    drawPvH2(c, QStringLiteral("Production prévisionnelle"));
    drawKvGrid(c,
               {{QStringLiteral("Puissance du générateur PV"),
                 QStringLiteral("%1 kWc").arg(num(ppeak, 2))},
                {QStringLiteral("Productible spécifique"),
                 QStringLiteral("%1 kWh/kWc").arg(num(specific, 0))},
                {QStringLiteral("Performance Ratio (PR)"),
                 prPct > 0 ? QStringLiteral("%1 %").arg(num(prPct, 1))
                           : QStringLiteral("—")},
                {QStringLiteral("Pertes par ombrage"),
                 site.value(QStringLiteral("annualLossPct")).toDouble() > 0
                     ? QStringLiteral("%1 %")
                           .arg(num(site.value(QStringLiteral("annualLossPct")).toDouble(), 1))
                     : QStringLiteral("—")}},
               2);
    drawPvH2(c, QStringLiteral("Bilan énergétique"));
    if (!sizing.isEmpty())
        c.para(sizingPhaseNotice(sizingRoot), 7, kMuted);
    drawKvGrid(c,
               {{QStringLiteral("Énergie AC produite"),
                 QStringLiteral("%1 kWh/an").arg(num(eGrid > 0 ? eGrid : eAnnual, 0))},
                {QStringLiteral("Autoconsommation simulée"),
                 autoconsoKwh},
                {QStringLiteral("Injection réseau"),
                 injectedKwh}},
               2);
    c.para(QStringLiteral("E_Grid désigne l'énergie AC disponible avant répartition entre consommation, batterie et réseau : elle ne représente pas nécessairement l'injection. Production AC et flux d’autoconsommation / injection proviennent de simulations aux périmètres potentiellement différents : ils ne sont pas additifs et leur écart ne représente pas les pertes de batterie."), 7, kMuted);
    drawPvH2(c, QStringLiteral("Indicateurs"));
    drawKvGrid(c,
               {{QStringLiteral("Taux d'autoconsommation"),
                 autoconsoRate},
                {QStringLiteral("Émissions de CO₂ évitées"),
                 QStringLiteral("%1 kg/an").arg(num(co2Kg, 0))},
                {QStringLiteral("Taux d'autosuffisance"),
                 coverage}},
               2);
    endPage();

    // ═══════════════ 3. ANALYSE FINANCIÈRE (SYNTHÈSE) ═══════════════
    startSection(QStringLiteral("3. Analyse financière"));
    if (!hasFinance) {
        c.para(QStringLiteral("Pas de résultat financier — lancez le dimensionnement "
                              "puis le calcul avant de générer ce rapport."),
               10, kMuted);
    } else {
        c.para(sizingPhaseNotice(sizingRoot), 7, kMuted);
        c.para(QStringLiteral("Gain annuel total simulé : %1").arg(sizingNumber("savings", QStringLiteral("€/an"), 0)), 9);
        c.para(QStringLiteral("Économies sur la facture : %1").arg(sizingNumber("selfUseSavings", QStringLiteral("€/an"), 2)), 9);
        c.para(QStringLiteral("Recettes de vente du surplus : %1").arg(sizingNumber("surplusRevenue", QStringLiteral("€/an"), 2)), 9);
        c.para(QStringLiteral("Temps de retour simulé : %1").arg(paybackLabel(sizing, sizingRoot)), 9);
        c.para(QStringLiteral("Le gain inclut la valorisation du surplus. Le temps de retour dépend des hypothèses du modèle et reste indicatif."), 7, kMuted);
        if (sizingRoot.value(QStringLiteral("paybackAssumptions")).toMap().value(QStringLiteral("version")).toInt() != 1)
            c.para(QStringLiteral("Les hypothèses du temps de retour ne sont pas enregistrées avec ce résultat et ne peuvent pas être reconstituées."), 7, kMuted);
        if (sizingRoot.value(QStringLiteral("financeInputs")).toMap().value(QStringLiteral("version")).toInt() != 1)
            c.para(QStringLiteral("Les tarifs effectivement utilisés ne sont pas enregistrés ; recalculer pour les tracer."), 7, kMuted);
        c.para(QStringLiteral("Les résultats ont été calculés à l'aide d'un modèle "
                              "mathématique d'Open Solar Energy. Le rendement réel de "
                              "l'installation peut différer en raison des variations "
                              "météorologiques, du rendement des modules et de l'onduleur, "
                              "et d'autres facteurs."),
               7, kMuted);
    }
    endPage();

    // ═══════════════ 4. CONFIGURATION DU SYSTÈME ═══════════════
    startSection(QStringLiteral("4. Configuration du système"));
    drawPvH2(c, QStringLiteral("Données système"));
    drawKvGrid(c,
               {{QStringLiteral("Type de système"), installLabel(install)},
                {QStringLiteral("Puissance crête"), QStringLiteral("%1 kWc").arg(num(ppeak, 2))},
                {QStringLiteral("Surface"), QStringLiteral("%1 m²").arg(num(nPanels * panelArea, 1))},
                {QStringLiteral("Modules"),
                 QStringLiteral("%1 × %2 Wc").arg(nPanels).arg(num(panelWp, 0))},
                {QStringLiteral("Onduleurs (quantité)"), QStringLiteral("Non renseignée")},
                {QStringLiteral("Batterie"),
                 battKwh > 0 ? QStringLiteral("%1 kWh").arg(num(battKwh, 1))
                             : QStringLiteral("—")}},
               2);

    drawPvH2(c, QStringLiteral("Données climatiques"));
    drawKvGrid(c,
               {{QStringLiteral("Localisation"), locName},
                {QStringLiteral("Source des valeurs"), meteoSrc},
                {QStringLiteral("Résolution des données"),
                 form.value(QStringLiteral("energyMode")).toString() == QLatin1String("study")
                     ? QStringLiteral("1 h (mode étude)")
                     : QStringLiteral("Mensuelle")},
                {QStringLiteral("Diffuse sur plan horizontal"), QStringLiteral("Erbs")},
                {QStringLiteral("Irradiation sur plan incliné"),
                 QStringLiteral("Hay & Davies (HDKR)")},
                {QStringLiteral("Albédo (défaut)"), QStringLiteral("0,20")}},
               2);

    drawPvH2(c, QStringLiteral("Consommation"));
    drawKvGrid(c,
               {{QStringLiteral("Consommation totale"),
                 totalLoad > 0 ? QStringLiteral("%1 kWh/an").arg(num(totalLoad, 0))
                               : QStringLiteral("—")},
                {QStringLiteral("Facture annuelle de référence"),
                 annualBill > 0 ? euro0(annualBill) + QStringLiteral("/an")
                                : QStringLiteral("—")},
                {QStringLiteral("Taux de couverture (autosuffisance)"),
                 coverage}},
               2);

    drawPvH2(c, QStringLiteral("Zones de modules"));
    const QString panelName = form.value(QStringLiteral("panelModel")).toString().isEmpty()
                                  ? QStringLiteral("Module %1 Wc").arg(num(panelWp, 0))
                                  : form.value(QStringLiteral("panelModel")).toString();
    const QString panelMfr = form.value(QStringLiteral("panelManufacturer")).toString();
    if (roofs.isEmpty()) {
        drawKvGrid(c,
                   {{QStringLiteral("Zone"), QStringLiteral("Toiture")},
                    {QStringLiteral("Modules"),
                     QStringLiteral("%1 × %2").arg(nPanels).arg(panelName)},
                    {QStringLiteral("Fabricant"),
                     panelMfr.isEmpty() ? QStringLiteral("—") : panelMfr},
                    {QStringLiteral("Inclinaison"), QStringLiteral("%1 °").arg(num(tilt, 1))},
                    {QStringLiteral("Orientation"),
                     QStringLiteral("%1 ° (0 = Sud)").arg(num(azimuth, 1))},
                    {QStringLiteral("Type de pose"), QStringLiteral("Non renseigné")},
                    {QStringLiteral("Surface"),
                     QStringLiteral("%1 m²").arg(num(nPanels * panelArea, 1))}},
                   2);
    } else {
        int zi = 1;
        for (const QVariant& rv : roofs) {
            const QVariantMap r = rv.toMap();
            const QVariantList pos = r.value(QStringLiteral("positions")).toList();
            const double rtilt = pos.isEmpty()
                                     ? tilt
                                     : pos.first().toMap().value(QStringLiteral("tilt"), tilt).toDouble();
            const double raz = r.value(QStringLiteral("azimuth"), azimuth).toDouble();
            const int rn = r.value(QStringLiteral("nPanels"), 0).toInt();
            const double rw = r.value(QStringLiteral("panelW"), 0).toDouble();
            const double rh = r.value(QStringLiteral("panelH"), 0).toDouble();
            const double rsurf = (rw > 0 && rh > 0) ? rn * rw * rh : rn * panelArea;
            const QString zoneName = r.value(QStringLiteral("name")).toString().isEmpty()
                                         ? QStringLiteral("Zone %1").arg(zi)
                                         : r.value(QStringLiteral("name")).toString();
            const QString pose = QStringLiteral("Non renseigné");
            drawKvGrid(c,
                       {{QStringLiteral("Zone"), zoneName},
                        {QStringLiteral("Modules"),
                         QStringLiteral("%1 × %2").arg(rn).arg(panelName)},
                        {QStringLiteral("Fabricant"),
                         panelMfr.isEmpty() ? QStringLiteral("—") : panelMfr},
                        {QStringLiteral("Inclinaison"), QStringLiteral("%1 °").arg(num(rtilt, 1))},
                        {QStringLiteral("Orientation"),
                         QStringLiteral("%1 ° (0 = Sud)").arg(num(raz, 1))},
                        {QStringLiteral("Type de pose"), pose},
                        {QStringLiteral("Surface"),
                         QStringLiteral("%1 m²").arg(num(rsurf, 1))}},
                       2);
            ++zi;
        }
    }

    drawPvH2(c, QStringLiteral("Onduleur"));
    drawKvGrid(c,
               {{QStringLiteral("Modèle"),
                 form.value(QStringLiteral("inverterModel")).toString().isEmpty()
                     ? QStringLiteral("Non renseigné")
                     : form.value(QStringLiteral("inverterModel")).toString()},
                {QStringLiteral("Fabricant"),
                 form.value(QStringLiteral("inverterManufacturer")).toString().isEmpty()
                     ? QStringLiteral("—")
                     : form.value(QStringLiteral("inverterManufacturer")).toString()},
                {QStringLiteral("Quantité"), QStringLiteral("Non renseignée")},
                {QStringLiteral("Facteur de dimensionnement (DC/AC)"),
                 QStringLiteral("%1").arg(num(ppeak / std::max(0.1, pac), 2))},
                {QStringLiteral("Puissance AC"), QStringLiteral("%1 kWac").arg(num(pac, 2))}},
               2);

    if (!lossTree.isEmpty()) {
        drawPvH2(c, QStringLiteral("Pertes du système"));
        QList<QPair<QString, QString>> lossRows;
        const QList<QPair<QString, QString>> lossKeys{
            {QStringLiteral("soiling"), QStringLiteral("Salissures")},
            {QStringLiteral("iam"), QStringLiteral("IAM")},
            {QStringLiteral("lid"), QStringLiteral("LID")},
            {QStringLiteral("mismatch"), QStringLiteral("Mismatch")},
            {QStringLiteral("ohmicDc"), QStringLiteral("Ohmique DC")},
            {QStringLiteral("ohmicAc"), QStringLiteral("Ohmique AC")},
            {QStringLiteral("availability"), QStringLiteral("Indisponibilité")},
            {QStringLiteral("quality"), QStringLiteral("Qualité modules")},
        };
        for (const auto& k : lossKeys)
            if (lossTree.contains(k.first))
                lossRows.append({k.second,
                                 QStringLiteral("%1 %").arg(num(lossTree.value(k.first).toDouble(), 2))});
        if (!lossRows.isEmpty())
            drawKvGrid(c, lossRows, 2);
    }

    if (!cable.isEmpty()) {
        drawPvH2(c, QStringLiteral("Câblage"));
        const QVariantMap cableRec = cable.value(QStringLiteral("recommended")).toMap();
        drawKvGrid(c,
                   {{QStringLiteral("Circuit"),
                     cable.value(QStringLiteral("circuit")).toString().toUpper()},
                    {QStringLiteral("Matériau"),
                     cable.value(QStringLiteral("material")).toString().isEmpty()
                         ? QStringLiteral("Cuivre")
                         : cable.value(QStringLiteral("material")).toString()},
                    {QStringLiteral("Section recommandée"),
                     cableRec.value(QStringLiteral("section")).toDouble() > 0
                         ? QStringLiteral("%1 mm²").arg(num(cableRec.value(QStringLiteral("section")).toDouble(), 1))
                         : QStringLiteral("—")},
                    {QStringLiteral("Chute de tension"),
                     cableRec.value(QStringLiteral("dropPct")).toDouble() > 0
                         ? QStringLiteral("%1 %").arg(num(cableRec.value(QStringLiteral("dropPct")).toDouble(), 2))
                         : QStringLiteral("—")}},
                   2);
    }

    if (battKwh > 0) {
        drawPvH2(c, QStringLiteral("Batterie"));
        drawKvGrid(c,
                   {{QStringLiteral("Modèle"),
                     form.value(QStringLiteral("batteryModel")).toString().isEmpty()
                         ? QStringLiteral("—")
                         : form.value(QStringLiteral("batteryModel")).toString()},
                    {QStringLiteral("Fabricant"),
                     form.value(QStringLiteral("batteryManufacturer")).toString().isEmpty()
                         ? QStringLiteral("—")
                         : form.value(QStringLiteral("batteryManufacturer")).toString()},
                    {QStringLiteral("Capacité"), QStringLiteral("%1 kWh").arg(num(battKwh, 1))},
                    {QStringLiteral("Quantité"), QStringLiteral("Non renseignée")}},
                   2);
    }

    drawPvH2(c, QStringLiteral("Raccordement AC"));
    drawKvGrid(c,
               {{QStringLiteral("Réseau"), isOffgrid ? QStringLiteral("Hors réseau") : QStringLiteral("Réseau public (à confirmer)")},
                {QStringLiteral("Concept d'injection"),
                 isOffgrid ? QStringLiteral("Hors réseau (autoconsommation)")
                           : QStringLiteral("Injection du surplus")},
                {QStringLiteral("Facteur de puissance (cos φ)"), QStringLiteral("1,0")}},
               2);
    endPage();

    // ═══════════════ 5. RÉSULTATS DE SIMULATION ═══════════════
    startSection(QStringLiteral("5. Résultats de simulation"));
    drawPvH2(c, QStringLiteral("Bilan énergétique détaillé"));
    drawKvGrid(c,
               {{QStringLiteral("Énergie produite (AC)"),
                 QStringLiteral("%1 kWh/an").arg(num(eGrid > 0 ? eGrid : eAnnual, 0))},
                {QStringLiteral("Productible spécifique"),
                 QStringLiteral("%1 kWh/kWc/an").arg(num(specific, 0))},
                {QStringLiteral("Performance Ratio (PR)"),
                 prPct > 0 ? QStringLiteral("%1 %").arg(num(prPct, 1))
                           : QStringLiteral("—")},
                {QStringLiteral("Indice final (Yf)"),
                 QStringLiteral("%1 kWh/kWc/j")
                     .arg(num(kpi.value(QStringLiteral("Yf_d")).toDouble(), 2))},
                {QStringLiteral("Autoconsommation"),
                 autoconsoKwh},
                {QStringLiteral("Injection réseau"),
                 injectedKwh}},
               2);
    c.para(QStringLiteral("E_Grid désigne l'énergie AC disponible avant répartition entre consommation, batterie et réseau : elle ne représente pas nécessairement l'injection. Production AC et flux d’autoconsommation / injection proviennent de simulations aux périmètres potentiellement différents : ils ne sont pas additifs et leur écart ne représente pas les pertes de batterie."), 7, kMuted);
    if (balMonths.isEmpty()) {
        c.para(QStringLiteral("Bilan mensuel indisponible — lancez Dimensionnement → "
                              "Calculer (nécessite la météo)."),
               9, kMuted);
    } else {
        drawMonthlyBarsDual(c, balMonths, monthlyKwh);
        drawBalancesTable(c, balMonths, kpi);
        if (balances.value(QStringLiteral("studyBalances")).toBool())
            c.para(QStringLiteral("Étude : le PR utilise l’irradiation horaire dans le plan des modules, sans ombrage. GlobEff s’entend après ombrage géométrique."), 7, kMuted);
        drawNormalizedYields(c, kpi);
    }
    endPage();

    // ═══════════════ 6. DIAGRAMME DES PERTES ═══════════════
    startSection(QStringLiteral("6. Diagramme des pertes"));
    if (lossDiag.isEmpty()) {
        c.para(QStringLiteral("Diagramme indisponible — lancez Dimensionnement → "
                              "Calculer (nécessite la météo)."),
               9, kMuted);
    } else {
        if (balances.value(QStringLiteral("studyBalances")).toBool())
            c.para(QStringLiteral("En mode étude, les pertes forfaitaires sont regroupées avant l’onduleur, y compris les pertes AC ; EArray est donc une énergie effective et non une mesure DC physique."), 7, kMuted);
        drawLossDiagramVisual(c, lossDiag);
    }
    endPage();

    // ═══════════════ 7. PLANS ET LISTE DES PIÈCES ═══════════════
    startSection(QStringLiteral("7. Plans et liste des pièces"));
    drawCircuitDiagram(c, hasBattery, destLabel);
    drawPartsList(c, form, nPanels);
    endPage();

    // ═══════════════ 8. ANNEXE PVGIS + MÉTHODOLOGIE ═══════════════
    startSection(QStringLiteral("8. Annexe — PVGIS et méthodologie"));
    drawPvH2(c, QStringLiteral("Contrôle croisé PVGIS (JRC)"));
    if (pvgis.value(QStringLiteral("ok")).toBool() || pvgis.value(QStringLiteral("E_y")).toDouble() > 0) {
        drawKvGrid(c,
                   {{QStringLiteral("Localisation"),
                     QStringLiteral("%1 °N, %2 °E").arg(lat, 0, 'f', 4).arg(lon, 0, 'f', 4)},
                    {QStringLiteral("Base de rayonnement / météo"),
                     QStringLiteral("%1 / %2")
                         .arg(pvgis.value(QStringLiteral("radiation_db")).toString(),
                              pvgis.value(QStringLiteral("meteo_db")).toString())},
                    {QStringLiteral("Période"),
                     (pvgis.value(QStringLiteral("year_min")).toInt() > 0)
                         ? QStringLiteral("%1–%2")
                               .arg(pvgis.value(QStringLiteral("year_min")).toInt())
                               .arg(pvgis.value(QStringLiteral("year_max")).toInt())
                         : QStringLiteral("—")},
                    {QStringLiteral("Pente / azimut"),
                     QStringLiteral("%1 ° / %2 °")
                         .arg(num(pvgis.value(QStringLiteral("tilt"), tilt).toDouble(), 1))
                         .arg(num(pvgis.value(QStringLiteral("azimuth"), azimuth).toDouble(), 1))},
                    {QStringLiteral("Production annuelle E_y"),
                     QStringLiteral("%1 kWh/an").arg(num(pvgis.value(QStringLiteral("E_y")).toDouble(), 1))},
                    {QStringLiteral("Irradiation H(i)_y"),
                     QStringLiteral("%1 kWh/m²/an")
                         .arg(num(pvgis.value(QStringLiteral("H_i_y")).toDouble(), 1))}},
                   2);
        const QVariantList pvgisMonths = pvgis.value(QStringLiteral("monthly")).toList();
        drawPvgisMonthlyTable(c, pvgisMonths, pvgis);
        if (!pvgisMonths.isEmpty())
            drawSimpleMonthlyBars(c, pvgisMonths, QStringLiteral("E_m"),
                                  QStringLiteral("Production mensuelle E_m (kWh) — PVGIS"), kPvBar);
    } else {
        c.para(QStringLiteral("Aucune simulation PVcalc enregistrée sur ce projet."), 9, kMuted);
    }
    if (!balMonths.isEmpty())
        drawOsePvgisStyleTable(c, balMonths, prPct);

    drawPvH2(c, QStringLiteral("Méthodologie et limites"));
    c.para(QStringLiteral(
               "• Structure type PV*SOL : bilan GlobHor → E_Grid, PR IEC 61724, "
               "diagramme des pertes séquentiel, indices Yr/Ya/Yf.\n"
               "• Productible OSE : météo du projet + transposition HDKR ; ombrage du "
               "site si renseigné ; mode Étude = profil horaire.\n"
               "• LossTree = facteurs utilisateur (salissures, IAM, LID, mismatch…) "
               "appliqués en chaîne.\n"
               "• Hors périmètre : schéma unifilaire détaillé, Consuel / Enedis, "
               "études de structure et d'étanchéité.\n"
               "• Ce rapport est une simulation et ne constitue pas un engagement commercial."),
           8, kMuted);

    // L'information administrative est distincte des clauses contractuelles.
    endPage();
    startSection(QStringLiteral("9. Informations administratives et CGV"));
    c.para(QStringLiteral("Ressource administrative officielle à vérifier selon le projet :"), 8, kText);
    c.para(QStringLiteral("https://entreprendre.service-public.gouv.fr/vosdroits/R2028"), 8, kPvBlue);
    c.para(QStringLiteral("Ce lien ne constitue pas une autorisation automatique. "
                          "L'application ne remplit ni ne soumet le formulaire Cerfa."), 8, kText);

    endPage();
    startSection(QStringLiteral("Annexe — Conditions générales de vente CB4TECH"));
    c.para(QStringLiteral("Les CGV sont destinées exclusivement à une clientèle professionnelle, conformément à leur texte. Leur applicabilité au client et au projet doit être vérifiée ; leur présence en annexe ne suffit pas à l'établir."), 8, kText);
    // Chaque ligne source est mise en forme indépendamment : QTextLayout permet
    // aussi de couper les champs pointillés et les mots plus larges que la page.
    // Le contrôle est fait avant chaque ligne visuelle, pas sur un bloc entier.
    const QStringList sourceLines = cgvText.split(QLatin1Char('\n'));
    for (const QString& sourceLine : sourceLines) {
        const bool heading = sourceLine.startsWith(QStringLiteral("Article "))
                             || sourceLine.trimmed().startsWith(QStringLiteral("ANNEXE :"))
                             || sourceLine.startsWith(QStringLiteral("CONDITIONS GÉNÉRALES"));
        c.setFont(8, heading);
        c.p->setPen(heading ? kPvNavy : kText);
        if (sourceLine.isEmpty()) {
            const int height = c.p->fontMetrics().height();
            if (c.y + height > c.pageH - c.margin) {
                c.newPage();
                drawPvBand(c, headerLeft, QStringLiteral("CGV CB4TECH — suite"));
            } else {
                c.y += height;
            }
            continue;
        }
        QTextLayout textLayout(sourceLine, c.p->font(), c.p->device());
        QTextOption option;
        option.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        textLayout.setTextOption(option);
        textLayout.beginLayout();
        while (true) {
            QTextLine line = textLayout.createLine();
            if (!line.isValid())
                break;
            line.setLineWidth(c.contentW);
            line.setPosition(QPointF(0, 0));
        }
        textLayout.endLayout();
        for (int i = 0; i < textLayout.lineCount(); ++i) {
            const QTextLine line = textLayout.lineAt(i);
            const int height = int(std::ceil(line.height()));
            if (c.y + height > c.pageH - c.margin) {
                c.newPage();
                drawPvBand(c, headerLeft, QStringLiteral("CGV CB4TECH — suite"));
                c.setFont(8, heading);
                c.p->setPen(heading ? kPvNavy : kText);
            }
            line.draw(c.p, QPointF(c.margin, c.y));
            c.y += height;
        }
    }

    drawFooter(c, name, pageNo);
    painter.end();
    return path;
}

QVariantList PdfExport::previewPages(const QString& pdfPath, int maxPages) const
{
    QVariantList out;
    if (pdfPath.isEmpty() || !QFileInfo::exists(pdfPath))
        return out;

#if defined(OSE_HAS_QPDFDOCUMENT)
    QPdfDocument doc;
    if (doc.load(pdfPath) != QPdfDocument::Error::None)
        return out;

    const int n = std::min(doc.pageCount(), std::max(1, maxPages));
    const QString tmp = QStandardPaths::writableLocation(QStandardPaths::TempLocation)
                        + QStringLiteral("/ose-pdf-preview");
    QDir().mkpath(tmp);
    const QString prefix = QUuid::createUuid().toString(QUuid::Id128);

    for (int i = 0; i < n; ++i) {
        const QSizeF pt = doc.pagePointSize(i);
        // ~150 dpi preview
        const int w = int(pt.width() / 72.0 * 120);
        const int h = int(pt.height() / 72.0 * 120);
        const QImage img = doc.render(i, QSize(w, h));
        if (img.isNull())
            continue;
        const QString pagePath = tmp + QStringLiteral("/%1_page_%2.png").arg(prefix).arg(i);
        if (!img.save(pagePath, "PNG"))
            continue;
        out.append(QVariantMap{
            {QStringLiteral("page"), i + 1},
            {QStringLiteral("path"), pagePath},
            {QStringLiteral("url"), QUrl::fromLocalFile(pagePath).toString()},
            {QStringLiteral("width"), w},
            {QStringLiteral("height"), h},
        });
    }
#else
    Q_UNUSED(maxPages);
    // Qt Pdf (lecture) absent sur Android — ouvrir le fichier via intent
#endif
    return out;
}

int PdfExport::previewPagesAsync(const QString& pdfPath, int maxPages)
{
    if (m_nextPreviewRequest == std::numeric_limits<int>::max())
        m_nextPreviewRequest = 0;
    const int id = ++m_nextPreviewRequest;
    auto* watcher = new QFutureWatcher<QVariantList>(this);
    connect(watcher, &QFutureWatcher<QVariantList>::finished, this, [this, watcher, id] {
        QVariantList pages;
        try { pages = watcher->result(); } catch (...) { }
        watcher->deleteLater();
        m_previewFiles.insert(id, pages);
        emit previewPagesReady(id, pages);
    });
    watcher->setFuture(QtConcurrent::run([pdfPath, maxPages] {
        PdfExport exporter;
        return exporter.previewPages(pdfPath, std::clamp(maxPages, 1, 20));
    }));
    return id;
}

void PdfExport::discardPreviewPages(int requestId)
{
    const QVariantList pages = m_previewFiles.take(requestId);
    if (pages.isEmpty()) return;
    QThreadPool::globalInstance()->start([pages] {
        for (const QVariant& page : pages)
            QFile::remove(page.toMap().value(QStringLiteral("path")).toString());
    });
}

bool PdfExport::openPdf(const QString& path) const
{
    if (path.isEmpty() || !QFileInfo::exists(path))
        return false;
    return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
}

} // namespace ose
