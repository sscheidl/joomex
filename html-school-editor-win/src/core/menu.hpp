// The engine's context menu in the interface (owner's finding of 2026-11-28): its page entries ("Zurück",
// "Aktualisieren", "Speichern unter", "Weitere Tools") reload or leave the interface, and a reload throws away the
// open project, the page and every unsaved change. Only the editing commands and "Drucken" stay.
#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

struct MenuEntry {
    enum class Kind { Command, Separator, Submenu };
    Kind kind = Kind::Command;
    std::wstring name;  // the engine's name of the entry (ICoreWebView2ContextMenuItem::get_Name)
};

// Commands that stay. Not "undo" and "redo": the editor keeps its own history, and the engine's would bypass it.
inline bool menuCommandKept(std::wstring_view name) {
    for (const wchar_t* kept : {L"cut", L"copy", L"paste", L"selectAll", L"emoji", L"print"})
        if (name == kept) return true;
    return false;
}

// The indexes of the entries that stay, in order: the kept commands, and a separator only between two of them
// (never first, last or twice in a row). No submenu stays. Empty: no menu at all.
inline std::vector<std::size_t> keptMenuEntries(const std::vector<MenuEntry>& entries) {
    std::vector<std::size_t> kept;
    std::size_t pendingSeparator = entries.size();  // a separator seen after a kept command, not yet placed
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const auto& e = entries[i];
        if (e.kind == MenuEntry::Kind::Separator) {
            if (!kept.empty() && pendingSeparator == entries.size()) pendingSeparator = i;
        } else if (e.kind == MenuEntry::Kind::Command && menuCommandKept(e.name)) {
            if (pendingSeparator != entries.size()) kept.push_back(pendingSeparator);
            pendingSeparator = entries.size();
            kept.push_back(i);
        }
    }
    return kept;
}
