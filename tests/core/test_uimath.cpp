// Tests of src/core/ui_math (bd::uimath): the pure math the native panels and glyphs draw from. Expected numbers of the
// master.js functions and of the glyph come from node running ref/js/master.js and ref/js/dirt.js; the page formulas
// (stage geometry, S:585-604) were evaluated by node as well. Tier M: 1e-6.
//   node zz_gen.mjs   (require('./ref/js/master.js'): filterResponse, sideGain, label; require('./ref/js/dirt.js'): process
//                      on the S:1432 test sine, 5 periods, points of periods 3-4 as S:1437-1441; page lines copied
//                      from synth-fine.html for the stage). The script was deleted after the numbers were pasted.
#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <set>
#include <string>
#include <vector>

#include "core/master/master_clip.h"
#include "core/master/master_dsp.h"
#include "core/ui_math.h"

namespace
{
using namespace bd;
using master::MasterSettings;
namespace um = bd::uimath;

constexpr double kTol = 1e-6;

const std::vector<double> kFreqs = { 20.0, 28.77, 41.38, 59.53, 85.63, 123.17, 177.17, 254.85, 366.6, 527.33, 758.54, 1091.12, 1569.52, 2257.68, 3247.55, 4671.44, 6719.64, 9665.86, 13903.86, 20000.0 };

struct FilterCase { const char* name; MasterSettings::Filter f; std::vector<double> db; };

std::vector<FilterCase> filterCases()
{
    return {
        { "lp12", { -0.6, 12, 0.5, false }, { 0.0036933163058127153, 0.007640540992527022, 0.01579764449800751, 0.032658468727277734, 0.06741350909454366, 0.13876643245348913, 0.2838251077162458, 0.5709088015429277, 1.0892510405456723, 1.6574108014929387, 0.2140615153841714, -5.463741442439707, -12.440860213615812, -19.285899721224897, -25.987313266555955, -32.71650257096608, -39.71331359288098, -47.44681334844923, -57.22793780738521, -75.73695425568849 } },
        { "lp24", { -0.35, 24, 0.7, false }, { 0.00009053869197975456, 0.00018736561884547507, 0.0003876729619350049, 0.0008026205586928034, 0.0016619156013617823, 0.003443707365797513, 0.007147624476402374, 0.014886024906918333, 0.03122202299533807, 0.06643983215770242, 0.1457342631552923, 0.34013197401695117, 0.8933180496060846, 2.7193471190857426, -0.32632888393342724, -16.02119563144231, -30.75034131697612, -46.43408148762384, -66.07253696411233, -103.11837329257507 } },
        { "hp12", { 0.5, 12, 0.3, false }, { -39.971073345230565, -33.62343180071376, -27.247302496545764, -20.81230051258336, -14.30802490031552, -7.865083766962783, -2.396827285403757, 0.22099125174519538, 0.5486378222320138, 0.35948328587329964, 0.1932418163509283, 0.09749577015429604, 0.04790361572540683, 0.023194035497762666, 0.011083274180242162, 0.005192290566142097, 0.0023389070745737884, 0.0009638921127267431, 0.0003131652699570606, 0.00003721027485967894 } },
        { "hp24 keepSub", { 0.8, 24, 0.8, true }, { -0.02115514432333667, -0.09022509632576857, -0.3797166074790477, -1.5211658262945535, -5.197960434123079, -13.063263434596372, -23.80918092625437, -32.22638749824152, -25.979980826195117, -12.394350764359718, 4.061379465526399, 2.690743568568443, 0.8552404753807494, 0.32864859236383814, 0.14018274852520884, 0.06217860714557762, 0.027283484040756346, 0.011103376392005482, 0.003586112768252124, 0.00042503263253244677 } },
        { "hp12 keepSub near off", { 0.03, 12, 0.0, true }, { -0.015293128338325164, -0.0431283057063846, -0.08727779907050219, -0.13868690441023682, -0.14185868010993236, -0.08006113197494258, -0.03596246597818912, -0.016561337421956014, -0.007859204664731615, -0.0037718443512618294, -0.0018165459394059594, -0.0008753821739533119, -0.000421306650281058, -0.00020202715111440226, -0.00009609621649792896, -0.00004492009923481107, -0.000020213179241898272, -0.000008325860579925946, -0.0000027043936216851115, -3.213031252020335e-7 } },
    };
}

MasterSettings withFilter (double a) { MasterSettings s; s.filter.amount = a; return s; }
MasterSettings withWide (double a) { MasterSettings s; s.wide.amount = a; return s; }
MasterSettings withPush (double p) { MasterSettings s; s.out.push = p; return s; }
} // namespace

TEST_CASE ("uimath_filter_response_matches_master_js", "[uimath]")
{
    for (const FilterCase& c : filterCases())
    {
        INFO (c.name);
        const std::vector<double> got = um::filterResponseDb (c.f, kFreqs);
        REQUIRE (got.size() == kFreqs.size());
        for (std::size_t i = 0; i < got.size(); ++i)
        {
            INFO ("freq " << kFreqs[i]);
            CHECK (std::fabs (got[i] - c.db[i]) < kTol);
        }
    }
}

TEST_CASE ("uimath_filter_response_off_is_flat_zero", "[uimath]")
{
    for (double v : um::filterResponseDb (MasterSettings::Filter {}, kFreqs))
        CHECK (v == 0.0);
}

TEST_CASE ("uimath_side_gain_matches_master_js", "[uimath]")
{
    const double pts[10][2] = { { 1500, 100 }, { 1500, 700 }, { 1500, 1500 }, { 1500, 4000 }, { 1500, 12000 },
                                { 300, 300 }, { 300, 2000 }, { 8000, 2000 }, { 8000, 8000 }, { 8000, 16000 } };
    const double want[10] = { 1.3262441134116635e-10, 0.0021997515335521064, 0.4999812158247558, 0.9996329239590463, 1.0000200155626653, 0.4999294507303198, 1.0000206044088342, 0.000007018621108083788, 0.4999916333298708, 0.9998308766465351 };
    for (int i = 0; i < 10; ++i)
    {
        INFO ("xover " << pts[i][0] << " f " << pts[i][1]);
        CHECK (std::fabs (um::sideGain (pts[i][0], pts[i][1]) - want[i]) < kTol);
    }
}

TEST_CASE ("uimath_label_strings_match_master_js", "[uimath]")
{
    using um::Stage;
    CHECK (um::labelOf (Stage::filter, withFilter (-0.6)) == "LP 728");
    CHECK (um::labelOf (Stage::filter, withFilter (0.5)) == "HP 200");
    CHECK (um::labelOf (Stage::filter, withFilter (0)) == "off");
    CHECK (um::labelOf (Stage::filter, withFilter (-0.1)) == "LP 12k");
    CHECK (um::labelOf (Stage::filter, withFilter (0.95)) == "HP 1.6k");
    CHECK (um::labelOf (Stage::filter, withFilter (-1)) == "LP 80");
    CHECK (um::labelOf (Stage::wide, withWide (0.5)) == "50%");
    CHECK (um::labelOf (Stage::wide, withWide (0)) == "mono");
    CHECK (um::labelOf (Stage::wide, withWide (0.333)) == "33%");
    CHECK (um::labelOf (Stage::wide, withWide (0.005)) == "1%");
    CHECK (um::labelOf (Stage::out, withPush (0.5)) == "+9.0 dB");
    CHECK (um::labelOf (Stage::out, withPush (0.125)) == "+2.3 dB");   // 2.25: JS toFixed takes the larger
    CHECK (um::labelOf (Stage::out, withPush (0)) == "+0.0 dB");
    CHECK (um::labelOf (Stage::out, withPush (1)) == "+18.0 dB");
    CHECK (um::labelOf (Stage::out, withPush (0.375)) == "+6.8 dB");   // 6.75
}

TEST_CASE ("uimath_to_fixed_matches_js", "[uimath]")
{
    CHECK (um::toFixed (2.25, 1) == "2.3");
    CHECK (um::toFixed (1.25, 1) == "1.3");
    CHECK (um::toFixed (0.75, 1) == "0.8");
    CHECK (um::toFixed (12.5, 0) == "13");
    CHECK (um::toFixed (0.5, 0) == "1");
    CHECK (um::toFixed (1.5, 0) == "2");
    CHECK (um::toFixed (10.05, 1) == "10.1");   // 10.05 is above the tie as a double
    CHECK (um::toFixed (-2.25, 1) == "-2.3");
    CHECK (um::toFixed (-0.04, 1) == "-0.0");
    CHECK (um::toFixed (1.45, 1) == "1.4");   // 1.45 is below the tie as a double
}

TEST_CASE ("uimath_clip_curve_hand_cases", "[uimath]")
{
    CHECK (um::clipCurve (0.5, 0.3) == 0.5);            // under 1 - k: straight
    CHECK (um::clipCurve (-0.5, 0.3) == -0.5);
    CHECK (um::clipCurve (2.0, 0.3) == 1.0);            // from 1 + k: exactly 1
    CHECK (um::clipCurve (-2.0, 0.3) == -1.0);
    CHECK (um::clipCurve (1.5, 0.0) == 1.0);            // hard corner
    CHECK (um::clipCurve (1.0, 0.5) == Catch::Approx (0.875).margin (1e-15));   // t = 1 - 0.5 = 0.5: 1 - 0.25 / (4 * 0.5)
    // the same curve as the master's clipF (algebraically)
    for (double k : { 0.1, 0.45, 0.9 })
        for (double x = -2; x <= 2; x += 0.05)
            CHECK (std::fabs (um::clipCurve (x, k) - master::clipF (x, k)) < 1e-12);
}

TEST_CASE ("uimath_clip_out_db_monotone_and_hand_cases", "[uimath]")
{
    using Mode = MasterSettings::Mode;
    for (Mode m : { Mode::clip, Mode::limit, Mode::both })
        for (double knee : { 0.0, 0.35, 1.0 })
            for (double push : { 0.0, 0.5, 1.0 })
            {
                double prev = -1e9;
                for (double inDb = -60; inDb <= 24; inDb += 0.5)
                {
                    const double out = um::clipOutDb (inDb, push, m, knee, -0.3);
                    CHECK (out >= prev - 1e-12);
                    CHECK (out <= -0.3 + 1e-9);   // never over the ceiling
                    prev = out;
                }
            }
    // limit: a plain min(u, ceiling)
    CHECK (um::clipOutDb (-12, 0, Mode::limit, 0.35, -0.3) == Catch::Approx (-12).margin (1e-9));
    CHECK (um::clipOutDb (6, 0, Mode::limit, 0.35, -0.3) == Catch::Approx (-0.3).margin (1e-9));
    CHECK (um::clipOutDb (-10, 1, Mode::limit, 0.35, -3) == Catch::Approx (-3).margin (1e-9));   // -10 + 18 = +8 -> ceiling
    CHECK (um::clipOutDb (-30, 0.5, Mode::limit, 0.35, -0.3) == Catch::Approx (-21).margin (1e-9));   // +9 dB push
    // clip, hard knee: the straight part passes, the rest is the ceiling
    CHECK (um::clipOutDb (-20, 0, Mode::clip, 0.0, -0.3) == Catch::Approx (-20).margin (1e-9));
    CHECK (um::clipOutDb (3, 0, Mode::clip, 0.0, -0.3) == Catch::Approx (-0.3).margin (1e-9));
    // clip, soft knee 1: 0.9 * knee = 0.9, below the ceiling by the bend (u/top = 0.5 is under 1 - k = 0.1? no, in the knee)
    {
        const double c = std::pow (10, -0.3 / 20), x = 0.5, k = 0.9;
        const double t = x - (1 - k), want = c * (x - t * t / (4 * k));
        CHECK (um::clipOutDb (20 * std::log10 (0.5 * c), 0, Mode::clip, 1.0, -0.3) == Catch::Approx (20 * std::log10 (want)).margin (1e-9));
    }
    // both: the clipper sits 3 dB over the ceiling, then the min with the ceiling
    CHECK (um::clipOutDb (-20, 0, Mode::both, 0.0, -0.3) == Catch::Approx (-20).margin (1e-9));
    CHECK (um::clipOutDb (0, 0, Mode::both, 0.0, -0.3) == Catch::Approx (-0.3).margin (1e-9));
}

TEST_CASE ("uimath_dirt_glyph_finite_bounded_and_differs_per_character", "[uimath]")
{
    using dirt::Character;
    std::set<std::vector<double>> seen;
    for (int ci = 0; ci < dirt::kCharacterCount; ++ci)
    {
        dirt::DirtParams p = dirt::defaults (static_cast<Character> (ci));
        p.amount = 0.7;
        const std::vector<double> g = um::dirtGlyph (p, 72);
        REQUIRE (g.size() == 73);
        for (double v : g)
        {
            CHECK (std::isfinite (v));
            CHECK (std::fabs (v) <= 0.95 + 1e-12);
            CHECK (std::fabs (v) <= 1.0);
        }
        seen.insert (g);
    }
    CHECK (seen.size() == static_cast<std::size_t> (dirt::kCharacterCount));
}

TEST_CASE ("uimath_dirt_glyph_amount_zero_is_the_clean_sine", "[uimath]")
{
    dirt::DirtParams p = dirt::defaults (dirt::Character::Torn);   // amount 0
    const std::vector<double> g = um::dirtGlyph (p, 72);
    REQUIRE (g.size() == 73);
    for (int j = 0; j <= 72; ++j)   // S:1432 and S:1439: sample i = 1744 + round (j / 72 * 1744)
    {
        const long i = 872 * 2 + std::lround (j / 72.0 * 872 * 2);
        CHECK (std::fabs (g[static_cast<std::size_t> (j)] - static_cast<double> (static_cast<float> (0.9 * std::sin (2 * 3.141592653589793 * static_cast<double> (i) / 872)))) < 1e-12);
    }
    CHECK (um::glyphScale (34) == Catch::Approx (16.0 / 0.9).margin (1e-12));
}

TEST_CASE ("uimath_dirt_glyph_matches_dirt_js", "[uimath]")
{
    struct G { const char* id; double amount; std::vector<double> y; };
    const std::vector<G> cases = {
        { "torn", 0.6, { 0.666121780872345, 0.8999999761581421, 0.8999999761581421, 0.8999999761581421, 0.8999999761581421, 0.8970445394515991, 0.8598219156265259, 0.7710415124893188, 0.8102791905403137, 0.7893959879875183, 0.7865691184997559, 0.6982385516166687, 0.6993041038513184, 0.6472586989402771, 0.5778282284736633, 0.4908081293106079, 0.38649842143058777, 0.2786308228969574, 0.006982035934925079, -0.34309035539627075, -0.6600315570831299, -0.7444098591804504, -0.8112973570823669, -0.8614277243614197, -0.8862244486808777, -0.8911909461021423, -0.8845458030700684, -0.8607328534126282, -0.8204811215400696, -0.7730495929718018, -0.7212495803833008, -0.6734885573387146, -0.630571722984314, -0.5938284397125244, -0.5617895722389221, -0.031185701489448547, 0.6572621464729309, 0.8999999761581421, 0.8999999761581421, 0.8999999761581421, 0.8999999761581421, 0.8999655842781067, 0.8972806334495544, 0.8198271989822388, 0.7310723662376404, 0.721531331539154, 0.7447144985198975, 0.7183259725570679, 0.6358815431594849, 0.5989072322845459, 0.5658133625984192, 0.5347320437431335, 0.5045211315155029, 0.47752636671066284, 0.00480492552742362, -0.6826655864715576, -0.8999999761581421, -0.8999999761581421, -0.8999999761581421, -0.8999999761581421, -0.8999999761581421, -0.8999999761581421, -0.8904801607131958, -0.8505170345306396, -0.8045908808708191, -0.7610901594161987, -0.7182623147964478, -0.6794720888137817, -0.6429230570793152, -0.6086000800132751, -0.5752086043357849, -0.03872907906770706, 0.6490594744682312 } },
        { "damn", 0.8, { 0.6106367111206055, 0.6433688402175903, 0.6751024723052979, 0.7084687948226929, 0.7412164211273193, 0.7747633457183838, 0.799261748790741, 0.7916349172592163, 0.8661354780197144, 0.8808419108390808, 0.8917273283004761, 0.8427920937538147, 0.8375985026359558, 0.7793740034103394, 0.6959022879600525, 0.588589608669281, 0.4574396014213562, 0.3195101022720337, 0.1769988089799881, -0.0390457883477211, -0.8645700216293335, -0.8996163010597229, -0.8702723979949951, -0.8504762053489685, -0.8536226749420166, -0.8553412556648254, -0.8448196649551392, -0.8210356831550598, -0.7879562973976135, -0.7539780139923096, -0.7340688705444336, -0.7610865831375122, -0.8870837688446045, -0.8999999761581421, -0.8999999761581421, 0.36782336235046387, 0.6050398945808411, 0.6414023637771606, 0.6783134341239929, 0.7145497798919678, 0.7477731704711914, 0.7687022686004639, 0.8120279312133789, 0.7885338068008423, 0.7594333291053772, 0.7790565490722656, 0.8124585151672363, 0.7981739640235901, 0.7313145995140076, 0.68891841173172, 0.6407682299613953, 0.5865882039070129, 0.5251786708831787, 0.462902694940567, 0.39908504486083984, 0.15835437178611755, -0.8999999761581421, -0.8999999761581421, -0.8999999761581421, -0.8283451795578003, -0.7525092959403992, -0.7215173244476318, -0.7087007761001587, -0.7009384632110596, -0.6950753927230835, -0.693747878074646, -0.7086586356163025, -0.7663699984550476, -0.8988125324249268, -0.8999999761581421, -0.8999999761581421, 0.3547186255455017, 0.5904551148414612 } },
        { "ember", 1.0, { 0.11456727236509323, 0.6623767018318176, 0.8062289357185364, 0.8428847193717957, 0.854213535785675, 0.8584919571876526, 0.8599177002906799, 0.8598909378051758, 0.8589973449707031, 0.8575122952461243, 0.8555527329444885, 0.8531417846679688, 0.8500388264656067, 0.84610915184021, 0.8401631116867065, 0.828933835029602, 0.7985396385192871, 0.6901806592941284, 0.2395351678133011, -0.49141573905944824, -0.8147357702255249, -0.8855718970298767, -0.8954645991325378, -0.8975654244422913, -0.8980945944786072, -0.8980986475944519, -0.8978230357170105, -0.8973358869552612, -0.8966256976127625, -0.8956220149993896, -0.8940998315811157, -0.8917046785354614, -0.8868681788444519, -0.8729091882705688, -0.8131179809570312, -0.5659607648849487, 0.12314106523990631, 0.6708755493164062, 0.8146597146987915, 0.8512517213821411, 0.8625260591506958, 0.8667022585868835, 0.8680199384689331, 0.8679603338241577, 0.8670835494995117, 0.8656269907951355, 0.8636753559112549, 0.8612578511238098, 0.8581533432006836, 0.8542287349700928, 0.8482942581176758, 0.8370830416679382, 0.8067147135734558, 0.6983871459960938, 0.24777966737747192, -0.48312661051750183, -0.8063954710960388, -0.8797652125358582, -0.8919617533683777, -0.8948428630828857, -0.8955958485603333, -0.895571768283844, -0.8951246738433838, -0.8943683505058289, -0.8933044075965881, -0.8918690085411072, -0.8897611498832703, -0.8865932822227478, -0.8804961442947388, -0.8638887405395508, -0.8033047914505005, -0.555987536907196, 0.1332823932170868 } },
    };
    for (const G& c : cases)
    {
        INFO (c.id);
        dirt::DirtParams p;
        REQUIRE (dirt::parseCharacter (c.id, p.character));
        p = dirt::defaults (p.character);
        p.amount = c.amount;
        const std::vector<double> got = um::dirtGlyph (p, 72);
        REQUIRE (got.size() == c.y.size());
        for (std::size_t j = 0; j < got.size(); ++j)
            CHECK (std::fabs (got[j] - c.y[j]) < kTol);
    }
}

TEST_CASE ("uimath_glide_axis", "[uimath]")
{
    for (double u = 0; u <= 1.0000001; u += 0.01)
        CHECK (std::fabs (um::uOfG (um::gOfU (u)) - u) < 1e-9);
    for (double g : { 0.0, 1.0, 12.0, 90.0, 250.0, 1000.0 })
        CHECK (std::fabs (um::gOfU (um::uOfG (g)) - g) < 1e-9 * (1 + g));
    CHECK (um::gOfU (0) == 0.0);
    CHECK (um::gOfU (1) == Catch::Approx (1000.0).margin (1e-9));   // 10 * (101 - 1)
    CHECK (um::gOfU (0.5) == Catch::Approx (10 * (std::sqrt (101.0) - 1)).margin (1e-9));   // about 90 ms in the middle

    CHECK (um::gRound (99.4) == 99);
    CHECK (um::gRound (12.5) == 13);                // Math.round: half up
    CHECK (um::gRound (100) == 100);
    CHECK (um::gRound (102.4) == 100);              // 5 ms steps from 100
    CHECK (um::gRound (102.5) == 105);
    CHECK (um::gRound (297) == 295);
    CHECK (um::gRound (300) == 300);                // 10 ms steps from 300
    CHECK (um::gRound (304) == 300);
    CHECK (um::gRound (305) == 310);
    CHECK (um::gRound (999) == 1000);
}

TEST_CASE ("uimath_filter_axis_inverse", "[uimath]")
{
    for (bool lp : { true, false })
        for (double a = 0.01; a <= 1.0000001; a += 0.01)
        {
            const double amount = lp ? -a : a;
            const double hz = um::hzOf (lp, amount);
            CHECK (std::fabs (um::fAmtOf (lp, hz) - amount) < 1e-9);
            CHECK (hz == Catch::Approx (master::cutoff (amount).hz).epsilon (1e-12));
        }
    CHECK (um::fAmtOf (true, 20000) == 0.0);
    CHECK (! std::signbit (um::fAmtOf (true, 20000)));   // the page's "+ 0": never -0
    CHECK (um::fAmtOf (false, 20) == 0.0);
    CHECK (um::fAmtOf (true, 80) == Catch::Approx (-1).margin (1e-12));
    CHECK (um::fAmtOf (false, 2000) == Catch::Approx (1).margin (1e-12));
    CHECK (um::fAmtOf (true, 5) == -1.0);           // clamped
    CHECK (um::fAmtOf (false, 99999) == 1.0);
    CHECK (um::hzOf (true, 0) == 20000.0);
    CHECK (um::hzOf (false, 0) == 20.0);
}

TEST_CASE ("uimath_stage_geom_matches_page_formulas", "[uimath]")
{
    um::StageGeom g;
    g.setBounds (1240, 644);
    g.setLengthMs (1200);   // V = 1200 / 0.9
    CHECK (g.W == 1240);
    CHECK (g.H == 644);
    CHECK (g.PR == 1176);
    CHECK (g.PT == 36);
    CHECK (g.PB == 618);
    CHECK (g.WB == 588);
    CHECK (g.ST == 618);
    CHECK (g.V == Catch::Approx (1333.3333333333333).margin (1e-9));
    CHECK (g.xOf (0) == Catch::Approx (20).margin (1e-9));
    CHECK (g.xOf (300) == Catch::Approx (280.1).margin (1e-9));
    CHECK (g.xOf (g.V) == Catch::Approx (1176).margin (1e-9));
    CHECK (g.tOf (600) == Catch::Approx (668.9734717416378).margin (1e-9));
    CHECK (g.zeroY() == Catch::Approx (312).margin (1e-9));
    CHECK (g.ampPx() == Catch::Approx (268).margin (1e-9));
    CHECK (g.yOfG (0.5) == Catch::Approx (178).margin (1e-9));
    CHECK (g.yOfG (-1) == Catch::Approx (580).margin (1e-9));
    CHECK (g.FT == Catch::Approx (320).margin (1e-9));
    CHECK (g.FB == Catch::Approx (584).margin (1e-9));
    CHECK (g.yOfF (55) == Catch::Approx (584 - 264 * std::log (2.75) / std::log (100.0)).margin (1e-9));
    CHECK (g.yOfF (20) == Catch::Approx (584).margin (1e-9));
    CHECK (g.yOfF (5000) == Catch::Approx (320).margin (1e-9));
    CHECK (g.fOfY (500) == Catch::Approx (20 * std::exp (std::log (100.0) * 84.0 / 264.0)).margin (1e-9));
    CHECK (g.fOfY (0) == Catch::Approx (2000.000000000001).margin (1e-9));
    CHECK (g.gridStepMs() == 100);
    CHECK (g.pxPerMs() == Catch::Approx (0.8670000000000001).margin (1e-9));
    CHECK (um::StageGeom::outGain() == Catch::Approx (std::pow (10, -1.2 / 20)).margin (1e-15));

    um::StageGeom s;   // the minimum size
    s.setBounds (100.9, 50);
    CHECK (s.W == 300);
    CHECK (s.H == 200);
    CHECK (s.PR == 236);
    CHECK (s.PB == 174);
    CHECK (s.WB == 144);
    CHECK (s.ST == 174);
    um::StageGeom f;   // floor of a fractional size
    f.setBounds (1240.9, 644.9);
    CHECK (f.W == 1240);
    CHECK (f.H == 644);
}

TEST_CASE ("uimath_stage_geom_inverses_and_grid", "[uimath]")
{
    um::StageGeom g;
    g.setBounds (1240, 644);
    g.setLengthMs (800);
    for (double x = 20; x <= 1176; x += 17.3)
        CHECK (std::fabs (g.xOf (g.tOf (x)) - x) < 1e-9);
    for (double t = 0; t <= 900; t += 33.3)
        CHECK (std::fabs (g.tOf (g.xOf (t)) - t) < 1e-9);
    for (double f = 20; f <= 2000; f *= 1.07)
        CHECK (std::fabs (g.fOfY (g.yOfF (f)) - f) < 1e-9 * f);
    for (double y = g.FT; y <= g.FB; y += 7.7)
        CHECK (std::fabs (g.yOfF (g.fOfY (y)) - y) < 1e-9);
    for (double gain = -1; gain <= 1; gain += 0.1)
        CHECK (std::fabs (g.gOfY (g.yOfG (gain)) - gain) < 1e-12);
    CHECK (g.yOfF (5) == g.yOfF (20));   // clamped to the strip
    CHECK (g.yOfF (99999) == g.yOfF (2000));
    CHECK (g.yOfF (20) == g.FB);
    CHECK (g.yOfF (2000) == g.FT);

    // grid: the first step of 5, 10, 20, 50, 100, 200, 500, 1000 ms that is at least 80 px wide
    um::StageGeom w = g;
    w.setViewMs (100);     // 1156 / 100 = 11.56 px per ms: 5 * 11.56 = 57.8 < 80, 10 -> 115.6
    CHECK (w.gridStepMs() == 10);
    w.setViewMs (1000000);
    CHECK (w.gridStepMs() == 1000);
    w.setViewMs (1156);    // exactly 1 px per ms: 50 ms is < 80, 100 is the first
    CHECK (w.gridStepMs() == 100);
}

TEST_CASE ("uimath_toph_geometry_matches_mockup_v10", "[uimath]")
{
    um::StageGeom g;
    g.setBounds (1240, 394);   // VISUAL.md:1518-1524, toph / low
    g.setLengthMs (1200);
    CHECK (g.W == 1240);
    CHECK (g.H == 394);
    CHECK (g.PL == 20);
    CHECK (g.PR == 1176);
    CHECK (g.PT == 36);
    CHECK (g.WB == 338);
    CHECK (g.zeroY() == Catch::Approx (187).margin (1e-9));
    CHECK (g.ampPx() == Catch::Approx (143).margin (1e-9));
    CHECK (g.ST == 368);
    CHECK (g.PB == 368);
    CHECK (g.FT == Catch::Approx (195).margin (1e-9));
    CHECK (g.FB == Catch::Approx (334).margin (1e-9));
    CHECK (g.yOfG (1) == Catch::Approx (44).margin (1e-9));
    CHECK (g.yOfG (-1) == Catch::Approx (330).margin (1e-9));
    CHECK (g.gOfY (g.yOfG (0.3)) == Catch::Approx (0.3).margin (1e-12));
    // the pitch zone: 2000 Hz at the top of it, the 20 Hz end of the strip at the bottom, 50 Hz near the bottom
    CHECK (g.yOfF (2000) == Catch::Approx (195).margin (1e-9));
    CHECK (g.yOfF (5000) == Catch::Approx (195).margin (1e-9));
    CHECK (g.yOfF (20) == Catch::Approx (334).margin (1e-9));
    CHECK (g.yOfF (50) == Catch::Approx (334 - 139 * std::log (2.5) / std::log (100.0)).margin (1e-9));
    CHECK (g.yOfF (50) > 300);
    CHECK (g.yOfF (50) < g.FB);
    CHECK (g.fOfY (195) == Catch::Approx (2000).margin (1e-6));
    CHECK (g.fOfY (g.yOfF (333)) == Catch::Approx (333).margin (1e-9));
    CHECK (g.gridStepMs() == 100);
}
