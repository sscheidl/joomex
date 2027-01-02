// PDF Ninja - what a page can reach that decides whether it may be edited
// SPDX-License-Identifier: MIT
#include "pagescan.h"

#include "pdfdocument.h"
#include "pdfexception.h"
#include "pdfpage.h"

#include <set>

namespace pdfninja
{

namespace
{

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
    /// The same for resources in the resources of forms, patterns, masks and fonts.
    static constexpr int resourceDepthLimit = 64;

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

    /// Names may be written with escapes: /O#43 is /OC. All of them are resolved, also those that are no names.
    static QByteArray withoutEscapes(const QByteArray& content)
    {
        if (!content.contains('#'))
        {
            return content;
        }
        const auto digit = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
        QByteArray result;
        result.reserve(content.size());
        for (qsizetype i = 0; i < content.size(); ++i)
        {
            if (content[i] == '#' && i + 2 < content.size() && digit(content[i + 1]) >= 0 && digit(content[i + 2]) >= 0)
            {
                result += char(digit(content[i + 1]) * 16 + digit(content[i + 2]));
                i += 2;
            }
            else
            {
                result += content[i];
            }
        }
        return result;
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
            const QByteArray content = withoutEscapes(m_document->getDecodedStream(object.getStream()));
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
        // Forms in forms in forms: a chain that never repeats would otherwise use up the stack of the program.
        struct Level
        {
            int& depth;
            explicit Level(int& d) : depth(d) { ++depth; }
            ~Level() { --depth; }
        } level(m_depth);
        if (m_depth > resourceDepthLimit)
        {
            note(QStringLiteral("resources nested deeper than %1").arg(resourceDepthLimit));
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
    int m_depth = 0;
};

} // namespace

PageFindings scanPage(const pdf::PDFDocument* document, const pdf::PDFPage* page)
{
    PageFindings findings;
    PageScan(document, findings).scanPage(page);
    return findings;
}

} // namespace pdfninja
