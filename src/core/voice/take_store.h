// AsyncTakeStore (PLAN 4.2 and D8, W3-D): the TakeSource of the plugin. One worker thread renders the takes of the
// notes in the background; the audio thread gets them wait-free.
//
// Threads:
//  - audio thread (one): acquire, release, request, tick. Wait-free: atomics and a fixed loop only, no allocation, lock,
//    syscall or IO. tick() must be called at the end of every audio block (it drives reclamation, see below).
//  - any non-audio thread: setSpec, renderNow, generation, hasCurrent, liveTakes.
//  - the worker: renders, publishes, reclaims.
//
// Slots: std::atomic<NoteTake*> slots[128], index = MIDI note = semi + 33 (D1: all notes 0..127 play). A semi outside
// -33..94 has no slot: acquire returns nullptr and request is ignored.
//
// Generations: every setSpec starts a new generation at once (takes of older ones become stale); the worker waits until
// no setSpec came for 30 ms (debounce), then renders in this order: notes requested by the audio thread (in request
// order), then semi 0, +1, -1, +2, -2 ... inside the warm range [warmLo, warmHi]; other notes only on request.
//
// Reclamation: a replaced take goes to a retire list together with the audio epoch at that moment; the worker deletes it
// once users == 0 and the epoch has advanced at least twice since (so no audio block that could have read the old
// pointer is still running).
#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <thread>
#include <vector>

#include "core/sound_spec.h"
#include "core/take.h"
#include "core/take_source.h"
#include "core/voice/sync_take_source.h"  // RenderFn

namespace bd {

class AsyncTakeStore final : public TakeSource {
public:
    static constexpr int kSlots = 128;
    static constexpr int kSemiOffset = 33;  // semi = MIDI note - 33 (D1)
    static constexpr int kMinSemi = -kSemiOffset;
    static constexpr int kMaxSemi = kSlots - 1 - kSemiOffset;
    static constexpr int kFallbackRange = 12;   // semis
    static constexpr int kDebounceMs = 30;
    static constexpr int kRequestRingSize = 256;  // power of two
    // The worker renders no new take while this many replaced takes still wait to be freed. Takes are freed only as the
    // audio thread ticks, so a host that does not call processBlock must not make the memory grow without bound.
    static constexpr size_t kMaxRetired = 64;

    // Called by the worker right before a retired take is deleted (tests). Not called by the destructor. Runs under the
    // store's lock: it must not call the store.
    using DeleteHook = std::function<void(const NoteTake&)>;

    // warmLo..warmHi (semis) is clamped to -33..94. The worker starts at once and idles until the first setSpec.
    explicit AsyncTakeStore(RenderFn render, int warmLo = -12, int warmHi = 35, DeleteHook onDelete = {});
    // Stops and joins the worker, frees every take. No audio thread may use the store any more.
    ~AsyncTakeStore() override;

    AsyncTakeStore(const AsyncTakeStore&) = delete;
    AsyncTakeStore& operator=(const AsyncTakeStore&) = delete;

    // --- non-audio threads ---
    void setSpec(const SoundSpec& spec);
    // Renders semi for the latest spec on the calling thread and publishes it (prepareToPlay). false: no spec yet, semi
    // out of range or the render failed. Thread-safe with the worker.
    bool renderNow(int semi);
    uint64_t generation() const noexcept { return gen_.load(); }
    // The slot of semi holds a take of the current generation.
    bool hasCurrent(int semi) const;
    // Takes owned by the store: published plus retired and not yet deleted.
    int64_t liveTakes() const noexcept { return live_.load(); }
    // How many times the worker loop woke up (tests: idle cost, C15).
    uint64_t workerWakeups() const noexcept { return wakeups_.load(std::memory_order_relaxed); }

    // --- audio thread (wait-free) ---
    // Exact current take; else the nearest current take within +-12 semis (rateCorr = 2^((semi - take.semi)/12), the
    // lower one first on a tie); else the stale take of semi; else the nearest stale take within +-12; else nullptr.
    // The returned take has users incremented and stays valid until release().
    const NoteTake* acquire(int semi, double& rateCorr) noexcept override;
    void release(const NoteTake* take) noexcept override;
    // Ask the worker to render semi for the current generation soon. Dropped if out of range, already current or the
    // ring is full (it is a hint).
    void request(int semi) noexcept override;
    // End of an audio block.
    void tick() noexcept { epoch_.fetch_add(1); }

private:
    struct Retired {
        NoteTake* take;
        uint64_t epoch;
    };

    void workerLoop();
    // Under mu_. Publishes take if its slot is empty or holds an older generation; else deletes it. true = published.
    bool publishLocked(NoteTake* take);
    void reclaimLocked();
    bool isCurrentLocked(int idx, uint64_t gen) const;
    std::unique_ptr<NoteTake> renderSafe(const SoundSpec& spec, int semi) noexcept;

    const RenderFn render_;
    const DeleteHook onDelete_;
    std::vector<int> warmOrder_;  // semis

    // Shared with the audio thread.
    std::array<std::atomic<NoteTake*>, kSlots> slots_{};
    std::atomic<uint64_t> gen_{0};
    std::atomic<uint64_t> epoch_{0};
    std::array<int, kRequestRingSize> ring_{};
    std::atomic<uint32_t> ringHead_{0};  // written by the audio thread (producer)
    std::atomic<uint32_t> ringTail_{0};  // written by the worker (consumer)
    std::atomic<int64_t> live_{0};
    std::atomic<uint64_t> wakeups_{0};

    // Non-audio state, under mu_.
    mutable std::mutex mu_;
    std::condition_variable cv_;
    std::optional<SoundSpec> spec_;
    std::chrono::steady_clock::time_point lastChange_{};
    std::vector<Retired> retired_;
    bool stop_ = false;

    std::thread worker_;  // last: started after everything above is ready
};

}  // namespace bd
