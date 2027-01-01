// PDF Ninja - editing the objects of a page: move, order, delete (docs/EDITING_DESIGN.md)
// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QPointF>
#include <QRectF>
#include <QString>

#include <map>
#include <memory>
#include <vector>

namespace pdf
{
class PDFDocument;
}

namespace pdfninja
{

/// One object of a page that can be selected: what one painting instruction (or one text object BT ... ET) of the
/// page's own content stream draws. A form XObject is one object, whatever it holds.
struct PageElement
{
    enum class Kind
    {
        Text,
        Path,
        Image,
        Form,
        Shading
    };

    Kind kind = Kind::Path;
    QRectF bounds;            ///< what is visible of it inside its clip path, default user space; may be empty
    bool movable = true;      ///< false: painted with a pattern, which is fixed to the page and would not move along
    int firstOperator = 0;    ///< range in PageContent::operators
    int lastOperator = 0;
};

/// What the user did with one object. Objects without an entry are not touched.
struct ElementEdit
{
    bool deleted = false;
    QPointF offset;           ///< default user space
    int layer = 0;            ///< 0: its own place; > 0: in front of the page (higher = further front); < 0: behind it

    bool isNothing() const { return !deleted && offset.isNull() && layer == 0; }
    bool operator==(const ElementEdit&) const = default;
};

/// Edits by index in PageContent::elements of the unedited page.
using PageEdits = std::map<int, ElementEdit>;

/// The content of an unedited page, split into instructions and objects.
///
/// Rule R13 (docs/EDITING_DESIGN.md): an edit never writes an object again from what was understood of it. The bytes
/// of every instruction are kept; an edit removes the painting instructions of the edited object and, when it is
/// moved, repeats its own bytes at the new place. So character codes, widths, colours, fonts and forms stay as they
/// were, for the edited object as for all others.
struct PageContent
{
    struct Operator
    {
        QByteArray name;
        int begin = 0;                   ///< start of the first operand (or of white space before it)
        int end = 0;                     ///< behind the operator
        std::vector<int> operands;       ///< end of each operand
    };

    QByteArray data;                     ///< all content streams of the page, joined
    std::vector<Operator> operators;
    std::vector<PageElement> elements;
    /// Text that is not visible (the text layer of a scan): first and last operator. An edited page loses it (R2).
    std::vector<std::pair<int, int>> invisibleText;
    QString error;                       ///< why the page cannot be edited; empty: it can
    QString detail;                      ///< the technical reason, for the test tool only

    bool isEditable() const { return error.isEmpty(); }
    /// The selectable object at \p point (default user space), \p edits applied: the smallest one within
    /// \p tolerance. With \p below the next larger one after it. -1: none.
    int elementAt(const QPointF& point, double tolerance, const PageEdits& edits, int below = -1) const;
    /// Where the object is with its edit; an empty rectangle when it was deleted or nothing of it is visible.
    QRectF editedBounds(int element, const PageEdits& edits) const;
};

/// Reads the content of a page. Never fails: see PageContent::error.
std::shared_ptr<const PageContent> readPageContent(const pdf::PDFDocument& document, int pageIndex);

/// The content stream of the page with \p edits.
QByteArray editedContentStream(const PageContent& content, const PageEdits& edits);

/// A copy of \p document in which the pages of \p contents (page index -> new content stream) have that content.
/// Resources the new content no longer draws are left out of the page. The other objects are shared, not copied.
std::shared_ptr<const pdf::PDFDocument> documentWithContents(const pdf::PDFDocument& document,
                                                             const std::map<int, QByteArray>& contents,
                                                             bool withoutOutline = false);

/// An edited page: immutable, shared by the page list and its history.
struct EditedPage
{
    quint64 id = 0;                                       ///< differs for every edit (key of cached images)
    PageEdits edits;
    QByteArray stream;
    std::shared_ptr<const pdf::PDFDocument> document;     ///< the source document with this page edited
};

/// Applies \p edits and checks the result: read again, the page must hold exactly the expected objects at the
/// expected places. Returns null and an error text when it does not.
std::shared_ptr<const EditedPage> buildEditedPage(const pdf::PDFDocument& document, int pageIndex,
                                                  const PageContent& content, PageEdits edits, QString* error);

} // namespace pdfninja
