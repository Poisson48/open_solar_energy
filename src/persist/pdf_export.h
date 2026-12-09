#pragma once

#include <QObject>
#include <QHash>
#include <QVariantList>
#include <QVariantMap>

namespace ose {

class PdfExport : public QObject {
    Q_OBJECT
public:
    explicit PdfExport(QObject* parent = nullptr);

    /**
     * Rapport d'étude photovoltaïque : LaTeX et pdflatex sur Linux ;
     * rendu Qt conservé sur Android et les autres plateformes.
     */
    Q_INVOKABLE QString exportSimulationReport(const QVariantMap& project);
    Q_INVOKABLE QString lastError() const { return m_lastError; }

    /** Rend les pages PDF en PNG (aperçu) ; [{page, path, width, height}, …]. */
    Q_INVOKABLE QVariantList previewPages(const QString& pdfPath, int maxPages = 8) const;

    /** Lance le rendu sans bloquer l'interface et identifie chaque demande. */
    Q_INVOKABLE int previewPagesAsync(const QString& pdfPath, int maxPages = 8);
    Q_INVOKABLE void discardPreviewPages(int requestId);
    Q_INVOKABLE bool openPdf(const QString& path) const;

signals:
    void previewPagesReady(int requestId, const QVariantList& pages);

private:
    QString m_lastError;
    int m_nextPreviewRequest = 0;
    QHash<int, QVariantList> m_previewFiles;
};

} // namespace ose
