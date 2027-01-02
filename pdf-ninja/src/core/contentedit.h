// PDF Ninja - editing the objects of a page: move, order, delete, change text, add text (docs/EDITING_DESIGN.md)
// SPDX-License-Identifier: MIT
#pragma once

#include <QByteArray>
#include <QPointF>
#include <QRectF>
#include <QString>
#include <QStringList>
#include <QTransform>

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
    std::vector<QByteArray> layers;   ///< the instructions that begin the layers around it, from outside to inside
};

struct PageText;
struct SubstituteFont;

/// A character of a changed text: one of the original ones (kept with its code), or a new one.
struct TextPiece
{
    int glyph = -1;           ///< index in PageText::glyphs; -1: new
    char32_t character = 0;   ///< the new character
    int show = 0;             ///< the instruction it belongs to (index in PageText::shows): size, colour, place
    int font = 0;             ///< the font wanted for a new character

    bool operator==(const TextPiece&) const = default;
};

struct SegmentEdit
{
    std::vector<TextPiece> pieces;
    double shift = 0.0;       ///< along the line, in text space: what stands in front of it became longer or shorter

    bool operator==(const SegmentEdit&) const = default;
};

/// What the user did with one object. Objects without an entry are not touched.
struct ElementEdit
{
    bool deleted = false;
    QPointF offset;           ///< default user space
    int layer = 0;            ///< 0: its own place; > 0: in front of the page (higher = further front); < 0: behind it

    double scale = 1.0;       ///< about the origin of the default user space, before the offset
    std::map<int, SegmentEdit> text;   ///< changed text, by index in PageText::segments
    QRectF textBounds;        ///< where the changed text is, without scale and offset; null: not known yet

    QTransform matrix() const { return QTransform(scale, 0, 0, scale, offset.x(), offset.y()); }
    bool staysInPlace() const { return offset.isNull() && scale == 1.0; }
    bool isNothing() const { return !deleted && staysInPlace() && layer == 0 && text.empty(); }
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
    /// Text that is not visible (the text layer of a scan): first and last operator. An edited page loses it (R2), but not
    /// when only new texts were added or edited.
    std::vector<std::pair<int, int>> invisibleText;
    std::shared_ptr<const PageText> text;
    int newTexts = 0;                    ///< how many of the last objects are new texts (addTextToPage)
    QRectF pageBox;                      ///< the visible part of the page
    QStringList paintErrors;             ///< what the engine reports when it paints the page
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

/// A line of text as the user reads it. It can go through several text objects (Word and LibreOffice write one for
/// every change of the format).
struct TextLine
{
    std::vector<int> segments;           ///< indexes in PageText::segments, from left to right
    QString text;
    QTransform matrix;                   ///< of the first segment, with its edits: text space -> default user space
    QRectF bounds;                       ///< default user space
    double size = 0.0;                   ///< of the characters, in points of the default user space
};

/// The line of \p element nearest to \p point, \p edits applied. No segments: there is no text that can be changed.
TextLine textLineAt(const PageContent& content, const PageEdits& edits, int element, const QPointF& point);

/// Gives the line that starts with \p segment a new text. Characters that stay keep their codes (rule R13); what
/// follows on the line moves along. False: \p error says why. \p notice: what the user should know.
bool changeLineText(const PageContent& content, PageEdits& edits, int segment, const QString& text, QString* error,
                    QString* notice);

/// The content stream of an edited page and the fonts it needs in addition.
struct PageStream
{
    QByteArray data;
    std::vector<SubstituteFont> fonts;

    PageStream();
    PageStream(const PageStream&);
    PageStream& operator=(const PageStream&);
    ~PageStream();
};

PageStream editedContentStream(const PageContent& content, const PageEdits& edits);

/// A copy of \p document in which the pages of \p contents (page index -> new content stream) have that content.
/// Images and forms that only the old content draws are left out of the page's resources. The other objects are shared, not copied.
std::shared_ptr<const pdf::PDFDocument> documentWithContents(const pdf::PDFDocument& document,
                                                             const std::map<int, PageStream>& contents,
                                                             bool withoutOutline = false);

/// A new text on the page. It becomes an ordinary text object and can be edited like the others afterwards.
struct AddedText
{
    enum class Family
    {
        Sans,
        Serif,
        Mono
    };
    QString text;
    QTransform matrix;        ///< text space (origin: upper left corner, y upwards, points) -> default user space
    double width = 0.0;       ///< lines are broken at this width; 0: only where the text says so
    double size = 12.0;
    Family family = Family::Sans;
    bool bold = false;
    bool italic = false;
    unsigned int colour = 0;  ///< 0xRRGGBB

    bool operator==(const AddedText&) const = default;
};

/// An edited page: immutable, shared by the page list and its history.
struct EditedPage
{
    quint64 id = 0;                                       ///< differs for every edit (key of cached images)
    PageEdits edits;
    PageStream stream;
    std::shared_ptr<const pdf::PDFDocument> document;     ///< the source document with this page edited
    /// New texts. With them, the edits refer to \p base: the page of the source with the new texts at its end.
    std::vector<AddedText> added;
    std::shared_ptr<const PageContent> base;
    std::shared_ptr<const pdf::PDFDocument> baseDocument;
    std::vector<SubstituteFont> baseFonts;

    EditedPage();
    ~EditedPage();
};

/// Applies \p edits and checks the result: read again, the page must hold exactly the expected objects at the
/// expected places. Returns null and an error text when it does not.
std::shared_ptr<const EditedPage> buildEditedPage(const pdf::PDFDocument& document, int pageIndex,
                                                  const PageContent& content, PageEdits edits, QString* error);

/// Rule R2: true when an object of the page itself is edited. A new text on a scan leaves the scan searchable.
bool losesInvisibleText(const PageContent& content, const PageEdits& edits);

/// The same for a page that may have new texts already: \p previous (may be null) says which.
std::shared_ptr<const EditedPage> changeEdits(const pdf::PDFDocument& source, int pageIndex, const PageContent& content,
                                              const std::shared_ptr<const EditedPage>& previous, PageEdits edits, QString* error);

/// Adds a text to the page. It is the last object of EditedPage::base.
std::shared_ptr<const EditedPage> addTextToPage(const pdf::PDFDocument& source, int pageIndex, const PageContent& content,
                                                const std::shared_ptr<const EditedPage>& previous, const AddedText& text, QString* error);

} // namespace pdfninja
