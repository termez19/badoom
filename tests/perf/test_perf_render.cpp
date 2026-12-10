// Hidden perf case (tag [.perf]): CPU time (process, user+sys) of a note render and a hash of its output bits.
// Run: badoom_tests "perf_render_cpu". Prints CPU ms (best of N) and the FNV-1a hash of o, h, oR, hR, rel per spec.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <memory>
#include <string>
#include <vector>

#include "core/sound.h"
#include "core/sound_spec.h"
#include "core/take.h"

namespace {

double cpuMs() {
    timespec ts {};
    clock_gettime(CLOCK_PROCESS_CPUTIME_ID, &ts);
    return static_cast<double>(ts.tv_sec) * 1e3 + static_cast<double>(ts.tv_nsec) * 1e-6;
}

void hashVec(std::uint64_t& h, const std::vector<float>& v) {
    for (const float f : v) {
        std::uint32_t u = 0;
        std::memcpy(&u, &f, sizeof u);
        for (int b = 0; b < 4; ++b) {
            h ^= (u >> (8 * b)) & 0xffu;
            h *= 1099511628211ull;
        }
    }
    h ^= v.size();
    h *= 1099511628211ull;
}

bd::SoundSpec allOn() {
    bd::SoundSpec s = bd::legacy808();
    s.sub.on = true;
    s.sub.db = -3;
    s.dirt.amount = 0.6;
    s.dirt.character = bd::dirt::Character::Torn;
    s.master.filter.amount = 0.3;
    s.master.filter.res = 0.5;
    s.master.filter.slope = 24;
    s.master.wide.amount = 1;
    s.master.out.push = 0.8;
    s.master.out.mode = bd::master::MasterSettings::Mode::both;
    return s;
}

bd::SoundSpec allLayers() {
    bd::SoundSpec s = bd::factory808();
    s.layer.noise.level = 0.7;
    s.layer.noise.hold = 1500;
    s.layer.noise.decay = 300;
    s.layer.hit.source = bd::SoundSpec::Layer::Hit::Source::click;
    s.layer.hit.level = 0.6;
    s.dirt.amount = 0.6;
    s.dirt.character = bd::dirt::Character::Torn;
    return s;
}

}  // namespace

TEST_CASE("perf_render_cpu", "[.perf]") {
    const char* reps = std::getenv("PERF_REPS");
    const int n = reps ? std::max(1, std::atoi(reps)) : 7;
    struct Row { const char* id; bd::SoundSpec spec; };
    const std::vector<Row> rows = {{"default_808", bd::legacy808()}, {"all_on", allOn()}, {"factory808", bd::factory808()},
                                   {"layers_click_dirt", allLayers()}};
    const char* only = std::getenv("PERF_ONLY");
    for (const Row& r : rows) {
        if (only && std::string(r.id) != only)
            continue;
        double best = 1e30;
        std::uint64_t hash = 14695981039346656037ull;
        for (int i = 0; i < n; ++i) {
            const double t0 = cpuMs();
            const std::unique_ptr<bd::NoteTake> t = bd::buildNoteTake(r.spec, 0);
            best = std::min(best, cpuMs() - t0);
            REQUIRE(t != nullptr);
            if (i == 0) {
                hashVec(hash, t->o);
                hashVec(hash, t->h);
                hashVec(hash, t->oR);
                hashVec(hash, t->hR);
                hashVec(hash, t->rel);
            }
        }
        std::printf("PERF %s cpu_ms_best_of_%d %.2f hash %016llx\n", r.id, n, best, static_cast<unsigned long long>(hash));
    }
}
