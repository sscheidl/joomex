// PDF Ninja - measurements for the editing design (docs/EDITING_DESIGN.md, Phase 0). Test tool only, not shipped.
// SPDX-License-Identifier: MIT
#include "editroundtrip.h"

#include "pdfengine.h"

#include "pdfcms.h"
#include "pdfconstants.h"
#include "pdfdocument.h"
#include "pdfdocumentbuilder.h"
#include "pdfdocumentwriter.h"
#include "pdfexception.h"
#include "pdffont.h"
#include "pdfoptimizer.h"
#include "pdfoptionalcontent.h"
#include "pdfpage.h"
#include "pdfpagecontenteditorcontentstreambuilder.h"
#include "pdfpagecontenteditorprocessor.h"
#include "pdfstreamfilters.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QFont>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRawFont>
#include <QTextStream>

#include <algorithm>
#include <map>
#include <cmath>
#include <set>

namespace pdfninja
{

namespace
{

/// Resolution of the visual check (design, section 6).
constexpr double checkDpi = 150.0;
/// A pixel counts as different when one channel differs by more than this (antialiasing of re-encoded paths).
constexpr int channelTolerance = 32;

int failWith(const QString& message)
{
    QTextStream(stderr) << message << Qt::endl;
    return 2;
}

void print(const QJsonObject& object)
{
    QTextStream(stdout) << QJsonDocument(object).toJson(QJsonDocument::Compact) << Qt::endl;
}

/// What the content processors need besides the document.
struct EngineCaches
{
    explicit EngineCaches(const pdf::PDFDocument* document) :
        mutableDocument(const_cast<pdf::PDFDocument*>(document)),   // as in PageDrawContext: never changed
        fontCache(pdf::DEFAULT_FONT_CACHE_LIMIT, pdf::DEFAULT_REALIZED_FONT_CACHE_LIMIT),
        optionalContent(document, pdf::OCUsage::View, nullptr),
        cmsManager(nullptr)
    {
        pdf::PDFModifiedDocument modified(mutableDocument, &optionalContent);
        fontCache.setDocument(modified);
        iccProfileCache.setDocument(modified);
        cmsManager.setDocument(mutableDocument);
    }

    pdf::PDFDocument* mutableDocument;
    pdf::PDFFontCache fontCache;
    pdf::PDFICCProfileCache iccProfileCache;
    pdf::PDFOptionalContentActivity optionalContent;
    pdf::PDFCMSManager cmsManager;
};

bool isInvisibleMode(pdf::TextRenderingMode mode)
{
    return mode == pdf::TextRenderingMode::Invisible || mode == pdf::TextRenderingMode::Clip;
}

/// Rule R2: a text element with invisible text (rendering mode 3 or 7), at its start or after a state change.
bool hasInvisibleText(const pdf::PDFEditedPageContentElementText* text)
{
    if (isInvisibleMode(text->getState().getTextRenderingMode()))
    {
        return true;
    }
    for (const pdf::PDFEditedPageContentElementText::Item& item : text->getItems())
    {
        if (item.isUpdateGraphicState && isInvisibleMode(item.state.getTextRenderingMode()))
        {
            return true;
        }
    }
    return false;
}

struct Decomposition
{
    pdf::PDFEditedPageContent content;
    QStringList errors;
    QStringList signature;  ///< one line per element: type, bounding box, text markup
};

QString describe(const pdf::PDFRenderError& error)
{
    return error.message;
}

Decomposition decompose(const pdf::PDFDocument* document, EngineCaches& caches, size_t pageIndex)
{
    Decomposition result;
    const pdf::PDFPage* page = document->getCatalog()->getPage(pageIndex);
    const pdf::PDFCMSPointer cms = caches.cmsManager.getCurrentCMS();
    pdf::PDFPageContentEditorProcessor processor(page, document, &caches.fontCache, &caches.iccProfileCache, cms.data(),
                                                 &caches.optionalContent, QTransform(), pdf::PDFMeshQualitySettings());
    for (const pdf::PDFRenderError& error : processor.processContents())
    {
        const QString text = describe(error);
        if (!text.isEmpty() && !result.errors.contains(text))
        {
            result.errors.append(text);
        }
    }
    result.content = processor.takeEditedPageContent();
    for (size_t i = 0; i < result.content.getElementCount(); ++i)
    {
        const pdf::PDFEditedPageContentElement* element = result.content.getElement(i);
        const QRectF box = element->getTransform().mapRect(element->getBoundingBox());
        QString line = QStringLiteral("%1 %2 %3 %4 %5")
                           .arg(int(element->getType()))
                           .arg(box.left(), 0, 'f', 2)
                           .arg(box.top(), 0, 'f', 2)
                           .arg(box.right(), 0, 'f', 2)
                           .arg(box.bottom(), 0, 'f', 2);
        if (const pdf::PDFEditedPageContentElementText* text = element->asText())
        {
            line += QLatin1Char(' ') + text->getItemsAsText();
        }
        result.signature.append(line);
    }
    return result;
}

/// What a page holds that the editor of the engine does not write back (design, section 5). The rules look at what
/// the page can reach, not at what its content uses: a mask or a colour space that is defined and never set refuses
/// the page as well.
struct PageFindings
{
    bool optionalContent = false;  ///< rule R3 (risk E1): optional content
    bool softMask = false;         ///< rule R9 (risk E10): an /ExtGState with an /SMask other than /None
    bool spotColour = false;       ///< rule R12 (risk E15): a /Separation or /DeviceN colour space
    bool shadingPattern = false;   ///< proposed rule R10 (risk E8): a pattern of /PatternType 2
    /// What the scan could not examine (an unresolved reference, an object of the wrong kind, nesting too deep, too
    /// many objects, a stream that cannot be decoded). A page with an entry here is refused: an incomplete scan
    /// must not count as a clean one (review of 2027-01-01, A3-H3).
    QStringList incomplete;
};

/// One walk over everything the content of a page can reach: its resources (inherited ones included, the engine
/// resolves them), those of its form XObjects, tiling patterns and Type 3 fonts at any depth, the transparency
/// groups of soft masks, the graphics states of shading patterns, and the content streams themselves. Every object
/// is examined once, when it is first reached; there is no depth limit, only a limit of the number of objects.
/// Not followed: the colour space and the soft mask of an image XObject (the image is written back as the object it
/// was) and the appearance streams of annotations (annotations are carried over as objects).
class PageScan
{
public:
    PageScan(const pdf::PDFDocument* document, PageFindings& findings) : m_document(document), m_findings(findings) { }

    void scanPage(const pdf::PDFPage* page)
    {
        scanResources(page->getResources());
        const pdf::PDFDictionary* dictionary =
            m_document->getDictionaryFromObject(pdf::PDFObject::createReference(page->getPageReference()));
        if (!dictionary)
        {
            note(QStringLiteral("the page object is not a dictionary"));
            return;
        }
        scanGroup(dictionary->get("Group"));
        const pdf::PDFObject& contents = resolve(dictionary->get("Contents"), "page content");
        if (contents.isArray())
        {
            for (size_t i = 0; i < contents.getArray()->getCount(); ++i)
            {
                scanContent(contents.getArray()->getItem(i));
            }
        }
        else if (!contents.isNull())
        {
            scanContent(dictionary->get("Contents"));
        }
        // An annotation is carried over as it is, its membership of a layer included. A page with such an annotation
        // is refused all the same: the rule is "no optional content on an edited page".
        const pdf::PDFObject& annotations = resolve(dictionary->get("Annots"), "annotations");
        for (size_t i = 0; annotations.isArray() && i < annotations.getArray()->getCount(); ++i)
        {
            const pdf::PDFDictionary* annotation = dictionaryOf(annotations.getArray()->getItem(i), "annotation");
            if (!annotation)
            {
                continue;
            }
            m_findings.optionalContent = m_findings.optionalContent || annotation->hasKey("OC");
            const pdf::PDFDictionary* appearances = dictionaryOf(annotation->get("AP"), "annotation appearance");
            for (size_t k = 0; appearances && k < appearances->getCount(); ++k)
            {
                // /N, /R, /D: one stream, or one stream per appearance state.
                const pdf::PDFObject& appearance = m_document->getObject(appearances->getValue(k));
                if (appearance.isStream())
                {
                    m_findings.optionalContent = m_findings.optionalContent || appearance.getStream()->getDictionary()->hasKey("OC");
                }
                for (size_t n = 0; appearance.isDictionary() && n < appearance.getDictionary()->getCount(); ++n)
                {
                    const pdf::PDFObject& state = m_document->getObject(appearance.getDictionary()->getValue(n));
                    m_findings.optionalContent = m_findings.optionalContent ||
                                                 (state.isStream() && state.getStream()->getDictionary()->hasKey("OC"));
                }
            }
        }
    }

private:
    /// At most this many objects per page; more are not examined and the page is refused.
    static constexpr int objectLimit = 100000;
    /// Colour spaces nest through /Indexed and /Pattern; a deeper nesting is not examined and the page is refused.
    static constexpr int colourSpaceDepthLimit = 8;

    void note(const QString& text)
    {
        if (!m_findings.incomplete.contains(text) && m_findings.incomplete.size() < 20)
        {
            m_findings.incomplete.append(text);
        }
    }

    /// The object \p value stands for. A reference to an object that does not exist reads as null in PDF; here it is
    /// reported, because nothing can be said about what should have been there.
    const pdf::PDFObject& resolve(const pdf::PDFObject& value, const char* what)
    {
        const pdf::PDFObject& object = m_document->getObject(value);
        if (value.isReference() && object.isNull())
        {
            note(QStringLiteral("unresolved reference: %1").arg(QLatin1String(what)));
        }
        return object;
    }

    /// The dictionary of a dictionary or of a stream. Null for an absent entry; anything else is reported.
    const pdf::PDFDictionary* dictionaryOf(const pdf::PDFObject& value, const char* what)
    {
        const pdf::PDFObject& object = resolve(value, what);
        if (object.isStream())
        {
            return object.getStream()->getDictionary();
        }
        if (object.isDictionary())
        {
            return object.getDictionary();
        }
        if (!object.isNull())
        {
            note(QStringLiteral("not a dictionary: %1").arg(QLatin1String(what)));
        }
        return nullptr;
    }

    /// True when \p value is to be examined now: an object reached through a reference only the first time.
    bool enter(const pdf::PDFObject& value)
    {
        if (value.isReference() && !m_visited.insert(value.getReference()).second)
        {
            return false;
        }
        if (++m_objects > objectLimit)
        {
            note(QStringLiteral("more than %1 objects").arg(objectLimit));
            return false;
        }
        return true;
    }

    static bool isDelimiter(char c)
    {
        return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f' || c == '\0' || c == '/' || c == '[' ||
               c == ']' || c == '<' || c == '>' || c == '(' || c == ')' || c == '%';
    }

    static bool hasName(const QByteArray& content, const char* name)
    {
        const qsizetype length = qsizetype(qstrlen(name));
        for (qsizetype at = content.indexOf(name); at >= 0; at = content.indexOf(name, at + 1))
        {
            if (at + length >= content.size() || isDelimiter(content[at + length]))
            {
                return true;
            }
        }
        return false;
    }

    /// A content stream: the names that can only be written there. "/OC" opens optional content whatever its
    /// property list is (a named resource or not, typed or not); a /Separation or /DeviceN colour space can be
    /// written in the dictionary of an inline image. The bytes are searched, not parsed: a hit inside a string or
    /// inside image data refuses the page without need, which is the safe side.
    void scanContent(const pdf::PDFObject& value)
    {
        if (enter(value))
        {
            scanContentEntered(value);
        }
    }

    /// The same for an object enter() has accepted already.
    void scanContentEntered(const pdf::PDFObject& value)
    {
        const pdf::PDFObject& object = resolve(value, "content stream");
        if (!object.isStream())
        {
            if (!object.isNull())
            {
                note(QStringLiteral("not a stream: content"));
            }
            return;
        }
        try
        {
            const QByteArray content = m_document->getDecodedStream(object.getStream());
            m_findings.optionalContent = m_findings.optionalContent || hasName(content, "/OC");
            m_findings.spotColour = m_findings.spotColour || hasName(content, "/Separation") || hasName(content, "/DeviceN");
        }
        catch (const pdf::PDFException& exception)
        {
            note(QStringLiteral("content stream cannot be decoded: %1").arg(exception.getMessage()));
        }
    }

    /// Rule R12: the family /Separation or /DeviceN, directly, as the base of an /Indexed space or as the underlying
    /// space of a /Pattern space.
    void scanColourSpace(const pdf::PDFObject& value, int depth)
    {
        const pdf::PDFObject& space = resolve(value, "colour space");
        if (!space.isArray() || space.getArray()->getCount() == 0)
        {
            return;   // a name: a device space, or /Pattern without an underlying space
        }
        if (depth > colourSpaceDepthLimit)
        {
            note(QStringLiteral("colour space nested deeper than %1").arg(colourSpaceDepthLimit));
            return;
        }
        const pdf::PDFArray* array = space.getArray();
        const pdf::PDFObject& family = resolve(array->getItem(0), "colour space family");
        if (!family.isName())
        {
            note(QStringLiteral("colour space without a family name"));
            return;
        }
        const QByteArray name = family.getString();
        if (name == "Separation" || name == "DeviceN")
        {
            m_findings.spotColour = true;
        }
        else if ((name == "Indexed" || name == "Pattern") && array->getCount() > 1)
        {
            scanColourSpace(array->getItem(1), depth + 1);
        }
    }

    /// A transparency group: its blending colour space.
    void scanGroup(const pdf::PDFObject& value)
    {
        if (const pdf::PDFDictionary* group = dictionaryOf(value, "transparency group"))
        {
            scanColourSpace(group->get("CS"), 0);
        }
    }

    /// A form: a form XObject, the group of a soft mask, a tiling pattern or a glyph of a Type 3 font. Its own
    /// resources, its group and its content. A form without resources of its own uses those of its caller, which
    /// are examined as the caller's.
    void scanForm(const pdf::PDFObject& value, const pdf::PDFDictionary* dictionary)
    {
        scanGroup(dictionary->get("Group"));
        scanResources(dictionary->get("Resources"));
        scanContentEntered(value);
    }

    /// A graphics state parameter dictionary: rule R9, and the transparency group of the mask.
    void scanGraphicState(const pdf::PDFObject& value)
    {
        if (!enter(value))
        {
            return;
        }
        const pdf::PDFDictionary* state = dictionaryOf(value, "graphics state");
        if (!state || !state->hasKey("SMask"))
        {
            return;
        }
        const pdf::PDFObject& mask = resolve(state->get("SMask"), "soft mask");
        if (mask.isNull() || (mask.isName() && mask.getString() == "None"))
        {
            // No mask. A reference that leads nowhere was reported by resolve(): the page is refused for that.
            return;
        }
        m_findings.softMask = true;
        if (const pdf::PDFDictionary* maskDictionary = dictionaryOf(state->get("SMask"), "soft mask"))
        {
            const pdf::PDFObject& group = maskDictionary->get("G");
            if (enter(group))
            {
                if (const pdf::PDFDictionary* groupDictionary = dictionaryOf(group, "group of a soft mask"))
                {
                    scanForm(group, groupDictionary);
                }
            }
        }
    }

    void scanResources(const pdf::PDFObject& value)
    {
        if (!enter(value))
        {
            return;
        }
        const pdf::PDFDictionary* resources = dictionaryOf(value, "resources");
        if (!resources)
        {
            return;
        }
        const auto each = [this, resources](const char* category, const auto& examine)
        {
            const pdf::PDFDictionary* entries = dictionaryOf(resources->get(category), category);
            for (size_t i = 0; entries && i < entries->getCount(); ++i)
            {
                examine(entries->getValue(i));
            }
        };
        each("ColorSpace", [this](const pdf::PDFObject& entry) { scanColourSpace(entry, 0); });
        each("Shading", [this](const pdf::PDFObject& entry)
        {
            if (const pdf::PDFDictionary* shading = dictionaryOf(entry, "shading"))
            {
                scanColourSpace(shading->get("ColorSpace"), 0);
            }
        });
        each("ExtGState", [this](const pdf::PDFObject& entry) { scanGraphicState(entry); });
        each("Properties", [this](const pdf::PDFObject& entry)
        {
            // A property list of optional content: a group (/OCG) or a membership dictionary (/OCMD, with /OCGs,
            // /P or /VE), also when its /Type is missing.
            if (const pdf::PDFDictionary* properties = dictionaryOf(entry, "property list"))
            {
                const pdf::PDFObject& type = m_document->getObject(properties->get("Type"));
                const bool typed = type.isName() && (type.getString() == "OCG" || type.getString() == "OCMD");
                m_findings.optionalContent = m_findings.optionalContent || typed || properties->hasKey("OCGs") ||
                                             properties->hasKey("VE");
            }
        });
        each("XObject", [this](const pdf::PDFObject& entry)
        {
            if (!enter(entry))
            {
                return;
            }
            const pdf::PDFObject& object = resolve(entry, "XObject");
            if (!object.isStream())
            {
                if (!object.isNull())
                {
                    note(QStringLiteral("not a stream: XObject"));
                }
                return;
            }
            const pdf::PDFDictionary* dictionary = object.getStream()->getDictionary();
            m_findings.optionalContent = m_findings.optionalContent || dictionary->hasKey("OC");
            const pdf::PDFObject& subtype = m_document->getObject(dictionary->get("Subtype"));
            if (subtype.isName() && subtype.getString() == "Form")
            {
                scanForm(entry, dictionary);
            }
            else if (!subtype.isName() || subtype.getString() != "Image")
            {
                note(QStringLiteral("XObject that is neither a form nor an image"));
            }
        });
        each("Pattern", [this](const pdf::PDFObject& entry)
        {
            if (!enter(entry))
            {
                return;
            }
            const pdf::PDFDictionary* pattern = dictionaryOf(entry, "pattern");
            if (!pattern)
            {
                return;
            }
            const pdf::PDFObject& type = m_document->getObject(pattern->get("PatternType"));
            if (type.isInt() && type.getInteger() == 2)
            {
                // A shading pattern has its shading and its graphics state in the pattern dictionary itself.
                m_findings.shadingPattern = true;
                if (const pdf::PDFDictionary* shading = dictionaryOf(pattern->get("Shading"), "shading of a pattern"))
                {
                    scanColourSpace(shading->get("ColorSpace"), 0);
                }
                scanGraphicState(pattern->get("ExtGState"));
            }
            else if (type.isInt() && type.getInteger() == 1)
            {
                scanForm(entry, pattern);
            }
            else
            {
                note(QStringLiteral("pattern of an unknown type"));
            }
        });
        each("Font", [this](const pdf::PDFObject& entry)
        {
            if (!enter(entry))
            {
                return;
            }
            const pdf::PDFDictionary* font = dictionaryOf(entry, "font");
            if (!font)
            {
                return;
            }
            const pdf::PDFObject& subtype = m_document->getObject(font->get("Subtype"));
            if (!subtype.isName() || subtype.getString() != "Type3")
            {
                return;
            }
            // The glyphs of a Type 3 font are content streams with the resources of the font.
            scanResources(font->get("Resources"));
            const pdf::PDFDictionary* glyphs = dictionaryOf(font->get("CharProcs"), "glyphs of a Type 3 font");
            for (size_t i = 0; glyphs && i < glyphs->getCount(); ++i)
            {
                scanContent(glyphs->getValue(i));
            }
        });
    }

    const pdf::PDFDocument* m_document;
    PageFindings& m_findings;
    std::set<pdf::PDFObjectReference> m_visited;
    int m_objects = 0;
};

/// Risk E9: the builder of the engine writes a rectangle as "m l l l l". Poppler draws a thin filled rectangle of
/// the "re" operator with at least one device pixel, but not a path of the same shape, so table rules get thinner.
/// The content written by the builder has one operator per line and no literal strings or inline images, so the
/// five lines of an axis-parallel closed rectangle are replaced by one "re" with the same corners in the same order.
/// Only where the path is filled or used as a clip path (review of 2027-01-01, A6-M3): "re" closes its subpath and
/// may start at another corner, which is the same area but not the same stroke (caps, joins, dash phase). Corner
/// and size are written with ten decimals (five before), so a thin rectangle does not round to nothing.
QByteArray rectanglesAsRe(const QByteArray& content, int* replaced)
{
    const QList<QByteArray> lines = content.split('\n');
    struct Point { double x = 0.0; double y = 0.0; bool valid = false; };
    auto point = [&lines](qsizetype index, const char* op)
    {
        Point result;
        if (index >= lines.size())
        {
            return result;
        }
        const QList<QByteArray> parts = lines[index].trimmed().split(' ');
        if (parts.size() == 3 && parts[2] == op)
        {
            bool okX = false;
            bool okY = false;
            result.x = parts[0].toDouble(&okX);
            result.y = parts[1].toDouble(&okY);
            result.valid = okX && okY;
        }
        return result;
    };
    auto number = [](double value)
    {
        QByteArray text = QByteArray::number(value, 'f', 10);
        while (text.contains('.') && (text.endsWith('0') || text.endsWith('.')))
        {
            const bool dot = text.endsWith('.');
            text.chop(1);
            if (dot)
            {
                break;
            }
        }
        return text == "-0" ? QByteArray("0") : text;
    };
    QByteArray output;
    output.reserve(content.size());
    for (qsizetype i = 0; i < lines.size(); ++i)
    {
        const Point p0 = point(i, "m");
        const Point p1 = point(i + 1, "l");
        const Point p2 = point(i + 2, "l");
        const Point p3 = point(i + 3, "l");
        const Point p4 = point(i + 4, "l");
        const QByteArray next = i + 5 < lines.size() ? lines[i + 5].trimmed() : QByteArray();
        const bool filledOrClip = next == "f" || next == "f*" || next == "W" || next == "W*";
        if (p0.valid && p1.valid && p2.valid && p3.valid && p4.valid && filledOrClip && p4.x == p0.x && p4.y == p0.y)
        {
            const bool horizontalFirst = p1.y == p0.y && p2.x == p1.x && p3.y == p2.y && p3.x == p0.x;
            const bool verticalFirst = p1.x == p0.x && p2.y == p1.y && p3.x == p2.x && p3.y == p0.y;
            // "x y w h re" is x,y -> x+w,y -> x+w,y+h -> x,y+h. A rectangle that starts with a vertical side is
            // the same closed path when it starts at its last corner.
            const Point start = horizontalFirst ? p0 : p3;
            const double width = horizontalFirst ? p1.x - p0.x : p0.x - p3.x;
            const double height = horizontalFirst ? p2.y - p1.y : p1.y - p0.y;
            if ((horizontalFirst || verticalFirst) && width != 0.0 && height != 0.0)
            {
                output += number(start.x) + ' ' + number(start.y) + ' ' + number(width) + ' ' + number(height) + " re\n";
                i += 4;
                ++*replaced;
                continue;
            }
        }
        output += lines[i];
        if (i + 1 < lines.size())
        {
            output += '\n';
        }
    }
    return output;
}

/// The resource names a content stream written by the builder uses (operators Do, gs, Tf, sh). Returns false if a
/// name has an escape sequence; the resources are then left as they are.
bool collectResourceNames(const QByteArray& content, std::set<QByteArray> names[4])
{
    const QList<QByteArray> tokens = content.simplified().split(' ');
    for (qsizetype i = 1; i < tokens.size(); ++i)
    {
        const int category = tokens[i] == "Tf" ? 0 : tokens[i] == "Do" ? 1 : tokens[i] == "gs" ? 2 : tokens[i] == "sh" ? 3 : -1;
        const qsizetype nameIndex = category == 0 ? i - 2 : i - 1;
        if (category < 0 || nameIndex < 0 || !tokens[nameIndex].startsWith('/'))
        {
            continue;
        }
        if (tokens[nameIndex].contains('#'))
        {
            return false;
        }
        names[category].insert(tokens[nameIndex].mid(1));
    }
    return true;
}

/// What rebuildPage did besides writing the elements.
struct RebuildStatistics
{
    int rectangles = 0;         ///< rectangles written as "re" (E9)
    int resourcesRemoved = 0;   ///< entries of the resource dictionaries no content uses any more (E4)
    int objectsReused = 0;      ///< streams written by the builder that are an object of the file already (E4)
};

/// Streams the builder wants to add, by the reference they got (or had): the same image is stored once per file.
using StreamPool = std::vector<std::pair<pdf::PDFObject, pdf::PDFObjectReference>>;

/// Writes the elements back and replaces /Contents and the regenerated resource categories of the page (the way
/// the editor of the engine does it). Returns the errors of the content stream builder.
QStringList rebuildPage(const pdf::PDFDocument* document, EngineCaches& caches, const pdf::PDFPage* page,
                        const pdf::PDFEditedPageContent& content, pdf::PDFDocumentBuilder& builder,
                        StreamPool& pool, RebuildStatistics& statistics)
{
    pdf::PDFPageContentEditorContentStreamBuilder stream(caches.mutableDocument);
    stream.setFontDictionary(content.getFontDictionary());
    stream.setXObjectDictionary(content.getXObjectDictionary());
    stream.setGraphicStateDictionary(content.getGraphicStateDictionary());
    stream.setShadingDictionary(content.getShadingDictionary());
    for (size_t i = 0; i < content.getElementCount(); ++i)
    {
        stream.writeEditedElement(content.getElement(i));
    }
    QStringList errors = stream.getErrors();

    pdf::PDFDictionaryBuilder fonts = stream.getFontDictionary();
    pdf::PDFDictionaryBuilder xobjects = stream.getXObjectDictionary();
    pdf::PDFDictionaryBuilder graphicStates = stream.getGraphicStateDictionary();
    pdf::PDFDictionaryBuilder shadings = stream.getShadingDictionary();
    const QByteArray output = rectanglesAsRe(stream.getOutputContent(), &statistics.rectangles);

    // E4: the builder starts with the resource dictionaries of the page and adds what it writes under new names.
    // Only what the new content (and the transparency group forms of the builder, which use the resources of the
    // page) refers to is kept.
    std::set<QByteArray> used[4];
    bool namesKnown = collectResourceNames(output, used);
    for (size_t i = 0; i < xobjects.getCount(); ++i)
    {
        const pdf::PDFObject& value = xobjects.getValue(i);
        if (value.isStream() && !value.getStream()->getDictionary()->hasKey("Resources") &&
            document->getObject(value.getStream()->getDictionary()->get("Subtype")).getString() == "Form")
        {
            namesKnown = collectResourceNames(document->getDecodedStream(value.getStream()), used) && namesKnown;
        }
    }
    pdf::PDFDictionaryBuilder* categories[4] = { &fonts, &xobjects, &graphicStates, &shadings };
    for (int category = 0; namesKnown && category < 4; ++category)
    {
        pdf::PDFDictionaryBuilder kept;
        for (size_t i = 0; i < categories[category]->getCount(); ++i)
        {
            if (used[category].count(categories[category]->getKey(i).getString()))
            {
                kept.addEntry(pdf::PDFInplaceOrMemoryString(categories[category]->getKey(i)), pdf::PDFObject(categories[category]->getValue(i)));
            }
            else
            {
                ++statistics.resourcesRemoved;
            }
        }
        *categories[category] = std::move(kept);
    }

    // E4: a stream the builder hands over as a new object (an image it painted) is stored once. The objects the
    // resources of the page referred to before come first, so an unchanged image keeps its object.
    if (const pdf::PDFDictionary* resources = document->getDictionaryFromObject(page->getResources()))
    {
        const pdf::PDFDictionary* original = document->getDictionaryFromObject(resources->get("XObject"));
        for (size_t i = 0; original && i < original->getCount(); ++i)
        {
            const pdf::PDFObject& value = original->getValue(i);
            const bool known = value.isReference() && std::any_of(pool.cbegin(), pool.cend(), [&value](const auto& item) { return item.second == value.getReference(); });
            if (value.isReference() && !known && document->getObject(value).isStream())
            {
                pool.emplace_back(document->getObject(value), value.getReference());
            }
        }
    }
    for (size_t i = 0; i < xobjects.getCount(); ++i)
    {
        const pdf::PDFObject value = xobjects.getValue(i);
        if (!value.isStream())
        {
            continue;
        }
        const qsizetype size = value.getStream()->getContent()->size();
        auto it = std::find_if(pool.cbegin(), pool.cend(), [&value, size](const auto& item)
        {
            return item.first.getStream()->getContent()->size() == size && item.first == value;
        });
        pdf::PDFObjectReference reference;
        if (it != pool.cend())
        {
            reference = it->second;
            ++statistics.objectsReused;
        }
        else
        {
            reference = builder.addObject(builder.replaceNestedStreamsByReferences(value));
            pool.emplace_back(value, reference);
        }
        xobjects.setEntry(pdf::PDFInplaceOrMemoryString(xobjects.getKey(i)), pdf::PDFObject::createReference(reference));
    }

    builder.replaceObjectsByReferences(fonts);
    builder.replaceObjectsByReferences(xobjects);
    builder.replaceObjectsByReferences(graphicStates);
    builder.replaceObjectsByReferences(shadings);

    QByteArray compressed = pdf::PDFFlateDecodeFilter::compress(output);
    pdf::PDFDictionaryBuilder contentDictionary;
    contentDictionary.setEntry(pdf::PDFInplaceOrMemoryString("Length"), pdf::PDFObject::createInteger(compressed.size()));
    contentDictionary.setEntry(pdf::PDFInplaceOrMemoryString("Filter"), pdf::PDFObject::createName("FlateDecode"));
    const pdf::PDFObjectReference contentReference =
        builder.addObject(pdf::PDFObject::createStream(pdf::PDFStream(std::move(contentDictionary), std::move(compressed))));

    // The resources of the page (possibly inherited) stay, only the regenerated categories are replaced.
    pdf::PDFDictionaryBuilder resources;
    if (const pdf::PDFDictionary* current = document->getDictionaryFromObject(page->getResources()))
    {
        resources = pdf::PDFDictionaryBuilder(*current);
    }
    auto setCategory = [&resources](const char* key, const pdf::PDFDictionaryBuilder& dictionary)
    {
        // An empty dictionary replaces the old one as well: nothing of it is used any more.
        if (!dictionary.isEmpty() || resources.hasKey(key))
        {
            resources.setEntry(pdf::PDFInplaceOrMemoryString(key), pdf::PDFObject::createDictionary(dictionary));
        }
    };
    setCategory("Font", fonts);
    setCategory("XObject", xobjects);
    setCategory("ExtGState", graphicStates);
    setCategory("Shading", shadings);

    const pdf::PDFObject pageObject = builder.getObjectByReference(page->getPageReference());
    if (pageObject.isDictionary())
    {
        pdf::PDFDictionaryBuilder pageDictionary(*pageObject.getDictionary());
        pageDictionary.setEntry(pdf::PDFInplaceOrMemoryString("Resources"), pdf::PDFObject::createDictionary(std::move(resources)));
        pageDictionary.setEntry(pdf::PDFInplaceOrMemoryString("Contents"), pdf::PDFObject::createReference(contentReference));
        builder.setObject(page->getPageReference(), pdf::PDFObject::createDictionary(std::move(pageDictionary)));
    }
    else
    {
        errors.append(QStringLiteral("the page object is not a dictionary; the new content was not installed"));
    }
    return errors;
}

// Changes of the graphics state inside a text object, by parameter. The processor records each of them as an item of
// the text element. The text form of the element (createItemsAsText) carries colours, the text state and - with
// patches/pdf4qt/0001 - line width, cap, join, miter limit, dash pattern, alpha, blend mode, overprint and stroke
// adjustment. The other parameters are not written back; isWrittenBackInText() tells them apart.
bool isWrittenBackInText(const QString& name)
{
    static const QStringList written = { "lineWidth", "lineCap", "lineJoin", "miterLimit", "dashPattern", "alphaStroking",
                                         "alphaFilling", "blendMode", "overprint", "strokeAdjustment" };
    return written.contains(name);
}

void countStateChangesInText(const pdf::PDFEditedPageContentElementText* text, std::map<QString, int>& counts)
{
    using State = pdf::PDFPageContentProcessorState;
    static const std::pair<State::StateFlag, const char*> names[] = {
        { State::StateLineWidth, "lineWidth" },
        { State::StateLineCapStyle, "lineCap" },
        { State::StateLineJoinStyle, "lineJoin" },
        { State::StateMitterLimit, "miterLimit" },
        { State::StateLineDashPattern, "dashPattern" },
        { State::StateAlphaStroking, "alphaStroking" },
        { State::StateAlphaFilling, "alphaFilling" },
        { State::StateBlendMode, "blendMode" },
        { State::StateOverprint, "overprint" },
        { State::StateSoftMask, "softMask" },
        { State::StateRenderingIntent, "renderingIntent" },
        { State::StateFlatness, "flatness" },
        { State::StateSmoothness, "smoothness" },
        { State::StateAlphaIsShape, "alphaIsShape" },
        { State::StateStrokeAdjustment, "strokeAdjustment" },
        { State::StateBlackPointCompensation, "blackPointCompensation" },
        { State::StateBlackGenerationFunction, "blackGeneration" },
        { State::StateUndercolorRemovalFunction, "undercolorRemoval" },
        { State::StateTransferFunction, "transferFunction" },
        { State::StateHalftone, "halftone" },
        { State::StateHalftoneOrigin, "halftoneOrigin" },
    };
    State state = text->getState();
    state.setStateFlags(State::StateFlags());
    for (const pdf::PDFEditedPageContentElementText::Item& item : text->getItems())
    {
        if (!item.isUpdateGraphicState)
        {
            continue;
        }
        State changed = state;
        changed.setStateFlags(State::StateFlags());
        changed.setState(item.state);
        const State::StateFlags flags = changed.getStateFlags();
        for (const auto& [flag, name] : names)
        {
            counts[QString::fromLatin1(name)] += flags.testFlag(flag) ? 1 : 0;
        }
        state = changed;
        state.setStateFlags(State::StateFlags());
    }
}

QImage renderForCheck(PageDrawContext& context, const PageGeometry& geometry, int pageIndex, QStringList* errors)
{
    const QSizeF points = geometry.displaySizePoints(geometry.baseQuarter);
    const QSize size(qMax(1, int(std::lround(points.width() * checkDpi / 72.0))),
                     qMax(1, int(std::lround(points.height() * checkDpi / 72.0))));
    return context.render(pageIndex, geometry, geometry.baseQuarter, size, errors);
}

QJsonObject compareImages(const QImage& a, const QImage& b)
{
    if (a.isNull() || b.isNull() || a.size() != b.size())
    {
        return QJsonObject{ { "comparable", false } };
    }
    qint64 different = 0;
    qint64 blocks = 0;
    qint64 sum = 0;
    int maximum = 0;
    for (int y = 0; y < a.height(); ++y)
    {
        const QRgb* lineA = reinterpret_cast<const QRgb*>(a.constScanLine(y));
        const QRgb* lineB = reinterpret_cast<const QRgb*>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x)
        {
            const int d = qMax(qAbs(qRed(lineA[x]) - qRed(lineB[x])),
                               qMax(qAbs(qGreen(lineA[x]) - qGreen(lineB[x])), qAbs(qBlue(lineA[x]) - qBlue(lineB[x]))));
            maximum = qMax(maximum, d);
            sum += d;
            different += d > channelTolerance ? 1 : 0;
        }
    }
    // Differences that are at least two pixels thick in both directions. A single row or column of pixels is what an
    // edge gives that lies on a pixel centre and moves by a rounding of the builder; a changed glyph or a lost
    // filling gives blocks.
    auto differs = [&a, &b](int x, int y)
    {
        const QRgb p = a.pixel(x, y);
        const QRgb q = b.pixel(x, y);
        return qMax(qAbs(qRed(p) - qRed(q)), qMax(qAbs(qGreen(p) - qGreen(q)), qAbs(qBlue(p) - qBlue(q)))) > channelTolerance;
    };
    if (different > 0)
    {
        for (int y = 0; y + 1 < a.height(); ++y)
        {
            for (int x = 0; x + 1 < a.width(); ++x)
            {
                blocks += differs(x, y) && differs(x + 1, y) && differs(x, y + 1) && differs(x + 1, y + 1) ? 1 : 0;
            }
        }
    }
    const qint64 pixels = qint64(a.width()) * a.height();
    return QJsonObject{ { "comparable", true },
                        { "pixels", double(pixels) },
                        { "differentPixels", double(different) },
                        { "differentBlocks", double(blocks) },
                        { "maxDifference", maximum },
                        { "meanDifference", pixels ? double(sum) / double(pixels) : 0.0 } };
}

QByteArray writeToMemory(const pdf::PDFDocument& document, QString* error)
{
    QBuffer buffer;
    buffer.open(QIODevice::WriteOnly);
    pdf::PDFDocumentWriter writer(nullptr);
    const pdf::PDFOperationResult result = writer.write(&buffer, &document);
    if (!result)
    {
        *error = result.getErrorMessage();
        return QByteArray();
    }
    return buffer.data();
}

} // namespace

int runEditRoundtrip(const QStringList& arguments)
{
    if (arguments.size() != 4)
    {
        return failWith(QStringLiteral("usage: pdf-ninja-testtool edit-roundtrip <in.pdf> <out.pdf>   (out \"-\": take apart only)"));
    }
    LoadResult loaded = loadPdfFile(arguments[2], [](QString*) { return false; });
    if (loaded.status != LoadResult::Status::Ok)
    {
        return failWith(arguments[2] + QStringLiteral(": ") + loaded.errorMessage);
    }
    const SourceDocument& source = loaded.source;
    if (source.encrypted)
    {
        // Rule R6.
        print(QJsonObject{ { "refused", QStringLiteral("encrypted") }, { "pages", int(source.pages.size()) } });
        return 0;
    }
    const pdf::PDFDocument* document = source.document.get();
    EngineCaches caches(document);
    pdf::PDFDocumentBuilder builder(document);
    StreamPool pool;
    RebuildStatistics statistics;

    // Output "-": the pages are taken apart and counted, nothing is rebuilt, written or rendered. For files on which
    // the visual check runs too long (risk E11).
    const bool decomposeOnly = arguments[3] == QLatin1String("-");
    std::map<QString, int> stateChangesInText;
    const size_t pageCount = document->getCatalog()->getPageCount();
    std::vector<QJsonObject> reports(pageCount);
    std::vector<bool> rebuilt(pageCount, false);
    for (size_t index = 0; index < pageCount; ++index)
    {
        QJsonObject& report = reports[index];
        report.insert("page", int(index) + 1);
        const pdf::PDFPage* page = document->getCatalog()->getPage(index);
        const pdf::PDFDictionary* pageDictionary =
            document->getDictionaryFromObject(pdf::PDFObject::createReference(page->getPageReference()));
        // The rules that look at what the page can reach are applied before the page is taken apart, so a page that
        // is refused stays refused when the engine fails on it (review of 2027-01-01, A3-H2). Every rule that applies
        // is listed; "refused" names the first.
        PageFindings findings;
        PageScan(document, findings).scanPage(page);
        QStringList rules;
        if (findings.optionalContent)
        {
            rules.append(QStringLiteral("optional content (R3)"));
        }
        if (findings.softMask)
        {
            // Rule R9 (risk E10): the editor of the engine does not write a soft mask of the graphics state back.
            rules.append(QStringLiteral("soft mask (R9)"));
        }
        if (findings.spotColour)
        {
            // Rule R12 (risk E15): the editor of the engine writes every colour as a device colour.
            rules.append(QStringLiteral("spot colour (R12)"));
        }
        if (!findings.incomplete.isEmpty())
        {
            rules.append(QStringLiteral("not fully examined: ") + findings.incomplete.join(QStringLiteral("; ")));
        }
        report.insert("optionalContent", findings.optionalContent);
        report.insert("softMask", findings.softMask);
        report.insert("spotColour", findings.spotColour);
        report.insert("shadingPattern", findings.shadingPattern);
        report.insert("scanIncomplete", QJsonArray::fromStringList(findings.incomplete));
        report.insert("tagged", pageDictionary && pageDictionary->hasKey("StructParents"));
        try
        {
            const Decomposition first = decompose(document, caches, index);
            const Decomposition second = decompose(document, caches, index);
            int counts[4] = { 0, 0, 0, 0 };
            int invisible = 0;
            std::map<QString, int> pageStateChanges;
            for (size_t i = 0; i < first.content.getElementCount(); ++i)
            {
                const pdf::PDFEditedPageContentElement* element = first.content.getElement(i);
                ++counts[qBound(0, int(element->getType()), 3)];
                invisible += element->asText() && hasInvisibleText(element->asText()) ? 1 : 0;
                if (element->asText())
                {
                    countStateChangesInText(element->asText(), pageStateChanges);
                }
            }
            QStringList lostInText;
            for (const auto& [name, count] : pageStateChanges)
            {
                stateChangesInText[name] += count;
                if (count > 0 && !isWrittenBackInText(name))
                {
                    lostInText.append(name);
                }
            }
            report.insert("elements", QJsonObject{ { "path", counts[int(pdf::PDFEditedPageContentElement::Type::Path)] },
                                                   { "text", counts[int(pdf::PDFEditedPageContentElement::Type::Text)] },
                                                   { "image", counts[int(pdf::PDFEditedPageContentElement::Type::Image)] },
                                                   { "shading", counts[int(pdf::PDFEditedPageContentElement::Type::Shading)] } });
            report.insert("invisibleTextElements", invisible);
            report.insert("stableDecomposition", first.signature == second.signature);
            report.insert("processErrors", QJsonArray::fromStringList(first.errors));
            if (!lostInText.isEmpty())
            {
                // Proposed rule R11: a parameter of the graphics state that changes inside a text object and that the
                // editor of the engine cannot write back (soft mask, rendering intent, flatness, ...).
                rules.append(QStringLiteral("graphics state in text (R11): ") + lostInText.join(QStringLiteral(", ")));
            }
            if (findings.shadingPattern)
            {
                rules.append(QStringLiteral("shading pattern (R10)"));
            }
            if (!rules.isEmpty())
            {
                report.insert("refused", rules.first());
                report.insert("refusedBy", QJsonArray::fromStringList(rules));
            }
            if (decomposeOnly || !rules.isEmpty())
            {
                continue;
            }
            report.insert("builderErrors",
                          QJsonArray::fromStringList(rebuildPage(document, caches, page, first.content, builder, pool, statistics)));
            rebuilt[index] = true;
        }
        catch (const pdf::PDFException& exception)
        {
            report.insert("exception", exception.getMessage());
        }
        catch (const std::exception& exception)
        {
            report.insert("exception", QString::fromLocal8Bit(exception.what()));
        }
        if (!rules.isEmpty() && !report.contains("refused"))
        {
            // The engine failed on a page the rules refuse anyway.
            report.insert("refused", rules.first());
            report.insert("refusedBy", QJsonArray::fromStringList(rules));
        }
    }

    QJsonObject stateChanges;
    for (const auto& [name, count] : stateChangesInText)
    {
        if (count > 0)
        {
            stateChanges.insert(name, count);
        }
    }
    if (decomposeOnly)
    {
        QJsonArray pages;
        for (const QJsonObject& report : reports)
        {
            pages.append(report);
        }
        print(QJsonObject{ { "pages", pages }, { "graphicsStateChangesInText", stateChanges } });
        return 0;
    }

    QString error;
    const QByteArray rewritten = writeToMemory(*document, &error);    // the writer alone, as the size baseline
    // Objects nothing refers to any more (replaced content streams, flattened forms) are removed, the way the
    // exporter of the application does it.
    const pdf::PDFDocument built = builder.build();
    pdf::PDFOptimizer optimizer(pdf::PDFOptimizer::OptimizationFlags(pdf::PDFOptimizer::RemoveNullObjects |
                                                                     pdf::PDFOptimizer::RemoveUnusedObjects |
                                                                     pdf::PDFOptimizer::ShrinkObjectStorage),
                                nullptr);
    optimizer.setDocument(&built);
    optimizer.optimize();
    const pdf::PDFDocument result = optimizer.takeOptimizedDocument();
    const QByteArray output = error.isEmpty() ? writeToMemory(result, &error) : QByteArray();
    if (!error.isEmpty())
    {
        return failWith(QStringLiteral("cannot write the document: ") + error);
    }
    QFile file(arguments[3]);
    if (!file.open(QIODevice::WriteOnly) || file.write(output) != output.size())
    {
        return failWith(QStringLiteral("cannot write ") + arguments[3]);
    }
    file.close();

    LoadResult reopened = loadPdfFile(arguments[3], [](QString*) { return false; });
    if (reopened.status != LoadResult::Status::Ok)
    {
        return failWith(QStringLiteral("the written file cannot be opened: ") + reopened.errorMessage);
    }
    if (reopened.source.pages.size() != source.pages.size())
    {
        return failWith(QStringLiteral("the written file has %1 pages, the original %2")
                            .arg(reopened.source.pages.size()).arg(source.pages.size()));
    }
    PageDrawContext before(source.document);
    PageDrawContext after(reopened.source.document);
    // A page is counted once: refused (a rule), failed (the engine threw, the builder reported an error, a render
    // reported an error or the two images cannot be compared) or compared. Only a compared page can be equal: a page
    // that both renders leave incomplete in the same way is not "equal" (review of 2027-01-01, A3-H1).
    int pagesRebuilt = 0;
    int pagesCompared = 0;
    int pagesEqual = 0;
    int pagesEqualTolerant = 0;
    int pagesTextEqual = 0;
    int pagesRefused = 0;
    int pagesWithBuilderErrors = 0;
    int pagesWithRenderErrors = 0;
    int pagesUnstable = 0;
    int pagesFailed = 0;
    QJsonArray pages;
    for (size_t index = 0; index < pageCount; ++index)
    {
        QJsonObject& report = reports[index];
        const bool refused = report.contains("refused");
        bool failed = !refused && report.contains("exception");
        pagesRefused += refused ? 1 : 0;
        pagesUnstable += report.contains("stableDecomposition") && !report.value("stableDecomposition").toBool() ? 1 : 0;
        if (rebuilt[index])
        {
            ++pagesRebuilt;
            const bool builderErrors = !report.value("builderErrors").toArray().isEmpty();
            pagesWithBuilderErrors += builderErrors ? 1 : 0;
            QStringList errorsBefore;
            QStringList errorsAfter;
            const QImage a = renderForCheck(before, source.pages[index], int(index), &errorsBefore);
            const QImage b = renderForCheck(after, reopened.source.pages[index], int(index), &errorsAfter);
            const QJsonObject visual = compareImages(a, b);
            const bool renderErrors = !errorsBefore.isEmpty() || !errorsAfter.isEmpty();
            const bool sameGeometry = source.pages[index].displaySizePoints(source.pages[index].baseQuarter) ==
                                      reopened.source.pages[index].displaySizePoints(reopened.source.pages[index].baseQuarter);
            const bool compared = !builderErrors && !renderErrors && sameGeometry && visual.value("comparable").toBool();
            const bool textEqual = before.extractText(int(index)) == after.extractText(int(index));
            const bool equal = compared && visual.value("differentPixels").toDouble() == 0.0;
            const bool equalTolerant = compared && visual.value("differentBlocks").toDouble() == 0.0;
            report.insert("visual", visual);
            report.insert("compared", compared);
            report.insert("visualEqual", equal);
            report.insert("visualEqualTolerant", equalTolerant);
            report.insert("textEqual", compared && textEqual);
            report.insert("renderErrorsBefore", QJsonArray::fromStringList(errorsBefore));
            report.insert("renderErrorsAfter", QJsonArray::fromStringList(errorsAfter));
            pagesWithRenderErrors += renderErrors ? 1 : 0;
            pagesCompared += compared ? 1 : 0;
            pagesEqual += equal ? 1 : 0;
            pagesEqualTolerant += equalTolerant ? 1 : 0;
            pagesTextEqual += compared && textEqual ? 1 : 0;
            failed = failed || !compared;
        }
        report.insert("status", refused ? QStringLiteral("refused") : failed ? QStringLiteral("failed")
                                                                            : QStringLiteral("compared"));
        pagesFailed += failed ? 1 : 0;
        pages.append(report);
    }
    print(QJsonObject{ { "pages", pages },
                       { "checkDpi", checkDpi },
                       { "channelTolerance", channelTolerance },
                       { "sizeInput", double(QFileInfo(arguments[2]).size()) },
                       { "sizeRewrittenUnchanged", double(rewritten.size()) },
                       { "sizeOutput", double(output.size()) },
                       { "rectanglesAsRe", statistics.rectangles },
                       { "resourcesRemoved", statistics.resourcesRemoved },
                       { "objectsReused", statistics.objectsReused },
                       { "graphicsStateChangesInText", stateChanges },
                       { "summary", QJsonObject{ { "pages", int(pageCount) },
                                                 { "refused", pagesRefused },
                                                 { "failed", pagesFailed },
                                                 { "rebuilt", pagesRebuilt },
                                                 { "compared", pagesCompared },
                                                 { "withRenderErrors", pagesWithRenderErrors },
                                                 { "visualEqual", pagesEqual },
                                                 { "visualEqualTolerant", pagesEqualTolerant },
                                                 { "textEqual", pagesTextEqual },
                                                 { "withBuilderErrors", pagesWithBuilderErrors },
                                                 { "unstableDecomposition", pagesUnstable } } } });
    return 0;
}

int runFallbackFonts(const QStringList& arguments)
{
    if (arguments.size() != 3)
    {
        return failWith(QStringLiteral("usage: pdf-ninja-testtool fallback-fonts <characters>"));
    }
    const QList<uint> codePoints = arguments[2].toUcs4();

    // The requests of PDFEditorFallbackFontManager: a font like the one of the document (here: only the style
    // hint, as for a font the system does not have), then its cascade.
    struct Request
    {
        QString name;
        QFont font;
    };
    QList<Request> requests;
    auto withHint = [](QFont::StyleHint hint)
    {
        QFont font;
        font.setStyleHint(hint);
        return font;
    };
    requests.append({ QStringLiteral("like a sans serif font"), withHint(QFont::SansSerif) });
    requests.append({ QStringLiteral("like a serif font"), withHint(QFont::Serif) });
    requests.append({ QStringLiteral("like a fixed pitch font"), withHint(QFont::Monospace) });
    requests.append({ QStringLiteral("cascade: default font"), QFont() });
    requests.append({ QStringLiteral("cascade: Segoe UI Symbol"), QFont(QStringLiteral("Segoe UI Symbol")) });
    requests.append({ QStringLiteral("cascade: Segoe UI Emoji"), QFont(QStringLiteral("Segoe UI Emoji")) });

    QJsonArray fonts;
    for (Request& request : requests)
    {
        request.font.setPixelSize(1000);
        const QRawFont raw = QRawFont::fromFont(request.font);
        QJsonObject entry{ { "request", request.name }, { "valid", raw.isValid() } };
        if (raw.isValid())
        {
            entry.insert("family", raw.familyName());
            entry.insert("style", raw.styleName());
            // OpenType OS/2 table: version (2 bytes), xAvgCharWidth, usWeightClass, usWidthClass, fsType at offset 8.
            const QByteArray os2 = raw.fontTable("OS/2");
            if (os2.size() >= 10)
            {
                const int fsType = (quint8(os2[8]) << 8) | quint8(os2[9]);
                entry.insert("fsType", fsType);
                // Rule R7: not "Restricted License embedding" (bit 1), not "Bitmap embedding only" (bit 9).
                entry.insert("embeddingPermitted", (fsType & 0x0002) == 0 && (fsType & 0x0200) == 0);
            }
            else
            {
                entry.insert("fsType", QJsonValue());
                entry.insert("embeddingPermitted", false);
            }
            QJsonObject has;
            for (uint codePoint : codePoints)
            {
                has.insert(QStringLiteral("U+%1").arg(codePoint, 4, 16, QLatin1Char('0')).toUpper(), raw.supportsCharacter(codePoint));
            }
            entry.insert("characters", has);
        }
        fonts.append(entry);
    }
    print(QJsonObject{ { "fonts", fonts } });
    return 0;
}

} // namespace pdfninja
