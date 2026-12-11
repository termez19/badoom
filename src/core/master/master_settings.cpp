#include "core/master/master_settings.h"

#include <cmath>

#include "core/jsval.h"

namespace bd::master {

namespace {
// master.js:21 clamp (NaN passes through like in JS), master.js:22 num (a finite number or the default).
using jsval::clamp;
using jsval::num;
} // namespace

// master.js:56-64
MasterSettings normalize (MasterSettings s)
{
    MasterSettings r;
    // master.js:59
    r.filter.amount = clamp (num (s.filter.amount, 0), -1, 1);
    r.filter.slope = s.filter.slope >= 18 ? 24 : 12;
    r.filter.res = clamp (num (s.filter.res, 0), 0, 0.9);
    r.filter.keepSub = s.filter.keepSub;
    // master.js:60 (xover limits: SCHEMA.wide.xover.min/max, master.js:41)
    r.wide.amount = clamp (num (s.wide.amount, 0), 0, 1);
    r.wide.xover = clamp (num (s.wide.xover, 1500), 300, 8000);
    r.wide.monoCheck = s.wide.monoCheck;
    // master.js:61-62
    r.out.push = clamp (num (s.out.push, 0), 0, 1);
    switch (s.out.mode) {
        case MasterSettings::Mode::clip:
        case MasterSettings::Mode::limit:
        case MasterSettings::Mode::both: r.out.mode = s.out.mode; break;
        default: r.out.mode = MasterSettings::Mode::limit; break; // unknown value -> 'limit'
    }
    r.out.knee = clamp (num (s.out.knee, 0.35), 0, 1);
    r.out.release = clamp (num (s.out.release, 60), 10, 500);
    r.out.ceiling = clamp (num (s.out.ceiling, -0.3), -12, 0);
    return r;
}

const char* modeName (MasterSettings::Mode m)
{
    switch (m) {
        case MasterSettings::Mode::clip: return "clip";
        case MasterSettings::Mode::limit: return "limit";
        case MasterSettings::Mode::both: return "both";
    }
    return "limit";
}

bool modeFromName (std::string_view name, MasterSettings::Mode& out)
{
    if (name == "clip") { out = MasterSettings::Mode::clip; return true; }
    if (name == "limit") { out = MasterSettings::Mode::limit; return true; }
    if (name == "both") { out = MasterSettings::Mode::both; return true; }
    return false;
}

} // namespace bd::master
