// PDF Ninja - dialog for a new text on the page
// SPDX-License-Identifier: MIT
#include "newtextdialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QVBoxLayout>

namespace pdfninja
{

NewTextDialog::NewTextDialog(const AddedText& start, QWidget* parent)
    : QDialog(parent), m_start(start), m_text(new QPlainTextEdit(this)), m_family(new QComboBox(this)), m_size(new QDoubleSpinBox(this)),
      m_bold(new QCheckBox(tr("Bold"), this)), m_italic(new QCheckBox(tr("Italic"), this)), m_colour(new QComboBox(this))
{
    setWindowTitle(tr("Insert text"));
    setWindowFlag(Qt::WindowContextHelpButtonHint, false);

    m_text->setObjectName(QStringLiteral("newText"));
    m_text->setAccessibleName(tr("Text"));
    m_text->setPlaceholderText(tr("Your text. Lines are broken at the width of the rectangle."));
    m_text->setPlainText(start.text);
    m_text->setTabChangesFocus(true);

    m_family->addItem(QStringLiteral("Arial"), int(AddedText::Family::Sans));
    m_family->addItem(QStringLiteral("Times New Roman"), int(AddedText::Family::Serif));
    m_family->addItem(QStringLiteral("Courier New"), int(AddedText::Family::Mono));
    m_family->setCurrentIndex(m_family->findData(int(start.family)));
    m_family->setAccessibleName(tr("Font"));

    m_size->setRange(4, 200);
    m_size->setDecimals(1);
    m_size->setSuffix(QStringLiteral(" pt"));
    m_size->setValue(start.size);
    m_size->setAccessibleName(tr("Font size"));

    m_bold->setChecked(start.bold);
    m_italic->setChecked(start.italic);

    const std::pair<QString, unsigned int> colours[] = { { tr("Black"), 0x000000 }, { tr("Blue"), 0x0044AA }, { tr("Red"), 0xC00000 },
                                                         { tr("Green"), 0x007030 }, { tr("Gray"), 0x606060 } };
    for (const auto& [name, rgb] : colours)
    {
        QPixmap sample(16, 16);
        sample.fill(QColor::fromRgb(rgb));
        m_colour->addItem(QIcon(sample), name, rgb);
    }
    m_colour->setCurrentIndex(std::max(0, m_colour->findData(start.colour)));
    m_colour->setAccessibleName(tr("Colour"));

    auto* look = new QHBoxLayout;
    for (QWidget* w : std::initializer_list<QWidget*>{ m_family, m_size, m_bold, m_italic, m_colour })
    {
        look->addWidget(w);
    }
    look->addStretch();

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, this);
    QPushButton* ok = buttons->button(QDialogButtonBox::Ok);
    ok->setText(tr("Insert"));
    buttons->button(QDialogButtonBox::Cancel)->setText(tr("Cancel"));
    const auto update = [this, ok] { ok->setEnabled(!m_text->toPlainText().trimmed().isEmpty()); };
    connect(m_text, &QPlainTextEdit::textChanged, this, update);
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    // Return makes a new line in the text; Ctrl+Return finishes.
    for (const int key : { int(Qt::Key_Return), int(Qt::Key_Enter) })
    {
        connect(new QShortcut(QKeySequence(Qt::CTRL | Qt::Key(key)), this), &QShortcut::activated, ok, &QPushButton::click);
    }

    auto* layout = new QVBoxLayout(this);
    layout->addLayout(look);
    layout->addWidget(m_text, 1);
    layout->addWidget(buttons);
    resize(520, 280);

    connect(m_family, &QComboBox::currentIndexChanged, this, &NewTextDialog::showLook);
    connect(m_colour, &QComboBox::currentIndexChanged, this, &NewTextDialog::showLook);
    connect(m_bold, &QCheckBox::toggled, this, &NewTextDialog::showLook);
    connect(m_italic, &QCheckBox::toggled, this, &NewTextDialog::showLook);
    showLook();
    update();
    m_text->setFocus();
}

void NewTextDialog::showLook()
{
    QFont font(m_family->currentText());
    font.setPointSizeF(12);
    font.setBold(m_bold->isChecked());
    font.setItalic(m_italic->isChecked());
    m_text->setFont(font);
    QPalette colours = m_text->palette();
    colours.setColor(QPalette::Base, Qt::white);   // the paper
    colours.setColor(QPalette::Text, QColor::fromRgb(m_colour->currentData().toUInt()));
    colours.setColor(QPalette::PlaceholderText, QColor(110, 110, 110));
    m_text->setPalette(colours);
}

AddedText NewTextDialog::result() const
{
    AddedText text = m_start;
    text.text = m_text->toPlainText();
    text.family = AddedText::Family(m_family->currentData().toInt());
    text.size = m_size->value();
    text.bold = m_bold->isChecked();
    text.italic = m_italic->isChecked();
    text.colour = m_colour->currentData().toUInt();
    return text;
}

} // namespace pdfninja
