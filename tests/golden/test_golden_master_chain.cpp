// golden_master_chain_: the stage functions up2, down2, clipRun, truePeak and the whole chain processEx of bd::master equal
// master.js on every master case with fn up2 / down2 / clip / truePeak / process of the golden manifest (tiers MS and M, see
// rules.md). process: left, right, mainL, mainR and the five meters. Worst margins are printed.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <limits>
#include <map>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/master/master.h"
#include "core/master/master_clip.h"
#include "core/master/master_dsp.h"
#include "core/master/master_limit.h"
#include "core/master/master_settings.h"
#include "support/golden.h"

namespace golden = bd::test::golden;
namespace json = bd::json;
namespace master = bd::master;

namespace {

struct Worst {
    double maxAbs = 0;
    double residualDb = -std::numeric_limits<double>::infinity();
    std::string maxAbsId, residualId;
    int cases = 0;
};

void note (Worst& w, const std::string& id, const golden::Result& r)
{
    ++w.cases;
    if (r.maxAbs >= w.maxAbs) { w.maxAbs = r.maxAbs; w.maxAbsId = id; }
    if (r.residualDb >= w.residualDb) { w.residualDb = r.residualDb; w.residualId = id; }
}

std::vector<double> load (const json::Value& files, const char* key)
{
    return golden::loadF64 (golden::goldenDir() / files.str (key));
}

master::MasterSettings settingsOf (const json::Value& js)
{
    master::MasterSettings s;
    const json::Value& f = js.obj ("filter");
    s.filter.amount = f.num ("amount");
    s.filter.slope = static_cast<int> (f.num ("slope", 12));
    s.filter.res = f.num ("res");
    s.filter.keepSub = f.boolean ("keepSub");
    const json::Value& w = js.obj ("wide");
    s.wide.amount = w.num ("amount");
    s.wide.xover = w.num ("xover", 1500);
    s.wide.monoCheck = w.boolean ("monoCheck");
    const json::Value& o = js.obj ("out");
    s.out.push = o.num ("push");
    REQUIRE (master::modeFromName (o.str ("mode"), s.out.mode));
    s.out.knee = o.num ("knee", 0.35);
    s.out.release = o.num ("release", 60);
    s.out.ceiling = o.num ("ceiling", -0.3);
    return s;
}

// One buffer: compare against the reference in `tier`, count the worst margins, assert.
void checkBuffer (const std::string& id, const char* what, const std::vector<double>& ref, const std::vector<double>& got,
                  golden::Tier tier, Worst& w)
{
    const golden::Limits lim = golden::limits (tier);
    const golden::Result r = golden::compare (ref, got, tier);
    golden::print (id + " " + what, r);
    note (w, id + " " + what, r);
    INFO ("case " << id << " " << what << ", first bad index " << r.firstBadIndex << ", n " << ref.size() << " got " << got.size());
    CHECK_FALSE (r.lengthMismatch);
    CHECK (r.maxAbs <= lim.maxAbs);
    CHECK (r.residualDb <= lim.residualDb);
    CHECK (r.pass);
}

void printWorst (const char* label, const std::map<std::string, Worst>& worst, golden::Tier tier)
{
    const golden::Limits lim = golden::limits (tier);
    for (const auto& [what, w] : worst)
        std::printf ("golden_master_chain %s %s: %d buffers, worst max abs %.3e (%s), worst residual %.2f dB (%s); limits %.0e, %.0f dB\n",
                     label, what.c_str(), w.cases, w.maxAbs, w.maxAbsId.c_str(), w.residualDb, w.residualId.c_str(), lim.maxAbs,
                     lim.residualDb);
}

int g_stageCases = 0, g_processCases = 0;

} // namespace

TEST_CASE ("golden_master_chain_stages", "[golden_master_chain]")
{
    const json::Value manifest = golden::loadManifest();
    std::map<std::string, Worst> worst;
    Worst tp;
    for (const json::Value& c : golden::cases (manifest, "master")) {
        const std::string fn = c.str ("fn"), id = c.str ("id");
        if (fn != "up2" && fn != "down2" && fn != "clip" && fn != "truePeak")
            continue;
        const json::Value& files = c.obj ("files");
        const std::vector<double> in = load (files, "in");
        INFO ("case " << id << " fn " << fn);
        if (fn == "truePeak") {
            const double ref = c.num ("value", -1);
            double got;
            if (files.has ("sub")) {
                const std::vector<double> sub = load (files, "sub");
                got = master::truePeak (in, &sub);
            } else
                got = master::truePeak (in);
            const double d = std::abs (got - ref);
            std::printf ("golden_master_chain %s truePeak js %.17g cpp %.17g diff %.3e\n", id.c_str(), ref, got, d);
            tp.cases++;
            if (d >= tp.maxAbs) { tp.maxAbs = d; tp.maxAbsId = id; }
            CHECK (d <= 1e-9 * std::max (1.0, std::abs (ref)));
        } else {
            const std::vector<double> ref = load (files, "out");
            std::vector<double> got;
            if (fn == "up2" || fn == "down2") {
                const std::string hb = c.obj ("args").str ("hb");
                REQUIRE ((hb == "HB1" || hb == "HB2"));
                const std::vector<double>& k = hb == "HB1" ? master::hb1() : master::hb2();
                got = fn == "up2" ? master::up2 (in, k) : master::down2 (in, k);
                checkBuffer (id, fn.c_str(), ref, got, golden::Tier::MS, worst[fn]);
            } else {
                const json::Value& a = c.obj ("args");
                const double k = a.num ("k");
                if (files.has ("thr")) {
                    const std::vector<double> thr = load (files, "thr");
                    REQUIRE (thr.size() == in.size());
                    got = master::clipRun (in, thr.data(), 0.0, k);
                } else
                    got = master::clipRun (in, nullptr, a.num ("thr"), k);
                checkBuffer (id, "clip", ref, got, golden::Tier::M, worst[fn]);
            }
        }
        ++g_stageCases;
    }
    std::map<std::string, Worst> ms, m;
    for (const auto& [k, w] : worst)
        (k == "clip" ? m : ms)[k] = w;
    printWorst ("stages", ms, golden::Tier::MS);
    printWorst ("stages", m, golden::Tier::M);
    std::printf ("golden_master_chain truePeak: %d cases, worst abs diff %.3e (%s)\n", tp.cases, tp.maxAbs, tp.maxAbsId.c_str());
    REQUIRE (g_stageCases >= 15);
}

TEST_CASE ("golden_master_chain_process", "[golden_master_chain]")
{
    const json::Value manifest = golden::loadManifest();
    const std::vector<json::Value> all = golden::cases (manifest, "master");
    std::map<std::string, Worst> worst;
    double worstSubGain = 0, worstGr = 0, worstClip = 0, worstPeak = 0, worstTp = 0;
    std::string idSubGain, idGr, idClip, idPeak, idTp;
    for (const json::Value& c : all) {
        if (c.str ("fn") != "process")
            continue;
        const std::string id = c.str ("id");
        INFO ("case " << id);
        const json::Value& files = c.obj ("files");
        const std::vector<double> in = load (files, "in");
        std::vector<double> sub;
        master::Ctx ctx;
        if (files.has ("sub")) {
            sub = load (files, "sub");
            REQUIRE (sub.size() == in.size());
            ctx.sub = sub.data();
        }
        ctx.loop = c.obj ("args").boolean ("loop");
        ctx.parts = true;
        const master::MasterSettings s = settingsOf (c.obj ("settings"));
        const master::Result r = master::processEx (in.data(), in.size(), s, ctx);
        const bool rNull = c.boolean ("rNull");

        const std::vector<double> refL = load (files, "left"), refR = load (files, "right");
        const std::vector<double> refML = load (files, "mainL"), refMR = load (files, "mainR");
        checkBuffer (id, "left", refL, r.left, golden::Tier::M, worst["left"]);
        if (rNull) {
            CHECK (r.right.empty());  // JS R is null or the mono check applies: the caller uses left for both
            CHECK (refR == refL);     // and the JS right equals the JS left bit for bit
        } else {
            REQUIRE (! r.right.empty());
            checkBuffer (id, "right", refR, r.right, golden::Tier::M, worst["right"]);
        }
        checkBuffer (id, "mainL", refML, r.mainL, golden::Tier::M, worst["mainL"]);
        if (s.wide.amount == 0) {
            CHECK (r.mainR.empty());
            CHECK (refMR == refML);
        } else {
            REQUIRE (! r.mainR.empty());
            checkBuffer (id, "mainR", refMR, r.mainR, golden::Tier::M, worst["mainR"]);
        }

        const json::Value& mt = c.obj ("meters");
        const double sg = std::abs (r.subGain - mt.num ("subGain")) / std::max (1e-300, std::abs (mt.num ("subGain")));
        const double gr = std::abs (r.grDb - mt.num ("grDb")), cl = std::abs (r.clipDb - mt.num ("clipDb"));
        const double pk = std::abs (r.peakDb - mt.num ("peakDb")), tpd = std::abs (r.truePeakDb - mt.num ("truePeakDb"));
        std::printf ("golden_master_chain %s meters: subGain rel %.2e, grDb %.2e, clipDb %.2e, peakDb %.2e, truePeakDb %.2e\n",
                     id.c_str(), sg, gr, cl, pk, tpd);
        if (sg >= worstSubGain) { worstSubGain = sg; idSubGain = id; }
        if (gr >= worstGr) { worstGr = gr; idGr = id; }
        if (cl >= worstClip) { worstClip = cl; idClip = id; }
        if (pk >= worstPeak) { worstPeak = pk; idPeak = id; }
        if (tpd >= worstTp) { worstTp = tpd; idTp = id; }
        CHECK (sg <= 1e-9);
        CHECK (gr <= 1e-6);
        CHECK (cl <= 1e-6);
        CHECK (pk <= 1e-6);
        CHECK (tpd <= 1e-6);
        ++g_processCases;
    }
    printWorst ("process", worst, golden::Tier::M);
    std::printf ("golden_master_chain meters worst: subGain rel %.2e (%s) / 1e-9, grDb %.2e (%s), clipDb %.2e (%s), peakDb %.2e (%s), "
                 "truePeakDb %.2e (%s) / 1e-6\n",
                 worstSubGain, idSubGain.c_str(), worstGr, idGr.c_str(), worstClip, idClip.c_str(), worstPeak, idPeak.c_str(),
                 worstTp, idTp.c_str());
    // No empty pass: >= 20 such cases (up2, down2, clip, truePeak, process) and >= 30 master cases in the manifest.
    REQUIRE (g_processCases >= 20);
    REQUIRE (all.size() >= 30);
}

TEST_CASE ("golden_master_chain_empty_and_wrapper", "[golden_master_chain]")
{
    // n == 0: master.js:356
    const master::MasterSettings s;
    const master::Result e = master::processEx (nullptr, 0, s, master::Ctx {});
    CHECK (e.left.empty());
    CHECK (e.right.empty());
    CHECK (e.subGain == 1);
    CHECK (e.peakDb == -240);
    CHECK (e.truePeakDb == -240);
    CHECK (e.grDb == 0);
    CHECK (e.clipDb == 0);
    // processLoop == processEx with loop = true
    std::vector<double> x (3000);
    for (std::size_t i = 0; i < x.size(); ++i)
        x[i] = 0.9 * std::sin (0.05 * static_cast<double> (i));
    master::Ctx l;
    l.loop = true;
    const master::Result a = master::processLoop (x.data(), x.size(), s, master::Ctx {});
    const master::Result b = master::processEx (x.data(), x.size(), s, l);
    CHECK (a.left == b.left);
    CHECK (a.grDb == b.grDb);
}

TEST_CASE ("golden_master_chain_timing", "[golden_master_chain]")
{
    // Release, best of 3, processEx on the 1200 ms 808 with its sub. Prints TIMING lines, no assertion on speed.
    const json::Value manifest = golden::loadManifest();
    std::vector<double> in, sub;
    for (const json::Value& c : golden::cases (manifest, "master"))
        if (c.str ("id") == "m_proc_allon_808_sub") {
            in = load (c.obj ("files"), "in");
            sub = load (c.obj ("files"), "sub");
        }
    REQUIRE (! in.empty());
    struct Run { const char* name; master::MasterSettings s; };
    std::vector<Run> runs (4);
    runs[0].name = "defaults";
    runs[1].name = "wide 1";
    runs[1].s.wide.amount = 1;
    runs[2].name = "clip push 0.6";
    runs[2].s.out.mode = master::MasterSettings::Mode::clip;
    runs[2].s.out.push = 0.6;
    runs[3].name = "all on";
    runs[3].s.filter.amount = 0.4;
    runs[3].s.filter.slope = 24;
    runs[3].s.filter.res = 0.3;
    runs[3].s.wide.amount = 0.7;
    runs[3].s.out.mode = master::MasterSettings::Mode::both;
    runs[3].s.out.push = 0.6;
    master::Ctx ctx;
    ctx.sub = sub.data();
    for (const Run& run : runs) {
        double best = 1e30;
        for (int i = 0; i < 3; ++i) {
            const auto t0 = std::chrono::steady_clock::now();
            const master::Result r = master::processEx (in.data(), in.size(), run.s, ctx);
            const double ms = std::chrono::duration<double, std::milli> (std::chrono::steady_clock::now() - t0).count();
            best = std::min (best, ms);
            REQUIRE (! r.left.empty());
        }
        std::printf ("TIMING processEx 1200 ms 808 + sub, %s: %.1f ms (best of 3)\n", run.name, best);
    }
}
