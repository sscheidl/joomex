// PDF Ninja - document model
// SPDX-License-Identifier: MIT
#include "documentmodel.h"

#include <algorithm>

namespace pdfninja
{

DocumentModel::DocumentModel(QObject* parent) : QObject(parent)
{
}

DocumentModel::~DocumentModel() = default;

SourceId DocumentModel::addSource(SourceDocument source)
{
    source.id = ++m_lastSourceId;
    const SourceId id = source.id;
    m_sources.emplace(id, std::move(source));
    return id;
}

const SourceDocument* DocumentModel::source(SourceId id) const
{
    auto it = m_sources.find(id);
    return it != m_sources.end() ? &it->second : nullptr;
}

void DocumentModel::resetToSource(SourceId sourceId)
{
    const SourceDocument* src = source(sourceId);
    m_pages.clear();
    if (src)
    {
        for (int i = 0; i < int(src->pages.size()); ++i)
        {
            m_pages.push_back(PageEntry{ newPageUid(), sourceId, i, 0, {} });
        }
    }
    // Sources of an earlier document are not needed any more.
    for (auto it = m_sources.begin(); it != m_sources.end();)
    {
        it = (it->first == sourceId) ? std::next(it) : m_sources.erase(it);
    }
    clearHistory();
    m_savedPages = m_pages;
    Q_EMIT changed();
}

void DocumentModel::clear()
{
    m_pages.clear();
    m_sources.clear();
    clearHistory();
    m_savedPages.clear();
    Q_EMIT changed();
}

int DocumentModel::indexOf(PageUid uid) const
{
    for (int i = 0; i < int(m_pages.size()); ++i)
    {
        if (m_pages[i].uid == uid)
        {
            return i;
        }
    }
    return -1;
}

const PageEntry* DocumentModel::page(PageUid uid) const
{
    const int index = indexOf(uid);
    return index >= 0 ? &m_pages[index] : nullptr;
}

PageEntry* DocumentModel::mutablePage(PageUid uid)
{
    const int index = indexOf(uid);
    return index >= 0 ? &m_pages[index] : nullptr;
}

const PageGeometry* DocumentModel::geometry(const PageEntry& page) const
{
    const SourceDocument* src = source(page.source);
    if (!src || page.sourcePage < 0 || page.sourcePage >= int(src->pages.size()))
    {
        return nullptr;
    }
    return &src->pages[page.sourcePage];
}

int DocumentModel::effectiveQuarter(const PageEntry& page) const
{
    const PageGeometry* g = geometry(page);
    return normalizeQuarter((g ? g->baseQuarter : 0) + page.userQuarter);
}

int DocumentModel::maskCount() const
{
    int count = 0;
    for (const PageEntry& p : m_pages)
    {
        count += int(p.masks.size());
    }
    return count;
}

void DocumentModel::commit(const QString& text, std::vector<PageEntry> before)
{
    if (before == m_pages)
    {
        return;
    }
    m_history.resize(m_undoPosition);
    m_history.push_back(Step{ text, std::move(before), m_pages });
    m_undoPosition = m_history.size();
    Q_EMIT changed();
}

bool DocumentModel::movePages(const std::set<PageUid>& uids, int insertBefore)
{
    insertBefore = std::clamp(insertBefore, 0, pageCount());
    std::vector<PageEntry> before = m_pages;
    std::vector<PageEntry> moved;
    std::vector<PageEntry> rest;
    int target = insertBefore;
    for (int i = 0; i < pageCount(); ++i)
    {
        if (uids.count(m_pages[i].uid))
        {
            moved.push_back(m_pages[i]);
            if (i < insertBefore)
            {
                --target;
            }
        }
        else
        {
            rest.push_back(m_pages[i]);
        }
    }
    if (moved.empty())
    {
        return false;
    }
    rest.insert(rest.begin() + target, moved.begin(), moved.end());
    m_pages = std::move(rest);
    const bool changedOrder = (m_pages != before);
    commit(tr("Move pages"), std::move(before));
    return changedOrder;
}

bool DocumentModel::rotatePages(const std::set<PageUid>& uids, int quarters)
{
    std::vector<PageEntry> before = m_pages;
    bool any = false;
    for (PageEntry& p : m_pages)
    {
        if (uids.count(p.uid))
        {
            p.userQuarter = normalizeQuarter(p.userQuarter + quarters);
            any = true;
        }
    }
    if (!any || normalizeQuarter(quarters) == 0)
    {
        m_pages = std::move(before);
        return false;
    }
    commit(quarters > 0 ? tr("Rotate pages right") : tr("Rotate pages left"), std::move(before));
    return true;
}

bool DocumentModel::deletePages(const std::set<PageUid>& uids)
{
    std::vector<PageEntry> before = m_pages;
    std::vector<PageEntry> remaining;
    for (const PageEntry& p : m_pages)
    {
        if (!uids.count(p.uid))
        {
            remaining.push_back(p);
        }
    }
    if (remaining.size() == m_pages.size() || remaining.empty())
    {
        return false;
    }
    m_pages = std::move(remaining);
    commit(tr("Delete pages"), std::move(before));
    return true;
}

std::vector<PageUid> DocumentModel::duplicatePages(const std::set<PageUid>& uids)
{
    std::vector<PageEntry> before = m_pages;
    std::vector<PageEntry> result;
    std::vector<PageUid> created;
    for (const PageEntry& p : m_pages)
    {
        result.push_back(p);
        if (uids.count(p.uid))
        {
            PageEntry copy = p;
            copy.uid = newPageUid();
            for (Mask& m : copy.masks)
            {
                m.id = newMaskUid();
            }
            created.push_back(copy.uid);
            result.push_back(std::move(copy));
        }
    }
    if (created.empty())
    {
        return created;
    }
    m_pages = std::move(result);
    commit(tr("Duplicate pages"), std::move(before));
    return created;
}

std::vector<PageEntry> DocumentModel::copyPages(const std::set<PageUid>& uids) const
{
    std::vector<PageEntry> pages;
    for (const PageEntry& p : m_pages)
    {
        if (uids.count(p.uid))
        {
            pages.push_back(p);
        }
    }
    return pages;
}

std::vector<PageUid> DocumentModel::insertPages(const std::vector<PageEntry>& pages, int insertBefore, const QString& text)
{
    std::vector<PageUid> created;
    std::vector<PageEntry> inserted;
    for (const PageEntry& p : pages)
    {
        const SourceDocument* src = source(p.source);
        if (!src || p.sourcePage < 0 || p.sourcePage >= int(src->pages.size()))
        {
            continue;
        }
        PageEntry copy = p;
        copy.uid = newPageUid();
        for (Mask& m : copy.masks)
        {
            m.id = newMaskUid();
        }
        created.push_back(copy.uid);
        inserted.push_back(std::move(copy));
    }
    if (inserted.empty())
    {
        return created;
    }
    std::vector<PageEntry> before = m_pages;
    insertBefore = std::clamp(insertBefore, 0, pageCount());
    m_pages.insert(m_pages.begin() + insertBefore, inserted.begin(), inserted.end());
    commit(text, std::move(before));
    return created;
}

std::vector<PageUid> DocumentModel::insertSourcePages(SourceId sourceId, int insertBefore)
{
    std::vector<PageUid> created;
    const SourceDocument* src = source(sourceId);
    if (!src)
    {
        return created;
    }
    insertBefore = std::clamp(insertBefore, 0, pageCount());
    std::vector<PageEntry> before = m_pages;
    std::vector<PageEntry> inserted;
    for (int i = 0; i < int(src->pages.size()); ++i)
    {
        inserted.push_back(PageEntry{ newPageUid(), sourceId, i, 0, {} });
        created.push_back(inserted.back().uid);
    }
    m_pages.insert(m_pages.begin() + insertBefore, inserted.begin(), inserted.end());
    commit(tr("Insert pages"), std::move(before));
    return created;
}

MaskUid DocumentModel::addMask(PageUid uid, const QRectF& userRect)
{
    PageEntry* p = mutablePage(uid);
    const PageGeometry* g = p ? geometry(*p) : nullptr;
    if (!p || !g)
    {
        return 0;
    }
    const QRectF clipped = g->clipToVisible(userRect);
    if (clipped.isEmpty())
    {
        return 0;
    }
    std::vector<PageEntry> before = m_pages;
    p = mutablePage(uid);
    const MaskUid id = newMaskUid();
    p->masks.push_back(Mask{ id, clipped });
    commit(tr("Add redaction"), std::move(before));
    return id;
}

bool DocumentModel::setMaskRect(PageUid uid, MaskUid maskId, const QRectF& userRect)
{
    PageEntry* p = mutablePage(uid);
    const PageGeometry* g = p ? geometry(*p) : nullptr;
    if (!p || !g)
    {
        return false;
    }
    const QRectF clipped = g->clipToVisible(userRect);
    if (clipped.isEmpty())
    {
        return false;
    }
    std::vector<PageEntry> before = m_pages;
    p = mutablePage(uid);
    auto it = std::find_if(p->masks.begin(), p->masks.end(), [maskId](const Mask& m) { return m.id == maskId; });
    if (it == p->masks.end() || it->rect == clipped)
    {
        return false;
    }
    it->rect = clipped;
    commit(tr("Change redaction"), std::move(before));
    return true;
}

bool DocumentModel::removeMask(PageUid uid, MaskUid maskId)
{
    PageEntry* p = mutablePage(uid);
    if (!p)
    {
        return false;
    }
    std::vector<PageEntry> before = m_pages;
    p = mutablePage(uid);
    auto it = std::find_if(p->masks.begin(), p->masks.end(), [maskId](const Mask& m) { return m.id == maskId; });
    if (it == p->masks.end())
    {
        return false;
    }
    p->masks.erase(it);
    commit(tr("Remove redaction"), std::move(before));
    return true;
}

QString DocumentModel::undoText() const
{
    return canUndo() ? m_history[m_undoPosition - 1].text : QString();
}

QString DocumentModel::redoText() const
{
    return canRedo() ? m_history[m_undoPosition].text : QString();
}

bool DocumentModel::undo()
{
    if (!canUndo())
    {
        return false;
    }
    --m_undoPosition;
    m_pages = m_history[m_undoPosition].before;
    Q_EMIT changed();
    return true;
}

bool DocumentModel::redo()
{
    if (!canRedo())
    {
        return false;
    }
    m_pages = m_history[m_undoPosition].after;
    ++m_undoPosition;
    Q_EMIT changed();
    return true;
}

void DocumentModel::clearHistory()
{
    m_history.clear();
    m_undoPosition = 0;
}

bool DocumentModel::isModified() const
{
    return m_pages != m_savedPages;
}

void DocumentModel::markSaved()
{
    m_savedPages = m_pages;
}

} // namespace pdfninja
