#include "core/voice/take_store.h"

#include <algorithm>
#include <cmath>
#include <utility>

namespace bd {

namespace {
constexpr uint32_t kRingMask = AsyncTakeStore::kRequestRingSize - 1;
static_assert((AsyncTakeStore::kRequestRingSize & kRingMask) == 0, "ring size must be a power of two");
// The audio thread never wakes the worker (no syscall), so the worker polls: often while there was work or a request
// lately, rarely when idle (C15). The worst extra delay of a cold request after a long idle is kIdlePoll - kBusyPoll.
constexpr auto kBusyPoll = std::chrono::milliseconds(2);
constexpr auto kIdlePoll = std::chrono::milliseconds(10);
constexpr auto kBusyWindow = std::chrono::milliseconds(1000);
}  // namespace

AsyncTakeStore::AsyncTakeStore(RenderFn render, int warmLo, int warmHi, DeleteHook onDelete)
    : render_(std::move(render)), onDelete_(std::move(onDelete))
{
    const int lo = std::clamp(warmLo, kMinSemi, kMaxSemi);
    const int hi = std::clamp(warmHi, kMinSemi, kMaxSemi);
    // 0, +1, -1, +2, -2 ... inside [lo, hi]
    if (lo <= 0 && 0 <= hi)
        warmOrder_.push_back(0);
    for (int d = 1; d < kSlots; ++d)
    {
        if (d >= lo && d <= hi)
            warmOrder_.push_back(d);
        if (-d >= lo && -d <= hi)
            warmOrder_.push_back(-d);
    }
    worker_ = std::thread([this] { workerLoop(); });
}

AsyncTakeStore::~AsyncTakeStore()
{
    {
        std::lock_guard lk(mu_);
        stop_ = true;
    }
    cv_.notify_all();
    if (worker_.joinable())
        worker_.join();
    for (auto& s : slots_)
        delete s.exchange(nullptr);
    for (const Retired& r : retired_)
        delete r.take;
    retired_.clear();
}

void AsyncTakeStore::setSpec(const SoundSpec& spec)
{
    {
        std::lock_guard lk(mu_);
        spec_ = spec;
        lastChange_ = std::chrono::steady_clock::now();
        gen_.fetch_add(1);  // under mu_: renderNow reads spec and generation as a pair
    }
    cv_.notify_all();
}

bool AsyncTakeStore::renderNow(int semi)
{
    if (semi < kMinSemi || semi > kMaxSemi)
        return false;
    std::optional<SoundSpec> spec;
    uint64_t g = 0;
    {
        std::lock_guard lk(mu_);
        if (!spec_)
            return false;
        spec = spec_;
        g = gen_.load();
    }
    std::unique_ptr<NoteTake> take = renderSafe(*spec, semi);
    if (!take)
        return false;
    take->semi = semi;
    take->generation = g;
    std::lock_guard lk(mu_);
    publishLocked(take.release());
    // Published, or the slot already holds this generation or a newer one.
    return true;
}

bool AsyncTakeStore::hasCurrent(int semi) const
{
    if (semi < kMinSemi || semi > kMaxSemi)
        return false;
    std::lock_guard lk(mu_);
    return isCurrentLocked(semi + kSemiOffset, gen_.load());
}

// ---- audio thread ----------------------------------------------------------------------------------------------
// Wait-free: at most 1 + 2 * kFallbackRange atomic loads, one atomic increment, one exp2. No allocation, lock or
// syscall. All slot loads are seq_cst: together with the seq_cst exchange and epoch load on the worker this makes the
// epoch argument hold (a block that read an old pointer ends with a tick the worker must see twice).

const NoteTake* AsyncTakeStore::acquire(int semi, double& rateCorr) noexcept
{
    rateCorr = 1.0;
    if (semi < kMinSemi || semi > kMaxSemi)
        return nullptr;
    const int idx = semi + kSemiOffset;
    const uint64_t g = gen_.load();

    NoteTake* pick = slots_[idx].load();
    if (!(pick && pick->generation == g))
    {
        NoteTake* const own = pick;  // stale or empty
        NoteTake* nearestStale = nullptr;
        pick = nullptr;
        for (int d = 1; d <= kFallbackRange && !pick; ++d)
        {
            for (int j : {idx - d, idx + d})  // the lower note first on a tie
            {
                if (j < 0 || j >= kSlots)
                    continue;
                NoteTake* t = slots_[j].load();
                if (!t)
                    continue;
                if (t->generation == g)
                {
                    pick = t;
                    break;
                }
                if (!nearestStale)
                    nearestStale = t;
            }
        }
        if (!pick)
            pick = own ? own : nearestStale;
        if (!pick)
            return nullptr;
    }
    pick->users.fetch_add(1, std::memory_order_relaxed);  // published to the worker by the seq_cst tick()
    if (pick->semi != semi)
        rateCorr = std::exp2(static_cast<double>(semi - pick->semi) / 12.0);
    return pick;
}

void AsyncTakeStore::release(const NoteTake* take) noexcept
{
    if (take)  // every take is a non-const heap object of the store; const is only the audio-side view
        const_cast<NoteTake*>(take)->users.fetch_sub(1, std::memory_order_release);
}

void AsyncTakeStore::request(int semi) noexcept
{
    if (semi < kMinSemi || semi > kMaxSemi)
        return;
    const int idx = semi + kSemiOffset;
    const NoteTake* t = slots_[idx].load();
    if (t && t->generation == gen_.load())
        return;  // already current
    const uint32_t head = ringHead_.load(std::memory_order_relaxed);
    const uint32_t tail = ringTail_.load(std::memory_order_acquire);
    if (head - tail >= static_cast<uint32_t>(kRequestRingSize))
        return;  // full: a hint may be dropped
    ring_[head & kRingMask] = idx;
    ringHead_.store(head + 1, std::memory_order_release);
}

// ---- worker ----------------------------------------------------------------------------------------------------

std::unique_ptr<NoteTake> AsyncTakeStore::renderSafe(const SoundSpec& spec, int semi) noexcept
{
    if (!render_)
        return nullptr;
    try
    {
        return render_(spec, semi);
    }
    catch (...)
    {
        return nullptr;
    }
}

bool AsyncTakeStore::isCurrentLocked(int idx, uint64_t gen) const
{
    const NoteTake* t = slots_[idx].load();
    return t && t->generation == gen;
}

bool AsyncTakeStore::publishLocked(NoteTake* take)
{
    const int idx = take->semi + kSemiOffset;
    const NoteTake* cur = slots_[idx].load();
    if (cur && cur->generation >= take->generation)
    {
        delete take;  // never published: nobody can hold it
        return false;
    }
    live_.fetch_add(1);
    NoteTake* old = slots_[idx].exchange(take);
    if (old)
        retired_.push_back({old, epoch_.load()});  // the epoch is read after the exchange
    return true;
}

void AsyncTakeStore::reclaimLocked()
{
    if (retired_.empty())
        return;
    const uint64_t e = epoch_.load();  // first the epoch, then users (the users++ of a block precede its tick)
    std::erase_if(retired_, [&](const Retired& r) {
        if (e - r.epoch < 2 || r.take->users.load(std::memory_order_acquire) != 0)
            return false;
        if (onDelete_)
            onDelete_(*r.take);
        delete r.take;
        live_.fetch_sub(1);
        return true;
    });
}

void AsyncTakeStore::workerLoop()
{
    std::vector<int> queue;  // requested slot indices, in request order
    queue.reserve(kSlots);
    std::array<bool, kSlots> queued{};
    uint64_t workGen = 0;  // the generation being rendered; 0 = none yet
    std::optional<SoundSpec> workSpec;
    size_t warmPos = 0;

    using Clock = std::chrono::steady_clock;
    Clock::time_point lastActive = Clock::now();  // last render, new generation or request
    const auto poll = [&] { return Clock::now() - lastActive < kBusyWindow ? kBusyPoll : kIdlePoll; };

    std::unique_lock lk(mu_);
    while (!stop_)
    {
        wakeups_.fetch_add(1, std::memory_order_relaxed);
        // Drain the request ring (SPSC consumer).
        uint32_t tail = ringTail_.load(std::memory_order_relaxed);
        const uint32_t head = ringHead_.load(std::memory_order_acquire);
        if (tail != head)
            lastActive = Clock::now();
        for (; tail != head; ++tail)
        {
            const int idx = ring_[tail & kRingMask];
            if (!queued[idx])
            {
                queued[idx] = true;
                queue.push_back(idx);
            }
        }
        ringTail_.store(tail, std::memory_order_release);

        reclaimLocked();

        // A new generation: wait for the debounce, then take its spec.
        const uint64_t g = gen_.load();
        if (g != workGen && spec_)
        {
            lastActive = Clock::now();
            const auto due = lastChange_ + std::chrono::milliseconds(kDebounceMs);
            if (std::chrono::steady_clock::now() < due)
            {
                cv_.wait_until(lk, due);
                continue;
            }
            workSpec = spec_;
            workGen = g;
            warmPos = 0;
        }

        // Backpressure: replaced takes are freed by reclaimLocked() only after the audio thread ticked.
        if (retired_.size() >= kMaxRetired)
        {
            cv_.wait_for(lk, poll());
            continue;
        }

        // Next note: requests first, then the warm range.
        int pick = -1;
        bool fromRequest = false;
        if (workGen != 0)
        {
            while (!queue.empty() && pick < 0)
            {
                const int idx = queue.front();
                queue.erase(queue.begin());
                queued[idx] = false;
                if (!isCurrentLocked(idx, workGen))
                {
                    pick = idx;
                    fromRequest = true;
                }
            }
            while (warmPos < warmOrder_.size() && pick < 0)
            {
                const int idx = warmOrder_[warmPos++] + kSemiOffset;
                if (!isCurrentLocked(idx, workGen))
                    pick = idx;
            }
        }
        if (pick < 0)
        {
            cv_.wait_for(lk, poll());
            continue;
        }

        const int semi = pick - kSemiOffset;
        lk.unlock();
        std::unique_ptr<NoteTake> take = renderSafe(*workSpec, semi);
        lk.lock();
        lastActive = Clock::now();
        if (take)
        {
            take->semi = semi;
            take->generation = workGen;
            publishLocked(take.release());
        }
        // An explicit request overtaken by a new spec is rendered again for it.
        if (fromRequest && gen_.load() != workGen && !queued[pick])
        {
            queued[pick] = true;
            queue.push_back(pick);
        }
    }
}

}  // namespace bd
