// PDF Ninja - asynchronous page images for the interface (thumbnails and the page view)
// SPDX-License-Identifier: MIT
#pragma once

#include "documentmodel.h"

#include <QCache>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QSet>
#include <QThreadPool>

#include <memory>
#include <mutex>

namespace pdfninja
{

class PageDrawContext;

struct RenderKey
{
    SourceId source = -1;
    int page = -1;
    int quarter = 0;
    QSize size;
    quint64 edit = 0;   ///< EditedPage::id; 0: the page as in the source

    bool operator==(const RenderKey& o) const
    {
        return source == o.source && page == o.page && quarter == o.quarter && size == o.size && edit == o.edit;
    }
};

inline size_t qHash(const RenderKey& k, size_t seed = 0)
{
    return ::qHash(k.source, seed) ^ ::qHash(k.page, seed << 1) ^ ::qHash(k.quarter, seed << 2) ^
           ::qHash(k.size.width(), seed << 3) ^ ::qHash(k.size.height(), seed << 4) ^ ::qHash(k.edit, seed << 5);
}

/// Renders page images on worker threads. Visible pages are requested first; at most two pages are rendered at
/// the same time; finished images stay in a size limited cache. Nothing is written to disk.
class RenderService : public QObject
{
    Q_OBJECT

public:
    explicit RenderService(QObject* parent = nullptr);
    ~RenderService() override;

    /// Makes the sources of the model known. Contexts of sources that are no longer used are released.
    void setSources(const std::map<SourceId, SourceDocument>& sources);
    /// Removes everything (document closed). Running jobs finish, their results are dropped.
    void clear();

    /// Returns the image if it is cached; otherwise schedules it (once) and returns a null image.
    /// \p edited is the edited page of RenderKey::edit (null when that is 0).
    QImage image(const RenderKey& key, bool highPriority, const std::shared_ptr<const EditedPage>& edited = nullptr);
    /// The best cached image of a page in any size (used as a placeholder while a sharp one is rendered).
    QImage anyCachedImage(SourceId source, int page, int quarter, quint64 edit = 0) const;

Q_SIGNALS:
    /// The image is delivered also when it is too large for the cache.
    void imageReady(const pdfninja::RenderKey& key, const QImage& image);

private:
    void finished(quint64 generation, RenderKey key, QImage image, bool skipped, std::shared_ptr<const EditedPage> edited);

    QThreadPool m_pool;
    std::map<SourceId, std::shared_ptr<PageDrawContext>> m_contexts;
    std::map<SourceId, std::vector<PageGeometry>> m_geometries;
    std::map<quint64, std::shared_ptr<PageDrawContext>> m_editContexts;   ///< the newest few edits
    QCache<RenderKey, QImage> m_cache;
    QSet<RenderKey> m_pending;
    quint64 m_generation = 1;
    /// The image the page view wants now. View requests for other keys that have not started yet are skipped, so
    /// fast zooming does not queue many large renderings; asking again for a pending key makes it wanted again.
    struct WantedView
    {
        std::mutex mutex;
        RenderKey key;
    };
    std::shared_ptr<WantedView> m_wantedView = std::make_shared<WantedView>();
};

} // namespace pdfninja
