#include "enedis_import.h"

#include <QDateTime>
#include <QElapsedTimer>
#include <QMap>
#include <QSet>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QRegularExpression>
#include <QStringList>
#include <QTextStream>
#include <QFutureWatcher>
#include <QtConcurrentRun>
#include <cmath>
#include <iterator>

namespace ose {

EnedisImport::EnedisImport(QObject* parent) : QObject(parent) {}

int EnedisImport::parseFileAsync(const QString& path)
{
    const int requestId = ++m_nextRequestId;
    auto* watcher = new QFutureWatcher<QVariantMap>(this);
    connect(watcher, &QFutureWatcher<QVariantMap>::finished, this, [this, watcher, requestId] {
        const QVariantMap result = watcher->result();
        watcher->deleteLater();
        emit fileParsed(requestId, result);
    });
    watcher->setFuture(QtConcurrent::run([path] {
        EnedisImport worker;
        return worker.parseFile(path);
    }));
    return requestId;
}

QVariantMap EnedisImport::parseFile(const QString& path) const
{
    constexpr qint64 maxImportBytes = 64 * 1024 * 1024;
    QFileInfo fi(path);
    if (!fi.exists())
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("Fichier introuvable")}};

    if (fi.suffix().compare(QLatin1String("zip"), Qt::CaseInsensitive) == 0) {
        QProcess unzip;
        QByteArray output;
        bool tooLarge = false;
        const auto runUnzip = [&](const QStringList& args, int timeoutMs) {
            output.clear();
            unzip.start(QStringLiteral("unzip"), args);
            if (!unzip.waitForStarted(3000))
                return false;
            QElapsedTimer timer;
            timer.start();
            while (unzip.state() != QProcess::NotRunning && timer.elapsed() < timeoutMs) {
                unzip.waitForReadyRead(200);
                output += unzip.readAllStandardOutput();
                unzip.readAllStandardError();
                if (output.size() > maxImportBytes) {
                    tooLarge = true;
                    break;
                }
            }
            if (unzip.state() != QProcess::NotRunning) {
                unzip.kill();
                unzip.waitForFinished();
                return false;
            }
            output += unzip.readAllStandardOutput();
            tooLarge = output.size() > maxImportBytes;
            return !tooLarge && unzip.exitStatus() == QProcess::NormalExit && unzip.exitCode() == 0;
        };
        if (!runUnzip({QStringLiteral("-p"), path, QStringLiteral("*.csv")}, 15000)) {
            if (tooLarge)
                return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("Fichier Enedis trop volumineux (64 Mo maximum)")}};
            // Fallback: list then extract first csv-like entry
            if (!runUnzip({QStringLiteral("-Z1"), path}, 8000))
                return {{QStringLiteral("ok"), false},
                        {QStringLiteral("error"),
                         QStringLiteral("ZIP illisible (installez unzip)")}};
            const QStringList names =
                QString::fromUtf8(output).split(QLatin1Char('\n'), Qt::SkipEmptyParts);
            QString csvName;
            for (const QString& n : names) {
                if (n.contains(QLatin1String(".csv"), Qt::CaseInsensitive)
                    || n.contains(QLatin1String(".txt"), Qt::CaseInsensitive)) {
                    csvName = n;
                    break;
                }
            }
            if (csvName.isEmpty())
                return {{QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("Aucun CSV dans le ZIP")}};
            if (!runUnzip({QStringLiteral("-p"), path, csvName}, 15000))
                return {{QStringLiteral("ok"), false},
                        {QStringLiteral("error"), QStringLiteral("Extraction ZIP échouée")}};
        }
        return parse(QString::fromUtf8(output));
    }

    if (fi.size() > maxImportBytes)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("Fichier Enedis trop volumineux (64 Mo maximum)")}};
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return {{QStringLiteral("ok"), false},
                {QStringLiteral("error"), QStringLiteral("Impossible d'ouvrir le fichier")}};
    const QByteArray data = f.read(maxImportBytes + 1);
    if (data.size() > maxImportBytes)
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("Fichier Enedis trop volumineux (64 Mo maximum)")}};
    return parse(QString::fromUtf8(data));
}

QVariantMap EnedisImport::parse(const QString& text) const
{
    QString t = text;
    if (t.startsWith(QChar(0xFEFF)))
        t.remove(0, 1);

    QStringList lines = t.split(QRegularExpression(QStringLiteral("[\r\n]+")), Qt::SkipEmptyParts);
    if (lines.isEmpty())
        return {{QStringLiteral("ok"), false}, {QStringLiteral("error"), QStringLiteral("Fichier vide")}};

    const auto fail = [](const QString& message) {
        return QVariantMap{{QStringLiteral("ok"), false}, {QStringLiteral("error"), message}};
    };
    const QRegularExpression energyUnit(QStringLiteral(R"(\b(kwh|wh)\b)"), QRegularExpression::CaseInsensitiveOption);
    const auto unquote = [](QString field) {
        field = field.trimmed();
        if (field.startsWith(QLatin1Char('"')) && field.endsWith(QLatin1Char('"')))
            field = field.mid(1, field.size() - 2).trimmed();
        return field;
    };
    QChar sep;
    int headerRow = -1, valueColumn = -1;
    double multiplier = 1;
    for (int row = 0; row < std::min<int>(lines.size(), 20) && headerRow < 0; ++row) {
        for (const QChar candidate : {QLatin1Char(';'), QLatin1Char('\t'), QLatin1Char(',')}) {
            const auto heads = lines[row].split(candidate);
            if (heads.size() < 2 || !heads[0].contains(QStringLiteral("date"), Qt::CaseInsensitive))
                continue;
            for (int col = 1; col < heads.size(); ++col) {
                const auto unit = energyUnit.match(heads[col]);
                if (!unit.hasMatch())
                    continue;
                if (headerRow >= 0)
                    return fail(QStringLiteral("Plusieurs colonnes d’énergie : conservez une seule colonne en Wh ou kWh."));
                sep = candidate;
                headerRow = row;
                valueColumn = col;
                multiplier = unit.captured(1).compare(QLatin1String("Wh"), Qt::CaseInsensitive) == 0 ? 0.001 : 1;
            }
            if (headerRow >= 0)
                break;
        }
    }
    if (headerRow < 0)
        return fail(QStringLiteral("Unité d’énergie absente : indiquez Wh ou kWh dans l’en-tête de la colonne. Les puissances (W, kW) ne sont pas importées."));

    QVector<double> monthly(12, 0.0), dayNight(2, 0.0), slots48(48, 0.0);
    QMap<QDate, QSet<int>> daySlots;
    QSet<QDate> dates;
    QSet<int> observedMonths;
    QMap<qint64, QPair<QDate, int>> timeline;
    int timedRows = 0, matched = 0, offsetRows = 0, year = 0;
    bool invalidIntervals = false;
    const QRegularExpression dateRe(QStringLiteral(R"(^(\d{4})[-/](\d{1,2})[-/](\d{1,2})(.*)$)"));
    const QRegularExpression dateFr(QStringLiteral(R"(^(\d{1,2})[-/](\d{1,2})[-/](\d{4})(.*)$)"));
    const QRegularExpression timeRe(QStringLiteral(R"(^[Tt ]?(\d{1,2}):(\d{2})(?::00)?\s*(Z|[+-]\d{2}:?\d{2})?$)"));

    for (int row = headerRow + 1; row < lines.size(); ++row) {
        if (lines[row].trimmed().isEmpty())
            continue;
        const auto cols = lines[row].split(sep);
        auto m = dateRe.match(unquote(cols.value(0)));
        QDate date;
        if (m.hasMatch())
            date = QDate(m.captured(1).toInt(), m.captured(2).toInt(), m.captured(3).toInt());
        else {
            m = dateFr.match(unquote(cols.value(0)));
            if (m.hasMatch())
                date = QDate(m.captured(3).toInt(), m.captured(2).toInt(), m.captured(1).toInt());
        }
        bool ok = false;
        const double val = unquote(cols.value(valueColumn)).replace(QLatin1Char(','), QLatin1Char('.')).toDouble(&ok) * multiplier;
        if (!date.isValid() || !ok || !std::isfinite(val) || val < 0)
            return fail(QStringLiteral("Date ou énergie invalide à la ligne %1.").arg(row + 1));
        if (year != 0 && year != date.year())
            return fail(QStringLiteral("Importez une seule année civile par fichier."));
        year = date.year();
        QString time = m.captured(4).trimmed();
        if (time.isEmpty() && valueColumn != 1 && unquote(cols.value(1)).contains(QLatin1Char(':')))
            time = unquote(cols.value(1));
        if (!time.isEmpty()) {
            const auto tm = timeRe.match(time);
            const int hour = tm.captured(1).toInt(), minute = tm.captured(2).toInt();
            if (!tm.hasMatch() || hour >= 24 || (minute != 0 && minute != 30))
                return fail(QStringLiteral("Horodatage non reconnu à la ligne %1 (pas de 30 ou 60 minutes requis).").arg(row + 1));
            const int slot = hour * 2 + minute / 30;
            QString offset = tm.captured(3);
            QSet<int>& seen = daySlots[date];
            if (offset.isEmpty()) {
                if (seen.contains(slot))
                    invalidIntervals = true;
            } else {
                ++offsetRows;
                int minutes = 0;
                if (offset != QLatin1String("Z")) {
                    offset.remove(QLatin1Char(':'));
                    const int hours = offset.mid(1, 2).toInt(), mins = offset.right(2).toInt();
                    if (hours > 14 || mins >= 60 || (hours == 14 && mins != 0))
                        return fail(QStringLiteral("Décalage UTC invalide à la ligne %1.").arg(row + 1));
                    minutes = (hours * 60 + mins) * (offset.startsWith(QLatin1Char('-')) ? -1 : 1);
                }
                const qint64 utc = date.toJulianDay() * 1440 + hour * 60 + minute - minutes;
                if (timeline.contains(utc))
                    invalidIntervals = true;
                timeline.insert(utc, {date, slot});
            }
            seen.insert(slot);
            slots48[slot] += val;
            dayNight[hour >= 6 && hour < 21 ? 0 : 1] += val;
            ++timedRows;
        } else {
            if (dates.contains(date))
                return fail(QStringLiteral("Date en double : %1.").arg(date.toString(Qt::ISODate)));
            dates.insert(date);
        }
        observedMonths.insert(date.month());
        monthly[date.month() - 1] += val;
        ++matched;
    }
    if (matched == 0)
        return fail(QStringLiteral("Aucune ligne de consommation détectée."));
    if (timedRows != 0 && timedRows != matched)
        return fail(QStringLiteral("Le fichier mélange des relevés datés et horodatés."));

    QVariantList out;
    double total = 0;
    for (double v : monthly) {
        out.append(v);
        total += v;
    }

    if (!std::isfinite(total))
        return fail(QStringLiteral("Consommation totale trop élevée."));

    QVariantMap result{{QStringLiteral("ok"), true},
                       {QStringLiteral("monthlyKwh"), out},
                       {QStringLiteral("annualKwh"), total},
                       {QStringLiteral("rows"), matched}};

    result.insert(QStringLiteral("observedMonths"), observedMonths.size());
    if (timedRows > 0) {
        const QDate first = daySlots.firstKey(), last = daySlots.lastKey();
        const auto regularStep = [&](int stepMinutes) {
            if (invalidIntervals || (offsetRows > 0 && offsetRows != timedRows)
                || daySlots.size() != first.daysTo(last) + 1)
                return false;
            const int slotsPerDay = 1440 / stepMinutes;
            if (offsetRows == 0) {
                for (const auto& dailySlots : daySlots) {
                    if (dailySlots.size() != slotsPerDay)
                        return false;
                    for (int slot = 0; slot < 48; slot += stepMinutes / 30)
                        if (!dailySlots.contains(slot))
                            return false;
                }
            } else {
                // Les changements d’heure sont continus en UTC, même si une
                // heure locale manque ou apparaît deux fois avec des décalages distincts.
                if (timeline.first() != QPair<QDate, int>{first, 0}
                    || timeline.last() != QPair<QDate, int>{last, 48 - stepMinutes / 30})
                    return false;
                for (auto it = std::next(timeline.cbegin()); it != timeline.cend(); ++it)
                    if (it.key() - std::prev(it).key() != stepMinutes || it.value().second % (stepMinutes / 30) != 0)
                        return false;
            }
            return true;
        };
        const bool halfHourly = regularStep(30);
        const bool regular = halfHourly || regularStep(60);
        const bool completeYear = regular && first == QDate(year, 1, 1) && last == QDate(year, 12, 31);
        result.insert(QStringLiteral("timedRows"), timedRows);
        result.insert(QStringLiteral("observedDays"), daySlots.size());
        result.insert(QStringLiteral("regularIntervals"), regular);
        result.insert(QStringLiteral("completeYear"), completeYear);
        if (regular) {
            const double days = daySlots.size();
            result.insert(QStringLiteral("loadDayKwh"), dayNight[0] / days);
            result.insert(QStringLiteral("loadNightKwh"), dayNight[1] / days);
            if (halfHourly) {
                QVariantList profile;
                for (double slot : slots48)
                    profile.append(slot / days);
                result.insert(QStringLiteral("halfHourly"), true);
                result.insert(QStringLiteral("halfHourlyProfile"), profile);
            }
        }
    }

    return result;
}

} // namespace ose
