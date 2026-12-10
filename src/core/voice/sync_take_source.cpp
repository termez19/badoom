#include "core/voice/sync_take_source.h"

#include <utility>

namespace bd {

SyncTakeSource::SyncTakeSource(RenderFn render) : render_(std::move(render)) {}

SyncTakeSource::~SyncTakeSource() = default;

void SyncTakeSource::setSpec(const SoundSpec& spec)
{
    spec_ = spec;
    ++generation_;
    for (auto& [semi, take] : cache_)
        retired_.push_back(std::move(take));
    cache_.clear();
    freeUnused();
}

const NoteTake* SyncTakeSource::acquire(int semi, double& rateCorr) noexcept
{
    rateCorr = 1.0;
    if (!spec_ || !render_)
        return nullptr;
    try
    {
        auto it = cache_.find(semi);
        if (it == cache_.end())
        {
            std::unique_ptr<NoteTake> take = render_(*spec_, semi);
            if (!take)
                return nullptr;
            take->semi = semi;
            take->generation = generation_;
            it = cache_.emplace(semi, std::move(take)).first;
        }
        it->second->users.fetch_add(1, std::memory_order_relaxed);
        return it->second.get();
    }
    catch (...)
    {
        return nullptr;
    }
}

void SyncTakeSource::release(const NoteTake* take) noexcept
{
    if (take)
        const_cast<NoteTake*>(take)->users.fetch_sub(1, std::memory_order_release);
}

void SyncTakeSource::request(int) noexcept {}

void SyncTakeSource::freeUnused() noexcept
{
    std::erase_if(retired_, [](const std::unique_ptr<NoteTake>& t) {
        return t->users.load(std::memory_order_acquire) == 0;
    });
}

}  // namespace bd
