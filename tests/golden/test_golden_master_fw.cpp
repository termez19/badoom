// golden_master_fw_: the FILTER and WIDE stages of bd::master (filterRun, wideSide) equal master.js (_filter, _side) on every
// master case with fn filter or side of the golden manifest (tier MS: max abs 1e-9, residual -160 dB). The other master
// functions (up2, down2, clip, truePeak, process) are tested by W3-A.
#include <catch2/catch_test_macros.hpp>

#include <algorithm>
#include <cstdio>
#include <limits>
#include <map>
#include <string>
#include <vector>

#include "core/json.h"
#include "core/master/master_dsp.h"
#include "core/master/master_settings.h"
#include "support/golden.h"

namespace golden = bd::test::golden;
namespace json = bd::json;

namespace {

struct Worst {
    double maxAbs = 0;
    double residualDb = -std::numeric_limits<double>::infinity();
    std::string maxAbsId, residualId;
    int cases = 0;
};

void note(Worst& w, const std::string& id, const golden::Result& r) {
    ++w.cases;
    if (r.maxAbs >= w.maxAbs) { w.maxAbs = r.maxAbs; w.maxAbsId = id; }
    if (r.residualDb >= w.residualDb) { w.residualDb = r.residualDb; w.residualId = id; }
}

}  // namespace

TEST_CASE("golden_master_fw_filter_and_side", "[golden_master_fw]") {
    const json::Value manifest = golden::loadManifest();
    const std::vector<json::Value> cases = golden::cases(manifest, "master");
    const golden::Limits lim = golden::limits(golden::Tier::MS);

    std::map<std::string, Worst> worst;
    int tested = 0;
    for (const json::Value& c : cases) {
        const std::string fn = c.str("fn");
        if (fn != "filter" && fn != "side") continue;
        const std::string id = c.str("id");
        {
            INFO("case " << id << " fn " << fn);
            const json::Value& files = c.obj("files");
            const std::vector<double> in = golden::loadF64(golden::goldenDir() / files.str("in"));
            const std::vector<double> ref = golden::loadF64(golden::goldenDir() / files.str("out"));
            CHECK(static_cast<double>(in.size()) == c.num("n", -1));

            std::vector<double> got;
            if (fn == "filter") {
                const json::Value& f = c.obj("settings").obj("filter");
                bd::master::MasterSettings::Filter fs;
                fs.amount = f.num("amount");
                fs.slope = static_cast<int>(f.num("slope", 12));
                fs.res = f.num("res");
                fs.keepSub = f.boolean("keepSub");
                got = bd::master::filterRun(in, fs);
            } else {
                const json::Value& a = c.obj("args");
                got = bd::master::wideSide(in, a.num("amount"), a.num("xover"), a.boolean("fade"));
            }

            const golden::Result r = golden::compare(ref, got, golden::Tier::MS);
            golden::print(id, r);
            note(worst[fn], id, r);
            ++tested;
            INFO("first bad index " << r.firstBadIndex << ", n " << ref.size());
            CHECK_FALSE(r.lengthMismatch);
            CHECK(r.maxAbs <= lim.maxAbs);
            CHECK(r.residualDb <= lim.residualDb);
            CHECK(r.pass);
        }
    }
    // No empty pass: the manifest must hold enough filter and side cases.
    REQUIRE(tested >= 10);
    for (const auto& [fn, w] : worst) {
        std::printf("golden_master_fw %s: %d cases, worst max abs %.3e (%s), worst residual %.2f dB (%s); limits %.0e, %.0f dB\n",
                    fn.c_str(), w.cases, w.maxAbs, w.maxAbsId.c_str(), w.residualDb, w.residualId.c_str(), lim.maxAbs,
                    lim.residualDb);
        INFO("worst " << fn << " max abs " << w.maxAbs << " (" << w.maxAbsId << ") residual " << w.residualDb << " dB ("
                      << w.residualId << ")");
        CHECK(w.maxAbs <= lim.maxAbs);
    }
}
