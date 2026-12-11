// PDF Ninja - language of the user interface (English or German)
// SPDX-License-Identifier: MIT
#pragma once

#include <QString>

namespace pdfninja
{

enum class UiLanguage
{
    English,
    German,
};

/// German when the user interface of the system is German, otherwise English.
UiLanguage systemUiLanguage();
/// The language shown now (English until setUiLanguage() is called).
UiLanguage currentUiLanguage();
/// Shows the interface in \p language: installs the embedded German texts (src/app/i18n/de.json) or removes them. Qt
/// then sends a LanguageChange event to every widget. The choice is not stored anywhere (no settings file).
bool setUiLanguage(UiLanguage language);
/// "en" or "de".
QString uiLanguageCode(UiLanguage language);
bool uiLanguageFromCode(const QString& code, UiLanguage* language);

} // namespace pdfninja
