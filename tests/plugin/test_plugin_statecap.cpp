// B1-D: the 16 MiB limit of a state and the optional Ui row (editor size + snap switch).
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "PluginTestSupport.h"
#include "plugin/Params.h"
#include "plugin/PluginProcessor.h"
#include "plugin/StateCodec.h"

using namespace bd::test::plugin_support;
namespace st = bd::plugin::state;

namespace
{
    bd::plugin::state::Snapshot snapshotOf (bd::plugin::Processor& p)
    {
        st::Snapshot snap;
        snap.curves = p.curves();
        for (const auto& d : bd::plugin::paramDefs())
            snap.values.push_back ({ &d, getPlain (p, d.id) });
        return snap;
    }

    std::string withPadding (std::string xml, std::size_t total)
    {
        REQUIRE (xml.size() <= total);
        xml.append (total - xml.size(), ' ');   // whitespace after the root element
        return xml;
    }

    // Insert a literal Ui row after the Spec row of an encoded state.
    std::string withUiRow (const std::string& xml, const std::string& row)
    {
        const auto at = xml.find ("<P ");
        REQUIRE (at != std::string::npos);
        return xml.substr (0, at) + row + xml.substr (at);
    }
}

TEST_CASE_METHOD (PluginTestFixture, "statecap_over_limit_is_refused_and_changes_nothing")
{
    auto a = makeProcessor();
    setPlain (*a, "length", 640);
    setPlain (*a, "outCeiling", -2.5);
    auto s = a->curves();
    s.pitch = { { 0, 200, -0.4 }, { 80, 90, 0.25 }, { 300, 41, 0 } };
    a->setCurves (s.pitch, s.amp);
    const auto before = stateBytes (*a);

    auto other = makeProcessor();
    setPlain (*other, "length", 300);
    const auto otherState = stateBytes (*other);
    REQUIRE (otherState != before);

    const std::string tooBig = withPadding (otherState, st::kMaxStateBytes + 1);
    REQUIRE (tooBig.size() == st::kMaxStateBytes + 1);

    st::Snapshot snap;
    CHECK_FALSE (st::decode (tooBig.data(), tooBig.size(), snap));

    loadBytes (*a, tooBig);
    CHECK (stateBytes (*a) == before);
    CHECK (getPlain (*a, "length") == 640);
}

TEST_CASE_METHOD (PluginTestFixture, "statecap_exactly_at_limit_still_loads")
{
    auto a = makeProcessor();
    setPlain (*a, "length", 300);
    const auto good = stateBytes (*a);

    const std::string atLimit = withPadding (good, st::kMaxStateBytes);
    REQUIRE (atLimit.size() == st::kMaxStateBytes);

    st::Snapshot snap;
    CHECK (st::decode (atLimit.data(), atLimit.size(), snap));

    auto b = makeProcessor();
    setPlain (*b, "length", 900);
    loadBytes (*b, atLimit);
    CHECK (getPlain (*b, "length") == 300);
}

TEST_CASE_METHOD (PluginTestFixture, "statecap_ui_round_trip")
{
    auto p = makeProcessor();
    auto snap = snapshotOf (*p);
    snap.ui = { true, 1600, 1000, true };

    const auto bytes = st::encode (snap);
    CHECK (bytes.find ("<Ui w=\"1600\" h=\"1000\" snap=\"1\"/>") != std::string::npos);
    CHECK (bytes.find ("<Ui") > bytes.find ("<Spec"));
    CHECK (bytes.find ("<Ui") < bytes.find ("<P "));

    st::Snapshot back;
    REQUIRE (st::decode (bytes.data(), bytes.size(), back));
    CHECK (back.ui.has);
    CHECK (back.ui.w == 1600);
    CHECK (back.ui.h == 1000);
    CHECK (back.ui.snap);
    CHECK (st::encode (back) == bytes);

    snap.ui.snap = false;
    const auto off = st::encode (snap);
    CHECK (off.find ("snap=\"0\"") != std::string::npos);
    st::Snapshot back2;
    REQUIRE (st::decode (off.data(), off.size(), back2));
    CHECK (back2.ui.has);
    CHECK_FALSE (back2.ui.snap);
}

TEST_CASE_METHOD (PluginTestFixture, "statecap_state_without_ui_is_byte_identical")
{
    auto p = makeProcessor();
    setPlain (*p, "length", 555);
    auto snap = snapshotOf (*p);

    snap.ui = { false, 1600, 1000, true };   // values are ignored while has is false
    const auto without = st::encode (snap);
    CHECK (without.find ("<Ui") == std::string::npos);
    CHECK (without == stateBytes (*p));       // the processor writes no Ui row
    CHECK (without.rfind ("<Badoom version=\"4\"><Spec json=", 0) == 0);   // StateCodec kVersion 4 since W3-A (PLAN v3.1 C4)

    st::Snapshot back;
    REQUIRE (st::decode (without.data(), without.size(), back));
    CHECK_FALSE (back.ui.has);
    CHECK (st::encode (back) == without);
}

TEST_CASE_METHOD (PluginTestFixture, "statecap_bad_ui_values_drop_ui_but_load_the_rest")
{
    auto src = makeProcessor();
    setPlain (*src, "length", 420);
    const auto base = stateBytes (*src);

    const char* rows[] = {
        "<Ui w=\"959\" h=\"800\" snap=\"1\"/>",
        "<Ui w=\"2561\" h=\"800\" snap=\"1\"/>",
        "<Ui w=\"1280\" h=\"599\" snap=\"1\"/>",
        "<Ui w=\"1280\" h=\"1793\" snap=\"1\"/>",   // kUiMaxH is 1792 (896 x 2) since the 1280x896 frame
        "<Ui w=\"0\" h=\"0\" snap=\"1\"/>",
        "<Ui w=\"-5\" h=\"800\" snap=\"1\"/>",
        "<Ui w=\"abc\" h=\"800\" snap=\"1\"/>",
        "<Ui h=\"800\" snap=\"1\"/>",
        "<Ui w=\"1280\" snap=\"1\"/>",
        "<Ui/>",
    };
    for (const char* row : rows)
    {
        INFO (row);
        const auto xml = withUiRow (base, row);
        st::Snapshot snap;
        REQUIRE (st::decode (xml.data(), xml.size(), snap));
        CHECK_FALSE (snap.ui.has);

        auto dst = makeProcessor();
        setPlain (*dst, "length", 900);
        loadBytes (*dst, xml);
        CHECK (getPlain (*dst, "length") == 420);
    }

    // the limits themselves are inside
    for (const char* row : { "<Ui w=\"960\" h=\"600\" snap=\"0\"/>", "<Ui w=\"2560\" h=\"1600\" snap=\"1\"/>" })
    {
        INFO (row);
        const auto xml = withUiRow (base, row);
        st::Snapshot snap;
        REQUIRE (st::decode (xml.data(), xml.size(), snap));
        CHECK (snap.ui.has);
    }
}
