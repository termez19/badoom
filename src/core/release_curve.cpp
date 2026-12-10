#include "core/release_curve.h"

#include <cmath>

#include "core/dsp/curves.h"
#include "core/jsmath.h"

namespace bd {

namespace {

double clampD(double v, double lo, double hi) noexcept { return v < lo ? lo : (v > hi ? hi : v); }
double round3(double v) noexcept { return jsRound(v * 1000) / 1000; }
double round2(double v) noexcept { return jsRound(v * 100) / 100; }

// A tiny slack so that points written by relInsert (u rounded to 0.001, kept strictly kRelGap apart) survive a JSON trip.
constexpr double kGapSlack = 1e-9;

}  // namespace

double relK(double u, double c0, const RelPt* p, int n) noexcept {
    if (n <= 0 || p == nullptr) return 1.0 - dsp::curveY(u, c0);
    double au = 0.0, ak = 1.0, ac = c0;
    for (int i = 0; i < n; ++i) {
        const RelPt& b = p[i];
        if (u < b.u) return ak + (b.k - ak) * dsp::curveY((u - au) / (b.u - au), ac);
        au = b.u;
        ak = b.k;
        ac = b.c;
    }
    return ak * (1.0 - dsp::curveY((u - au) / (1.0 - au), ac));
}

int relInsert(std::vector<RelPt>& pts, double& c0, double u) {
    if (static_cast<int>(pts.size()) >= kRelMaxPts) return -1;
    u = round3(u);
    const int n = static_cast<int>(pts.size());
    for (int i = 0; i <= n; ++i) {
        const double au = i == 0 ? 0.0 : pts[i - 1].u;
        const double ak = i == 0 ? 1.0 : pts[i - 1].k;
        const double ac = i == 0 ? c0 : pts[i - 1].c;
        const double bu = i == n ? 1.0 : pts[i].u;
        const double bk = i == n ? 0.0 : pts[i].k;
        if (!(u > au + kRelGap && u < bu - kRelGap)) continue;
        const double x = (u - au) / (bu - au);
        const double k = round3(ak + (bk - ak) * dsp::curveY(x, ac));
        const double cL = round2(ac * x);
        const double cR = round2(ac * (1 - x));
        if (i == 0) c0 = cL; else pts[i - 1].c = cL;
        pts.insert(pts.begin() + i, RelPt{u, k, cR});
        return i;
    }
    return -1;
}

bool relRemove(std::vector<RelPt>& pts, double& c0, int i) {
    if (i < 0 || i >= static_cast<int>(pts.size())) return false;
    double& left = i == 0 ? c0 : pts[i - 1].c;
    left = clampD(round2(left + pts[i].c), -1, 1);
    pts.erase(pts.begin() + i);
    return true;
}

int relNormalize(RelPt* p, int n) noexcept {
    if (p == nullptr || n <= 0) return 0;
    int m = 0;
    double prev = 0.0;
    for (int i = 0; i < n && m < kRelMaxPts; ++i) {
        RelPt q = p[i];
        if (!std::isfinite(q.u) || !std::isfinite(q.k)) continue;
        q.u = clampD(q.u, kRelGap, 1 - kRelGap);
        if (q.u - prev < kRelGap - kGapSlack) continue;
        q.k = clampD(q.k, 0, 1);
        q.c = std::isnan(q.c) ? 0.0 : clampD(q.c, -1, 1);
        p[m++] = q;
        prev = q.u;
    }
    return m;
}

void relNormalize(std::vector<RelPt>& pts) {
    pts.resize(static_cast<std::size_t>(relNormalize(pts.data(), static_cast<int>(pts.size()))));
}

}  // namespace bd
