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
    m_geometries.clear();
    m_cache.clear();
    m_pending.clear();
}

QImage RenderService::image(const RenderKey& key, bool highPriority)
{
    if (const QImage* cached = m_cache.object(key))
    {
        return *cached;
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
    const PageGeometry geometry = geometries[size_t(key.page)];
    const quint64 generation = m_generation;
    QPointer<RenderService> self(this);
    m_pool.start([self, context, geometry, key, generation]()
                 {
                     QStringList errors;
                     QImage image = context->render(key.page, geometry, key.quarter, key.size, &errors);
                     if (self)
                     {
                         QMetaObject::invokeMethod(self, [self, generation, key, image]()
                                                   {
                                                       if (self)
                                                       {
                                                           self->finished(generation, key, image);
                                                       }
                                                   }, Qt::QueuedConnection);
                     }
                 },
                 highPriority ? 10 : 0);
    return QImage();
}

QImage RenderService::anyCachedImage(SourceId source, int page, int quarter) const
{
    QImage best;
    const QList<RenderKey> keys = m_cache.keys();
    for (const RenderKey& k : keys)
    {
        if (k.source == source && k.page == page && k.quarter == quarter)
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

void RenderService::finished(quint64 generation, RenderKey key, QImage image)
{
    if (generation != m_generation)
    {
        return;
    }
    m_pending.remove(key);
    if (!image.isNull())
    {
        m_cache.insert(key, new QImage(image), int(std::min<qsizetype>(image.sizeInBytes(), INT_MAX)));
    }
    Q_EMIT imageReady(key, image);
}

} // namespace pdfninja
