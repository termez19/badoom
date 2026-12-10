// The release slope with optional extra points (step 5, PLAN 6; the mockup part2.html relK :44-50, envInsertRel /
// envRemoveRel :73-80). The release goes from the level at key up (share 1) to 0 over the release time; u is the share of
// that time 0..1, k the share of the key-up level. With no points it is one bent segment, 1 - curveY (u, c0), exactly the
// expression the voice used before. Pure C++ + std, no allocation in relK (the audio thread calls it).
#pragma once

#include <vector>

namespace bd {

// One extra point on the release slope: u = share of the release time (kRelGap..1-kRelGap), k = share of the key-up
// level 0..1, c = bend of the segment that leaves the point (the curveY convention, -1..1).
struct RelPt {
    double u = 0.5, k = 0.5, c = 0.0;
    bool operator==(const RelPt&) const = default;
};

constexpr int kRelMaxPts = 6;       // at most this many extra points on the release
constexpr double kRelGap = 0.03;    // the least distance in u between two points, and from a point to 0 and 1

// The release share at u (0..1). c0 = bend of the first segment (from u 0, k 1). n == 0: 1 - curveY (u, c0), the very
// expression of the classic release (bit for bit). With points: 0 -> p[0] -> ... -> p[n-1] -> (1, 0), segment i bent by the
// c of the point it leaves. p must be normalised (relNormalize): u strictly rising inside (0, 1).
double relK(double u, double c0, const RelPt* p, int n) noexcept;
inline double relK(double u, double c0, const std::vector<RelPt>& p) noexcept {
    return relK(u, c0, p.data(), static_cast<int>(p.size()));
}

// Add a point at u on the line (u rounded to 0.001, its k to 0.001): the bend of the segment it falls in is split exactly
// (cL = c * x, cR = c * (1 - x), x = how far along the segment, each rounded to 0.01), so the line does not move beyond
// the rounding. c0 is the bend of the first segment (it changes when the point lands there). -> the index of the new point,
// or -1: already kRelMaxPts points, or u closer than kRelGap to a neighbour or to 0 / 1 (NaN too).
int relInsert(std::vector<RelPt>& pts, double& c0, double u);

// Remove point i: the bends of the two segments around it add up (clamped -1..1, rounded to 0.01) into the one that leaves
// the previous point (c0 for i == 0). false: no such point.
bool relRemove(std::vector<RelPt>& pts, double& c0, int i);

// Clean points read from outside: u clamped to [kRelGap, 1 - kRelGap]; a point with a non-finite u or k, or closer than
// kRelGap to the previous one (or to 0), is dropped; k clamped 0..1, c clamped -1..1 (NaN: 0); at most kRelMaxPts kept.
// The array form works in place without allocating and returns the new count.
int relNormalize(RelPt* p, int n) noexcept;
void relNormalize(std::vector<RelPt>& pts);

}  // namespace bd
