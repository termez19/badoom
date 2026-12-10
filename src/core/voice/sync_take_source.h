// SyncTakeSource (PLAN 4.2, W3-D): a TakeSource that renders a note on the calling thread the first time it is
// acquired and caches it per semi until the next setSpec. For the CLI and tests. NOT for the audio thread: acquire()
// may render (allocate, take seconds). Single-threaded use.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "core/sound_spec.h"
#include "core/take.h"
#include "core/take_source.h"

namespace bd {

// Renders the take of one note (semi relative to the drawn pitch) for a spec. The real one comes with W4-A.
// May return nullptr or throw: the note then stays empty.
using RenderFn = std::function<std::unique_ptr<NoteTake>(const SoundSpec&, int semi)>;

class SyncTakeSource final : public TakeSource {
public:
    explicit SyncTakeSource(RenderFn render);
    ~SyncTakeSource() override;

    SyncTakeSource(const SyncTakeSource&) = delete;
    SyncTakeSource& operator=(const SyncTakeSource&) = delete;

    // New spec: the cache is invalidated (takes still in use are kept until released).
    void setSpec(const SoundSpec& spec);
    uint64_t generation() const noexcept { return generation_; }

    // Renders on a cache miss; nullptr without a spec or when the render failed. rateCorr is always 1.
    const NoteTake* acquire(int semi, double& rateCorr) noexcept override;
    void release(const NoteTake* take) noexcept override;
    void request(int semi) noexcept override;  // no-op: acquire renders

private:
    void freeUnused() noexcept;

    RenderFn render_;
    std::optional<SoundSpec> spec_;
    uint64_t generation_ = 0;
    std::map<int, std::unique_ptr<NoteTake>> cache_;    // semi -> take of the current generation
    std::vector<std::unique_ptr<NoteTake>> retired_;    // invalidated, freed once users == 0
};

}  // namespace bd
