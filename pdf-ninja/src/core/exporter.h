// PDF Ninja - export: selective rasterization of anonymized pages, rebuilding the PDF, validation, safe writing
// SPDX-License-Identifier: MIT
#pragma once

#include "documentmodel.h"
#include "ocrlayer.h"
#include "rasterpage.h"

#include <QHash>
#include <QString>
#include <QStringList>

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <vector>

namespace pdf
{
class PDFDocumentBuilder;
struct PDFObjectReference;
}

namespace pdfninja
{

/// Immutable snapshot of what is exported. Built in the interface thread, used by a worker thread.
struct ExportJob
{
    struct Page
    {
        PageUid uid = 0;
        SourceId source = -1;           ///< key of documents; a further version of a page has a copy of its own
        SourceId original = -1;         ///< the file the page comes from (key of originals), whatever was edited
        int sourcePage = -1;
        int quarter = 0;                ///< absolute clockwise quarter turns of the exported page
        std::vector<QRectF> masks;      ///< user space of the source page
    };

    std::vector<Page> pages;
    std::map<SourceId, std::shared_ptr<const pdf::PDFDocument>> documents;   ///< with the edits
    std::map<SourceId, std::shared_ptr<const pdf::PDFDocument>> originals;   ///< as opened, for the redaction checks
    std::map<SourceId, std::vector<PageGeometry>> geometries;
    std::map<SourceId, QString> sourcePaths;
    std::map<SourceId, bool> encrypted;
    std::map<SourceId, bool> signatures;

    bool anonymizing() const;
    static ExportJob fromModel(const DocumentModel& model);
    /// Puts the edited versions of pages (one entry per page, null: not edited) into the documents of the job.
    void applyEdits(const std::vector<std::shared_ptr<const EditedPage>>& edits);
};

/// Leaves out of an edited page's resources the XObjects that \p before (its old content) draws and \p after (its new
/// content) does not draw any more, neither directly nor through a form, a pattern, a soft mask or a Type 3 font.
/// Nothing else is changed: no object that another page may use, and nothing at all when a content cannot be parsed.
void dropXObjectsNoLongerDrawn(pdf::PDFDocumentBuilder& builder, pdf::PDFObjectReference pageReference,
                               const QByteArray& before, const QByteArray& after);

/// Findings before the export, shown to the user.
struct ExportAnalysis
{
    QStringList blocking;          ///< the export is not possible until these are resolved
    QStringList confirmations;     ///< the user must confirm these explicitly (export option acceptSharedResources)
    QStringList notes;             ///< information only
};

ExportAnalysis analyzeExport(const ExportJob& job);

struct ExportOptions
{
    RasterSettings raster;
    bool searchable = false;       ///< add local OCR text on pages without searchable text
    /// With \p searchable: pages (indices in the job) to recognize although they have 40 or more characters of text
    /// of their own. Only pages with images; words over the existing text are still dropped (review finding M2).
    QList<int> ocrForcePages;
    /// With \p searchable: recognition profile and whether earlier PDF Ninja layers are recognized again.
    OcrSettings ocr;
    bool acceptSharedResources = false;
    bool allowOverwrite = false;   ///< the user confirmed replacing an existing target file
    /// Files that are never replaced, whatever else is set: every original opened or inserted in this session, also
    /// after its pages left the document (review finding A1-C3). The sources of the job are always protected too.
    QStringList protectedPaths;
    /// The one file this session wrote itself and may write again although it is now a source of the job (Ctrl+S
    /// after a save). Never wins over \p protectedPaths.
    QString replaceableOutput;
    /// fileIdentity() of the target when the user confirmed replacing it (empty: the target did not exist). Checked
    /// again as the last step before the move; a changed or replaced target is not overwritten (review A1-H1).
    QString confirmedTargetIdentity;
    /// contentRevision() of the bytes the user takes the target to hold: for Save over the document's own file the
    /// bytes it was read from, for a file chosen in Save as its content at that moment. When set, the target is
    /// replaced only while it still holds these bytes; checked before the export starts and again as the last step
    /// before the move (review of 2027-01-01, A1-H1). Between that last check and the move, which follows at once,
    /// Windows offers no way to keep another program from writing.
    QString confirmedTargetRevision;
    /// Called (from the worker thread) at the commit point, right before the file is moved into place; from here on
    /// cancelling has no effect (review A1-M1). The interface removes its cancel button.
    std::function<void()> commitStarted;
};

struct ExportStatistics
{
    int pages = 0;
    int rasterizedPages = 0;
    qint64 fileSize = 0;
    qint64 milliseconds = 0;
    QList<int> dpis;
    QList<int> ocrPages;            ///< zero-based indices of pages that received a text layer
    /// The words handed to the layer writer, per page and in order; the check after writing compares the written
    /// layer with them (review finding M1).
    QHash<int, std::vector<OcrWordRecord>> ocrWords;
    QList<OcrSkippedPage> ocrSkipped; ///< pages with images not recognized because of their own text (finding M2)
    int ocrCurrentLayers = 0;         ///< pages whose earlier PDF Ninja layer still matched and was kept
    int ocrReplacedLayers = 0;        ///< pages whose earlier, still matching PDF Ninja layer was replaced on request
    int ocrStaleLayers = 0;           ///< pages whose earlier PDF Ninja layer no longer matched (finding M5)
    qint64 ocrMilliseconds = 0;
};

struct ExportResult
{
    bool ok = false;
    bool cancelled = false;
    /// Not saved because the target no longer holds the bytes of ExportOptions::confirmedTargetRevision: another
    /// program changed or replaced it. The target was not touched.
    bool targetChanged = false;
    QString error;
    QStringList warnings;
    ExportStatistics statistics;
};

using ExportProgress = std::function<void(int done, int total, const QString& text)>;

/// Builds the new PDF in memory without writing anything. Used by exportPdf and by tests.
/// On success, \p output holds the complete document.
ExportResult buildExportDocument(const ExportJob& job, const ExportOptions& options, const ExportProgress& progress,
                                 const std::atomic_bool* cancel, std::shared_ptr<pdf::PDFDocument>* output);

/// Writes a complete new PDF to \p targetPath: temporary file in the target folder, flush, re-open and
/// structure check, then an atomic rename. The original files and an existing target stay unchanged on any error.
ExportResult exportPdf(const ExportJob& job, const QString& targetPath, const ExportOptions& options,
                       const ExportProgress& progress, const std::atomic_bool* cancel);

/// Checks the re-opened file against the job (page count, orientation, size, structure of rasterized pages). \p ocr
/// names the pages with a new text layer and the words handed to the writer. Every layer's data must hold exactly
/// these words with their positions; a redacted page with a layer is checked on \p written alone (one image, the
/// generated content stream, the invisible layer, and exactly these words in order, each at its place).
QString verifyWrittenDocument(const ExportJob& job, const pdf::PDFDocument& written,
                              const ExportStatistics& ocr = ExportStatistics());

} // namespace pdfninja
