// PDF Ninja - document model: sources, pages with stable identities, masks, undo/redo
// SPDX-License-Identifier: MIT
#pragma once

#include "contentedit.h"
#include "pagegeometry.h"

#include <QObject>
#include <QRectF>
#include <QString>

#include <map>
#include <memory>
#include <set>
#include <vector>

namespace pdf
{
class PDFDocument;
}

namespace pdfninja
{

using SourceId = int;
using PageUid = quint64;
using MaskUid = quint64;

/// A loaded PDF file. Sources are immutable and stay loaded for the whole session of a document,
/// so that undo can always return to pages of an imported file.
struct SourceDocument
{
    SourceId id = -1;
    QString filePath;
    QString displayName;
    /// contentRevision() of the bytes this document was read from. Save replaces the file only while it still holds
    /// these bytes (review of 2027-01-01, A1-H1).
    QString revision;
    std::shared_ptr<const pdf::PDFDocument> document;
    std::vector<PageGeometry> pages;
    bool encrypted = false;
    bool signatures = false;
};

/// A rectangle to be removed, in the default user space of the source page.
struct Mask
{
    MaskUid id = 0;
    QRectF rect;

    bool operator==(const Mask&) const = default;
};

/// One page of the edited document. The uid is independent of the visible page number; masks and rotation
/// belong to the uid, so they follow the page through reordering, import, deletion and duplication.
struct PageEntry
{
    PageUid uid = 0;
    SourceId source = -1;
    int sourcePage = -1;     ///< Page index in the source document
    int userQuarter = 0;     ///< Rotation chosen by the user, clockwise quarter turns, added to /Rotate
    std::vector<Mask> masks;
    std::shared_ptr<const EditedPage> edited;   ///< null: the page is as in the source

    bool operator==(const PageEntry&) const = default;
};

/// The pages of the document and the history of their changes. No GUI dependency.
class DocumentModel : public QObject
{
    Q_OBJECT

public:
    explicit DocumentModel(QObject* parent = nullptr);
    ~DocumentModel() override;

    // ---- sources ----
    /// Adds a loaded source. Returns its id.
    SourceId addSource(SourceDocument source);
    const SourceDocument* source(SourceId id) const;
    const std::map<SourceId, SourceDocument>& sources() const { return m_sources; }

    /// Starts a new document from all pages of \p sourceId. Clears the history.
    void resetToSource(SourceId sourceId);
    /// Removes everything.
    void clear();

    // ---- pages ----
    const std::vector<PageEntry>& pages() const { return m_pages; }
    int pageCount() const { return int(m_pages.size()); }
    int indexOf(PageUid uid) const;
    const PageEntry* page(PageUid uid) const;
    const PageGeometry* geometry(const PageEntry& page) const;
    int effectiveQuarter(const PageEntry& page) const;
    int maskCount() const;

    // ---- editing (each call is one undo step; returns false if nothing changed) ----
    /// Moves the pages in their current relative order so that they are placed before the page that is at
    /// \p insertBefore now (0..pageCount(); pageCount() = append).
    bool movePages(const std::set<PageUid>& uids, int insertBefore);
    bool rotatePages(const std::set<PageUid>& uids, int quarters);
    /// Refuses to delete all pages (a document needs at least one page).
    bool deletePages(const std::set<PageUid>& uids);
    /// Inserts a copy of each page directly after it. Copies get new uids and own copies of the masks.
    std::vector<PageUid> duplicatePages(const std::set<PageUid>& uids);
    /// The pages of \p uids in document order, with rotation and masks (for copy and paste of pages).
    std::vector<PageEntry> copyPages(const std::set<PageUid>& uids) const;
    /// Inserts copies of \p pages before \p insertBefore, with new uids and own copies of the masks. Pages whose source
    /// is no longer part of the document are left out. One undo step (\p text). Returns the new uids.
    std::vector<PageUid> insertPages(const std::vector<PageEntry>& pages, int insertBefore, const QString& text);
    /// Inserts all pages of a source before \p insertBefore. Returns the new uids.
    std::vector<PageUid> insertSourcePages(SourceId sourceId, int insertBefore);
    /// Adds a mask. The rectangle is clipped to the visible area; empty results are ignored (returns 0).
    MaskUid addMask(PageUid page, const QRectF& userRect);
    bool setMaskRect(PageUid page, MaskUid mask, const QRectF& userRect);
    bool removeMask(PageUid page, MaskUid mask);

    // ---- objects of a page (docs/EDITING_DESIGN.md) ----
    /// The content of the page with its objects, without the edits but with new texts; read once and kept for the last pages. Null: no such page.
    std::shared_ptr<const PageContent> pageContent(PageUid page) const;
    /// The edits of the page (empty when it is not edited).
    PageEdits pageEdits(PageUid page) const;
    int editedPageCount() const;
    /// Each call is one undo step. False when nothing changed; \p error then says why, if there is a reason.
    bool moveElement(PageUid page, int element, const QPointF& offset, QString* error = nullptr);
    bool deleteElement(PageUid page, int element, QString* error = nullptr);
    /// The line of the text object \p element at \p point (default user space), with the edits of the page.
    TextLine textLine(PageUid uid, int element, const QPointF& point) const;
    /// Gives the line that starts with \p segment (TextLine::segments) a new text. \p notice: what the user should know.
    bool changeText(PageUid uid, int segment, const QString& text, QString* error = nullptr, QString* notice = nullptr);
    /// Makes the object larger or smaller; the point \p fixed (default user space) stays where it is.
    bool scaleElement(PageUid page, int element, double factor, const QPointF& fixed, QString* error = nullptr);
    /// Puts a new text on the page; it is the last object of pageContent() then.
    bool addText(PageUid page, const AddedText& text, QString* error = nullptr);
    bool orderElement(PageUid page, int element, bool toFront, QString* error = nullptr);

    // ---- history ----
    bool canUndo() const { return m_undoPosition > 0; }
    bool canRedo() const { return m_undoPosition < m_history.size(); }
    QString undoText() const;
    QString redoText() const;
    bool undo();
    bool redo();
    /// Clears the history (used after an export, see docs/ARCHITECTURE.md "Undo boundary").
    void clearHistory();

    // ---- modification state ----
    bool isModified() const;
    void markSaved();

Q_SIGNALS:
    /// Emitted after every change of the page list or of masks.
    void changed();

private:
    struct Step
    {
        QString text;
        std::vector<PageEntry> before;
        std::vector<PageEntry> after;
    };

    void commit(const QString& text, std::vector<PageEntry> before);
    PageUid newPageUid() { return ++m_lastPageUid; }
    MaskUid newMaskUid() { return ++m_lastMaskUid; }
    PageEntry* mutablePage(PageUid uid);
    bool applyEdits(PageUid page, PageEdits edits, const QString& text, QString* error);

    struct CachedContent
    {
        SourceId source;
        int page;
        std::shared_ptr<const PageContent> content;
    };
    mutable std::vector<CachedContent> m_contents;   ///< most recently used last

    std::map<SourceId, SourceDocument> m_sources;
    std::vector<PageEntry> m_pages;
    std::vector<Step> m_history;
    size_t m_undoPosition = 0;
    std::vector<PageEntry> m_savedPages;
    SourceId m_lastSourceId = 0;
    PageUid m_lastPageUid = 0;
    MaskUid m_lastMaskUid = 0;
};

} // namespace pdfninja
