// AsyncTakeStore and SyncTakeSource (PLAN 4.2, D8; W3-D) with a fake render: it sleeps 1-3 ms and tags the take with
// o = {semi, spec tag}, the tag being spec.length (each test spec gets its own).
#include "core/voice/sync_take_source.h"
#include "core/voice/take_store.h"

#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace {

using bd::AsyncTakeStore;
using bd::NoteTake;
using bd::SoundSpec;

struct Call {
    int semi;
    int tag;
};

struct FakeRender {
    std::mutex m;
    std::vector<Call> calls;
    std::atomic<int> blockTag{-1};  // renders of this tag wait until it changes

    bd::RenderFn fn()
    {
        return [this](const SoundSpec& spec, int semi) {
            const int tag = static_cast<int>(spec.length);
            while (blockTag.load() == tag)
                std::this_thread::sleep_for(std::chrono::milliseconds(1));
            std::this_thread::sleep_for(std::chrono::milliseconds(1 + ((semi % 3) + 3) % 3));
            {
                std::lock_guard lk(m);
                calls.push_back({semi, tag});
            }
            auto t = std::make_unique<NoteTake>();
            t->o = {static_cast<float>(semi), static_cast<float>(tag)};
            return t;
        };
    }
    std::vector<Call> snapshot()
    {
        std::lock_guard lk(m);
        return calls;
    }
    size_t count()
    {
        std::lock_guard lk(m);
        return calls.size();
    }
};

SoundSpec specTagged(int tag)
{
    SoundSpec s = bd::legacy808();
    s.length = tag;
    return s;
}

template <class Pred>
bool waitUntil(Pred pred, int timeoutMs = 30000)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(timeoutMs);
    while (!pred())
    {
        if (std::chrono::steady_clock::now() > end)
            return false;
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
    return true;
}

void sleepMs(int ms) { std::this_thread::sleep_for(std::chrono::milliseconds(ms)); }

bool allCurrent(const AsyncTakeStore& store, int lo, int hi)
{
    for (int s = lo; s <= hi; ++s)
        if (!store.hasCurrent(s))
            return false;
    return true;
}

std::vector<int> expectedWarmOrder(int lo, int hi)
{
    std::vector<int> v;
    if (lo <= 0 && 0 <= hi)
        v.push_back(0);
    for (int d = 1; d < 128; ++d)
    {
        if (d >= lo && d <= hi)
            v.push_back(d);
        if (-d >= lo && -d <= hi)
            v.push_back(-d);
    }
    return v;
}

double rc12(int d) { return std::exp2(d / 12.0); }

}  // namespace

TEST_CASE("take_store_warm_order")
{
    FakeRender fake;
    AsyncTakeStore store(fake.fn());  // warm -12..35 (MIDI 21..68)
    store.setSpec(specTagged(101));
    REQUIRE(store.generation() == 1);
    REQUIRE(waitUntil([&] { return allCurrent(store, -12, 35); }));
    sleepMs(30);  // nothing else gets rendered on its own

    const auto calls = fake.snapshot();
    const auto order = expectedWarmOrder(-12, 35);
    REQUIRE(order.size() == 48);
    REQUIRE(order[0] == 0);
    REQUIRE(order[1] == 1);
    REQUIRE(order[2] == -1);
    REQUIRE(calls.size() == order.size());
    for (size_t i = 0; i < order.size(); ++i)
    {
        CHECK(calls[i].semi == order[i]);
        CHECK(calls[i].tag == 101);
    }
    CHECK_FALSE(store.hasCurrent(-13));
    CHECK_FALSE(store.hasCurrent(36));
    CHECK(store.liveTakes() == 48);
}

TEST_CASE("take_store_requests_first_and_range")
{
    FakeRender fake;
    AsyncTakeStore store(fake.fn(), 0, 2);
    store.setSpec(specTagged(101));
    REQUIRE(waitUntil([&] { return allCurrent(store, 0, 2); }));
    const size_t mark = fake.count();

    // This thread is the only request() producer here, as the audio thread is in the plugin.
    store.setSpec(specTagged(102));
    store.request(60);
    store.request(-30);
    store.request(-34);  // no slot: ignored
    store.request(95);   // no slot: ignored
    store.request(60);   // duplicate
    REQUIRE(waitUntil([&] { return allCurrent(store, 0, 2) && store.hasCurrent(60) && store.hasCurrent(-30); }));
    sleepMs(30);

    const auto calls = fake.snapshot();
    REQUIRE(calls.size() == mark + 5);
    const int want[] = {60, -30, 0, 1, 2};
    for (size_t i = 0; i < 5; ++i)
    {
        CHECK(calls[mark + i].semi == want[i]);
        CHECK(calls[mark + i].tag == 102);
    }
    // A request for a current note renders nothing.
    store.request(60);
    store.request(0);
    sleepMs(30);
    CHECK(fake.count() == mark + 5);
    for (const Call& c : fake.snapshot())
        CHECK((c.semi >= -33 && c.semi <= 94));
}

TEST_CASE("take_store_fallback_choices")
{
    FakeRender fake;
    AsyncTakeStore store(fake.fn(), 0, 0);
    double rc = 0;

    REQUIRE(store.acquire(0, rc) == nullptr);  // nothing yet
    CHECK(rc == 1.0);

    store.setSpec(specTagged(101));
    REQUIRE(waitUntil([&] { return store.hasCurrent(0); }));
    store.request(4);
    REQUIRE(waitUntil([&] { return store.hasCurrent(4); }));

    // Exact current take; users counted.
    const NoteTake* t = store.acquire(0, rc);
    REQUIRE(t);
    CHECK(t->semi == 0);
    CHECK(rc == 1.0);
    CHECK(t->users.load() == 1);
    store.release(t);
    CHECK(t->users.load() == 0);

    struct Case {
        int semi;
        int takeSemi;  // 999 = nullptr
    };
    auto check = [&](const Case* cases, size_t n, uint64_t wantGenOfTake) {
        for (size_t i = 0; i < n; ++i)
        {
            INFO("semi " << cases[i].semi);
            const NoteTake* p = store.acquire(cases[i].semi, rc);
            if (cases[i].takeSemi == 999)
            {
                CHECK(p == nullptr);
                CHECK(rc == 1.0);
                continue;
            }
            REQUIRE(p);
            CHECK(p->semi == cases[i].takeSemi);
            CHECK(p->o[0] == static_cast<float>(cases[i].takeSemi));
            if (wantGenOfTake != 0 && p->semi == 0)
                CHECK(p->generation == wantGenOfTake);
            CHECK(std::abs(rc - rc12(cases[i].semi - cases[i].takeSemi)) < 1e-15);
            store.release(p);
        }
    };

    // Current takes at 0 and 4 (generation 1).
    const Case current[] = {
        {3, 4},     // nearest current
        {2, 0},     // tie: the lower note
        {16, 4},    // 12 semis away
        {17, 999},  // 13 away: no current, no stale
        {-12, 0},   // rateCorr 0.5
        {-13, 999},
        {-34, 999},  // no slot
        {95, 999},   // no slot
    };
    check(current, std::size(current), 1);

    // Generation 2 is blocked in the render: every take is stale.
    fake.blockTag = 102;
    store.setSpec(specTagged(102));
    REQUIRE(store.generation() == 2);
    const Case stale[] = {
        {0, 0},     // the stale take of the note itself
        {4, 4},
        {3, 4},     // nearest stale
        {1, 0},
        {16, 4},
        {17, 999},  // nearest stale is 13 away
    };
    check(stale, std::size(stale), 1);

    // Generation 2 renders 0 (warm) but not 4: a current take within 12 wins over the stale take of the note.
    fake.blockTag = -1;
    REQUIRE(waitUntil([&] { return store.hasCurrent(0); }));
    CHECK_FALSE(store.hasCurrent(4));
    const Case mixed[] = {
        {4, 0},     // current 0 beats the stale 4
        {3, 0},
        {12, 0},
        {16, 4},    // no current within 12, no stale own: nearest stale
        {17, 999},
    };
    check(mixed, std::size(mixed), 2);
}

TEST_CASE("take_store_generation_switch_and_debounce")
{
    FakeRender fake;
    AsyncTakeStore store(fake.fn(), -2, 2);
    store.setSpec(specTagged(101));
    REQUIRE(waitUntil([&] { return allCurrent(store, -2, 2); }));
    const uint64_t g1 = store.generation();
    const size_t mark = fake.count();

    for (int n = 2; n <= 6; ++n)  // well inside the 30 ms debounce
        store.setSpec(specTagged(100 + n));
    CHECK(store.generation() == g1 + 5);
    CHECK_FALSE(store.hasCurrent(0));  // stale at once
    REQUIRE(waitUntil([&] { return allCurrent(store, -2, 2); }));
    sleepMs(30);

    const auto calls = fake.snapshot();
    REQUIRE(calls.size() == mark + 5);  // one pass, only for the last spec
    for (size_t i = mark; i < calls.size(); ++i)
        CHECK(calls[i].tag == 106);
    for (int s = -2; s <= 2; ++s)
    {
        double rc = 0;
        const NoteTake* t = store.acquire(s, rc);
        REQUIRE(t);
        CHECK(t->semi == s);
        CHECK(t->o[1] == 106.0f);
        CHECK(t->generation == store.generation());
        store.release(t);
    }
    // The 5 replaced takes are reclaimed once the audio epoch moves on.
    CHECK(waitUntil([&] {
        store.tick();
        return store.liveTakes() == 5;
    }));
}

TEST_CASE("take_store_edge_notes_own_slots")
{
    FakeRender fake;
    AsyncTakeStore store(fake.fn(), 0, 0);
    store.setSpec(specTagged(101));
    store.request(-33);  // MIDI 0
    store.request(63);   // MIDI 96
    store.request(94);   // MIDI 127
    store.request(-34);  // MIDI -1: ignored, never clamped into slot 0
    store.request(95);   // MIDI 128: ignored, never clamped into slot 127
    REQUIRE(waitUntil([&] {
        return store.hasCurrent(-33) && store.hasCurrent(63) && store.hasCurrent(94) && store.hasCurrent(0);
    }));
    sleepMs(30);

    const int notes[] = {-33, 63, 94};
    const NoteTake* got[3] = {};
    for (int i = 0; i < 3; ++i)
    {
        double rc = 0;
        got[i] = store.acquire(notes[i], rc);
        REQUIRE(got[i]);
        CHECK(got[i]->semi == notes[i]);
        CHECK(got[i]->o[0] == static_cast<float>(notes[i]));
        CHECK(rc == 1.0);
    }
    CHECK(got[0] != got[1]);
    CHECK(got[1] != got[2]);
    for (const NoteTake* t : got)
        store.release(t);
    CHECK_FALSE(store.hasCurrent(-34));
    CHECK_FALSE(store.hasCurrent(95));
    for (const Call& c : fake.snapshot())
        CHECK((c.semi == 0 || c.semi == -33 || c.semi == 63 || c.semi == 94));
    CHECK(fake.count() == 4);
    CHECK(store.liveTakes() == 4);
}

TEST_CASE("take_store_reclaim_waits_for_users_and_epochs")
{
    FakeRender fake;
    std::atomic<int> deletes{0}, violations{0};
    AsyncTakeStore store(fake.fn(), 0, 0, [&](const NoteTake& t) {
        if (t.users.load() != 0)
            ++violations;
        ++deletes;
    });
    store.setSpec(specTagged(101));
    REQUIRE(waitUntil([&] { return store.hasCurrent(0); }));

    // a) A held take survives its replacement and any number of ticks.
    double rc = 0;
    const NoteTake* a = store.acquire(0, rc);
    REQUIRE(a);
    store.setSpec(specTagged(102));
    REQUIRE(waitUntil([&] { return store.hasCurrent(0); }));
    for (int i = 0; i < 5; ++i)
        store.tick();
    sleepMs(30);
    CHECK(store.liveTakes() == 2);
    CHECK(deletes == 0);
    CHECK(a->o[0] == 0.0f);
    CHECK(a->o[1] == 101.0f);

    // b) Released: freed (the epoch already moved on).
    store.release(a);
    CHECK(waitUntil([&] { return store.liveTakes() == 1; }));
    CHECK(deletes == 1);

    // c) An unused replaced take waits for two epoch ticks.
    store.setSpec(specTagged(103));
    REQUIRE(waitUntil([&] { return store.hasCurrent(0); }));
    sleepMs(30);
    CHECK(store.liveTakes() == 2);
    store.tick();
    sleepMs(30);
    CHECK(store.liveTakes() == 2);
    store.tick();
    CHECK(waitUntil([&] { return store.liveTakes() == 1; }));
    CHECK(deletes == 2);
    CHECK(violations == 0);
}

TEST_CASE("take_store_set_spec_without_tick_does_not_grow_without_bound")
{
    FakeRender fake;
    AsyncTakeStore store(fake.fn(), AsyncTakeStore::kMinSemi, AsyncTakeStore::kMaxSemi);   // warm range: every slot
    const int64_t bound = AsyncTakeStore::kSlots + 64 + 2;   // the published slots, at most 64 replaced takes, one in flight
    store.setSpec(specTagged(201));
    REQUIRE(waitUntil([&] { return allCurrent(store, AsyncTakeStore::kMinSemi, AsyncTakeStore::kMaxSemi); }));

    // The audio thread is idle (no tick): five more specs, the worker keeps up as far as the cap lets it.
    int64_t peak = 0;
    for (int tag = 202; tag <= 206; ++tag)
    {
        store.setSpec(specTagged(tag));
        for (int i = 0; i < 150; ++i)
        {
            sleepMs(4);
            peak = std::max(peak, store.liveTakes());
        }
    }
    CHECK(peak <= bound);

    // The audio thread is back: the worker finishes the newest generation and the old takes are freed.
    CHECK(waitUntil([&] {
        store.tick();
        return allCurrent(store, AsyncTakeStore::kMinSemi, AsyncTakeStore::kMaxSemi);
    }));
    CHECK(waitUntil([&] {
        store.tick();
        return store.liveTakes() == AsyncTakeStore::kSlots;
    }));
}

TEST_CASE("take_store_render_now")
{
    FakeRender fake;
    AsyncTakeStore store(fake.fn(), 0, 0);
    CHECK_FALSE(store.renderNow(0));  // no spec yet
    store.setSpec(specTagged(101));
    REQUIRE(store.renderNow(0));  // inside the debounce: the worker has not started on this spec
    CHECK(store.hasCurrent(0));
    REQUIRE(store.renderNow(7));
    CHECK(store.hasCurrent(7));
    CHECK_FALSE(store.renderNow(95));
    CHECK_FALSE(store.renderNow(-34));
    sleepMs(80);  // the worker sees 0 current and skips it
    size_t zeros = 0;
    for (const Call& c : fake.snapshot())
        zeros += c.semi == 0 ? 1u : 0u;
    CHECK(zeros == 1);
    CHECK(fake.count() == 2);
}

TEST_CASE("take_store_stress_audio_vs_set_spec")
{
    FakeRender fake;
    std::atomic<int> violations{0}, deletes{0};
    std::array<std::atomic<const NoteTake*>, 4> held{};
    AsyncTakeStore store(fake.fn(), -12, 35, [&](const NoteTake& t) {
        if (t.users.load() != 0)
            ++violations;
        for (auto& h : held)
            if (h.load() == &t)
                ++violations;
        ++deletes;
    });
    store.setSpec(specTagged(101));

    const std::vector<int> outsideWarm = {-33, -20, 36, 50, 63, 94};
    const int semis[] = {-33, 0, 63, -34, 10, 94, -20, 95, 3, 36, 300, -12, 50, 35, -200};
    const size_t nSemis = std::size(semis);
    std::atomic<bool> mainDone{false};
    std::atomic<int> bad{0};
    std::atomic<long> iterations{0};

    std::thread audio([&] {
        const NoteTake* hold[4] = {};
        long i = 0;
        for (; i < 200000 || !mainDone.load(); ++i)
        {
            const int semi = semis[static_cast<size_t>(i) % nSemis];
            const int k = static_cast<int>(i & 3);
            if (hold[k])
            {
                held[k].store(nullptr);
                store.release(hold[k]);
                hold[k] = nullptr;
            }
            double rc = 0;
            const NoteTake* t = store.acquire(semi, rc);
            if (t)
            {
                const bool valid = semi >= -33 && semi <= 94;
                if (!valid || std::abs(semi - t->semi) > 12 || t->o.size() != 2 ||
                    t->o[0] != static_cast<float>(t->semi) || std::abs(rc - rc12(semi - t->semi)) > 1e-12)
                    ++bad;
                held[k].store(t);
                hold[k] = t;
            }
            if ((i & 7) == 0)
                store.request(semi);
            if ((i & 15) == 15)
                store.tick();
            if ((i & 1023) == 0)
                std::this_thread::yield();
        }
        for (int k = 0; k < 4; ++k)
            if (hold[k])
            {
                held[k].store(nullptr);
                store.release(hold[k]);
            }
        store.tick();
        iterations = i;
    });

    for (int n = 0; n < 300; ++n)
    {
        store.setSpec(specTagged(102 + n));
        sleepMs(n % 10 == 9 ? 35 : n % 3);  // now and then past the debounce, so renders do happen
    }
    mainDone = true;
    audio.join();
    CHECK(iterations.load() >= 200000);
    CHECK(bad == 0);

    // The audio thread is gone; this thread is the request producer now.
    for (int s : outsideWarm)
        store.request(s);
    const int64_t want = 48 + static_cast<int64_t>(outsideWarm.size());
    const bool settled = waitUntil([&] {
        store.tick();
        if (!allCurrent(store, -12, 35))
            return false;
        for (int s : outsideWarm)
            if (!store.hasCurrent(s))
                return false;
        return store.liveTakes() == want;
    });
    CHECK(settled);
    CHECK(store.liveTakes() == want);
    CHECK(violations == 0);
    CHECK(deletes > 0);
    for (const Call& c : fake.snapshot())
        CHECK((c.semi >= -33 && c.semi <= 94));
}

TEST_CASE("take_store_sync_source")
{
    FakeRender fake;
    bd::SyncTakeSource src(fake.fn());
    double rc = 0;
    CHECK(src.acquire(3, rc) == nullptr);  // no spec
    src.setSpec(specTagged(101));
    CHECK(src.generation() == 1);

    const NoteTake* a = src.acquire(3, rc);
    REQUIRE(a);
    CHECK(rc == 1.0);
    CHECK(a->semi == 3);
    CHECK(a->generation == 1);
    const NoteTake* b = src.acquire(3, rc);
    CHECK(b == a);  // cached
    CHECK(fake.count() == 1);
    CHECK(a->users.load() == 2);
    src.release(b);

    // Invalidated by setSpec; a take still held stays valid until released.
    src.setSpec(specTagged(102));
    CHECK(a->o[1] == 101.0f);
    const NoteTake* c = src.acquire(3, rc);
    REQUIRE(c);
    CHECK(c->o[1] == 102.0f);
    CHECK(c->generation == 2);
    CHECK(fake.count() == 2);
    src.release(a);
    src.release(c);
    src.request(5);  // no-op
    CHECK(fake.count() == 2);
}

// C15: an idle worker polls every 10 ms (not every 2 ms), a busy one every 2 ms.
TEST_CASE("take_store_idle_wakeups")
{
    FakeRender fake;
    AsyncTakeStore store(fake.fn(), 0, 2);
    store.setSpec(specTagged(201));
    REQUIRE(waitUntil([&] { return allCurrent(store, 0, 2); }));
    sleepMs(1200);  // the busy window (1000 ms) is over
    const uint64_t w0 = store.workerWakeups();
    sleepMs(1000);
    const uint64_t woke = store.workerWakeups() - w0;
    INFO("wakeups in 1 s of idle: " << woke);
    CHECK(woke <= 110);
    CHECK(woke >= 20);  // it still polls (the audio thread never wakes it)
}

// C15: a request after a long idle is served at most kBusyPoll..kIdlePoll later than before (+10 ms).
TEST_CASE("take_store_request_after_idle_latency")
{
    FakeRender fake;
    AsyncTakeStore store(fake.fn(), 0, 0);
    store.setSpec(specTagged(202));
    REQUIRE(waitUntil([&] { return store.hasCurrent(0); }));
    sleepMs(1300);

    using Clock = std::chrono::steady_clock;
    int64_t worstUs = 0;
    for (int i = 0; i < 5; ++i)
    {
        const int semi = 20 + i;
        const auto t0 = Clock::now();
        store.request(semi);
        REQUIRE(waitUntil([&] { return store.hasCurrent(semi); }, 2000));
        worstUs = std::max<int64_t>(
            worstUs, std::chrono::duration_cast<std::chrono::microseconds>(Clock::now() - t0).count());
        sleepMs(1200);  // idle again
    }
    INFO("worst request latency after idle, us: " << worstUs);
    // before: <= 2 ms poll + render (1-3 ms); now: <= 10 ms poll + render + 1 ms test poll; the rest is CI jitter.
    CHECK(worstUs <= (2 + 3 + 10 + 1) * 1000 + 40000);
}
