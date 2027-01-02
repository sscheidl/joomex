// PDF Ninja - changing the text of a page (docs/EDITING_DESIGN.md, section 4b)
// SPDX-License-Identifier: MIT
#pragma once

#include "contentedit.h"

#include "pdffont.h"

#include <QTransform>

#include <array>
#include <map>
#include <memory>
#include <vector>

namespace pdf
{
class PDFDictionary;
class PDFDocumentBuilder;
}

namespace pdfninja
{

/// A font of the page as the text shows it: which code is which text and how wide it is. Read from the font
/// dictionary; the engine's tables keep only one character per code, so a ligature ("tt") would read as one letter.
class TextFont
{
public:
    TextFont(const pdf::PDFDocument& document, const pdf::PDFDictionary& dictionary, QByteArray resource, pdf::PDFFontPointer font);

    struct Code
    {
        QByteArray bytes;
        QString text;          ///< U+FFFD: unknown
        double width = 0.0;    ///< thousandths of the font size
    };

    bool isUsable() const { return m_usable; }
    bool isType3() const { return m_kind == Kind::Type3; }
    bool isComposite() const { return m_kind == Kind::Composite; }
    const QByteArray& resource() const { return m_resource; }
    const pdf::PDFFontPointer& engineFont() const { return m_font; }

    /// Splits a string of the content into codes. False when it cannot be read for certain.
    bool decode(const QByteArray& string, std::vector<Code>* codes) const;
    /// Remembers that the page uses this code: its glyph exists.
    void markUsed(const Code& code);
    /// The code of one character, when its glyph and its width are known for certain (rule R13).
    const Code* encode(char32_t character) const;

    QStringList families;      ///< names to look for in the system, the font's own first
    bool bold = false;
    bool italic = false;

private:
    enum class Kind
    {
        Simple,
        Composite,
        Type3
    };
    QString textOf(const QByteArray& bytes, unsigned int cid) const;
    double widthOf(const QByteArray& bytes, unsigned int cid) const;   ///< < 0: unknown
    quint64 glyphOf(const QByteArray& bytes, const QString& text) const;   ///< 0: none; for comparison only

    Kind m_kind = Kind::Simple;
    bool m_usable = false;
    QByteArray m_resource;
    pdf::PDFFontPointer m_font;
    std::map<QByteArray, QString> m_toUnicode;
    std::array<double, 256> m_widths{};
    std::map<char32_t, std::vector<Code>> m_used;   ///< every code the page uses for a character
    mutable std::map<char32_t, Code> m_found;
    mutable pdf::PDFRealizedFontPointer m_realized;
};

/// One character of a string, or a gap that reads as a space (no code). Some programs put a letter together from
/// several characters ("a" and two dots) and say in the file what it reads as (/ActualText): the first one has the
/// whole text then, the others have none, and they stay together.
struct TextGlyph
{
    int show = 0;
    TextFont::Code code;
    bool composed = false;         ///< the first of several characters that read as code.text
    QByteArray before;             ///< numbers of a TJ array in front of it, as they were
    double beforeValue = 0.0;      ///< their sum, thousandths of the font size, positive = to the left
};

/// One instruction that shows text, with the state it is executed in.
struct TextShow
{
    int op = 0;
    int segment = 0;
    int font = 0;
    double size = 0.0;
    double characterSpacing = 0.0;
    double wordSpacing = 0.0;
    double scale = 1.0;
    int firstGlyph = 0;
    int glyphCount = 0;
    QByteArray after;              ///< numbers behind the last character
    double afterValue = 0.0;
};

/// Instructions that follow each other without a new position. Moves and changes as one piece.
struct TextSegment
{
    int element = -1;
    int firstShow = 0;
    int showCount = 0;
    QTransform matrix;             ///< text space at its start -> default user space
    QRectF clip;                   ///< null: none
    bool editable = true;
};

/// Everything known about the visible text of a page.
struct PageText
{
    std::vector<std::shared_ptr<TextFont>> fonts;
    std::vector<TextGlyph> glyphs;
    std::vector<TextShow> shows;
    std::vector<TextSegment> segments;
    QByteArray substitutePrefix;   ///< name for substitute fonts that the page does not use yet
};

/// Characters drawn with a font of the system, because the page's font does not have them (rule R7): outlines in a
/// Type 3 font, no font program is embedded.
struct SubstituteFont
{
    struct Glyph
    {
        char32_t character = 0;
        double width = 0.0;        ///< thousandths of the font size
        QByteArray outline;        ///< path instructions
    };
    QByteArray resource;
    QByteArray standardName;       ///< not empty: one of the standard fonts every viewer has (new texts), no outlines
    std::vector<double> standardWidths;   ///< codes 32 to 255
    QString family;
    bool bold = false;
    bool italic = false;
    std::vector<Glyph> glyphs;     ///< codes from 33 on
};

pdf::PDFObject substituteFontObject(pdf::PDFDocumentBuilder& builder, const SubstituteFont& font);

/// Writes the text object \p element with its edits; \p substitutes collects the substitute fonts of the page.
QByteArray editedTextObject(const PageContent& content, int element, const ElementEdit& edit,
                            std::vector<SubstituteFont>* substitutes);

/// The instructions that show a new text, broken into lines. Throws pdf::PDFException with a message for the user
/// when a character has no font.
QByteArray addedTextObject(const AddedText& text, const QByteArray& prefix, std::vector<SubstituteFont>* fonts);

/// Where every character with a code is, in painting order. To compare an edited page with what was wanted.
struct PlacedText
{
    QString text;
    QPointF origin;
};
std::vector<PlacedText> placedText(const PageContent& content, int element, const ElementEdit* edit);

} // namespace pdfninja
