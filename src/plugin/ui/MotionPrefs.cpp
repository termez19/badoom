#include "plugin/ui/MotionPrefs.h"

#include <atomic>
#include <chrono>
#include <cstdint>

#if defined(__APPLE__)
 #include <CoreFoundation/CoreFoundation.h>
#endif

namespace bd::plugin::ui
{
namespace
{
    constexpr std::int64_t kReadEveryNs = 1'000'000'000;   // one second

    // 0 = follow the system, 1 = forced off, 2 = forced on.
    std::atomic<int> forced { 0 };
    std::atomic<bool> cached { false };
    std::atomic<bool> haveCache { false };
    std::atomic<std::int64_t> lastReadNs { 0 };
    std::atomic<int> reads { 0 };

    std::int64_t nowNs() noexcept
    {
        return std::chrono::duration_cast<std::chrono::nanoseconds> (
                   std::chrono::steady_clock::now().time_since_epoch()).count();
    }

    bool readSystem() noexcept
    {
        reads.fetch_add (1, std::memory_order_relaxed);
#if defined(__APPLE__)
        bool on = false;
        if (CFPropertyListRef v = CFPreferencesCopyAppValue (CFSTR ("reduceMotion"), CFSTR ("com.apple.universalaccess")))
        {
            if (CFGetTypeID (v) == CFBooleanGetTypeID())
                on = CFBooleanGetValue (static_cast<CFBooleanRef> (v));
            else if (CFGetTypeID (v) == CFNumberGetTypeID())
            {
                int n = 0;
                if (CFNumberGetValue (static_cast<CFNumberRef> (v), kCFNumberIntType, &n))
                    on = n != 0;
            }
            CFRelease (v);
        }
        return on;
#else
        return false;
#endif
    }
}

bool motionReduced() noexcept
{
    const int f = forced.load (std::memory_order_relaxed);
    if (f != 0)
        return f == 2;

    const auto now = nowNs();
    if (! haveCache.load (std::memory_order_acquire) || now - lastReadNs.load (std::memory_order_relaxed) >= kReadEveryNs)
    {
        cached.store (readSystem(), std::memory_order_relaxed);
        lastReadNs.store (now, std::memory_order_relaxed);
        haveCache.store (true, std::memory_order_release);
    }
    return cached.load (std::memory_order_relaxed);
}

void setMotionReducedForTest (std::optional<bool> v) noexcept
{
    forced.store (v.has_value() ? (*v ? 2 : 1) : 0, std::memory_order_relaxed);
}

int motionPrefsReadsForTest() noexcept
{
    return reads.load (std::memory_order_relaxed);
}

} // namespace bd::plugin::ui
