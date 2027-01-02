// PDF Ninja - dialog for a new text on the page
// SPDX-License-Identifier: MIT
#pragma once

#include "contentedit.h"

#include <QDialog>

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QPlainTextEdit;

namespace pdfninja
{

/// Asks for the text and its look. The place and the width come from the rectangle drawn on the page.
class NewTextDialog : public QDialog
{
    Q_OBJECT

public:
    explicit NewTextDialog(const AddedText& start, QWidget* parent = nullptr);

    AddedText result() const;

private:
    void showLook();

    AddedText m_start;
    QPlainTextEdit* m_text;
    QComboBox* m_family;
    QDoubleSpinBox* m_size;
    QCheckBox* m_bold;
    QCheckBox* m_italic;
    QComboBox* m_colour;
};

} // namespace pdfninja
