// PDF Ninja - changing the text of a page (docs/EDITING_DESIGN.md, section 4b)
// SPDX-License-Identifier: MIT
#include "textedit.h"

#include "pdfdocument.h"
#include "pdfdocumentbuilder.h"
#include "pdfexception.h"
#include "pdfparser.h"

#include <QObject>
#include <QStringList>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <optional>
#include <set>

#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_OUTLINE_H

#ifdef Q_OS_WIN
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

namespace pdfninja
{

namespace
{

using TokenType = pdf::PDFLexicalAnalyzer::TokenType;

constexpr double GAP_WIDTH = 250.0;          // a new space in a font without one, thousandths of the font size
constexpr double KERNING_LIMIT = 120.0;      // smaller numbers fit two certain characters only
constexpr int FIRST_SUBSTITUTE_CODE = 33;    // not 32: word spacing applies to it

QByteArray formatted(double value)
{
    QByteArray text = QByteArray::number(value, 'f', 4);
    while (text.endsWith('0'))
    {
        text.chop(1);
    }
    if (text.endsWith('.'))
    {
        text.chop(1);
    }
    return text == "-0" ? QByteArray("0") : text;
}

constexpr size_t MAP_LIMIT = 400000;          // entries of a ToUnicode map; two-byte codes have 65536 at most
constexpr qsizetype MAP_TEXT_LIMIT = 512;     // bytes one code stands for (the limit of the PDF specification)
constexpr size_t COMPARE_LIMIT = 4000000;     // words of a line before times after a change

/// The ToUnicode map of a font, with the whole text of a code. Nothing when the map breaks the rules or is unreasonably
/// large: a part of it would be a wrong answer (review of 2027-01-02, B5).
std::optional<std::map<QByteArray, QString>> readToUnicode(const QByteArray& data)
{
    std::map<QByteArray, QString> result;
    const auto isCode = [](const QByteArray& bytes) { return bytes.size() >= 1 && bytes.size() <= 4; };
    const auto text = [](const QByteArray& utf16)
    {
        QString s;
        for (int i = 0; i + 1 < utf16.size(); i += 2)
        {
            s += QChar(char16_t((uchar(utf16[i]) << 8) | uchar(utf16[i + 1])));
        }
        return s;
    };
    const auto codeValue = [](const QByteArray& bytes)
    {
        quint32 value = 0;
        for (const char c : bytes)
        {
            value = (value << 8) | uchar(c);
        }
        return value;
    };
    struct Item
    {
        QByteArray string;
        std::vector<QByteArray> list;
    };
    std::vector<Item> items;
    bool inList = false;
    pdf::PDFLexicalAnalyzer lexer(data.constBegin(), data.constEnd());
    while (true)
    {
        const pdf::PDFLexicalAnalyzer::Token token = lexer.fetch();
        if (token.type == TokenType::EndOfFile)
        {
            return result;
        }
        if (token.type == TokenType::ArrayStart)
        {
            items.emplace_back();
            inList = true;
        }
        else if (token.type == TokenType::ArrayEnd)
        {
            inList = false;
        }
        else if (token.type == TokenType::String)
        {
            if (inList)
            {
                items.back().list.push_back(token.data.toByteArray());
            }
            else
            {
                items.push_back({ token.data.toByteArray(), {} });
            }
        }
        else if (token.type == TokenType::Command)
        {
            const QByteArray command = token.data.toByteArray();
            if (command == "endbfchar")
            {
                for (size_t i = 0; i + 1 < items.size(); i += 2)
                {
                    if (!isCode(items[i].string) || items[i + 1].string.size() > MAP_TEXT_LIMIT || result.size() >= MAP_LIMIT)
                    {
                        return std::nullopt;
                    }
                    result.emplace(items[i].string, text(items[i + 1].string));
                }
            }
            else if (command == "endbfrange")
            {
                for (size_t i = 0; i + 2 < items.size(); i += 3)
                {
                    const quint32 first = codeValue(items[i].string), last = codeValue(items[i + 1].string);
                    if (!isCode(items[i].string) || items[i].string.size() != items[i + 1].string.size() ||
                        items[i + 2].string.size() > MAP_TEXT_LIMIT ||
                        (last >= first && (last - first >= 65536 || result.size() + (last - first) >= MAP_LIMIT)))
                    {
                        return std::nullopt;
                    }
                    for (quint64 code = first; code <= last; ++code)
                    {
                        QByteArray bytes(items[i].string.size(), '\0');
                        for (int b = 0; b < bytes.size(); ++b)
                        {
                            bytes[bytes.size() - 1 - b] = char((code >> (8 * b)) & 0xFF);
                        }
                        const size_t index = size_t(code - first);
                        if (!items[i + 2].list.empty())
                        {
                            if (index < items[i + 2].list.size())
                            {
                                result.emplace(bytes, text(items[i + 2].list[index]));
                            }
                            continue;
                        }
                        QString value = text(items[i + 2].string);
                        if (!value.isEmpty())
                        {
                            value.back() = QChar(char16_t(value.back().unicode() + index));
                        }
                        result.emplace(bytes, value);
                    }
                }
            }
            items.clear();
            inList = false;
        }
    }
}

/// "ABCDEF+TimesNewRomanPS-BoldMT" -> "Times New Roman", bold
void readFontName(QString name, QStringList* families, bool* bold, bool* italic)
{
    if (name.size() > 7 && name[6] == QLatin1Char('+'))
    {
        name = name.mid(7);
    }
    *bold = *bold || name.contains(QLatin1String("Bold"), Qt::CaseInsensitive) || name.contains(QLatin1String("Black"), Qt::CaseInsensitive);
    *italic = *italic || name.contains(QLatin1String("Italic"), Qt::CaseInsensitive) || name.contains(QLatin1String("Oblique"), Qt::CaseInsensitive);
    qsizetype cut = name.indexOf(QLatin1Char(','));
    if (cut < 0)
    {
        cut = name.indexOf(QLatin1Char('-'));
    }
    QString family = cut > 0 ? name.left(cut) : name;
    for (const char* end : { "PSMT", "PS", "MT" })
    {
        if (family.endsWith(QLatin1String(end)) && family.size() > qsizetype(qstrlen(end)) + 2)
        {
            family.chop(qsizetype(qstrlen(end)));
            break;
        }
    }
    QString spaced;
    for (qsizetype i = 0; i < family.size(); ++i)
    {
        if (i > 0 && family[i].isUpper() && family[i - 1].isLower())
        {
            spaced += QLatin1Char(' ');
        }
        spaced += family[i];
    }
    families->append(family);
    families->append(spaced);
    if (family == QLatin1String("Helvetica"))
    {
        families->append(QStringLiteral("Arial"));
    }
    else if (family == QLatin1String("Times"))
    {
        families->append(QStringLiteral("Times New Roman"));
    }
    else if (family == QLatin1String("Courier"))
    {
        families->append(QStringLiteral("Courier New"));
    }
    families->removeDuplicates();
}

/// A font installed on this computer.
struct SystemFont
{
    QString family;
    QByteArray data;
    FT_Face face = nullptr;
};

/// The installed font \p family, when there is one and its embedding permission allows the use (rule R7). Kept for
/// the life of the program. Call with the lock of systemGlyph() held.
const SystemFont* systemFont(const QString& family, bool bold, bool italic)
{
    static std::map<std::tuple<QString, bool, bool>, std::unique_ptr<SystemFont>> fonts;
    const auto key = std::make_tuple(family, bold, italic);
    if (const auto found = fonts.find(key); found != fonts.end())
    {
        return found->second.get();
    }
    std::unique_ptr<SystemFont> font;
#ifdef Q_OS_WIN
    static FT_Library library = []
    {
        FT_Library l = nullptr;
        return FT_Init_FreeType(&l) == 0 ? l : nullptr;
    }();
    if (library && family.size() < LF_FACESIZE)
    {
        LOGFONTW wanted{};
        wanted.lfHeight = -1000;
        wanted.lfWeight = bold ? FW_BOLD : FW_NORMAL;
        wanted.lfItalic = italic;
        wanted.lfCharSet = DEFAULT_CHARSET;
        family.toWCharArray(wanted.lfFaceName);
        const HDC dc = CreateCompatibleDC(nullptr);
        const HFONT handle = CreateFontIndirectW(&wanted);
        const HGDIOBJ previous = SelectObject(dc, handle);
        wchar_t actual[LF_FACESIZE]{};
        GetTextFaceW(dc, LF_FACESIZE, actual);
        // Windows always answers with some font; only the one asked for counts.
        if (QString::fromWCharArray(actual).compare(family, Qt::CaseInsensitive) == 0)
        {
            // Several fonts in one file (.ttc) come as the whole file.
            constexpr DWORD collection = 0x66637474;   // "ttcf"
            const DWORD wholeSize = GetFontData(dc, collection, 0, nullptr, 0);
            const DWORD table = wholeSize != GDI_ERROR && wholeSize > 0 ? collection : 0;
            const DWORD size = table ? wholeSize : GetFontData(dc, 0, 0, nullptr, 0);
            if (size != GDI_ERROR && size > 0)
            {
                font = std::make_unique<SystemFont>();
                font->family = family;
                font->data.resize(qsizetype(size));
                const auto* program = reinterpret_cast<const FT_Byte*>(font->data.constData());
                bool found = GetFontData(dc, table, 0, font->data.data(), size) == size && FT_New_Memory_Face(library, program, FT_Long(size), 0, &font->face) == 0;
                if (found && table)
                {
                    // The face of the family with the style asked for, or its first face when Windows makes the style itself.
                    const FT_Long count = font->face->num_faces;
                    FT_Long chosen = -1;
                    bool exact = false;
                    for (FT_Long i = 0; i < count && !exact; ++i)
                    {
                        FT_Face face = nullptr;
                        if (FT_New_Memory_Face(library, program, FT_Long(size), i, &face) != 0)
                        {
                            continue;
                        }
                        if (family.compare(QLatin1String(face->family_name), Qt::CaseInsensitive) == 0)
                        {
                            exact = ((face->style_flags & FT_STYLE_FLAG_BOLD) != 0) == bold && ((face->style_flags & FT_STYLE_FLAG_ITALIC) != 0) == italic;
                            chosen = exact || chosen < 0 ? i : chosen;
                        }
                        FT_Done_Face(face);
                    }
                    FT_Done_Face(font->face);
                    font->face = nullptr;
                    found = chosen >= 0 && FT_New_Memory_Face(library, program, FT_Long(size), chosen, &font->face) == 0;
                }
                if (!found)
                {
                    font.reset();
                }
            }
        }
        SelectObject(dc, previous);
        DeleteObject(handle);
        DeleteDC(dc);
    }
    if (font)
    {
        const FT_UShort permission = FT_Get_FSType_Flags(font->face);
        // The bit counts, also when a font sets others with it.
        if ((permission & FT_FSTYPE_RESTRICTED_LICENSE_EMBEDDING) || (permission & FT_FSTYPE_BITMAP_EMBEDDING_ONLY) ||
            FT_Select_Charmap(font->face, FT_ENCODING_UNICODE) != 0 || font->face->units_per_EM == 0)
        {
            FT_Done_Face(font->face);
            font.reset();
        }
    }
#else
    Q_UNUSED(bold);
    Q_UNUSED(italic);
#endif
    return fonts.emplace(key, std::move(font)).first->second.get();
}

struct SystemGlyph
{
    QString family;
    SubstituteFont::Glyph glyph;
};

/// The character from the first installed font of \p families that has it, or nothing.
std::optional<SystemGlyph> systemGlyph(const QStringList& families, bool bold, bool italic, char32_t character)
{
    static std::mutex mutex;
    const std::lock_guard<std::mutex> lock(mutex);
    for (const QString& family : families)
    {
        const SystemFont* candidate = systemFont(family, bold, italic);
        const FT_UInt index = candidate ? FT_Get_Char_Index(candidate->face, FT_ULong(character)) : 0;
        if (index == 0 || FT_Load_Glyph(candidate->face, index, FT_LOAD_NO_SCALE | FT_LOAD_NO_BITMAP) != 0 ||
            candidate->face->glyph->format != FT_GLYPH_FORMAT_OUTLINE)
        {
            continue;
        }
        struct Path
        {
            QByteArray data;
            double scale = 1.0;
            QPointF current;
            bool open = false;

            QPointF point(const FT_Vector* v) const { return QPointF(double(v->x), double(v->y)) * scale; }
            void add(std::initializer_list<QPointF> points, const char* name)
            {
                for (const QPointF& p : points)
                {
                    data += formatted(p.x()) + ' ' + formatted(p.y()) + ' ';
                    current = p;
                }
                data += name;
                data += '\n';
            }
        } path;
        path.scale = 1000.0 / candidate->face->units_per_EM;
        FT_Outline_Funcs functions{};
        functions.move_to = [](const FT_Vector* to, void* user)
        {
            auto* p = static_cast<Path*>(user);
            if (p->open)
            {
                p->data += "h\n";
            }
            p->open = true;
            p->add({ p->point(to) }, "m");
            return 0;
        };
        functions.line_to = [](const FT_Vector* to, void* user)
        {
            auto* p = static_cast<Path*>(user);
            p->add({ p->point(to) }, "l");
            return 0;
        };
        functions.conic_to = [](const FT_Vector* control, const FT_Vector* to, void* user)
        {
            auto* p = static_cast<Path*>(user);
            const QPointF c = p->point(control), e = p->point(to), s = p->current;
            p->add({ s + (c - s) * (2.0 / 3.0), e + (c - e) * (2.0 / 3.0), e }, "c");
            return 0;
        };
        functions.cubic_to = [](const FT_Vector* a, const FT_Vector* b, const FT_Vector* to, void* user)
        {
            auto* p = static_cast<Path*>(user);
            p->add({ p->point(a), p->point(b), p->point(to) }, "c");
            return 0;
        };
        if (FT_Outline_Decompose(&candidate->face->glyph->outline, &functions, &path) != 0)
        {
            continue;
        }
        if (path.open)
        {
            path.data += "h\nf\n";
        }
        if (path.data.isEmpty() && !QChar::isSpace(character))
        {
            continue;
        }
        return SystemGlyph{ candidate->family, { character, candidate->face->glyph->metrics.horiAdvance * path.scale, path.data } };
    }
    return std::nullopt;
}

/// The character from an installed font that resembles \p font, or nothing.
std::optional<SystemGlyph> systemGlyph(const TextFont& font, char32_t character)
{
    QStringList families = font.families;
    const pdf::FontDescriptor* descriptor = font.engineFont()->getFontDescriptor();
    families << (descriptor->isFixedPitch() ? QStringLiteral("Courier New") : descriptor->isSerif() ? QStringLiteral("Times New Roman") : QStringLiteral("Arial"))
             << QStringLiteral("Segoe UI") << QStringLiteral("Segoe UI Symbol");
    return systemGlyph(families, font.bold, font.italic, character);
}

/// The code of a character in WinAnsiEncoding; 0: it has none.
unsigned char winAnsiCode(char32_t character)
{
    static constexpr char32_t high[32] = { 0x20AC, 0, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0, 0x017D, 0,
                                           0, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0, 0x017E, 0x0178 };
    if ((character >= 32 && character < 127) || (character >= 160 && character < 256 && character != 0xAD))
    {
        return static_cast<unsigned char>(character);
    }
    for (int i = 0; i < 32; ++i)
    {
        if (high[i] != 0 && high[i] == character)
        {
            return static_cast<unsigned char>(128 + i);
        }
    }
    return 0;
}

/// How a piece of a changed text is drawn.
struct Drawn
{
    const TextFont* font = nullptr;          // null: substitute
    const TextFont* wanted = nullptr;
    std::optional<SystemGlyph> substitute;
    QByteArray code;                         // empty: a gap, or a substitute
    QString text;
    double width = 0.0;
};

std::optional<Drawn> draw(const PageText& text, const TextPiece& piece)
{
    Drawn drawn;
    if (piece.glyph >= 0)
    {
        const TextGlyph& glyph = text.glyphs[size_t(piece.glyph)];
        drawn.font = drawn.wanted = text.fonts[size_t(text.shows[size_t(glyph.show)].font)].get();
        drawn.code = glyph.code.bytes;
        drawn.text = glyph.code.text;
        drawn.width = glyph.code.width;
        return drawn;
    }
    drawn.wanted = text.fonts[size_t(piece.font)].get();
    drawn.text = QString::fromUcs4(&piece.character, 1);
    if (const TextFont::Code* code = drawn.wanted->encode(piece.character))
    {
        drawn.font = drawn.wanted;
        drawn.code = code->bytes;
        drawn.width = code->width;
        return drawn;
    }
    if (piece.character == U' ')
    {
        drawn.font = drawn.wanted;
        drawn.width = GAP_WIDTH;
        return drawn;
    }
    drawn.substitute = systemGlyph(*drawn.wanted, piece.character);
    if (!drawn.substitute)
    {
        return std::nullopt;
    }
    drawn.width = drawn.substitute->glyph.width;
    return drawn;
}

/// A changed (or unchanged) segment, laid out.
struct Laid
{
    struct Item
    {
        TextPiece piece;
        Drawn drawn;
        QByteArray before;
        double x = 0.0;       // start, text space
    };
    std::vector<std::vector<Item>> shows;   // one list per instruction
    std::vector<bool> keepsAfter;
    double length = 0.0;
};

std::vector<TextPiece> originalPieces(const PageText& text, int segmentIndex)
{
    const TextSegment& segment = text.segments[size_t(segmentIndex)];
    std::vector<TextPiece> pieces;
    for (int s = segment.firstShow; s < segment.firstShow + segment.showCount; ++s)
    {
        const TextShow& show = text.shows[size_t(s)];
        for (int g = show.firstGlyph; g < show.firstGlyph + show.glyphCount; ++g)
        {
            pieces.push_back({ g, 0, s, show.font });
        }
    }
    return pieces;
}

const SegmentEdit* segmentEdit(const PageEdits& edits, const PageText& text, int segment)
{
    const auto element = edits.find(text.segments[size_t(segment)].element);
    if (element == edits.end())
    {
        return nullptr;
    }
    const auto edit = element->second.text.find(segment);
    return edit == element->second.text.end() ? nullptr : &edit->second;
}

/// Nothing, when a character cannot be drawn; it is put into \p missing.
std::optional<Laid> layOut(const PageText& text, int segmentIndex, const std::vector<TextPiece>& pieces, QString* missing = nullptr)
{
    const TextSegment& segment = text.segments[size_t(segmentIndex)];
    Laid laid;
    double x = 0.0;
    int previous = -1;      // the last original character, when it was the last one written
    size_t next = 0;
    for (int s = segment.firstShow; s < segment.firstShow + segment.showCount; ++s)
    {
        const TextShow& show = text.shows[size_t(s)];
        std::vector<Laid::Item> items;
        for (; next < pieces.size() && pieces[next].show == s; ++next)
        {
            const TextPiece& piece = pieces[next];
            std::optional<Drawn> drawn = draw(text, piece);
            if (!drawn)
            {
                if (missing)
                {
                    *missing = QString::fromUcs4(&piece.character, 1);
                }
                return std::nullopt;
            }
            Laid::Item item{ piece, std::move(*drawn), QByteArray(), 0.0 };
            if (piece.glyph >= 0)
            {
                const TextGlyph& glyph = text.glyphs[size_t(piece.glyph)];
                const bool neighbours = previous == piece.glyph - 1 || piece.glyph == text.shows[size_t(segment.firstShow)].firstGlyph;
                if (neighbours || std::abs(glyph.beforeValue) >= KERNING_LIMIT)
                {
                    item.before = glyph.before;
                    x -= glyph.beforeValue / 1000 * show.size * show.scale;
                }
            }
            item.x = x;
            const bool gap = item.drawn.code.isEmpty() && !item.drawn.substitute;
            const bool wordSpace = item.drawn.font && !item.drawn.font->isComposite() && item.drawn.code == " ";
            x += (item.drawn.width / 1000 * show.size + (gap ? 0.0 : show.characterSpacing) + (wordSpace ? show.wordSpacing : 0.0)) * show.scale;
            previous = piece.glyph >= 0 ? piece.glyph : -2;
            items.push_back(std::move(item));
        }
        const bool keepsAfter = show.glyphCount == 0 || previous == show.firstGlyph + show.glyphCount - 1;
        if (keepsAfter)
        {
            x -= show.afterValue / 1000 * show.size * show.scale;
        }
        laid.keepsAfter.push_back(keepsAfter);
        laid.shows.push_back(std::move(items));
    }
    laid.length = x;
    return laid;
}

/// A segment where it is now.
struct Place
{
    int segment = -1;
    QPointF start, end, along;    // along: unit vector of the line
    double scale = 1.0;           // text space -> user space along the line
    double size = 0.0;
    std::vector<TextPiece> pieces;
    double shift = 0.0;
    double length = 0.0;
};

std::optional<Place> placeOf(const PageContent& content, const PageEdits& edits, int index)
{
    const PageText& text = *content.text;
    const TextSegment& segment = text.segments[size_t(index)];
    const auto element = edits.find(segment.element);
    if (!segment.editable || segment.element < 0 || (element != edits.end() && element->second.deleted))
    {
        return std::nullopt;
    }
    Place place;
    place.segment = index;
    const SegmentEdit* edit = segmentEdit(edits, text, index);
    place.pieces = edit ? edit->pieces : originalPieces(text, index);
    place.shift = edit ? edit->shift : 0.0;
    const std::optional<Laid> laid = layOut(text, index, place.pieces);
    const QTransform moved = element != edits.end() ? segment.matrix * element->second.matrix() : segment.matrix;
    const QPointF origin = moved.map(QPointF(0, 0));
    const QPointF x = moved.map(QPointF(1, 0)) - origin, y = moved.map(QPointF(0, 1)) - origin;
    place.scale = std::hypot(x.x(), x.y());
    if (!laid || place.pieces.empty() || place.scale < 1e-9)
    {
        return std::nullopt;
    }
    place.length = laid->length;
    place.along = x / place.scale;
    for (int s = segment.firstShow; s < segment.firstShow + segment.showCount; ++s)
    {
        place.size = std::max(place.size, text.shows[size_t(s)].size * std::hypot(y.x(), y.y()));
    }
    place.start = moved.map(QPointF(place.shift, 0));
    place.end = place.start + x * place.length;
    return place;
}

double dot(const QPointF& a, const QPointF& b) { return a.x() * b.x() + a.y() * b.y(); }
double across(const QPointF& a, const QPointF& b) { return a.x() * b.y() - a.y() * b.x(); }

/// True when \p next continues the line of \p place to the right.
bool continues(const Place& place, const Place& next)
{
    const double larger = std::max(place.size, next.size), smaller = std::min(place.size, next.size);
    const double gap = dot(next.start - place.end, place.along);
    const double height = std::abs(across(place.along, next.start - place.start));
    return dot(place.along, next.along) > 0.9998 && dot(next.start - place.start, place.along) > 0 && gap > -0.35 * larger &&
           gap < 0.8 * larger && (height < 0.12 * larger || (height < 0.55 * larger && smaller < 0.8 * larger));
}

/// True when the two pieces stand in different cells or columns although they are close: the clip path of one ends before
/// the other, or the edge of a line, a frame or a filled area runs through the gap between them (review of 2027-01-02,
/// B7). Without a gap there is no such edge: a highlighted word begins and ends where its background does.
bool isSeparated(const PageContent& content, const PageEdits& edits, const Place& place, const Place& next)
{
    const double size = std::max(place.size, next.size);
    const double gap = dot(next.start - place.end, place.along);
    if (gap < 0.08 * size)
    {
        return false;
    }
    const auto endsBefore = [&](const Place& own, const QPointF& other)
    {
        const TextSegment& segment = content.text->segments[size_t(own.segment)];
        const auto edit = edits.find(segment.element);
        const bool stays = edit == edits.end() || edit->second.staysInPlace();   // a moved object has left its clip path
        return stays && !segment.clip.isNull() && !segment.clip.adjusted(-0.5, -0.5, 0.5, 0.5).contains(other);
    };
    if (endsBefore(place, next.start + next.along * 0.2 * size) || endsBefore(next, place.end - place.along * 0.2 * size))
    {
        return true;
    }
    const bool horizontal = std::abs(place.along.x()) > 0.9998;
    if (!horizontal && std::abs(place.along.y()) < 0.9998)
    {
        return false;   // the objects are known by upright rectangles only
    }
    // The gap, from the baseline to the height of small letters.
    const QPointF up(-place.along.y(), place.along.x());
    const double from = dot(place.end, place.along), to = dot(next.start, place.along), base = dot(place.start, up);
    for (int i = 0; i < int(content.elements.size()); ++i)
    {
        if (content.elements[size_t(i)].kind != PageElement::Kind::Path)
        {
            continue;
        }
        const QRectF box = content.editedBounds(i, edits);
        if (box.isEmpty())
        {
            continue;
        }
        const double a1 = dot(box.topLeft(), place.along), a2 = dot(box.bottomRight(), place.along);
        const double u1 = dot(box.topLeft(), up), u2 = dot(box.bottomRight(), up);
        const bool tall = std::min(u1, u2) < base + 0.1 * size && std::max(u1, u2) > base + 0.4 * size;
        if (tall && ((a1 > from && a1 < to) || (a2 > from && a2 < to)))
        {
            return true;
        }
    }
    return false;
}

/// All segments of the line that \p seed belongs to, from left to right.
std::vector<Place> lineOf(const PageContent& content, const PageEdits& edits, int seed)
{
    std::vector<Place> all;
    std::vector<Place> line;
    for (int i = 0; i < int(content.text->segments.size()); ++i)
    {
        if (std::optional<Place> place = placeOf(content, edits, i))
        {
            (i == seed ? line : all).push_back(std::move(*place));
        }
    }
    if (line.empty())
    {
        return line;
    }
    for (const bool right : { true, false })
    {
        while (true)
        {
            const Place& end = right ? line.back() : line.front();
            auto best = all.end();
            double bestGap = 1e9;
            for (auto it = all.begin(); it != all.end(); ++it)
            {
                if (right ? continues(end, *it) && !isSeparated(content, edits, end, *it)
                          : continues(*it, end) && !isSeparated(content, edits, *it, end))
                {
                    const double gap = std::abs(right ? dot(it->start - end.end, end.along) : dot(end.start - it->end, end.along));
                    if (gap < bestGap)
                    {
                        bestGap = gap;
                        best = it;
                    }
                }
            }
            if (best == all.end())
            {
                break;
            }
            Place found = std::move(*best);
            all.erase(best);
            line.insert(right ? line.end() : line.begin(), std::move(found));
        }
    }
    return line;
}

/// One step of a line as the user reads it: a character, or the gap between two segments.
struct Unit
{
    QString text;
    int place = 0;            // index in the line
    std::vector<TextPiece> pieces;
    bool boundary = false;    // the gap in front of this place
    double gap = 0.0;
};

std::vector<Unit> unitsOf(const PageText& text, const std::vector<Place>& line)
{
    std::vector<Unit> units;
    for (int i = 0; i < int(line.size()); ++i)
    {
        const Place& place = line[size_t(i)];
        std::vector<Unit> own;
        for (const TextPiece& piece : place.pieces)
        {
            const QString read = piece.glyph >= 0 ? text.glyphs[size_t(piece.glyph)].code.text : QString::fromUcs4(&piece.character, 1);
            if (read.isEmpty() && !own.empty())
            {
                own.back().pieces.push_back(piece);   // a further part of a composed letter
            }
            else
            {
                own.push_back({ read, i, { piece } });
            }
        }
        if (i > 0 && !units.empty() && !own.empty())
        {
            const double gap = dot(place.start - line[size_t(i) - 1].end, place.along);
            if (gap > 0.18 * place.size && !units.back().text.back().isSpace() && !own.front().text.front().isSpace())
            {
                units.push_back({ QStringLiteral(" "), i, {}, true, gap });
            }
        }
        units.insert(units.end(), own.begin(), own.end());
    }
    return units;
}

} // namespace

TextFont::TextFont(const pdf::PDFDocument& document, const pdf::PDFDictionary& dictionary, QByteArray resource, pdf::PDFFontPointer font)
    : m_resource(std::move(resource)), m_font(std::move(font))
{
    switch (m_font->getFontType())
    {
        case pdf::FontType::Type0:
            m_kind = Kind::Composite;
            break;
        case pdf::FontType::Type3:
            m_kind = Kind::Type3;
            break;
        default:
            m_kind = Kind::Simple;
            break;
    }
    const pdf::PDFDocumentDataLoaderDecorator loader(&document);
    const pdf::FontDescriptor* descriptor = m_font->getFontDescriptor();
    bold = descriptor->fontWeight >= 600;
    italic = descriptor->isItalic();
    readFontName(QString::fromLatin1(loader.readNameFromDictionary(&dictionary, "BaseFont")), &families, &bold, &italic);

    if (const pdf::PDFObject& map = document.getObject(dictionary.get("ToUnicode")); map.isStream())
    {
        std::optional<std::map<QByteArray, QString>> codes = readToUnicode(document.getDecodedStream(map.getStream()));
        if (!codes)
        {
            return;   // not usable: the text can be moved, but not changed
        }
        m_toUnicode = std::move(*codes);
        if (m_kind != Kind::Composite)
        {
            // Some programs write the codes of simple fonts with two bytes.
            std::map<QByteArray, QString> single;
            for (const auto& [code, text] : m_toUnicode)
            {
                single.emplace(code.right(1), text);
            }
            m_toUnicode = std::move(single);
        }
    }

    m_widths.fill(-1.0);
    if (m_kind == Kind::Simple)
    {
        const auto* simple = dynamic_cast<const pdf::PDFSimpleFont*>(m_font.data());
        const pdf::PDFObject& widths = document.getObject(dictionary.get("Widths"));
        const int first = int(loader.readIntegerFromDictionary(&dictionary, "FirstChar", 0));
        for (int code = 0; simple && code < 256; ++code)
        {
            if (widths.isArray())
            {
                const int index = code - first;
                if (index >= 0 && index < int(widths.getArray()->getCount()))
                {
                    m_widths[size_t(code)] = loader.readNumber(widths.getArray()->getItem(size_t(index)), -1.0);
                }
                else
                {
                    m_widths[size_t(code)] = descriptor->missingWidth;
                }
            }
            else if (const auto advance = simple->getGlyphAdvance(size_t(code)); advance > 0)
            {
                m_widths[size_t(code)] = double(advance);   // a standard font without widths in the file
            }
        }
        m_usable = simple != nullptr;
    }
    else if (m_kind == Kind::Composite)
    {
        m_usable = m_font->getCMap() && m_font->getCMap()->isValid() && !m_font->getCMap()->isVertical();
    }
    else
    {
        m_usable = true;
    }
}

QString TextFont::textOf(const QByteArray& bytes, unsigned int cid) const
{
    QString text;
    if (const auto found = m_toUnicode.find(bytes); found != m_toUnicode.end())
    {
        text = found->second;
    }
    else if (m_kind == Kind::Simple)
    {
        // Only without a map: the engine's own table keeps one character per code.
        const auto* simple = static_cast<const pdf::PDFSimpleFont*>(m_font.data());
        const QChar character = (*simple->getEncoding())[size_t(uchar(bytes[0]))];
        text = character.isNull() ? QString() : QString(character);
    }
    else if (m_kind == Kind::Composite && m_toUnicode.empty())
    {
        const QChar character = static_cast<const pdf::PDFType0Font*>(m_font.data())->getUnicodeFromCID(cid);
        text = character.isNull() ? QString() : QString(character);
    }
    const bool readable = !text.isEmpty() && std::none_of(text.begin(), text.end(), [](QChar c) { return c.unicode() < 32 || c.unicode() == 0xFFFF; });
    return readable ? text : QString(QChar(QChar::ReplacementCharacter));
}

double TextFont::widthOf(const QByteArray& bytes, unsigned int cid) const
{
    switch (m_kind)
    {
        case Kind::Simple:
            return m_widths[size_t(uchar(bytes[0]))];
        case Kind::Composite:
            return static_cast<const pdf::PDFType0Font*>(m_font.data())->getGlyphAdvance(cid);
        case Kind::Type3:
            break;
    }
    const auto* type3 = static_cast<const pdf::PDFType3Font*>(m_font.data());
    return type3->getWidth(uchar(bytes[0])) * type3->getFontMatrix().m11() * 1000;
}

bool TextFont::decode(const QByteArray& string, std::vector<Code>* codes) const
{
    const auto add = [&](const QByteArray& bytes, unsigned int cid)
    {
        const double width = widthOf(bytes, cid);
        if (width < 0)
        {
            return false;
        }
        codes->push_back({ bytes, textOf(bytes, cid), width });
        return true;
    };
    if (m_kind != Kind::Composite)
    {
        for (qsizetype i = 0; i < string.size(); ++i)
        {
            if (!add(string.mid(i, 1), uchar(string[i])))
            {
                return false;
            }
        }
        return true;
    }
    qsizetype position = 0;
    for (const pdf::PDFFontCMap::MappedCode& code : m_font->getCMap()->interpretWithCode(string))
    {
        if (code.byteCount == 0 || position + code.byteCount > string.size() || !add(string.mid(position, code.byteCount), code.cid))
        {
            return false;
        }
        position += code.byteCount;
    }
    return position == string.size();
}

void TextFont::markUsed(const Code& code)
{
    const QList<uint> characters = code.text.toUcs4();
    if (characters.size() == 1 && characters.front() != QChar::ReplacementCharacter)
    {
        std::vector<Code>& used = m_used[char32_t(characters.front())];
        if (std::none_of(used.begin(), used.end(), [&code](const Code& other) { return other.bytes == code.bytes; }))
        {
            used.push_back(code);
        }
    }
}

quint64 TextFont::glyphOf(const QByteArray& bytes, const QString& text) const
{
    if (m_kind == Kind::Type3)
    {
        const auto* type3 = static_cast<const pdf::PDFType3Font*>(m_font.data());
        return type3->getContentStream(uchar(bytes[0])) ? 1 + uchar(bytes[0]) : 0;
    }
    pdf::PDFRenderErrorReporterDummy reporter;
    if (!m_realized)
    {
        m_realized = pdf::PDFRealizedFont::createRealizedFont(m_font, 100.0, &reporter);
    }
    pdf::TextSequence sequence;
    m_realized->fillTextSequence(bytes, sequence, &reporter);
    if (sequence.items.size() != 1 || !sequence.items.front().glyph)
    {
        return 0;
    }
    // A subset keeps the place of a glyph it does not have, but not the outline.
    const pdf::PDFGlyphOutline& outline = *sequence.items.front().glyph;
    if (outline.isEmpty())
    {
        return text.front().isSpace() ? 1 : 0;   // all spaces look the same
    }
    return outline.getId() + 1;
}

const TextFont::Code* TextFont::encode(char32_t character) const
{
    const auto used = m_used.find(character);
    if (used != m_used.end() && used->second.size() == 1)
    {
        return &used->second.front();
    }
    auto [found, isNew] = m_found.emplace(character, Code());
    Code& result = found->second;
    if (isNew)
    {
        const QString text = QString::fromUcs4(&character, 1);
        quint64 glyph = 0;
        const auto consider = [&](const QByteArray& bytes)
        {
            std::vector<Code> codes;
            if (!decode(bytes, &codes) || codes.size() != 1 || codes.front().text != text || codes.front().width <= 0)
            {
                return true;
            }
            const quint64 own = glyphOf(bytes, text);
            if (own == 0)
            {
                return true;
            }
            if (!result.bytes.isEmpty() && (own != glyph || std::abs(result.width - codes.front().width) > 0.01))
            {
                return false;   // two codes that look different: not known for certain
            }
            if (result.bytes.isEmpty())
            {
                result = codes.front();
                glyph = own;
            }
            return true;
        };
        bool certain = true;
        try
        {
            if (used != m_used.end())
            {
                // The page uses several codes for this character: only when all of them look the same.
                for (const Code& code : used->second)
                {
                    certain = certain && glyphOf(code.bytes, text) != 0 && consider(code.bytes);
                }
            }
            else if (m_kind == Kind::Composite)
            {
                for (auto it = m_toUnicode.begin(); certain && it != m_toUnicode.end(); ++it)
                {
                    certain = it->second != text || consider(it->first);
                }
            }
            for (int code = 0; used == m_used.end() && m_kind != Kind::Composite && certain && code < 256; ++code)
            {
                certain = consider(QByteArray(1, char(code)));
            }
        }
        catch (const pdf::PDFException&)
        {
            certain = false;
        }
        if (!certain)
        {
            result = Code();
        }
    }
    return result.bytes.isEmpty() ? nullptr : &result;
}

pdf::PDFObject substituteFontObject(pdf::PDFDocumentBuilder& builder, const SubstituteFont& font)
{
    const auto key = [](const char* name) { return pdf::PDFInplaceOrMemoryString(name); };
    const auto stream = [&builder, &key](QByteArray data)
    {
        pdf::PDFDictionaryBuilder dictionary;
        dictionary.setEntry(key("Length"), pdf::PDFObject::createInteger(data.size()));
        return pdf::PDFObject::createReference(
            builder.addObject(pdf::PDFObject::createStream(pdf::PDFStream(std::move(dictionary), std::move(data)))));
    };
    if (!font.standardName.isEmpty())
    {
        pdf::PDFArrayBuilder widths;
        for (const double width : font.standardWidths)
        {
            widths.appendItem(pdf::PDFObject::createReal(width));
        }
        pdf::PDFDictionaryBuilder result;
        result.setEntry(key("Type"), pdf::PDFObject::createName("Font"));
        result.setEntry(key("Subtype"), pdf::PDFObject::createName("Type1"));
        result.setEntry(key("BaseFont"), pdf::PDFObject::createName(font.standardName));
        result.setEntry(key("Encoding"), pdf::PDFObject::createName("WinAnsiEncoding"));
        result.setEntry(key("FirstChar"), pdf::PDFObject::createInteger(32));
        result.setEntry(key("LastChar"), pdf::PDFObject::createInteger(255));
        result.setEntry(key("Widths"), pdf::PDFObject::createArray(std::move(widths)));
        return pdf::PDFObject::createDictionary(std::move(result));
    }
    pdf::PDFArrayBuilder widths, differences, box, matrix;
    pdf::PDFDictionaryBuilder procedures;
    QByteArray map = "/CIDInit /ProcSet findresource begin\n12 dict begin\nbegincmap\n/CMapType 2 def\n"
                     "1 begincodespacerange\n<00> <FF>\nendcodespacerange\n";
    differences.appendItem(pdf::PDFObject::createInteger(FIRST_SUBSTITUTE_CODE));
    for (size_t i = 0; i < font.glyphs.size(); ++i)
    {
        const SubstituteFont::Glyph& glyph = font.glyphs[i];
        const QByteArray name = "u" + QByteArray::number(quint32(glyph.character), 16).toUpper().rightJustified(4, '0');
        widths.appendItem(pdf::PDFObject::createReal(glyph.width));
        differences.appendItem(pdf::PDFObject::createName(name));
        procedures.setEntry(pdf::PDFInplaceOrMemoryString(name), stream(formatted(glyph.width) + " 0 d0\n" + glyph.outline));
        QByteArray utf16;
        for (const QChar c : QString::fromUcs4(&glyph.character, 1))
        {
            utf16 += QByteArray::number(c.unicode(), 16).rightJustified(4, '0');
        }
        map += "1 beginbfchar\n<" + QByteArray::number(FIRST_SUBSTITUTE_CODE + int(i), 16) + "> <" + utf16 + ">\nendbfchar\n";
    }
    map += "endcmap\nCMapName currentdict /CMap defineresource pop\nend\nend\n";
    for (const double value : { 0.0, 0.0, 0.0, 0.0 })   // all zero: the size is not stated
    {
        box.appendItem(pdf::PDFObject::createReal(value));
    }
    for (const double value : { 0.001, 0.0, 0.0, 0.001, 0.0, 0.0 })
    {
        matrix.appendItem(pdf::PDFObject::createReal(value));
    }
    pdf::PDFDictionaryBuilder encoding;
    encoding.setEntry(key("Type"), pdf::PDFObject::createName("Encoding"));
    encoding.setEntry(key("Differences"), pdf::PDFObject::createArray(std::move(differences)));
    pdf::PDFDictionaryBuilder result;
    result.setEntry(key("Type"), pdf::PDFObject::createName("Font"));
    result.setEntry(key("Subtype"), pdf::PDFObject::createName("Type3"));
    result.setEntry(key("FontBBox"), pdf::PDFObject::createArray(std::move(box)));
    result.setEntry(key("FontMatrix"), pdf::PDFObject::createArray(std::move(matrix)));
    result.setEntry(key("FirstChar"), pdf::PDFObject::createInteger(FIRST_SUBSTITUTE_CODE));
    result.setEntry(key("LastChar"), pdf::PDFObject::createInteger(FIRST_SUBSTITUTE_CODE + int(font.glyphs.size()) - 1));
    result.setEntry(key("Widths"), pdf::PDFObject::createArray(std::move(widths)));
    result.setEntry(key("Encoding"), pdf::PDFObject::createDictionary(std::move(encoding)));
    result.setEntry(key("CharProcs"), pdf::PDFObject::createDictionary(std::move(procedures)));
    result.setEntry(key("Resources"), pdf::PDFObject::createDictionary(pdf::PDFDictionaryBuilder()));
    result.setEntry(key("ToUnicode"), stream(std::move(map)));
    return pdf::PDFObject::createDictionary(std::move(result));
}

QByteArray editedTextObject(const PageContent& content, int element, const ElementEdit& edit, std::vector<SubstituteFont>* substitutes)
{
    const PageText& text = *content.text;
    const auto bytes = [&content](const PageContent::Operator& op) { return content.data.mid(op.begin, op.end - op.begin); };
    const auto operand = [&content](const PageContent::Operator& op, int i)
    {
        const int begin = i == 0 ? op.begin : op.operands[size_t(i) - 1];
        return content.data.mid(begin, op.operands[size_t(i)] - begin).trimmed();
    };

    std::map<int, int> showOf;   // by instruction
    std::map<int, Laid> laid;    // by segment
    for (int i = 0; i < int(text.shows.size()); ++i)
    {
        const TextShow& show = text.shows[size_t(i)];
        if (text.segments[size_t(show.segment)].element != element)
        {
            continue;
        }
        showOf[show.op] = i;
        const auto changed = edit.text.find(show.segment);
        // Composed letters are always written again, with the note how they read.
        const bool composed = std::any_of(text.glyphs.begin() + show.firstGlyph, text.glyphs.begin() + show.firstGlyph + show.glyphCount,
                                          [](const TextGlyph& g) { return g.composed; });
        if ((changed != edit.text.end() || composed) && !laid.count(show.segment))
        {
            std::optional<Laid> layout = layOut(text, show.segment, changed != edit.text.end() ? changed->second.pieces : originalPieces(text, show.segment));
            if (!layout)
            {
                throw pdf::PDFException(QStringLiteral("a character cannot be drawn"));
            }
            laid[show.segment] = std::move(*layout);
        }
    }

    const auto substituteCode = [&](const Drawn& drawn, QByteArray* resource)
    {
        const SystemGlyph& wanted = *drawn.substitute;
        auto font = std::find_if(substitutes->begin(), substitutes->end(), [&](const SubstituteFont& f)
                                 { return f.standardName.isEmpty() && f.family == wanted.family && f.bold == drawn.wanted->bold && f.italic == drawn.wanted->italic && f.glyphs.size() < 200; });
        if (font == substitutes->end())
        {
            SubstituteFont added;
            added.resource = text.substitutePrefix + QByteArray::number(int(substitutes->size()) + 1);
            added.family = wanted.family;
            added.bold = drawn.wanted->bold;
            added.italic = drawn.wanted->italic;
            substitutes->push_back(std::move(added));
            font = std::prev(substitutes->end());
        }
        *resource = font->resource;
        auto glyph = std::find_if(font->glyphs.begin(), font->glyphs.end(), [&](const auto& g) { return g.character == wanted.glyph.character; });
        if (glyph == font->glyphs.end())
        {
            font->glyphs.push_back(wanted.glyph);
            glyph = std::prev(font->glyphs.end());
        }
        return QByteArray(1, char(FIRST_SUBSTITUTE_CODE + int(glyph - font->glyphs.begin())));
    };

    const PageElement& object = content.elements[size_t(element)];
    QByteArray result;
    double shifted = 0.0;
    for (int i = object.firstOperator; i <= object.lastOperator; ++i)
    {
        const PageContent::Operator& op = content.operators[size_t(i)];
        const QByteArray& n = op.name;
        if (n == "BMC" || n == "BDC" || n == "EMC" || n == "MP" || n == "DP")
        {
            continue;
        }
        const bool nextLine = n == "'" || n == "\"";
        if ((nextLine || n == "Td" || n == "TD" || n == "Tm" || n == "T*" || n == "ET") && shifted != 0.0)
        {
            result += '\n' + formatted(-shifted) + " 0 Td";
            shifted = 0.0;
        }
        const auto found = showOf.find(i);
        const auto layout = found == showOf.end() ? laid.end() : laid.find(text.shows[size_t(found->second)].segment);
        if (layout == laid.end())
        {
            result += bytes(op);
            continue;
        }

        const TextShow& show = text.shows[size_t(found->second)];
        const TextSegment& segment = text.segments[size_t(show.segment)];
        const size_t index = size_t(found->second - segment.firstShow);
        const std::vector<Laid::Item>& items = layout->second.shows[index];
        if (n == "\"")
        {
            result += '\n' + operand(op, 0) + " Tw " + operand(op, 1) + " Tc";
        }
        if (nextLine)
        {
            result += "\nT*";
        }
        if (index == 0)
        {
            // Rounded to what is written, so that the way back is exactly as long.
            const auto changed = edit.text.find(show.segment);
            shifted = changed == edit.text.end() ? 0.0 : formatted(changed->second.shift).toDouble();
            if (shifted != 0.0)
            {
                result += '\n' + formatted(shifted) + " 0 Td";
            }
        }
        bool same = !nextLine && int(items.size()) == show.glyphCount && layout->second.keepsAfter[index];
        for (size_t k = 0; same && k < items.size(); ++k)
        {
            const int glyph = show.firstGlyph + int(k);
            same = items[k].piece.glyph == glyph && !text.glyphs[size_t(glyph)].composed && items[k].before == text.glyphs[size_t(glyph)].before;
        }
        if (same)
        {
            result += bytes(op);
            continue;
        }

        const QByteArray ownFont = text.fonts[size_t(show.font)]->resource();
        QByteArray current = ownFont;
        QByteArray array;
        QByteArray codes;
        const auto closeString = [&]
        {
            if (!codes.isEmpty())
            {
                array += '<' + codes.toHex() + '>';
                codes.clear();
            }
        };
        const auto closeArray = [&]
        {
            closeString();
            if (!array.isEmpty())
            {
                result += "\n[" + array + "] TJ";
                array.clear();
            }
        };
        const auto useFont = [&](const QByteArray& resource)
        {
            if (resource != current)
            {
                closeArray();
                result += "\n/" + resource + ' ' + formatted(show.size) + " Tf";
                current = resource;
            }
        };
        bool inMark = false;
        for (const Laid::Item& item : items)
        {
            if (inMark && !item.drawn.text.isEmpty())
            {
                closeArray();
                result += "\nEMC";
                inMark = false;
            }
            if (item.piece.glyph >= 0 && text.glyphs[size_t(item.piece.glyph)].composed)
            {
                closeArray();
                result += "\n/Span <</ActualText <feff";
                for (const QChar c : item.drawn.text)
                {
                    result += QByteArray::number(c.unicode(), 16).rightJustified(4, '0');
                }
                result += ">>> BDC";
                inMark = true;
            }
            if (!item.before.isEmpty())
            {
                closeString();
                array += item.before + ' ';
            }
            if (item.drawn.substitute)
            {
                QByteArray resource;
                const QByteArray code = substituteCode(item.drawn, &resource);
                useFont(resource);
                codes += code;
            }
            else if (!item.drawn.code.isEmpty())
            {
                useFont(item.drawn.font->resource());
                codes += item.drawn.code;
            }
            else if (item.piece.glyph < 0)
            {
                closeString();
                array += ' ' + formatted(-item.drawn.width) + ' ';
            }
        }
        if (inMark)
        {
            closeArray();
            result += "\nEMC";
        }
        if (layout->second.keepsAfter[index] && !show.after.isEmpty())
        {
            closeString();
            array += show.after;
        }
        closeArray();
        useFont(ownFont);
    }
    return result;
}

QByteArray addedTextObject(const AddedText& added, const QByteArray& prefix, std::vector<SubstituteFont>* fonts)
{
    using Family = AddedText::Family;
    const QString family = added.family == Family::Serif ? QStringLiteral("Times New Roman") : added.family == Family::Mono ? QStringLiteral("Courier New") : QStringLiteral("Arial");
    const char* const style = added.bold ? (added.italic ? "-BoldOblique" : "-Bold") : added.italic ? "-Oblique" : "";
    const char* const timesStyle = added.bold ? (added.italic ? "-BoldItalic" : "-Bold") : added.italic ? "-Italic" : "-Roman";
    const QByteArray name = added.family == Family::Serif ? QByteArray("Times") + timesStyle : QByteArray(added.family == Family::Mono ? "Courier" : "Helvetica") + style;

    const auto fontIndex = [&](const auto& same, auto make)
    {
        const auto found = std::find_if(fonts->begin(), fonts->end(), same);
        if (found != fonts->end())
        {
            return size_t(found - fonts->begin());
        }
        SubstituteFont font = make();
        font.resource = prefix + QByteArray::number(int(fonts->size()) + 1);
        font.bold = added.bold;
        font.italic = added.italic;
        fonts->push_back(std::move(font));
        return fonts->size() - 1;
    };
    const size_t standard = fontIndex([&](const SubstituteFont& f) { return f.standardName == name; }, [&]
    {
        SubstituteFont font;
        font.standardName = name;
        font.family = family;
        // Arial, Times New Roman and Courier New have the widths of the standard fonts.
        std::array<char32_t, 256> characters{};
        for (char32_t c = 32; c < 0x2200; ++c)
        {
            if (const unsigned char code = winAnsiCode(c))
            {
                characters[code] = c;
            }
        }
        for (int code = 32; code < 256; ++code)
        {
            const char32_t c = characters[size_t(code)];
            const std::optional<SystemGlyph> glyph = c ? systemGlyph({ family }, added.bold, added.italic, c) : std::nullopt;
            if (!glyph && c == U'A')
            {
                throw pdf::PDFException(QObject::tr("The font %1 is not installed.").arg(family));
            }
            font.standardWidths.push_back(glyph ? std::round(glyph->glyph.width) : 0.0);
        }
        return font;
    });

    struct Letter
    {
        char32_t character = 0;
        size_t font = 0;
        char code = 0;
        double width = 0.0;
    };
    const auto letterOf = [&](char32_t character)
    {
        const unsigned char code = winAnsiCode(character);
        if (code && (*fonts)[standard].standardWidths[size_t(code) - 32] > 0)
        {
            return Letter{ character, standard, char(code), (*fonts)[standard].standardWidths[size_t(code) - 32] };
        }
        const std::optional<SystemGlyph> glyph = systemGlyph({ family, QStringLiteral("Segoe UI"), QStringLiteral("Segoe UI Symbol") }, added.bold, added.italic, character);
        if (!glyph)
        {
            throw pdf::PDFException(QObject::tr("No installed font may be used for the character %1.").arg(QString::fromUcs4(&character, 1)));
        }
        const size_t index = fontIndex([&](const SubstituteFont& f) { return f.standardName.isEmpty() && f.family == glyph->family && f.bold == added.bold &&
                                                                                 f.italic == added.italic && f.glyphs.size() < 200; },
                                       [&] { SubstituteFont font; font.family = glyph->family; return font; });
        std::vector<SubstituteFont::Glyph>& glyphs = (*fonts)[index].glyphs;
        auto known = std::find_if(glyphs.begin(), glyphs.end(), [&](const auto& g) { return g.character == character; });
        if (known == glyphs.end())
        {
            glyphs.push_back(glyph->glyph);
            known = std::prev(glyphs.end());
        }
        return Letter{ character, index, char(FIRST_SUBSTITUTE_CODE + int(known - glyphs.begin())), glyph->glyph.width };
    };

    // Lines: at every line break of the text, and between words where the width ends. A word longer than a line is cut.
    std::vector<std::vector<Letter>> lines;
    QString text = added.text;
    text.replace(QLatin1String("\r\n"), QLatin1String("\n")).replace(QLatin1Char('\t'), QLatin1String("    "));
    while (text.endsWith(QLatin1Char('\n')) || text.endsWith(QLatin1Char(' ')))
    {
        text.chop(1);
    }
    const double room = added.width > 0 ? added.width / added.size * 1000 : 1e12;
    for (const QString& paragraph : text.split(QLatin1Char('\n')))
    {
        std::vector<Letter> line;
        double width = 0.0;
        size_t lastSpace = 0;   // behind the last space of the line; 0: none
        for (const uint character : paragraph.toUcs4())
        {
            line.push_back(letterOf(char32_t(character)));
            width += line.back().width;
            if (character == ' ')
            {
                lastSpace = line.size();
                continue;
            }
            if (width > room && line.size() > 1)
            {
                const size_t cut = lastSpace > 0 ? lastSpace : line.size() - 1;
                std::vector<Letter> rest(line.begin() + std::ptrdiff_t(cut), line.end());
                line.resize(cut);
                lines.push_back(std::move(line));
                line = std::move(rest);
                width = 0.0;
                for (const Letter& letter : line)
                {
                    width += letter.width;
                }
                lastSpace = 0;
            }
        }
        lines.push_back(std::move(line));
    }

    const QTransform& m = added.matrix;
    QByteArray result = "q\n";
    for (const double value : { m.m11(), m.m12(), m.m21(), m.m22() })
    {
        result += QByteArray::number(value, 'f', 8) + ' ';
    }
    result += formatted(m.dx()) + ' ' + formatted(m.dy()) + ' ';
    result += "cm\nBT\n";
    for (const int shift : { 16, 8, 0 })
    {
        result += formatted(((added.colour >> shift) & 0xFF) / 255.0) + ' ';
    }
    result += "rg\n" + formatted(added.size * 1.2) + " TL\n0 " + formatted(-added.size * 0.95) + " Td";
    size_t current = fonts->size();
    for (size_t i = 0; i < lines.size(); ++i)
    {
        if (i > 0)
        {
            result += "\nT*";
        }
        QByteArray codes;
        const auto show = [&]
        {
            if (!codes.isEmpty())
            {
                result += "\n<" + codes.toHex() + "> Tj";
                codes.clear();
            }
        };
        for (const Letter& letter : lines[i])
        {
            if (letter.font != current)
            {
                show();
                current = letter.font;
                result += "\n/" + (*fonts)[current].resource + ' ' + formatted(added.size) + " Tf";
            }
            codes += letter.code;
        }
        show();
    }
    return result + "\nET\nQ\n";
}

std::vector<PlacedText> placedText(const PageContent& content, int element, const ElementEdit* edit)
{
    const PageText& text = *content.text;
    std::vector<PlacedText> result;
    for (int i = 0; i < int(text.segments.size()); ++i)
    {
        const TextSegment& segment = text.segments[size_t(i)];
        if (segment.element != element || !segment.editable)
        {
            continue;
        }
        const SegmentEdit* changed = nullptr;
        if (edit)
        {
            const auto found = edit->text.find(i);
            changed = found == edit->text.end() ? nullptr : &found->second;
        }
        const std::optional<Laid> laid = layOut(text, i, changed ? changed->pieces : originalPieces(text, i));
        if (!laid)
        {
            continue;
        }
        for (const auto& show : laid->shows)
        {
            for (const Laid::Item& item : show)
            {
                if (!item.drawn.code.isEmpty() || item.drawn.substitute)
                {
                    const QPointF origin = segment.matrix.map(QPointF(item.x + (changed ? changed->shift : 0.0), 0));
                    result.push_back({ item.drawn.text, edit ? edit->matrix().map(origin) : origin });
                }
            }
        }
    }
    return result;
}

TextLine textLineAt(const PageContent& content, const PageEdits& edits, int element, const QPointF& point)
{
    TextLine result;
    if (!content.text || !content.isEditable())
    {
        return result;
    }
    int nearest = -1;
    double distance = 1e18;
    for (int i = 0; i < int(content.text->segments.size()); ++i)
    {
        if (content.text->segments[size_t(i)].element != element)
        {
            continue;
        }
        if (const std::optional<Place> place = placeOf(content, edits, i))
        {
            // The middle of the letters, not the baseline.
            const QPointF up(-place->along.y(), place->along.x());
            const QTransform& m = content.text->segments[size_t(i)].matrix;
            const QPointF delta = point - place->start - up * (m.determinant() < 0 ? -0.3 : 0.3) * place->size;
            const double along = dot(delta, place->along), width = dot(place->end - place->start, place->along);
            const double d = std::hypot(along < 0 ? along : along > width ? along - width : 0.0, across(place->along, delta));
            if (d < distance)
            {
                distance = d;
                nearest = i;
            }
        }
    }
    if (nearest < 0)
    {
        return result;
    }
    const std::vector<Place> line = lineOf(content, edits, nearest);
    for (const Unit& unit : unitsOf(*content.text, line))
    {
        result.text += unit.text;
    }
    for (const Place& place : line)
    {
        result.segments.push_back(place.segment);
        result.size = std::max(result.size, place.size);
        const TextSegment& segment = content.text->segments[size_t(place.segment)];
        const auto edit = edits.find(segment.element);
        const QTransform linear = edit == edits.end() ? segment.matrix : segment.matrix * edit->second.matrix();
        const double height = place.size / std::max(1e-9, std::abs(linear.determinant()) / place.scale);
        const QTransform m = linear * QTransform::fromTranslate(place.start.x() - linear.dx(), place.start.y() - linear.dy());
        result.bounds = result.bounds.united(m.mapRect(QRectF(QPointF(0, -0.25 * height), QPointF(place.length, 0.85 * height))));
        if (&place == &line.front())
        {
            result.matrix = m;
        }
    }
    return result;
}

bool changeLineText(const PageContent& content, PageEdits& edits, int segment, const QString& wanted, QString* error, QString* notice)
{
    const PageText& text = *content.text;
    std::vector<Place> line = lineOf(content, edits, segment);
    if (line.empty())
    {
        *error = QObject::tr("This text cannot be changed.");
        return false;
    }
    QString target = wanted;
    target.replace(QLatin1Char('\n'), QLatin1Char(' ')).replace(QLatin1Char('\t'), QLatin1Char(' ')).remove(QLatin1Char('\r'));
    const std::vector<Unit> units = unitsOf(text, line);

    // Words first, so that a new word is not put together from letters of several old ones; then inside the changed
    // places the characters that stay at the start and at the end.
    struct Word
    {
        size_t first = 0, count = 0;   // units, or characters of the new text
        QString text;
    };
    std::vector<Word> before, after;
    for (size_t i = 0; i < units.size(); ++i)
    {
        const bool space = units[i].text.front().isSpace();
        if (before.empty() || space || before.back().text.back().isSpace())
        {
            before.push_back({ i, 0, QString() });
        }
        ++before.back().count;
        before.back().text += units[i].text;
    }
    for (qsizetype i = 0; i < target.size(); ++i)
    {
        if (after.empty() || target[i].isSpace() || after.back().text.back().isSpace())
        {
            after.push_back({ size_t(i), 0, QString() });
        }
        ++after.back().count;
        after.back().text += target[i];
    }
    const size_t rows = before.size(), columns = after.size();
    if (columns + 1 > COMPARE_LIMIT / (rows + 1))
    {
        *error = QObject::tr("This text is too long to be changed.");
        return false;
    }
    std::vector<int> common((rows + 1) * (columns + 1), 0);
    const auto cell = [&](size_t i, size_t j) -> int& { return common[i * (columns + 1) + j]; };
    for (size_t i = rows; i-- > 0;)
    {
        for (size_t j = columns; j-- > 0;)
        {
            cell(i, j) = std::max(cell(i + 1, j), cell(i, j + 1));
            if (before[i].text == after[j].text)
            {
                cell(i, j) = std::max(cell(i, j), cell(i + 1, j + 1) + int(before[i].text.size()));
            }
        }
    }

    std::vector<std::vector<TextPiece>> pieces(line.size());
    std::set<int> removedGaps;
    std::optional<std::pair<int, TextPiece>> last;   // the last character written
    const auto keep = [&](const Unit& unit)
    {
        if (!unit.boundary)
        {
            pieces[size_t(unit.place)].insert(pieces[size_t(unit.place)].end(), unit.pieces.begin(), unit.pieces.end());
            last = std::make_pair(unit.place, unit.pieces.back());
        }
        else
        {
            last.reset();   // what comes now belongs to the next piece
        }
    };
    /// Units [u0, u1) become the characters [c0, c1).
    const auto replace = [&](size_t u0, size_t u1, qsizetype c0, qsizetype c1)
    {
        while (u0 < u1 && QStringView(target).mid(c0, c1 - c0).startsWith(units[u0].text))
        {
            c0 += units[u0].text.size();
            keep(units[u0++]);
        }
        size_t tail = u1;
        while (tail > u0 && QStringView(target).mid(c0, c1 - c0).endsWith(units[tail - 1].text))
        {
            c1 -= units[--tail].text.size();
        }
        // New characters take place and style of what they replace, else of what is in front of them.
        std::optional<std::pair<int, TextPiece>> model;
        for (size_t u = u0; u < tail && !model; ++u)
        {
            if (!units[u].boundary)
            {
                model = std::make_pair(units[u].place, units[u].pieces.front());
            }
        }
        if (!model)
        {
            model = last;
        }
        for (size_t u = tail; u < units.size() && !model; ++u)
        {
            if (!units[u].boundary)
            {
                model = std::make_pair(units[u].place, units[u].pieces.front());
            }
        }
        for (size_t u = u0; u < tail; ++u)
        {
            if (units[u].boundary)
            {
                removedGaps.insert(units[u].place);
            }
        }
        if (model && c1 > c0)
        {
            TextPiece piece = model->second;
            piece.glyph = -1;
            // A substitute font has only the characters it was made for: prefer a real font of the line.
            for (size_t distance = 0; text.fonts[size_t(piece.font)]->isType3() && distance < units.size(); ++distance)
            {
                for (const qsizetype u : { qsizetype(u0) - qsizetype(distance), qsizetype(u0) + qsizetype(distance) })
                {
                    if (u >= 0 && u < qsizetype(units.size()) && !units[size_t(u)].boundary && !text.fonts[size_t(units[size_t(u)].pieces.front().font)]->isType3())
                    {
                        piece.font = units[size_t(u)].pieces.front().font;
                        break;
                    }
                }
            }
            for (const uint character : target.mid(c0, c1 - c0).toUcs4())
            {
                piece.character = char32_t(character);
                pieces[size_t(model->first)].push_back(piece);
            }
            last = std::make_pair(model->first, piece);
        }
        for (; tail < u1; ++tail)
        {
            keep(units[tail]);
        }
    };
    size_t i = 0, j = 0;
    while (i < rows || j < columns)
    {
        const size_t i0 = i, j0 = j;
        while ((i < rows || j < columns) && !(i < rows && j < columns && before[i].text == after[j].text &&
                                              cell(i, j) == cell(i + 1, j + 1) + int(before[i].text.size())))
        {
            (j >= columns || (i < rows && cell(i + 1, j) >= cell(i, j + 1)) ? i : j)++;
        }
        const size_t unit0 = i0 < rows ? before[i0].first : units.size(), unit1 = i < rows ? before[i].first : units.size();
        const qsizetype char0 = j0 < columns ? qsizetype(after[j0].first) : target.size();
        const qsizetype char1 = j < columns ? qsizetype(after[j].first) : target.size();
        if (unit1 > unit0 || char1 > char0)
        {
            replace(unit0, unit1, char0, char1);
        }
        if (i < rows && j < columns)
        {
            for (size_t u = before[i].first; u < before[i].first + before[i].count; ++u)
            {
                keep(units[u]);
            }
            ++i;
            ++j;
        }
    }

    // What follows moves by as much as the text in front of it became longer or shorter.
    double moved = 0.0;
    QStringList substituted;
    QString families;
    bool cutOff = false;
    for (size_t p = 0; p < line.size(); ++p)
    {
        Place& place = line[p];
        if (removedGaps.count(int(p)))
        {
            moved -= dot(place.start - line[p - 1].end, place.along);
        }
        QString missing;
        const std::optional<Laid> laid = layOut(text, place.segment, pieces[p], &missing);
        if (!laid)
        {
            *error = QObject::tr("The character %1 is not in the font of this text, and no installed font may be used for it.").arg(missing);
            return false;
        }
        for (const auto& show : laid->shows)
        {
            for (const Laid::Item& item : show)
            {
                if (item.drawn.substitute && !substituted.contains(item.drawn.text))
                {
                    substituted << item.drawn.text;
                    families = item.drawn.substitute->family;
                }
            }
        }
        const TextSegment& own = text.segments[size_t(place.segment)];
        SegmentEdit changed;
        changed.pieces = pieces[p];
        changed.shift = place.shift + moved / place.scale;
        const double end = changed.shift + laid->length;
        if (end > place.shift + place.length + 0.01)
        {
            const auto element = edits.find(own.element);
            const QPointF tip = own.matrix.map(QPointF(end, 0));
            const QPointF now = element != edits.end() ? element->second.matrix().map(tip) : tip;
            cutOff = cutOff || (!own.clip.isNull() && !own.clip.adjusted(-1, -1, 1, 1).contains(tip)) || !content.pageBox.adjusted(-1, -1, 1, 1).contains(now);
        }
        moved += (laid->length - place.length) * place.scale;
        ElementEdit& element = edits[own.element];
        if (std::abs(changed.shift) < 1e-4)
        {
            changed.shift = 0.0;
        }
        const SegmentEdit* previous = segmentEdit(edits, text, place.segment);
        if (changed == (previous ? *previous : SegmentEdit{ originalPieces(text, place.segment), 0.0 }))
        {
            continue;
        }
        element.textBounds = QRectF();
        if (changed.shift == 0.0 && changed.pieces == originalPieces(text, place.segment))
        {
            element.text.erase(place.segment);
        }
        else
        {
            element.text[place.segment] = std::move(changed);
        }
        // Nothing left of the whole object: it is deleted.
        bool empty = true;
        for (int s = 0; s < int(text.segments.size()) && empty; ++s)
        {
            if (text.segments[size_t(s)].element == own.element)
            {
                const auto edit = element.text.find(s);
                empty = text.segments[size_t(s)].editable && (edit == element.text.end() ? originalPieces(text, s).empty() : edit->second.pieces.empty());
            }
        }
        if (empty)
        {
            element = ElementEdit();
            element.deleted = true;
        }
    }
    QStringList notices;
    if (!substituted.isEmpty())
    {
        notices << QObject::tr("Not in the font of this text, drawn with %1: %2").arg(families, substituted.join(QLatin1Char(' ')));
    }
    if (cutOff)
    {
        notices << QObject::tr("The text is now longer than the space for it; its end may be cut off.");
    }
    *notice = notices.join(QLatin1Char(' '));
    return true;
}

} // namespace pdfninja
