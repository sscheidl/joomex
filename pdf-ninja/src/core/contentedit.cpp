// PDF Ninja - editing the objects of a page: move, order, delete, change text
// SPDX-License-Identifier: MIT
#include "contentedit.h"

#include "exporter.h"
#include "pagescan.h"
#include "textedit.h"

#include "pdfcms.h"
#include "pdfconstants.h"
#include "pdfdocument.h"
#include "pdfdocumentbuilder.h"
#include "pdfencoding.h"
#include "pdfexception.h"
#include "pdffont.h"
#include "pdfimage.h"
#include "pdfoptionalcontent.h"
#include "pdfpage.h"
#include "pdfpagecontentprocessor.h"
#include "pdfparser.h"
#include "pdfpattern.h"
#include "pdfsecurityhandler.h"

#include <QObject>
#include <QTransform>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <optional>
#include <set>

namespace pdfninja
{

namespace
{

using Operator = PageContent::Operator;
using TokenType = pdf::PDFLexicalAnalyzer::TokenType;

bool isOneOf(const QByteArray& name, std::initializer_list<const char*> names)
{
    return std::any_of(names.begin(), names.end(), [&name](const char* n) { return name == n; });
}

bool isPathConstruction(const QByteArray& n) { return isOneOf(n, { "m", "l", "c", "v", "y", "h", "re" }); }
bool isPathClip(const QByteArray& n) { return isOneOf(n, { "W", "W*" }); }
bool isPathEnd(const QByteArray& n) { return isOneOf(n, { "S", "s", "f", "F", "f*", "B", "B*", "b", "b*", "n" }); }
bool isTextShow(const QByteArray& n) { return isOneOf(n, { "Tj", "TJ", "'", "\"" }); }
bool isMarkedContent(const QByteArray& n) { return isOneOf(n, { "BMC", "BDC", "EMC", "MP", "DP" }); }
bool isSingleObject(const QByteArray& n) { return isOneOf(n, { "Do", "sh", "BI" }); }

/// Parameters of the graphics state that one instruction replaces as a whole.
bool isPlainParameter(const QByteArray& n)
{
    return isOneOf(n, { "w", "J", "j", "M", "d", "ri", "i", "Tc", "Tw", "Tz", "TL", "Tf", "Tr", "Ts" });
}

bool isColour(const QByteArray& n)
{
    return isOneOf(n, { "g", "rg", "k", "cs", "sc", "scn", "G", "RG", "K", "CS", "SC", "SCN" });
}

/// What may stand between BT and ET. Anything else means that the page is not understood.
bool isAllowedInText(const QByteArray& n)
{
    return isTextShow(n) || isMarkedContent(n) || isPlainParameter(n) || isColour(n) ||
           isOneOf(n, { "gs", "Td", "TD", "Tm", "T*", "BX", "EX" });
}

/// The value of a numeric operand; \p index counts from the end (0 = last).
double number(const PageContent& content, const Operator& op, int index)
{
    const int i = int(op.operands.size()) - 1 - index;
    if (i < 0)
    {
        throw pdf::PDFException(QStringLiteral("operand missing: ") + QString::fromLatin1(op.name));
    }
    const int begin = i == 0 ? op.begin : op.operands[size_t(i) - 1];
    pdf::PDFLexicalAnalyzer lexer(content.data.constBegin() + begin, content.data.constBegin() + op.operands[size_t(i)]);
    const pdf::PDFLexicalAnalyzer::Token token = lexer.fetch();
    if (token.type != TokenType::Integer && token.type != TokenType::Real)
    {
        throw pdf::PDFException(QStringLiteral("operand is not a number: ") + QString::fromLatin1(op.name));
    }
    return token.data.toDouble();
}

/// The bytes of an operand, without the white space and the comments in front of it.
QByteArray operandBytes(const PageContent& content, const Operator& op, int i)
{
    int begin = i == 0 ? op.begin : op.operands[size_t(i) - 1];
    const int end = op.operands[size_t(i)];
    while (begin < end && (content.data[begin] == '%' || pdf::PDFLexicalAnalyzer::isWhitespace(content.data[begin])))
    {
        if (content.data[begin] == '%')
        {
            while (begin < end && content.data[begin] != '\n' && content.data[begin] != '\r')
            {
                ++begin;
            }
        }
        else
        {
            ++begin;
        }
    }
    return content.data.mid(begin, end - begin).trimmed();
}

/// The operand as a name with its slash, as the engine reads it: without escapes (/O#43 is /OC) and whatever comment
/// is in front of it. Empty: not a name.
QByteArray operandName(const PageContent& content, const Operator& op, int i)
{
    const int begin = i == 0 ? op.begin : op.operands[size_t(i) - 1];
    pdf::PDFLexicalAnalyzer lexer(content.data.constBegin() + begin, content.data.constBegin() + op.operands[size_t(i)]);
    const pdf::PDFLexicalAnalyzer::Token token = lexer.fetch();
    return token.type == TokenType::Name ? '/' + token.data.toByteArray() : QByteArray();
}

/// True for the instruction that begins content of a layer.
bool beginsLayer(const PageContent& content, const Operator& op)
{
    return (op.name == "BDC" || op.name == "BMC") && !op.operands.empty() && operandName(content, op, 0) == "/OC";
}

QByteArray bytesOf(const PageContent& content, const Operator& op)
{
    return content.data.mid(op.begin, op.end - op.begin);
}

QByteArray pdfNumber(double value)
{
    QByteArray text = QByteArray::number(value, 'f', 6);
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

/// What the text of a marked part reads as, when the instruction itself says so and has no identifier of the
/// structure (which must not appear twice): such marks belong to the text and go with it.
QString actualText(const PageContent& content, const Operator& op)
{
    if (op.name != "BDC")
    {
        return QString();
    }
    for (int i = 0; i < int(op.operands.size()); ++i)
    {
        if (operandName(content, op, i) == "/MCID")
        {
            return QString();
        }
    }
    for (int i = 0; i + 1 < int(op.operands.size()); ++i)
    {
        if (operandName(content, op, i) == "/ActualText")
        {
            pdf::PDFLexicalAnalyzer lexer(content.data.constBegin() + op.operands[size_t(i)], content.data.constBegin() + op.operands[size_t(i) + 1]);
            const pdf::PDFLexicalAnalyzer::Token token = lexer.fetch();
            return token.type == TokenType::String ? pdf::PDFEncoding::convertTextString(token.data.toByteArray()) : QString();
        }
    }
    return QString();
}

/// The marks within the instructions first..last that go with a repeated object.
std::set<int> marksToKeep(const PageContent& content, int first, int last)
{
    std::set<int> result;
    std::vector<std::pair<int, bool>> open;
    for (int i = first; i <= last; ++i)
    {
        const Operator& op = content.operators[size_t(i)];
        if (op.name == "BMC" || op.name == "BDC")
        {
            open.emplace_back(i, !actualText(content, op).isEmpty());
        }
        else if (op.name == "EMC" && !open.empty())
        {
            if (open.back().second)
            {
                result.insert({ open.back().first, i });
            }
            open.pop_back();
        }
    }
    return result;
}

/// A page with more content than this is not editable (positions are kept as int; reading it would take very long).
constexpr qsizetype CONTENT_LIMIT = 256 * 1024 * 1024;
constexpr size_t OPERATOR_LIMIT = 3000000;

/// Splits the content into instructions. Throws when it cannot be read.
void splitContent(PageContent& content)
{
    const QByteArray& data = content.data;
    pdf::PDFLexicalAnalyzer lexer(data.constBegin(), data.constEnd());
    Operator current;
    while (true)
    {
        const pdf::PDFLexicalAnalyzer::Token token = lexer.fetch();
        if (token.type == TokenType::EndOfFile)
        {
            break;
        }
        if (token.type != TokenType::Command)
        {
            current.operands.push_back(int(lexer.pos()));
            continue;
        }
        current.name = token.data.toByteArray();
        if (current.name == "BI")
        {
            // The end of the image data: EI between white space. A wrong guess shows in the comparison with the
            // instructions the engine executes (readPageContent) and makes the page not editable.
            pdf::PDFInteger position = lexer.findSubstring("ID", lexer.pos());
            const auto isSpace = [&data](pdf::PDFInteger i)
            {
                return i >= data.size() || pdf::PDFLexicalAnalyzer::isWhitespace(data[i]);
            };
            while (position >= 0)
            {
                position = lexer.findSubstring("EI", position + 2);
                if (position > 0 && isSpace(position - 1) && isSpace(position + 2))
                {
                    break;
                }
            }
            if (position < 0)
            {
                throw pdf::PDFException(QStringLiteral("inline image without an end"));
            }
            lexer.seek(position + 2);
        }
        current.end = int(lexer.pos());
        if (content.operators.size() >= OPERATOR_LIMIT)
        {
            throw pdf::PDFException(QStringLiteral("more than %1 instructions").arg(OPERATOR_LIMIT));
        }
        content.operators.push_back(current);
        current = Operator();
        current.begin = content.operators.back().end;
    }
}

/// What the engine paints for every instruction of the page's own content streams.
class PaintRecorder : public pdf::PDFPageContentProcessor
{
public:
    using pdf::PDFPageContentProcessor::PDFPageContentProcessor;

    struct Painted
    {
        QByteArray name;
        QRectF bounds;
        bool paints = false;
        bool image = false;
        bool invisibleText = false;
        bool hidden = false;        ///< in a layer that is switched off
        // The state of the text, for the instructions that show text.
        pdf::PDFFontPointer font;
        double fontSize = 0.0;
        double characterSpacing = 0.0;
        double wordSpacing = 0.0;
        double horizontalScale = 1.0;
    };
    std::vector<Painted> instructions;
    /// Inline images: the engine does not report "BI" as an instruction. Key: number of instructions before it.
    std::map<size_t, QRectF> inlineImages;

protected:
    void performInterceptInstruction(Operator, ProcessOrder order, const QByteArray& text) override
    {
        if (order == ProcessOrder::AfterOperation)
        {
            if (--m_depth == 0 && isTextShow(instructions.back().name))
            {
                Painted& shown = instructions.back();
                shown.font = getGraphicState()->getTextFont();
                shown.fontSize = getGraphicState()->getTextFontSize();
                shown.characterSpacing = getGraphicState()->getTextCharacterSpacing();
                shown.wordSpacing = getGraphicState()->getTextWordSpacing();
                shown.horizontalScale = getGraphicState()->getTextHorizontalScaling() * 0.01;
            }
            return;
        }
        if (m_depth++ == 0)
        {
            Painted painted;
            painted.name = QByteArray(text.constData(), text.size());
            painted.hidden = isContentSuppressed();
            instructions.push_back(painted);
        }
    }

    void performPathPainting(const QPainterPath& path, bool stroke, bool, bool, Qt::FillRule) override
    {
        const QTransform matrix = getGraphicState()->getCurrentTransformationMatrix();
        QRectF box = path.boundingRect();
        if (stroke)
        {
            const double half = getGraphicState()->getLineWidth() / 2;
            box.adjust(-half, -half, half, half);
        }
        add(matrix.mapRect(box));
    }

    bool performPathPaintingUsingShading(const QPainterPath& path, bool stroke, bool fill, const pdf::PDFShadingPattern*) override
    {
        performPathPainting(path, stroke, fill, false, Qt::WindingFill);
        return true;
    }

    bool performOriginalImagePainting(const pdf::PDFImage&, const pdf::PDFStream*, pdf::PDFObjectReference) override
    {
        const QRectF box = getGraphicState()->getCurrentTransformationMatrix().mapRect(QRectF(0, 0, 1, 1));
        if (isContentSuppressed())
        {
            return true;
        }
        if (m_depth == 0)
        {
            QRectF& target = inlineImages[instructions.size()];
            target = target.united(box);
        }
        else
        {
            add(box);
            instructions.back().image = m_depth == 1;
        }
        return true;
    }

    void performMeshPainting(const pdf::PDFMesh& mesh) override
    {
        // The engine hands meshes over in device space, which is the user space of the page here.
        add(mesh.getBoundingPath().boundingRect());
    }

    void performOutputCharacter(const pdf::PDFTextCharacterInfo&) override
    {
        if (!instructions.empty() && getGraphicState()->getTextRenderingMode() == pdf::TextRenderingMode::Invisible)
        {
            instructions.back().invisibleText = true;
        }
    }

    bool isContentKindSuppressed(ContentKind) const override { return false; }
    // The tiles are not needed: the area of a tiled path is taken from the path itself.
    bool isTilingPatternProcessingAllowed(pdf::PDFInteger) const override { return false; }

private:
    void add(const QRectF& box)
    {
        if (!instructions.empty())
        {
            instructions.back().bounds = instructions.back().bounds.united(box);
            instructions.back().paints = true;
        }
    }

    int m_depth = 0;
};

/// The part of the graphics state the objects are looked at with.
struct ReadState
{
    QTransform matrix;
    std::optional<QRectF> clip;
    double lineWidth = 1.0;
    int renderMode = 0;
    bool fillPattern = false;
    bool strokePattern = false;
    QByteArray fontName;      ///< of the last Tf; empty: not known
    double leading = 0.0;
};

/// Reads the text of the page: the characters of every instruction and where they start.
class TextReader
{
public:
    TextReader(const PageContent& content, const pdf::PDFDocument& document, const pdf::PDFPage* page)
        : m_content(content), m_document(document), m_text(std::make_shared<PageText>())
    {
        const pdf::PDFDictionary* resources = document.getDictionaryFromObject(page->getResources());
        m_fontResources = resources ? document.getDictionaryFromObject(resources->get("Font")) : nullptr;
        m_states = resources ? document.getDictionaryFromObject(resources->get("ExtGState")) : nullptr;
        for (int i = 1; m_text->substitutePrefix.isEmpty(); ++i)
        {
            const QByteArray prefix = "PNinja" + QByteArray::number(i) + '_';
            bool used = false;
            for (size_t k = 0; m_fontResources && k < m_fontResources->getCount(); ++k)
            {
                used = used || m_fontResources->getKey(k).getString().startsWith(prefix);
            }
            if (!used)
            {
                m_text->substitutePrefix = prefix;
            }
        }
    }

    std::shared_ptr<PageText> text() const { return m_text; }

    void begin()
    {
        m_matrix = m_line = QTransform();
        m_open = false;
        m_start = { m_text->segments.size(), m_text->shows.size(), m_text->glyphs.size() };
    }

    /// The end of a text object; \p element < 0: its text is not visible and is forgotten.
    void end(int element, bool pattern)
    {
        if (element < 0)
        {
            m_text->segments.resize(m_start[0]);
            m_text->shows.resize(m_start[1]);
            m_text->glyphs.resize(m_start[2]);
        }
        for (size_t i = m_start[0]; i < m_text->segments.size(); ++i)
        {
            m_text->segments[i].element = element;
            m_text->segments[i].editable = m_text->segments[i].editable && !pattern;
        }
        m_open = false;
    }

    void position(const Operator& op, ReadState& state)
    {
        if (op.name == "Tm")
        {
            m_line = QTransform(number(m_content, op, 5), number(m_content, op, 4), number(m_content, op, 3),
                                number(m_content, op, 2), number(m_content, op, 1), number(m_content, op, 0));
        }
        else if (op.name == "Td" || op.name == "TD")
        {
            if (op.name == "TD")
            {
                state.leading = -number(m_content, op, 0);
            }
            m_line = QTransform::fromTranslate(number(m_content, op, 1), number(m_content, op, 0)) * m_line;
        }
        else   // T*, ' and "
        {
            m_line = QTransform::fromTranslate(0, -state.leading) * m_line;
        }
        m_matrix = m_line;
        m_open = false;
    }

    void mark(const Operator& op)
    {
        if (op.name == "BMC" || op.name == "BDC")
        {
            m_marks.push_back({ actualText(m_content, op), m_text->shows.size(), m_text->glyphs.size() });
            return;
        }
        if (op.name != "EMC" || m_marks.empty())
        {
            return;
        }
        const Mark mark = m_marks.back();
        m_marks.pop_back();
        const size_t count = m_text->glyphs.size() - std::min(mark.glyph, m_text->glyphs.size());
        if (mark.text.isEmpty() || m_text->shows.size() != mark.show + 1 || count < 1 || count > 8)
        {
            return;
        }
        QString own;
        for (size_t i = mark.glyph; i < m_text->glyphs.size(); ++i)
        {
            own += m_text->glyphs[i].code.text;
        }
        if (own == mark.text)
        {
            return;
        }
        for (size_t i = mark.glyph; i < m_text->glyphs.size(); ++i)
        {
            m_text->glyphs[i].code.text = i == mark.glyph ? mark.text : QString();
        }
        m_text->glyphs[mark.glyph].composed = true;
    }

    void graphicsState(const Operator& op, ReadState& state)
    {
        const pdf::PDFDictionary* dictionary = nullptr;
        if (m_states && !op.operands.empty())
        {
            dictionary = m_document.getDictionaryFromObject(m_states->get(operandName(m_content, op, int(op.operands.size()) - 1).mid(1)));
        }
        if (!dictionary || dictionary->hasKey("Font"))
        {
            state.fontName.clear();
        }
    }

    void show(int index, const ReadState& state, const PaintRecorder::Painted& painted)
    {
        const Operator& op = m_content.operators[size_t(index)];
        if (!m_open)
        {
            TextSegment segment;
            segment.firstShow = int(m_text->shows.size());
            segment.matrix = m_matrix * state.matrix;
            segment.clip = state.clip.value_or(QRectF());
            m_text->segments.push_back(segment);
            m_open = true;
        }
        TextSegment& segment = m_text->segments.back();
        // Invisible text in between is not shown to the user; the line around it is not offered for editing either.
        segment.editable = segment.editable && !painted.hidden && state.renderMode != 3;
        ++segment.showCount;
        TextShow show;
        show.op = index;
        show.segment = int(m_text->segments.size()) - 1;
        show.size = painted.fontSize;
        show.characterSpacing = painted.characterSpacing;
        show.wordSpacing = painted.wordSpacing;
        show.scale = painted.horizontalScale;
        show.firstGlyph = int(m_text->glyphs.size());
        show.font = font(state.fontName, painted.font);
        double advance = 0.0;
        if (show.font < 0 || show.size <= 0 || show.scale <= 0 || !read(op, show, &advance))
        {
            m_text->glyphs.resize(size_t(show.firstGlyph));
            segment.editable = false;
            advance = 0.0;
        }
        show.glyphCount = int(m_text->glyphs.size()) - show.firstGlyph;
        m_text->shows.push_back(show);
        m_matrix = QTransform::fromTranslate(advance, 0) * m_matrix;
    }

private:
    int font(const QByteArray& name, const pdf::PDFFontPointer& pointer)
    {
        if (name.isEmpty() || !pointer || !m_fontResources)
        {
            return -1;
        }
        for (size_t i = 0; i < m_text->fonts.size(); ++i)
        {
            if (m_text->fonts[i]->resource() == name)
            {
                return m_text->fonts[i]->engineFont() == pointer && m_text->fonts[i]->isUsable() ? int(i) : -1;
            }
        }
        const pdf::PDFDictionary* dictionary = m_document.getDictionaryFromObject(m_fontResources->get(name));
        if (!dictionary)
        {
            return -1;
        }
        m_text->fonts.push_back(std::make_shared<TextFont>(m_document, *dictionary, name, pointer));
        return m_text->fonts.back()->isUsable() ? int(m_text->fonts.size()) - 1 : -1;
    }

    bool read(const Operator& op, TextShow& show, double* advance)
    {
        TextFont& font = *m_text->fonts[size_t(show.font)];
        QByteArray numbers;
        double sum = 0.0;
        std::vector<TextFont::Code> codes;
        const auto add = [&](const TextFont::Code& code)
        {
            TextGlyph glyph;
            glyph.show = int(m_text->shows.size());
            const bool first = int(m_text->glyphs.size()) == show.firstGlyph;
            if (sum <= -200 && !first && !m_text->glyphs.back().code.text.endsWith(QLatin1Char(' ')) && code.text != QLatin1String(" "))
            {
                // A wide gap between two words, without a space in the file: the user sees and edits a space.
                glyph.before = numbers;
                glyph.beforeValue = sum;
                glyph.code.text = QStringLiteral(" ");
                m_text->glyphs.push_back(glyph);
                numbers.clear();
                sum = 0.0;
            }
            glyph.before = numbers;
            glyph.beforeValue = sum;
            glyph.code = code;
            m_text->glyphs.push_back(glyph);
            numbers.clear();
            sum = 0.0;
            *advance += (code.width / 1000 * show.size + show.characterSpacing +
                         (!font.isComposite() && code.bytes == " " ? show.wordSpacing : 0.0)) * show.scale;
        };
        for (int i = 0; i < int(op.operands.size()); ++i)
        {
            const int begin = i == 0 ? op.begin : op.operands[size_t(i) - 1];
            pdf::PDFLexicalAnalyzer lexer(m_content.data.constBegin() + begin, m_content.data.constBegin() + op.operands[size_t(i)]);
            const pdf::PDFLexicalAnalyzer::Token token = lexer.fetch();
            if (token.type == TokenType::String)
            {
                codes.clear();
                if (!font.decode(token.data.toByteArray(), &codes))
                {
                    return false;
                }
                for (const TextFont::Code& code : codes)
                {
                    font.markUsed(code);
                    add(code);
                }
            }
            else if (op.name == "TJ" && (token.type == TokenType::Integer || token.type == TokenType::Real))
            {
                numbers += ' ' + operandBytes(m_content, op, i);
                sum += token.data.toDouble();
                *advance -= token.data.toDouble() / 1000 * show.size * show.scale;
            }
        }
        show.after = numbers;
        show.afterValue = sum;
        return true;
    }

    const PageContent& m_content;
    const pdf::PDFDocument& m_document;
    std::shared_ptr<PageText> m_text;
    const pdf::PDFDictionary* m_fontResources = nullptr;
    const pdf::PDFDictionary* m_states = nullptr;
    QTransform m_matrix;
    QTransform m_line;
    bool m_open = false;
    std::array<size_t, 3> m_start{};
    struct Mark
    {
        QString text;
        size_t show;
        size_t glyph;
    };
    std::vector<Mark> m_marks;
};

/// Finds the objects. \p painted are the engine's instructions in the same order, without inline images.
void findElements(PageContent& content, const PaintRecorder& recorder, TextReader& reader)
{
    std::vector<ReadState> stack;
    ReadState state;
    int textStart = -1;
    bool visibleText = false;
    bool anyText = false;
    bool textPattern = false;
    QRectF textBounds;
    int pathStart = -1;
    bool pathClips = false;
    double minX = 0, minY = 0, maxX = 0, maxY = 0;
    bool hidden = false;
    std::vector<QByteArray> marks;       // open marked parts: the instruction that begins a layer, empty for others
    bool pathHasPoint = false;
    size_t engineIndex = 0;

    const auto fail = [](const QString& reason) { throw pdf::PDFException(reason); };
    const auto addPoint = [&](double x, double y)
    {
        const QPointF p = state.matrix.map(QPointF(x, y));
        minX = pathHasPoint ? std::min(minX, p.x()) : p.x();
        maxX = pathHasPoint ? std::max(maxX, p.x()) : p.x();
        minY = pathHasPoint ? std::min(minY, p.y()) : p.y();
        maxY = pathHasPoint ? std::max(maxY, p.y()) : p.y();
        pathHasPoint = true;
    };
    const auto clipped = [&](const QRectF& box) { return state.clip ? box.intersected(*state.clip) : box; };
    const auto addElement = [&](PageElement::Kind kind, int first, int last, const QRectF& bounds, bool movable)
    {
        PageElement element;
        element.kind = kind;
        element.firstOperator = first;
        element.lastOperator = last;
        // What a switched-off layer holds is not seen and cannot be selected; it stays as it is.
        element.bounds = hidden ? QRectF() : bounds;
        element.movable = movable;
        std::copy_if(marks.begin(), marks.end(), std::back_inserter(element.layers), [](const QByteArray& mark) { return !mark.isEmpty(); });
        content.elements.push_back(element);
    };

    for (int i = 0; i < int(content.operators.size()); ++i)
    {
        const Operator& op = content.operators[size_t(i)];
        const QByteArray& n = op.name;
        PaintRecorder::Painted painted;
        if (n == "BI")
        {
            const auto image = recorder.inlineImages.find(engineIndex);
            if (image != recorder.inlineImages.end())
            {
                painted.bounds = image->second;
                painted.paints = true;
            }
        }
        else
        {
            if (engineIndex >= recorder.instructions.size() || recorder.instructions[engineIndex].name != n)
            {
                fail(QStringLiteral("instruction %1 is read in two ways").arg(i + 1));
            }
            painted = recorder.instructions[engineIndex++];
        }

        hidden = n == "BI" ? engineIndex > 0 && recorder.instructions[engineIndex - 1].hidden : painted.hidden;
        if (n == "BMC" || n == "BDC")
        {
            marks.push_back(beginsLayer(content, op) ? bytesOf(content, op).trimmed() : QByteArray());
            if (textStart >= 0 && !marks.back().isEmpty())
            {
                fail(QStringLiteral("a layer begins in a text object"));
            }
        }
        else if (n == "EMC" && !marks.empty())
        {
            if (textStart >= 0 && !marks.back().isEmpty())
            {
                fail(QStringLiteral("a layer ends in a text object"));
            }
            marks.pop_back();
        }
        if (textStart >= 0 && n != "ET" && !isAllowedInText(n))
        {
            fail(QStringLiteral("instruction in a text object: ") + QString::fromLatin1(n));
        }
        if (pathStart >= 0 && !isPathConstruction(n) && !isPathClip(n) && !isPathEnd(n))
        {
            fail(QStringLiteral("instruction in a path: ") + QString::fromLatin1(n));
        }

        if (n == "q")
        {
            stack.push_back(state);
        }
        else if (n == "Q")
        {
            if (!stack.empty())
            {
                state = stack.back();
                stack.pop_back();
            }
        }
        else if (n == "cm")
        {
            state.matrix = QTransform(number(content, op, 5), number(content, op, 4), number(content, op, 3),
                                      number(content, op, 2), number(content, op, 1), number(content, op, 0)) * state.matrix;
        }
        else if (n == "w")
        {
            state.lineWidth = number(content, op, 0);
        }
        else if (n == "Tr")
        {
            state.renderMode = int(number(content, op, 0));
        }
        else if (isColour(n))
        {
            bool pattern = false;
            if ((n == "scn" || n == "SCN") && !op.operands.empty())
            {
                pattern = operandBytes(content, op, int(op.operands.size()) - 1).startsWith('/');
            }
            (n[0] >= 'A' && n[0] <= 'Z' ? state.strokePattern : state.fillPattern) = pattern;
        }
        else if (n == "Tf")
        {
            state.fontName = op.operands.size() == 2 ? operandName(content, op, 0).mid(1) : QByteArray();
        }
        else if (n == "TL")
        {
            state.leading = number(content, op, 0);
        }
        else if (n == "gs")
        {
            reader.graphicsState(op, state);
        }
        else if (isMarkedContent(n))
        {
            reader.mark(op);
        }
        else if (isOneOf(n, { "Td", "TD", "Tm", "T*" }))
        {
            reader.position(op, state);
        }
        else if (n == "BT")
        {
            textStart = i;
            visibleText = anyText = textPattern = false;
            textBounds = QRectF();
            reader.begin();
        }
        else if (isTextShow(n))
        {
            if (textStart < 0)
            {
                fail(QStringLiteral("text outside a text object"));
            }
            if (state.renderMode > 3 || state.renderMode < 0)
            {
                // Such text is a clip path for what follows; without it other objects would change.
                fail(QStringLiteral("text used as a clip path"));
            }
            anyText = true;
            visibleText = visibleText || state.renderMode != 3;
            textPattern = textPattern || (state.renderMode != 1 && state.fillPattern) || (state.renderMode != 0 && state.strokePattern);
            textBounds = textBounds.united(painted.bounds);
            if (n == "'" || n == "\"")
            {
                reader.position(op, state);
            }
            reader.show(i, state, painted);
        }
        else if (n == "ET")
        {
            if (textStart < 0)
            {
                fail(QStringLiteral("end of a text object without a start"));
            }
            if (visibleText)
            {
                addElement(PageElement::Kind::Text, textStart, i, clipped(textBounds), !textPattern);
            }
            else if (anyText)
            {
                content.invisibleText.emplace_back(textStart, i);
            }
            reader.end(visibleText ? int(content.elements.size()) - 1 : -1, textPattern);
            textStart = -1;
        }
        else if (isPathConstruction(n))
        {
            if (pathStart < 0)
            {
                pathStart = i;
                pathClips = false;
                pathHasPoint = false;
            }
            if (n == "re")
            {
                const double x = number(content, op, 3), y = number(content, op, 2);
                const double w = number(content, op, 1), h = number(content, op, 0);
                addPoint(x, y);
                addPoint(x + w, y);
                addPoint(x, y + h);
                addPoint(x + w, y + h);
            }
            else if (n != "h")
            {
                // The control points of a curve enclose it.
                const int count = n == "c" ? 3 : n == "v" || n == "y" ? 2 : 1;
                for (int p = 0; p < count; ++p)
                {
                    addPoint(number(content, op, 2 * p + 1), number(content, op, 2 * p));
                }
            }
        }
        else if (isPathClip(n))
        {
            pathClips = true;
        }
        else if (isPathEnd(n))
        {
            if (pathStart >= 0)
            {
                const QRectF box(QPointF(minX, minY), QPointF(maxX, maxY));
                if (n != "n")
                {
                    const bool strokes = isOneOf(n, { "S", "s", "B", "B*", "b", "b*" });
                    const bool fills = !isOneOf(n, { "S", "s" });
                    const double scale = std::sqrt(std::abs(state.matrix.determinant()));
                    const double grow = std::max(0.25, strokes ? state.lineWidth * scale / 2 : 0.0);
                    addElement(PageElement::Kind::Path, pathStart, i, clipped(box.adjusted(-grow, -grow, grow, grow)),
                               !(fills && state.fillPattern) && !(strokes && state.strokePattern));
                }
                if (pathClips)
                {
                    state.clip = clipped(box);
                }
            }
            pathStart = -1;
        }
        else if (isSingleObject(n))
        {
            if (n == "Do" && painted.invisibleText && !painted.paints)
            {
                content.invisibleText.emplace_back(i, i);
            }
            else
            {
                const PageElement::Kind kind = n == "sh" ? PageElement::Kind::Shading
                                               : n == "BI" || painted.image ? PageElement::Kind::Image : PageElement::Kind::Form;
                // A shading fills the clip path; without one it fills the page and there is nothing to move.
                const QRectF bounds = n == "sh" ? state.clip.value_or(QRectF()) : clipped(painted.bounds);
                addElement(kind, i, i, bounds, n == "sh" ? state.clip.has_value() : !state.fillPattern && !state.strokePattern);
            }
        }
    }
    if (engineIndex != recorder.instructions.size())
    {
        fail(QStringLiteral("the engine reads more instructions"));
    }
    if (textStart >= 0)
    {
        fail(QStringLiteral("text object without an end"));
    }
}

/// The instructions that made the graphics state at one place of the content, in their order. Of parameters that
/// are replaced as a whole only the last one is kept.
class LiveState
{
public:
    LiveState() : m_levels(1) {}

    size_t depth() const { return m_levels.size(); }
    void save() { m_levels.emplace_back(); }
    bool restore()
    {
        if (m_levels.size() == 1)
        {
            return false;   // one Q too many: without effect, and not written
        }
        m_levels.pop_back();
        return true;
    }

    void add(const QByteArray& key, const QByteArray& bytes, const QByteArray& alsoReplaces = QByteArray())
    {
        auto& level = m_levels.back();
        if (!key.isEmpty())
        {
            std::erase_if(level, [&](const auto& entry)
                          { return entry.first == key || (!alsoReplaces.isEmpty() && entry.first == alsoReplaces); });
        }
        level.emplace_back(key, bytes.trimmed());
    }

    /// Everything, for a place where nothing is set yet.
    QByteArray all() const
    {
        QByteArray result;
        for (const auto& level : m_levels)
        {
            result += bytes(level);
        }
        return result;
    }

    /// Leaves all levels; reopen() enters them again with the same state.
    QByteArray leave() const { return QByteArray("\nQ").repeated(int(m_levels.size())) + '\n'; }
    QByteArray reopen() const
    {
        QByteArray result;
        for (const auto& level : m_levels)
        {
            result += "q\n" + bytes(level);
        }
        return result;
    }

private:
    using Level = std::vector<std::pair<QByteArray, QByteArray>>;
    static QByteArray bytes(const Level& level)
    {
        QByteArray result;
        for (const auto& entry : level)
        {
            result += entry.second + '\n';
        }
        return result;
    }
    std::vector<Level> m_levels;
};

void follow(LiveState& live, const PageContent& content, const Operator& op)
{
    const QByteArray& n = op.name;
    if (isPlainParameter(n))
    {
        live.add(n, bytesOf(content, op));
    }
    else if (isOneOf(n, { "g", "rg", "k", "cs" }))
    {
        live.add("fill", bytesOf(content, op), "fill value");
    }
    else if (isOneOf(n, { "G", "RG", "K", "CS" }))
    {
        live.add("stroke", bytesOf(content, op), "stroke value");
    }
    else if (isOneOf(n, { "sc", "scn" }))
    {
        live.add("fill value", bytesOf(content, op));
    }
    else if (isOneOf(n, { "SC", "SCN" }))
    {
        live.add("stroke value", bytesOf(content, op));
    }
    else if (n == "gs")
    {
        live.add("gs " + bytesOf(content, op).trimmed(), bytesOf(content, op));
    }
    else if (n == "cm")
    {
        live.add(QByteArray(), bytesOf(content, op));
    }
    else if (n == "TD")
    {
        live.add("TL", pdfNumber(-number(content, op, 0)) + " TL");
    }
    else if (n == "\"" && op.operands.size() >= 3)
    {
        live.add("Tw", operandBytes(content, op, 0) + " Tw");
        live.add("Tc", operandBytes(content, op, 1) + " Tc");
    }
}

QString notEditable(const QString& reason)
{
    return QObject::tr("The objects of this page cannot be edited: %1").arg(reason);
}

} // namespace

int PageContent::elementAt(const QPointF& point, double tolerance, const PageEdits& edits, int below) const
{
    std::vector<std::pair<double, int>> hits;
    for (int i = int(elements.size()) - 1; i >= 0; --i)
    {
        const QRectF box = editedBounds(i, edits);
        if (!box.isEmpty() && box.adjusted(-tolerance, -tolerance, tolerance, tolerance).contains(point))
        {
            hits.emplace_back(box.width() * box.height(), i);
        }
    }
    // The smallest first: an object inside a frame or on a page-filling background can always be reached.
    std::stable_sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (hits.empty())
    {
        return -1;
    }
    const auto current = std::find_if(hits.begin(), hits.end(), [below](const auto& hit) { return hit.second == below; });
    return current == hits.end() || std::next(current) == hits.end() ? hits.front().second : std::next(current)->second;
}

QRectF PageContent::editedBounds(int element, const PageEdits& edits) const
{
    if (element < 0 || element >= int(elements.size()))
    {
        return QRectF();
    }
    QRectF box = elements[size_t(element)].bounds;
    const auto edit = edits.find(element);
    if (edit == edits.end())
    {
        return box;
    }
    if (!edit->second.text.empty() && !edit->second.textBounds.isNull())
    {
        box = edit->second.textBounds;
    }
    return edit->second.deleted || box.isEmpty() ? QRectF() : edit->second.matrix().mapRect(box);
}

/// All content streams of a page, joined. Throws when one cannot be read.
static QByteArray joinedContents(const pdf::PDFDocument& document, const pdf::PDFObject& pageContents)
{
    QByteArray data;
    const pdf::PDFObject contents = document.getObject(pageContents);
    const auto append = [&](const pdf::PDFObject& object)
    {
        const pdf::PDFObject& stream = document.getObject(object);
        if (!stream.isStream())
        {
            throw pdf::PDFException(QStringLiteral("content stream missing"));
        }
        const QByteArray decoded = document.getDecodedStream(stream.getStream());
        if (decoded.size() > CONTENT_LIMIT - data.size() - 1)
        {
            throw pdf::PDFException(QStringLiteral("more than %1 bytes of content").arg(CONTENT_LIMIT));
        }
        data += decoded;
        data += '\n';
    };
    if (contents.isArray())
    {
        for (size_t i = 0; i < contents.getArray()->getCount(); ++i)
        {
            append(contents.getArray()->getItem(i));
        }
    }
    else if (!contents.isNull())
    {
        append(contents);
    }
    return data;
}

/// Splits the content of a page and finds its objects; no rules applied. Used for the page and for the check of an
/// edited page.
static void readObjects(const pdf::PDFDocument& document, int pageIndex, PageContent& content)
{
    const pdf::PDFPage* page = document.getCatalog()->getPage(size_t(pageIndex));
    content.data = joinedContents(document, page->getContents());
    splitContent(content);

    // As in PageDrawContext: the engine wants a non-const pointer, the document is not changed.
    auto* engineDocument = const_cast<pdf::PDFDocument*>(&document);
    pdf::PDFFontCache fonts(pdf::DEFAULT_FONT_CACHE_LIMIT, pdf::DEFAULT_REALIZED_FONT_CACHE_LIMIT);
    pdf::PDFICCProfileCache profiles;
    pdf::PDFOptionalContentActivity optionalContent(&document, pdf::OCUsage::View, nullptr);
    pdf::PDFCMSManager cmsManager(nullptr);
    pdf::PDFModifiedDocument modified(engineDocument, &optionalContent);
    fonts.setDocument(modified);
    profiles.setDocument(modified);
    cmsManager.setDocument(engineDocument);
    const pdf::PDFCMSPointer cms = cmsManager.getCurrentCMS();
    PaintRecorder recorder(page, &document, &fonts, &profiles, cms.data(), &optionalContent, QTransform(), pdf::PDFMeshQualitySettings());
    if (!document.getObject(page->getContents()).isNull())
    {
        for (const pdf::PDFRenderError& paintError : recorder.processContents())
        {
            content.paintErrors << paintError.message;
        }
    }
    TextReader reader(content, document, page);
    findElements(content, recorder, reader);
    content.text = reader.text();
    content.pageBox = page->getCropBox().isEmpty() ? page->getMediaBox() : page->getCropBox();
}

std::shared_ptr<const PageContent> readPageContent(const pdf::PDFDocument& document, int pageIndex)
{
    auto content = std::make_shared<PageContent>();
    try
    {
        if (document.getStorage().getSecurityHandler()->getMode() != pdf::EncryptionMode::None)
        {
            content->error = notEditable(QObject::tr("the file is encrypted."));   // R6
            return content;
        }
        const PageFindings findings = scanPage(&document, document.getCatalog()->getPage(size_t(pageIndex)));
        // Layers (R3), soft masks (R9) and spot colours (R12) do not refuse a page here: their instructions are kept as
        // they are and repeated with the object (design sections 4a, 4c and 5).
        if (!findings.incomplete.isEmpty())
        {
            content->error = notEditable(QObject::tr("it could not be examined completely."));
            content->detail = findings.incomplete.join(QStringLiteral("; "));
        }
        if (content->isEditable())
        {
            readObjects(document, pageIndex, *content);
        }
    }
    catch (const pdf::PDFException& exception)
    {
        content->detail = exception.getMessage();
        content->error = notEditable(QObject::tr("its content could not be read completely."));
    }
    catch (const std::exception&)
    {
        content->error = notEditable(QObject::tr("its content could not be read completely."));
    }
    if (!content->isEditable())
    {
        content->elements.clear();
    }
    return content;
}

PageStream::PageStream() = default;
PageStream::PageStream(const PageStream&) = default;
PageStream& PageStream::operator=(const PageStream&) = default;
PageStream::~PageStream() = default;

bool losesInvisibleText(const PageContent& content, const PageEdits& edits)
{
    const int original = int(content.elements.size()) - content.newTexts;
    return std::any_of(edits.begin(), edits.end(), [original](const auto& edit) { return edit.first < original && !edit.second.isNothing(); });
}

EditedPage::EditedPage() = default;
EditedPage::~EditedPage() = default;

/// \p rewrite: also without edits, so that the graphics state at the end is the one of the start.
static PageStream contentStream(const PageContent& content, const PageEdits& edits, bool rewrite)
{
    PageStream stream;
    // Ranges whose painting instructions go: edited objects (written again elsewhere if moved) and invisible text.
    struct Range
    {
        int last = -1;
        int element = -1;
    };
    std::map<int, Range> ranges;
    for (const auto& [index, edit] : edits)
    {
        if (!edit.isNothing() && index >= 0 && index < int(content.elements.size()))
        {
            const PageElement& element = content.elements[size_t(index)];
            ranges[element.firstOperator] = { element.lastOperator, index };
        }
    }
    if (ranges.empty() && !rewrite)
    {
        stream.data = content.data;
        return stream;
    }
    for (const auto& [first, last] : content.invisibleText)
    {
        if (losesInvisibleText(content, edits))
        {
            ranges[first] = { last, -1 };
        }
    }

    LiveState live;
    QByteArray body;
    std::map<int, QByteArray> front;   // by layer
    std::map<int, QByteArray> back;
    Range range;
    QByteArray copy;                   // the edited object on its own
    int pathStart = -1;
    bool pathClips = false;
    std::vector<QByteArray> layers;    // open marked parts: the instruction that begins a layer, empty for others

    for (int i = 0; i < int(content.operators.size()); ++i)
    {
        const Operator& op = content.operators[size_t(i)];
        const QByteArray& n = op.name;
        if (n == "BMC" || n == "BDC")
        {
            layers.push_back(beginsLayer(content, op) ? bytesOf(content, op) : QByteArray());
        }
        else if (n == "EMC" && !layers.empty())
        {
            layers.pop_back();
        }
        if (const auto found = ranges.find(i); found != ranges.end())
        {
            range = found->second;
            copy.clear();
            if (range.element >= 0)
            {
                const ElementEdit& edit = edits.at(range.element);
                if (!edit.deleted)
                {
                    copy = "q\n";
                    if (!edit.staysInPlace())
                    {
                        const QByteArray scale = QByteArray::number(edit.scale, 'f', 9);
                        copy += scale + " 0 0 " + scale + ' ' + pdfNumber(edit.offset.x()) + ' ' + pdfNumber(edit.offset.y()) + " cm\n";
                    }
                    copy += live.all();
                    if (!edit.text.empty())
                    {
                        copy += editedTextObject(content, range.element, edit, &stream.fonts);
                    }
                    const std::set<int> marks = marksToKeep(content, i, range.last);
                    for (int k = i; k <= range.last && edit.text.empty(); ++k)
                    {
                        // Marked content stays at the old place: its identifiers must not appear twice.
                        if (!isMarkedContent(content.operators[size_t(k)].name) || marks.count(k))
                        {
                            copy += bytesOf(content, content.operators[size_t(k)]);
                        }
                    }
                    copy += "\nQ\n";
                }
            }
        }

        // The old place.
        const bool cut = range.last >= i;
        if (cut && (isTextShow(n) || isSingleObject(n)))
        {
            if (n == "\"" && op.operands.size() >= 3)
            {
                body += '\n' + operandBytes(content, op, 0) + " Tw " + operandBytes(content, op, 1) + " Tc";
            }
            body += '\n';
        }
        else if (cut && isPathEnd(n))
        {
            body += "\nn";     // the path may be a clip path as well
        }
        else if (n != "Q" || live.depth() > 1)
        {
            body += bytesOf(content, op);
        }

        if (n == "q")
        {
            live.save();
        }
        else if (n == "Q")
        {
            live.restore();
        }
        else if (isPathConstruction(n))
        {
            if (pathStart < 0)
            {
                pathStart = i;
                pathClips = false;
            }
        }
        else if (isPathClip(n))
        {
            pathClips = true;
        }
        else if (isPathEnd(n))
        {
            if (pathStart >= 0 && pathClips)
            {
                live.add(QByteArray(), content.data.mid(content.operators[size_t(pathStart)].begin,
                                                        content.operators[size_t(i) - 1].end - content.operators[size_t(pathStart)].begin) + " n");
            }
            pathStart = -1;
        }
        else
        {
            follow(live, content, op);
        }

        if (range.last == i)
        {
            if (!copy.isEmpty())
            {
                const int layer = edits.at(range.element).layer;
                if (layer != 0)
                {
                    // Away from its place, but still in its layers.
                    for (auto outer = layers.rbegin(); outer != layers.rend(); ++outer)
                    {
                        if (!outer->isEmpty())
                        {
                            copy = outer->trimmed() + '\n' + copy + "EMC\n";
                        }
                    }
                    (layer > 0 ? front : back)[layer] += copy;
                }
                else
                {
                    // Outside every clip path, so the object is not cut off at its old frame, but at the same place
                    // in the painting order.
                    body += live.leave() + copy + live.reopen();
                }
            }
            range = Range();
        }
    }

    QByteArray& result = stream.data;
    for (const auto& entry : back)
    {
        result += entry.second;
    }
    result += "q\n" + body + live.leave();
    for (const auto& entry : front)
    {
        result += entry.second;
    }
    return stream;
}

PageStream editedContentStream(const PageContent& content, const PageEdits& edits)
{
    return contentStream(content, edits, false);
}

std::shared_ptr<const pdf::PDFDocument> documentWithContents(const pdf::PDFDocument& document,
                                                             const std::map<int, PageStream>& contents, bool withoutOutline)
{
    pdf::PDFDocumentBuilder builder(&document);
    for (const auto& [pageIndex, stream] : contents)
    {
        const pdf::PDFPage* page = document.getCatalog()->getPage(size_t(pageIndex));
        const pdf::PDFObjectReference reference = page->getPageReference();
        const pdf::PDFDictionary* dictionary = document.getDictionaryFromObject(pdf::PDFObject::createReference(reference));
        if (!dictionary)
        {
            throw pdf::PDFException(QStringLiteral("the page object is not a dictionary"));
        }
        QByteArray data = qCompress(stream.data, 6).mid(4);   // without Qt's length: a zlib stream, as FlateDecode wants it
        pdf::PDFDictionaryBuilder streamDictionary;
        streamDictionary.setEntry(pdf::PDFInplaceOrMemoryString("Filter"), pdf::PDFObject::createName("FlateDecode"));
        streamDictionary.setEntry(pdf::PDFInplaceOrMemoryString("Length"), pdf::PDFObject::createInteger(data.size()));
        const pdf::PDFObjectReference streamReference =
            builder.addObject(pdf::PDFObject::createStream(pdf::PDFStream(std::move(streamDictionary), std::move(data))));

        pdf::PDFDictionaryBuilder edited(*dictionary);
        edited.setEntry(pdf::PDFInplaceOrMemoryString("Contents"), pdf::PDFObject::createReference(streamReference));
        pdf::PDFObject resources = page->getResources();   // also inherited ones
        if (!stream.fonts.empty())
        {
            const pdf::PDFDictionary* old = document.getDictionaryFromObject(resources);
            pdf::PDFDictionaryBuilder changed = old ? pdf::PDFDictionaryBuilder(*old) : pdf::PDFDictionaryBuilder();
            const pdf::PDFDictionary* oldFonts = old ? document.getDictionaryFromObject(old->get("Font")) : nullptr;
            pdf::PDFDictionaryBuilder fonts = oldFonts ? pdf::PDFDictionaryBuilder(*oldFonts) : pdf::PDFDictionaryBuilder();
            for (const SubstituteFont& font : stream.fonts)
            {
                fonts.setEntry(pdf::PDFInplaceOrMemoryString(font.resource),
                               pdf::PDFObject::createReference(builder.addObject(substituteFontObject(builder, font))));
            }
            changed.setEntry(pdf::PDFInplaceOrMemoryString("Font"), pdf::PDFObject::createDictionary(std::move(fonts)));
            resources = pdf::PDFObject::createDictionary(std::move(changed));
        }
        edited.setEntry(pdf::PDFInplaceOrMemoryString("Resources"), resources);
        // Private data of other programs (and of PDF Ninja's text layer) describe the page as it was.
        edited.removeEntry("PieceInfo");
        edited.removeEntry("Thumb");
        builder.setObject(reference, pdf::PDFObject::createDictionary(std::move(edited)));
        dropXObjectsNoLongerDrawn(builder, reference, joinedContents(document, page->getContents()), stream.data);
    }
    if (withoutOutline)
    {
        const pdf::PDFObject catalog = builder.getObjectByReference(builder.getCatalogReference());
        if (catalog.isDictionary() && catalog.getDictionary()->hasKey("Outlines"))
        {
            pdf::PDFDictionaryBuilder dictionary(*catalog.getDictionary());
            dictionary.removeEntry("Outlines");
            builder.setObject(builder.getCatalogReference(), pdf::PDFObject::createDictionary(std::move(dictionary)));
        }
    }
    return std::make_shared<const pdf::PDFDocument>(builder.build());
}

/// The objects of the edited page must be the expected ones, in order and place, with every character of their texts.
/// Fills in where changed texts are now.
static bool holdsExpectedElements(const PageContent& before, PageEdits& edits, const PageContent& after)
{
    std::vector<std::pair<int, int>> order;   // layer, element
    for (int i = 0; i < int(before.elements.size()); ++i)
    {
        const auto edit = edits.find(i);
        if (edit == edits.end() || !edit->second.deleted)
        {
            order.emplace_back(edit == edits.end() ? 0 : edit->second.layer, i);
        }
    }
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    if (order.size() != after.elements.size() ||
        after.invisibleText.size() != (losesInvisibleText(before, edits) ? 0 : before.invisibleText.size()))
    {
        return false;
    }
    // Nothing the engine could paint before may be a problem now (a resource that is missing, for example).
    if (std::any_of(after.paintErrors.begin(), after.paintErrors.end(), [&before](const QString& e) { return !before.paintErrors.contains(e); }))
    {
        return false;
    }
    for (size_t i = 0; i < order.size(); ++i)
    {
        const PageElement& actual = after.elements[i];
        if (actual.layers != before.elements[size_t(order[i].second)].layers)
        {
            return false;
        }
        const auto edit = edits.find(order[i].second);
        if (actual.kind == PageElement::Kind::Text)
        {
            const std::vector<PlacedText> wanted = placedText(before, order[i].second, edit == edits.end() ? nullptr : &edit->second);
            const std::vector<PlacedText> found = placedText(after, int(i), nullptr);
            if (!std::equal(wanted.begin(), wanted.end(), found.begin(), found.end(), [](const PlacedText& a, const PlacedText& b)
                            { return a.text == b.text && std::abs(a.origin.x() - b.origin.x()) < 0.02 && std::abs(a.origin.y() - b.origin.y()) < 0.02; }))
            {
                return false;
            }
        }
        if (edit != edits.end() && !edit->second.text.empty() && edit->second.textBounds.isNull())
        {
            edit->second.textBounds = edit->second.matrix().inverted().mapRect(actual.bounds);
            if (actual.kind != PageElement::Kind::Text)
            {
                return false;
            }
            continue;
        }
        const QRectF expected = before.editedBounds(order[i].second, edits);
        // The frame around thin lines is as wide for a large object as for a small one.
        const double frame = edit == edits.end() ? 0.0 : 0.3 * std::abs(edit->second.scale - 1.0);
        const double tolerance = 0.02 + frame + 1e-6 * (std::abs(expected.right()) + std::abs(expected.bottom()));
        if (actual.kind != before.elements[size_t(order[i].second)].kind || expected.isEmpty() != actual.bounds.isEmpty() ||
            (!expected.isEmpty() && (std::abs(expected.left() - actual.bounds.left()) > tolerance ||
                                     std::abs(expected.top() - actual.bounds.top()) > tolerance ||
                                     std::abs(expected.right() - actual.bounds.right()) > tolerance ||
                                     std::abs(expected.bottom() - actual.bounds.bottom()) > tolerance)))
        {
            return false;
        }
    }
    return true;
}

std::shared_ptr<const EditedPage> buildEditedPage(const pdf::PDFDocument& document, int pageIndex,
                                                  const PageContent& content, PageEdits edits, QString* error)
{
    static std::atomic<quint64> lastId = 0;
    if (!content.isEditable())
    {
        *error = content.error;
        return nullptr;
    }
    std::erase_if(edits, [](const auto& entry) { return entry.second.isNothing(); });
    for (const auto& [index, edit] : edits)
    {
        if (index < 0 || index >= int(content.elements.size()) ||
            (!edit.deleted && !edit.staysInPlace() && !content.elements[size_t(index)].movable))
        {
            *error = QObject::tr("This object cannot be moved: it is filled with a pattern that is fixed to the page.");
            return nullptr;
        }
    }
    try
    {
        auto edited = std::make_shared<EditedPage>();
        edited->stream = editedContentStream(content, edits);
        edited->document = documentWithContents(document, { { pageIndex, edited->stream } });
        PageContent check;
        readObjects(*edited->document, pageIndex, check);
        if (holdsExpectedElements(content, edits, check))
        {
            edited->id = ++lastId;
            edited->edits = std::move(edits);
            return edited;
        }
    }
    catch (const pdf::PDFException&)
    {
    }
    catch (const std::exception&)
    {
    }
    *error = QObject::tr("The edit was not applied: the page would change in other places as well.");
    return nullptr;
}

/// Puts what belongs to new texts into an edited page that was built from them.
static std::shared_ptr<const EditedPage> withNewTexts(const std::shared_ptr<const EditedPage>& edited, const EditedPage& texts)
{
    if (!edited)
    {
        return nullptr;
    }
    auto result = std::make_shared<EditedPage>(*edited);
    result->added = texts.added;
    result->base = texts.base;
    result->baseDocument = texts.baseDocument;
    result->baseFonts = texts.baseFonts;
    result->stream.fonts.insert(result->stream.fonts.begin(), texts.baseFonts.begin(), texts.baseFonts.end());
    return result;
}

std::shared_ptr<const EditedPage> changeEdits(const pdf::PDFDocument& source, int pageIndex, const PageContent& content,
                                              const std::shared_ptr<const EditedPage>& previous, PageEdits edits, QString* error)
{
    if (!previous || !previous->base)
    {
        return buildEditedPage(source, pageIndex, content, std::move(edits), error);
    }
    return withNewTexts(buildEditedPage(*previous->baseDocument, pageIndex, *previous->base, std::move(edits), error), *previous);
}

std::shared_ptr<const EditedPage> addTextToPage(const pdf::PDFDocument& source, int pageIndex, const PageContent& content,
                                                const std::shared_ptr<const EditedPage>& previous, const AddedText& text, QString* error)
{
    if (!content.isEditable())
    {
        *error = content.error;
        return nullptr;
    }
    try
    {
        EditedPage texts;
        texts.added = previous ? previous->added : std::vector<AddedText>();
        texts.added.push_back(text);
        PageStream stream = contentStream(content, {}, true);
        for (const AddedText& added : texts.added)
        {
            stream.data += addedTextObject(added, content.text->substitutePrefix, &stream.fonts);
        }
        texts.baseFonts = stream.fonts;
        texts.baseDocument = documentWithContents(source, { { pageIndex, stream } });
        auto base = std::make_shared<PageContent>();
        readObjects(*texts.baseDocument, pageIndex, *base);
        base->newTexts = int(texts.added.size());
        texts.base = base;
        // The page must be as it was, with one more object for every new text.
        PageContent old = *base;
        PageEdits none;
        if (base->elements.size() == content.elements.size() + texts.added.size())
        {
            old.elements.resize(content.elements.size());
            if (holdsExpectedElements(content, none, old))
            {
                return withNewTexts(buildEditedPage(*texts.baseDocument, pageIndex, *base, previous ? previous->edits : PageEdits(), error), texts);
            }
        }
    }
    catch (const pdf::PDFException& exception)
    {
        *error = exception.getMessage();
        return nullptr;
    }
    catch (const std::exception&)
    {
    }
    *error = QObject::tr("The edit was not applied: the page would change in other places as well.");
    return nullptr;
}

} // namespace pdfninja
