// PDF Ninja - language of the user interface (English or German)
// SPDX-License-Identifier: MIT
#include "language.h"

#include <QCoreApplication>
#include <QFile>
#include <QHash>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QTranslator>

#include <memory>

static void initializeLanguageResources()
{
    Q_INIT_RESOURCE(pdf_ninja_i18n);
}

namespace pdfninja
{

namespace
{
/// Translations from a table of English source text → German text. The table is plain JSON (reviewable, no binary
/// .qm file), embedded as a resource; tests/check_translations.py keeps it complete.
class TableTranslator : public QTranslator
{
public:
    bool load(const QString& path)
    {
        QFile file(path);
        if (!file.open(QIODevice::ReadOnly))
        {
            return false;
        }
        const QJsonObject table = QJsonDocument::fromJson(file.readAll()).object();
        for (auto it = table.begin(); it != table.end(); ++it)
        {
            const QString text = it.value().toString();
            if (!text.isEmpty())
            {
                m_texts.insert(it.key(), text);
            }
        }
        return !m_texts.isEmpty();
    }

    QString translate(const char*, const char* sourceText, const char* = nullptr, int = -1) const override
    {
        return sourceText ? m_texts.value(QString::fromUtf8(sourceText)) : QString();
    }

    bool isEmpty() const override { return m_texts.isEmpty(); }

private:
    QHash<QString, QString> m_texts;
};

std::unique_ptr<TableTranslator> g_translator;
UiLanguage g_language = UiLanguage::English;
} // namespace

UiLanguage systemUiLanguage()
{
    const QStringList languages = QLocale::system().uiLanguages();
    const QString first = languages.isEmpty() ? QLocale::system().name() : languages.first();
    return first.startsWith(QLatin1String("de"), Qt::CaseInsensitive) ? UiLanguage::German : UiLanguage::English;
}

UiLanguage currentUiLanguage()
{
    return g_language;
}

bool setUiLanguage(UiLanguage language)
{
    if (language == g_language && (language == UiLanguage::English || g_translator))
    {
        return true;
    }
    if (g_translator)
    {
        QCoreApplication::removeTranslator(g_translator.get());
        g_translator.reset();
    }
    g_language = UiLanguage::English;
    if (language == UiLanguage::German)
    {
        initializeLanguageResources();
        auto translator = std::make_unique<TableTranslator>();
        if (!translator->load(QStringLiteral(":/pdf-ninja/i18n/de.json")))
        {
            return false;
        }
        g_translator = std::move(translator);
        QCoreApplication::installTranslator(g_translator.get());
        g_language = UiLanguage::German;
    }
    return true;
}

QString uiLanguageCode(UiLanguage language)
{
    return language == UiLanguage::German ? QStringLiteral("de") : QStringLiteral("en");
}

bool uiLanguageFromCode(const QString& code, UiLanguage* language)
{
    if (code.compare(QLatin1String("de"), Qt::CaseInsensitive) == 0)
    {
        *language = UiLanguage::German;
        return true;
    }
    if (code.compare(QLatin1String("en"), Qt::CaseInsensitive) == 0)
    {
        *language = UiLanguage::English;
        return true;
    }
    return false;
}

} // namespace pdfninja
