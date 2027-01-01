// PDF Ninja - asynchronous page images for the interface
// SPDX-License-Identifier: MIT
#include "renderservice.h"

#include "pdfengine.h"

#include <QMetaObject>
#include <QPointer>

namespace pdfninja
{

RenderService::RenderService(QObject* parent) : QObject(parent)
{
    m_pool.setMaxThreadCount(2);
    m_cache.setMaxCost(256 * 1024 * 1024); // bytes
}

RenderService::~RenderService()
{
    ++m_generation;
    m_pool.clear();
    m_pool.waitForDone();
}

void RenderService::setSources(const std::map<SourceId, SourceDocument>& sources)
{
    for (auto it = m_contexts.begin(); it != m_contexts.end();)
    {
        if (sources.count(it->first))
        {
            ++it;
        }
        else
        {
            m_geometries.erase(it->first);
            it = m_contexts.erase(it);
        }
    }
    for (const auto& [id, source] : sources)
    {
        if (!m_contexts.count(id) && source.document)
        {
            m_contexts[id] = std::make_shared<PageDrawContext>(source.document);
            m_geometries[id] = source.pages;
        }
    }
}

void RenderService::clear()
{
    ++m_generation;
    m_pool.clear();
    m_contexts.clear();
    m_editContexts.clear();
    m_geometries.clear();
    m_cache.clear();
    m_pending.clear();
}

QImage RenderService::image(const RenderKey& key, bool highPriority, const std::shared_ptr<const EditedPage>& edited)
{
    if (const QImage* cached = m_cache.object(key))
    {
        return *cached;
    }
    if (highPriority)
    {
        std::lock_guard<std::mutex> lock(m_wantedView->mutex);
        m_wantedView->key = key;
    }
    if (m_pending.contains(key) || !m_contexts.count(key.source) || key.size.isEmpty())
    {
        return QImage();
    }
    const auto& geometries = m_geometries[key.source];
    if (key.page < 0 || key.page >= int(geometries.size()))
    {
        return QImage();
    }

    m_pending.insert(key);
    std::shared_ptr<PageDrawContext> context = m_contexts[key.source];
    if (edited)
    {
        auto& own = m_editContexts[key.edit];
        if (!own)
        {
            own = std::make_shared<PageDrawContext>(edited->document);
        }
        context = own;
        while (m_editContexts.size() > 6)
        {
            m_editContexts.erase(m_editContexts.begin());   // running jobs keep theirs
        }
    }
    const PageGeometry geometry = geometries[size_t(key.page)];
    const quint64 generation = m_generation;
    std::shared_ptr<WantedView> wanted = m_wantedView;
    QPointer<RenderService> self(this);
    m_pool.start([self, context, geometry, key, generation, highPriority, wanted, edited]()
                 {
                     bool render = true;
                     if (highPriority)
                     {
                         std::lock_guard<std::mutex> lock(wanted->mutex);
                         render = (wanted->key == key);
                     }
                     QStringList errors;
                     QImage image;
                     if (render)
                     {
                         image = context->render(key.page, geometry, key.quarter, key.size, &errors);
                     }
                     if (self)
                     {
                         QMetaObject::invokeMethod(self, [self, generation, key, image, render, edited]()
                                                   {
                                                       if (self)
                                                       {
                                                           self->finished(generation, key, image, !render, edited);
                                                       }
                                                   }, Qt::QueuedConnection);
                     }
                 },
                 highPriority ? 10 : 0);
    return QImage();
}

QImage RenderService::anyCachedImage(SourceId source, int page, int quarter, quint64 edit) const
{
    QImage best;
    const QList<RenderKey> keys = m_cache.keys();
    for (const RenderKey& k : keys)
    {
        if (k.source == source && k.page == page && k.quarter == quarter && k.edit == edit)
        {
            const QImage* img = m_cache.object(k);
            if (img && img->width() > best.width())
            {
                best = *img;
            }
        }
    }
    return best;
}

void RenderService::finished(quint64 generation, RenderKey key, QImage rendered, bool skipped,
                             std::shared_ptr<const EditedPage> edited)
{
    if (generation != m_generation)
    {
        return;
    }
    m_pending.remove(key);
    if (skipped)
    {
        // The view asked for this key again while the skipped job was waiting: schedule it now.
        bool wantedAgain = false;
        {
            std::lock_guard<std::mutex> lock(m_wantedView->mutex);
            wantedAgain = (m_wantedView->key == key);
        }
        if (wantedAgain)
        {
            this->image(key, true, edited);
        }
        return;
    }
    if (!rendered.isNull())
    {
        m_cache.insert(key, new QImage(rendered), int(std::min<qsizetype>(rendered.sizeInBytes(), INT_MAX)));
    }
    Q_EMIT imageReady(key, rendered);
}

} // namespace pdfninja
