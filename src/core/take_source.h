// TakeSource (PLAN 4.2): where the voice gets takes from. Header only.
#pragma once

#include "core/take.h"

namespace bd {

class TakeSource {
public:
    virtual ~TakeSource() = default;

    // Audio thread, wait-free. nullptr = nothing yet. rateCorr = 2^((semi - take->semi) / 12) for a fallback take
    // (a different note than asked for), else 1. A take returned here stays valid until release().
    virtual const NoteTake* acquire(int semi, double& rateCorr) noexcept = 0;
    virtual void release(const NoteTake*) noexcept = 0;
    // Hint: render this note soon.
    virtual void request(int semi) noexcept = 0;
};

}  // namespace bd
