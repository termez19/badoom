#include "plugin/ui/CurveEdit.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "core/dsp/curves.h"
#include "core/env_fit.h"
#include "core/jsmath.h"

namespace bd::plugin::ui
{

namespace
{
    using Env = CurveEdit::Env;
    constexpr double kGap = CurveEdit::kGapMs;      // pitch dots
    constexpr double kEGap = CurveEdit::kEnvGapMs;  // envelope dots
    constexpr double kEps = 1e-6;
    constexpr const char* kGapTxt = "   ";   // S:714

    double clampD (double v, double lo, double hi) { return std::min (std::max (v, lo), hi); }
    double dz (double v, double d) { return std::abs (v) <= d ? 0.0 : v - (v < 0 ? -d : d); }   // S:1048
    double rnd (double t) { return t < 10 ? jsRound (t * 10) / 10 : jsRound (t); }   // part3 rnd: 0.1 ms under 10 ms, else 1 ms
    double lvl (double g) { return clampD (jsRound (g * 100) / 100, 0, 1); }        // part3 lvl: 1 %

    // S:475-482: the pitch curve at t (the frequency is interpolated in the log domain). The amp curve is bd::envLevel.
    double evalPitch (const std::vector<Dot>& pts, double t)
    {
        const size_t n = pts.size();
        if (t <= pts[0].t)
            return pts[0].v;
        if (t >= pts[n - 1].t)
            return pts[n - 1].v;
        size_t s = 0;
        while (s < n - 2 && t >= pts[s + 1].t)
            ++s;
        const Dot& a = pts[s];
        const Dot& b = pts[s + 1];
        const double d = b.t - a.t, x = d > 0 ? (t - a.t) / d : 1, y = dsp::curveY (x, a.c);
        return std::exp (std::log (a.v) + (std::log (b.v) - std::log (a.v)) * y);
    }

    std::string trimZero (std::string s)
    {
        if (s.size() > 2 && s.compare (s.size() - 2, 2, ".0") == 0)
            s.resize (s.size() - 2);
        return s;
    }

    std::string fixed (double v, int digits)
    {
        char buf[48];
        std::snprintf (buf, sizeof buf, "%.*f", digits, v);
        return buf;
    }

    // The curves part of a state (what setCurves carries besides the attack and the hold numbers): the pitch, the extra
    // dots, every bend, cr, the release points.
    bool curvesDiffer (const CurveEdit::State& a, const CurveEdit::State& b)
    {
        if (a.pitch != b.pitch || a.relC != b.relC || a.relPts != b.relPts || a.amp.size() != b.amp.size())
            return true;
        const size_t n = a.amp.size();
        for (size_t i = 0; i < n; ++i)
        {
            if (a.amp[i].c != b.amp[i].c)
                return true;
            if (i >= 2 && i + 1 < n && (a.amp[i].t != b.amp[i].t || a.amp[i].v != b.amp[i].v))
                return true;
        }
        return false;
    }
}

CurveEdit::CurveEdit()
{
    s_.pitch = { { 0, 300, 0 }, { 400, 50, 0 } };
    s_.amp = { { 0, 0, -0.35 }, { kAttackMin, 1, 0 }, { 400, 0.25, 0 } };   // Start 808 B (v11c)
    s_.hold = 2;
    s_.relMs = 500;
    s_.relC = -0.3;
    geom_.setBounds (1240, 644);
    geom_.setLengthMs (1200);
    refresh();
}

// ---------------------------------------------------------------- state in

// L6: the axis may grow under a hold / release drag (StageEditor). The node keeps its place on the screen under the hand: the
// start of the drag moves to the time the same x has on the new axis, the edge of the drag is taken from the new axis.
void CurveEdit::setGeom (const bd::uimath::StageGeom& g)
{
    const bd::uimath::StageGeom old = geom_;
    geom_ = g;
    if (! g_.active)
        return;
    const auto moveTo = [&] (double t) { return g.tOf (old.xOf (t)); };
    const bool holdDrag = g_.hit.kind == Hit::Kind::dot && g_.hit.env == Env::amp && g_.index == int (s_.amp.size()) - 1;
    if (g_.prepared && holdDrag)
        g_.t0 = moveTo (g_.t0);
    else if (g_.prepared && g_.hit.kind == Hit::Kind::rHandle)
        g_.rel0 = moveTo (holdMs() + g_.rel0) - holdMs();
    setSlack();
}

// part3:315: the hold time and the release may not push the end of the picture past 0.98 of the axis (never less than where
// they were at the press: no jump). The axis is frozen during a drag unless StageEditor grows it (L6).
void CurveEdit::setSlack()
{
    const State& a = g_.start;
    if (a.amp.empty())
        return;
    const double hold = a.amp.back().t, edge = 0.98 * geom_.V;
    g_.slackS = std::max (hold, std::floor (edge - a.relMs));
    g_.slackR = std::max (a.relMs, std::floor (edge - hold));
}

void CurveEdit::setThMs (double ms) { thMs_ = ms; }

void CurveEdit::setState (const State& in)
{
    if (g_.active)
        return;
    if (in.pitch.size() < 2 || in.amp.size() < 3 || in.pitch.size() > size_t (kMaxDots) || in.amp.size() > size_t (kMaxDots))
        return;
    s_ = in;
    s_.hold = int (s_.amp.size()) - 1;   // v4: the hold is the last dot
    bd::relNormalize (s_.relPts);
    refresh();
    if (sel_ && (sel_->index < 0 || sel_->index >= int (shownOf (sel_->env).size()) || ! visible (sel_->env, sel_->index)))
        sel_.reset();
}

void CurveEdit::setFrom (const SoundSpec& sp)
{
    State s;
    s.pitch = sp.pitch;
    if (sp.env < 1 || sp.amp.size() < 3)
    {
        const EnvFit fit = fitEnv (sp);   // an old sound: the envelope as the plugin plays it (C4)
        s.amp = fit.amp;
        s.relMs = fit.release.ms;
        s.relC = fit.release.c;
        s.relPts = fit.release.pts;
    }
    else
    {
        s.amp = sp.amp;
        s.relMs = sp.release.ms;
        s.relC = sp.release.c;
        s.relPts = sp.release.pts;
    }
    s.hold = int (s.amp.size()) - 1;
    s.length = sp.length;
    setState (s);
}

void CurveEdit::refresh()
{
    dPitch_ = s_.pitch;   // v4: nothing is trimmed, what is shown is the state
    dAmp_ = s_.amp;
}

// ---------------------------------------------------------------- what is shown

bool CurveEdit::visible (Env e, int i) const noexcept
{
    const auto& pts = shownOf (e);
    if (i < 0 || i >= int (pts.size()))
        return false;
    if (e == Env::pitch)
        return pts[size_t (i)].t <= picEndMs() + kEps;   // C9: nothing after the end of the picture (StageView)
    const int n = int (pts.size());
    if (i == 0)
        return false;   // the origin {0, 0, ca} is not a handle
    if (i == 1 || i == n - 1)
        return true;
    // C2: an extra dot outside (ta + 1, ts - 1) is not played (it stays in the state); StageView skips it too
    const double t = pts[size_t (i)].t;
    return t > pts[1].t + kEGap && t < pts[size_t (n - 1)].t - kEGap;
}

double CurveEdit::ampAt (double t) const { return bd::envLevel (dAmp_, t); }
double CurveEdit::pitchAt (double t) const { return evalPitch (dPitch_, t); }

int CurveEdit::segAt (const std::vector<Dot>& pts, double t) const
{
    const size_t n = pts.size();
    if (t < 0 || t >= pts[n - 1].t)
        return -1;
    size_t s = 0;
    while (s < n - 2 && t >= pts[s + 1].t)
        ++s;
    return int (s);
}

double CurveEdit::holdMs() const { return s_.amp.back().t; }

double CurveEdit::rLevel() const { return s_.amp.back().v; }

double CurveEdit::picEndMs() const { return s_.amp.back().t + s_.relMs; }

double CurveEdit::rXOf (double relMs) const { return geom_.xOf (holdMs() + relMs); }

double CurveEdit::relMsOfX (double x) const { return clampD (geom_.tOf (x) - holdMs(), kRelMin, kRelEnvMax); }

juce::Point<double> CurveEdit::rHandlePos() const { return { rXOf (s_.relMs), geom_.zeroY() }; }

double CurveEdit::relLevelAt (double u) const { return s_.amp.back().v * bd::relK (u, s_.relC, s_.relPts); }

juce::Point<double> CurveEdit::relPtPos (int i) const
{
    if (i < 0 || i >= relCount())
        return {};
    const bd::RelPt& q = s_.relPts[size_t (i)];
    return { geom_.xOf (holdMs() + q.u * s_.relMs), envY (s_.amp.back().v * q.k) };
}

juce::Point<double> CurveEdit::dotPos (Env e, int i) const
{
    const auto& pts = shownOf (e);
    if (i < 0 || i >= int (pts.size()))
        return {};
    const Dot& d = pts[size_t (i)];
    return { geom_.xOf (d.t), e == Env::amp ? envY (d.v) : geom_.yOfF (d.v) };
}

bool CurveEdit::permanent (Env e, int i) const
{
    return e == Env::amp && (i <= 1 || i >= int (s_.amp.size()) - 1);
}

int CurveEdit::prevShown (int i) const
{
    int k = i - 1;
    while (k > 1 && ! visible (Env::amp, k))
        --k;
    return k;
}

int CurveEdit::nextShown (int i) const
{
    const int n = int (s_.amp.size());
    int k = i + 1;
    while (k < n - 1 && ! visible (Env::amp, k))
        ++k;
    return std::min (k, n - 1);
}

// part3 tLim: between the shown neighbours with a gap of 1 ms; the attack 0.5..2000, the hold up to 3000. Between an
// extra dot and the attack or the hold the gap is 1.1 ms (one rnd step more): the engine plays an extra dot only strictly
// inside (ta + 1, ts - 1) (SpecParams specFromValues4), so a dot pushed to exactly 1 ms would vanish from the sound.
CurveEdit::Span CurveEdit::ampTLim (int i) const
{
    const auto& p = s_.amp;
    const int n = int (p.size());
    const auto gap = [n] (int a, int b) {
        const bool ea = a > 1 && a < n - 1, eb = b > 1 && b < n - 1;
        return ea != eb ? kEGap + 0.1 : kEGap;
    };
    const int pv = prevShown (i), nx = nextShown (i);
    double lo = i == 1 ? kAttackMin : p[size_t (pv)].t + gap (pv, i);
    // the hold: the whole sound (hold + release) within kSoundMax (L6); the callers keep a hold that is already past it
    double hi = i == n - 1 ? std::min (kHoldMax, kSoundMax - std::max (s_.relMs, kRelMin)) : p[size_t (nx)].t - gap (i, nx);
    if (i == 1)
        hi = std::min (hi, kAttackMax);
    return { lo, std::max (lo, hi) };
}

std::optional<CurveEdit::SegGeom> CurveEdit::ampSeg (int i) const
{
    const auto& p = s_.amp;
    const int n = int (p.size()), m = relCount();
    if (i < 0 || i >= n + m)
        return std::nullopt;
    if (i <= n - 2)
    {
        if (i > 0 && ! visible (Env::amp, i))
            return std::nullopt;
        const Dot& b = p[size_t (i == 0 ? 1 : nextShown (i))];
        return SegGeom { p[size_t (i)].t, p[size_t (i)].v, b.t, b.v, p[size_t (i)].c };
    }
    // the release: segment j runs from (u, k) = (0, 1) / release point j - 1 to release point j / (1, 0); the first is cr
    const int j = i == n - 1 ? 0 : i - n + 1;
    const double ts = p.back().t, gs = p.back().v;
    const auto share = [&] (int q, double& u, double& k, double& c) {
        if (q == 0)
            u = 0, k = 1, c = s_.relC;
        else if (q <= m)
            u = s_.relPts[size_t (q - 1)].u, k = s_.relPts[size_t (q - 1)].k, c = s_.relPts[size_t (q - 1)].c;
        else
            u = 1, k = 0, c = 0;
    };
    double u0, k0, c0, u1, k1, c1;
    share (j, u0, k0, c0);
    share (j + 1, u1, k1, c1);
    return SegGeom { ts + u0 * s_.relMs, gs * k0, ts + u1 * s_.relMs, gs * k1, c0 };
}

double CurveEdit::bendOf (int i) const
{
    const int n = int (s_.amp.size());
    if (i == n - 1)
        return s_.relC;
    if (i >= n)
        return s_.relPts[size_t (i - n)].c;
    return s_.amp[size_t (i)].c;
}

void CurveEdit::setBend (int i, double c)
{
    const int n = int (s_.amp.size());
    if (i == n - 1)
        s_.relC = c;
    else if (i >= n)
        s_.relPts[size_t (i - n)].c = c;
    else
        s_.amp[size_t (i)].c = c;
}

std::optional<juce::Point<double>> CurveEdit::bendPos (Env e, int i) const
{
    if (e != Env::amp)
        return std::nullopt;
    const auto sg = ampSeg (i);
    if (! sg)
        return std::nullopt;
    if ((sg->t1 - sg->t0) * geom_.pxPerMs() < 28 || std::abs (sg->g1 - sg->g0) < 0.03)
        return std::nullopt;   // part3:185: a flat or a very short segment has nothing to bend
    return juce::Point<double> { geom_.xOf ((sg->t0 + sg->t1) / 2), envY (sg->g0 + (sg->g1 - sg->g0) * dsp::curveY (0.5, sg->c)) };
}

// ---------------------------------------------------------------- hit test (C9, part3 envHit)

CurveEdit::Hit CurveEdit::hitTest (juce::Point<float> pf, Mods m) const
{
    const double x = pf.x, y = pf.y;
    const auto& G = geom_;
    Hit h;
    if (x < G.PL - kHandleReach - 2 || x > G.PR + kHandleReach + 2 || y < G.PT - kHandleReach - 4 || y > G.PB + kHandleReach)
        return h;
    const auto dist = [&] (juce::Point<double> q) { return std::hypot (q.x - x, q.y - y); };

    // 1. the nearest handle within reach; on a tie the envelope (C9)
    {
        double best = kHandleReach + kEps;
        bool bestEnv = false;
        Hit bh;
        const auto offer = [&] (double d, bool env, const Hit& c) {
            if (d > kHandleReach + kEps)
                return;
            if (d < best - kEps || (std::abs (d - best) <= kEps && env && ! bestEnv))
            {
                best = d;
                bestEnv = env;
                bh = c;
            }
        };
        const int n = int (s_.amp.size());
        for (int i = 1; i < n; ++i)
            if (visible (Env::amp, i))
            {
                Hit c;
                c.kind = Hit::Kind::dot;
                c.env = Env::amp;
                c.index = i;
                c.direct = true;
                offer (dist (dotPos (Env::amp, i)), true, c);
            }
        {
            Hit c;
            c.kind = Hit::Kind::rHandle;
            c.env = Env::amp;
            c.index = n - 1;
            offer (dist (rHandlePos()), true, c);
        }
        for (int i = 0; i < relCount(); ++i)
        {
            Hit c;
            c.kind = Hit::Kind::rPoint;
            c.env = Env::amp;
            c.index = i;
            c.direct = true;
            offer (dist (relPtPos (i)), true, c);
        }
        for (int i = 0; i < int (s_.pitch.size()); ++i)
            if (visible (Env::pitch, i))
            {
                Hit c;
                c.kind = Hit::Kind::dot;
                c.env = Env::pitch;
                c.index = i;
                c.direct = true;
                offer (dist (dotPos (Env::pitch, i)), false, c);
            }
        if (bh.kind != Hit::Kind::none)
            return bh;
    }

    // 2. the bends of the envelope (the small dots in the middle of the segments)
    {
        double best = kEnvBendReach + kEps;
        for (int i = 0; i < int (s_.amp.size()) + relCount(); ++i)
            if (const auto b = bendPos (Env::amp, i))
            {
                const double d = dist (*b);
                if (d < best)
                {
                    best = d;
                    h.kind = Hit::Kind::bend;
                    h.env = Env::amp;
                    h.index = i;
                }
            }
        if (h.kind != Hit::Kind::none)
            return h;
    }

    const double t = G.tOf (x);
    const bool inPitchZone = y >= G.FT - 10 && y <= G.FB + 10 && y >= G.zeroY();
    const double pitchEnd = std::min (s_.pitch.back().t, picEndMs());
    const int ps = t >= 0 && t <= pitchEnd ? segAt (s_.pitch, t) : -1;

    // Alt: any pitch segment is a bend (as before)
    if (m.alt && inPitchZone && ps >= 0)
    {
        h.kind = Hit::Kind::bend;
        h.env = Env::pitch;
        h.index = ps;
        return h;
    }

    // 3. the lines: the envelope between the attack and the hold (a double-click adds a dot), the release slope (a double-click
    // adds a release point: u in (0.03, 0.97), level >= 0.03, 24 px wide, part3:239), the pitch (a bend)
    const auto& a = s_.amp;
    const double ta = a[1].t, ts = a.back().t;
    double dAmp = t > ta + kEGap && t < ts - kEGap ? std::abs (y - envY (ampAt (t))) : 1e9;
    double ru = 0;
    bool onRel = false;
    if (dAmp > 1e8 && s_.relMs > 0)
    {
        ru = (t - ts) / s_.relMs;
        if (ru > bd::kRelGap && ru < 1 - bd::kRelGap && a.back().v >= 0.03 && s_.relMs * G.pxPerMs() >= 24)
        {
            dAmp = std::abs (y - envY (relLevelAt (ru)));
            onRel = true;
        }
    }
    const double dPitch = ps >= 0 ? std::abs (y - G.yOfF (pitchAt (t))) : 1e9;
    if (dAmp <= kLineReach && (dAmp <= dPitch + kEps || dPitch > kBendReach))
    {
        h.kind = onRel ? Hit::Kind::rLine : Hit::Kind::line;
        h.env = Env::amp;
        h.t = t;
        if (onRel)
            h.u = ru;
        return h;
    }
    if (dPitch <= kBendReach)
    {
        h.kind = Hit::Kind::bend;
        h.env = Env::pitch;
        h.index = ps;
        return h;
    }

    // 4. empty: below the zero line in the pitch zone, the pitch; above it nothing (C9)
    if (inPitchZone && x >= G.PL && x <= G.PR && t <= kLenMax)
    {
        h.kind = Hit::Kind::empty;
        h.env = Env::pitch;
        h.t = clampD (t, 0, kLenMax);
    }
    return h;
}

// ---------------------------------------------------------------- change building

CurveEdit::Change CurveEdit::make (const State& before, std::string message) const
{
    Change c;
    c.changed = ! (before == s_);
    c.pitch = s_.pitch;
    c.amp = s_.amp;
    c.hold = s_.hold;
    c.relC = s_.relC;
    c.relPts = s_.relPts;
    if (before.relMs != s_.relMs)
        c.relMs = s_.relMs;
    if (before.amp.size() >= 3 && s_.amp.size() >= 3)
    {
        if (before.amp[1].t != s_.amp[1].t)
            c.attackMs = s_.amp[1].t;
        if (before.amp[1].v != s_.amp[1].v)
            c.attackLevel = s_.amp[1].v;
        if (before.amp.back().t != s_.amp.back().t)
            c.holdMs = s_.amp.back().t;
        if (before.amp.back().v != s_.amp.back().v)
            c.holdLevel = s_.amp.back().v;
    }
    c.curves = curvesDiffer (before, s_);
    c.message = std::move (message);
    return c;
}

// ---------------------------------------------------------------- insert, remove

// A pitch dot (the envelope goes through envInsert): on the curve (the shape stays) or after the last dot.
int CurveEdit::insertDot (Env e, double t, std::optional<double> v)
{
    if (e == Env::amp)
    {
        const int idx = envInsert (s_.amp, t);
        if (idx >= 0 && v)
            s_.amp[size_t (idx)].v = clampD (*v, 0, 1);
        s_.hold = int (s_.amp.size()) - 1;
        refresh();
        return idx;
    }
    auto& pts = s_.pitch;
    const size_t n = pts.size();
    if (int (n) >= kMaxDots)
        return -1;
    t = clampD (t, 0, kLenMax);
    if (v)
        v = clampD (*v, bd::uimath::StageGeom::kFmin, bd::uimath::StageGeom::kFmax);
    if (t >= pts[n - 1].t)
    {
        if (t - pts[n - 1].t < kGap)
            return -1;
        pts.push_back ({ t, v ? *v : pts[n - 1].v, 0 });
        refresh();
        return int (n);
    }
    const int s = segAt (pts, t);
    if (s < 0)
        return -1;
    const Dot a = pts[size_t (s)], b = pts[size_t (s) + 1];
    if (t - a.t < kGap || b.t - t < kGap)
        return -1;
    const double u = (t - a.t) / (b.t - a.t);
    Dot q { t, v ? *v : evalPitch (pts, t), a.c * (1 - u) };   // S:492-505: the curve keeps its shape
    pts[size_t (s)].c = a.c * u;
    pts.insert (pts.begin() + s + 1, q);
    refresh();
    return s + 1;
}

bool CurveEdit::canDelete (Env e, int i) const
{
    if (e == Env::amp)
        return i >= 2 && i + 1 < int (s_.amp.size());   // only the extra dots
    const auto& pts = s_.pitch;
    return i > 0 && i < int (pts.size()) && pts.size() > 2;
}

CurveEdit::Change CurveEdit::removeDot (Env e, int i)
{
    const State before = s_;
    if (i < 0 || i >= int (shownOf (e).size()))
        return make (before);
    if (! canDelete (e, i))
        return make (before, e == Env::amp ? kPermMsg : i == 0 ? "the first dot stays" : "the end stays");
    if (e == Env::amp)
    {
        envRemove (s_.amp, i);   // the two bends add up (C2)
        s_.hold = int (s_.amp.size()) - 1;
    }
    else
        s_.pitch.erase (s_.pitch.begin() + i);
    sel_.reset();
    refresh();
    return make (before);
}

CurveEdit::Change CurveEdit::insertAt (Env e, double tMs, std::optional<double> v)
{
    const State before = s_;
    if (e == Env::amp && extraAll() >= kMaxExtra)
        return make (before, kExtraMsg);
    if (e == Env::amp && extraCount() >= kMaxFall)
        return make (before, kFallMsg);
    if (e == Env::pitch && int (s_.pitch.size()) >= kMaxDots)
        return make (before, "8 dots max");
    const int idx = insertDot (e, tMs, v);
    if (idx >= 0)
        sel_ = Selection { e, idx };
    return make (before);
}

CurveEdit::Change CurveEdit::insertRelAt (double u)
{
    const State before = s_;
    if (extraAll() >= kMaxExtra)
        return make (before, kExtraMsg);
    const int idx = bd::relInsert (s_.relPts, s_.relC, u);
    if (idx < 0)
        return make (before, kExtraMsg);   // too close to another point (as the fall: the same words)
    sel_.reset();
    return make (before);
}

CurveEdit::Change CurveEdit::removeRelPt (int i)
{
    const State before = s_;
    if (! bd::relRemove (s_.relPts, s_.relC, i))
        return make (before);
    sel_.reset();
    return make (before);
}

// ---------------------------------------------------------------- pointer gestures (part3 pointerdown / dragTo)

CurveEdit::Change CurveEdit::press (juce::Point<float> p, Mods m)
{
    const State before = s_;
    if (g_.active)
        return make (before);
    const Hit h = hitTest (p, m);
    if (h.kind != Hit::Kind::dot && h.kind != Hit::Kind::rHandle && h.kind != Hit::Kind::bend && h.kind != Hit::Kind::rPoint)
    {
        sel_.reset();   // the line, the empty pitch zone: a double-click acts, a press does not
        return make (before);
    }
    g_ = {};
    g_.active = true;
    g_.hit = h;
    g_.last = p;
    g_.start = s_;
    g_.mods = m;
    setSlack();
    if (h.kind == Hit::Kind::dot)
    {
        g_.index = h.index;
        sel_ = Selection { h.env, h.index };
    }
    else if (h.kind == Hit::Kind::rPoint)
    {
        g_.index = h.index;
        sel_.reset();
    }
    else
        sel_.reset();
    return make (before);
}

CurveEdit::Change CurveEdit::drag (juce::Point<float> p, Mods m)
{
    const State before = s_;
    if (! g_.active)
        return make (before);
    const double k = m.shift ? 0.2 : 1.0;   // S:1052
    g_.ax += (p.x - g_.last.x) * k;
    g_.ay += (g_.last.y - p.y) * k;
    g_.last = p;
    g_.mods = m;
    EnvLimit lim;
    Change c = applyDrag (m, lim);
    c.limit = std::move (lim);
    return c;
}

CurveEdit::Change CurveEdit::follow()
{
    if (! g_.active)
        return make (s_);
    EnvLimit lim;
    Change c = applyDrag (g_.mods, lim);
    c.limit = std::move (lim);
    return c;
}

CurveEdit::Change CurveEdit::applyDrag (Mods m, EnvLimit& limit)
{
    const State before = s_;
    const auto& G = geom_;
    Gesture& d = g_;
    const auto kind = d.hit.kind;
    d.edge = false;
    if (kind == Hit::Kind::dot)
    {
        const double ex = dz (d.ax, 3), ey = dz (d.ay, 2);   // S:1088 (a direct hit)
        if (! d.moved && ex == 0 && ey == 0)
            return make (before);
        const Env e = d.hit.env;
        const int i = d.index;
        if (! d.prepared)
        {
            d.t0 = dotsOf (e)[size_t (i)].t;
            d.v0 = dotsOf (e)[size_t (i)].v;
            d.prepared = true;
        }
        d.moved = true;
        auto& pts = dotsOf (e);
        if (e == Env::amp)
        {
            Span lim = ampTLim (i);
            const bool isHold = i == int (pts.size()) - 1;
            double hard = lim.hi;   // the hold: the sound limit (an old hold past it stays where it was)
            if (isHold)
            {
                hard = std::max (lim.hi, d.start.amp.back().t);
                lim.hi = std::max (lim.lo, std::min (hard, d.slackS));
                d.edge = d.slackS < hard && ex != 0 && d.t0 + ex / G.pxPerMs() > d.slackS;
            }
            const double rawT = ex == 0 ? d.t0 : rnd (d.t0 + ex / G.pxPerMs());
            pts[size_t (i)].t = clampD (rawT, lim.lo, lim.hi);
            const double gMin = i == 1 ? kAttackLevelMin : 0.0;
            const double rawV = d.v0 + ey / (G.ampPx() * kOutline);
            pts[size_t (i)].v = ey == 0 ? d.v0 : std::max (gMin, lvl (rawV));
            // part3:332-349: a limit is named only after the pointer is kPushPx past the clamped value (measured in px of the
            // gesture, from the unrounded raw value); the attack and the hold time and level bite at their own ends, the
            // neighbours of the attack are not named. Several at once: the deepest push wins.
            if (i == 1 || isHold)
            {
                const double px = G.pxPerMs(), gpx = G.ampPx() * kOutline;
                const double rawU = d.t0 + ex / px, rawL = rawV;
                const int n = int (pts.size());
                double best = 0;
                const auto offer = [&] (double push, int which, int side, const char* text) {
                    if (push > kPushPx && push > best)
                    {
                        best = push;
                        limit = { which, side, text };
                    }
                };
                if (i == 1)
                {
                    offer ((kAttackMin - rawU) * px, 0, -1, "attack cannot go below 0.5 ms");
                    if (lim.hi >= kAttackMax)
                        offer ((rawU - kAttackMax) * px, 0, +1, "attack cannot go above 2000 ms");
                    offer ((gMin - rawL) * gpx, 1, -1, "the peak cannot go below 1%");
                    offer ((rawL - 1) * gpx, 1, +1, "the peak cannot go above 100%");
                }
                else
                {
                    offer ((lim.lo - rawU) * px, 2, -1, n > 3 ? "hold cannot come before the previous point" : "hold cannot come before attack");
                    if (lim.hi >= hard)   // else the edge of the axis: it grows (L6), no limit to name
                        offer ((rawU - hard) * px, 2, +1, hard >= kHoldMax && kHoldMax + s_.relMs <= kSoundMax ? kHoldMsg : kSoundMsg);
                    offer ((gMin - rawL) * gpx, 3, -1, "hold is at 0%: the sound ends by itself, a held key adds nothing");
                    offer ((rawL - 1) * gpx, 3, +1, "hold cannot go above 100%");
                }
            }
        }
        else
        {
            const int n = int (pts.size());
            if (i > 0)
            {
                const double lo = pts[size_t (i) - 1].t + kGap;
                const double hi = i < n - 1 ? pts[size_t (i) + 1].t - kGap : kLenMax;
                pts[size_t (i)].t = clampD (d.t0 + ex / G.pxPerMs(), lo, std::max (lo, hi));
            }
            double f = G.fOfY (G.yOfF (d.v0) - ey);
            if (snap_ || m.alt)
                f = snapHz (f);
            pts[size_t (i)].v = clampD (f, bd::uimath::StageGeom::kFmin, bd::uimath::StageGeom::kFmax);
        }
        refresh();
    }
    else if (kind == Hit::Kind::bend && d.hit.env == Env::amp)
        return envBendDrag (d);
    else if (kind == Hit::Kind::bend)
    {
        const double ey = dz (d.ay, 2);   // the middle of the curve follows the hand (S:1099-1103)
        if (ey == 0 && ! d.moved)
            return make (before);
        if (! d.prepared)
        {
            d.c0 = s_.pitch[size_t (d.hit.index)].c;
            d.prepared = true;
        }
        auto& pts = s_.pitch;
        const Dot& a = pts[size_t (d.hit.index)];
        const Dot& b = pts[size_t (d.hit.index) + 1];
        const double ya = G.yOfF (a.v), span = G.yOfF (b.v) - ya;
        if (std::abs (span) >= 1)
        {
            const double m0 = 1 / (1 + std::exp (5 * d.c0)), mm = clampD ((ya + span * m0 - ey - ya) / span, 0.0067, 0.9933);
            pts[size_t (d.hit.index)].c = clampD (std::log (1 / mm - 1) / 5, -1, 1);
            d.moved = true;
        }
        refresh();
    }
    else if (kind == Hit::Kind::rHandle)
    {
        const double ex = dz (d.ax, 3);   // the release moves sideways only (its bend is the cr dot)
        if (! d.moved && ex == 0)
            return make (before);
        if (! d.prepared)
        {
            d.rel0 = s_.relMs;
            d.prepared = true;
        }
        d.moved = true;
        // the whole sound within kSoundMax (L6; a release that is already past it stays), at most kRelEnvMax
        const double hard = std::max (d.start.relMs, std::min (kRelEnvMax, kSoundMax - holdMs()));
        const double hi = std::max (kRelMin, std::min (hard, d.slackR));
        const double raw = ex == 0 ? d.rel0 : rnd (d.rel0 + ex / G.pxPerMs());
        s_.relMs = clampD (raw, kRelMin, hi);
        // the release: named only kPushPx past the clamp (part3 setR); the edge of the axis is no limit, it grows (L6)
        const double rawU = d.rel0 + ex / G.pxPerMs();
        d.edge = d.slackR < hard && ex != 0 && rawU > d.slackR;
        if ((kRelMin - rawU) * G.pxPerMs() > kPushPx)
            limit = { 4, -1, "release cannot go below 0.5 ms: the shortest fade without a click" };
        else if (hi >= hard && (rawU - hi) * G.pxPerMs() > kPushPx)
            limit = { 4, +1, hard >= kRelEnvMax ? "release cannot go above 4000 ms" : kSoundMsg };
    }
    else if (kind == Hit::Kind::rPoint)
    {
        const double ex = dz (d.ax, 3), ey = dz (d.ay, 2);
        if (! d.moved && ex == 0 && ey == 0)
            return make (before);
        auto& q = s_.relPts;
        const size_t i = size_t (d.index);
        if (i >= q.size())
            return make (before);
        if (! d.prepared)
        {
            d.t0 = q[i].u;
            d.v0 = q[i].k;
            d.prepared = true;
        }
        d.moved = true;
        // between its neighbours (a gap of kRelGap in u), k 0..1 (part3 dragTo, 'x'): the level follows the hand
        const double lo = (i ? q[i - 1].u : 0.0) + bd::kRelGap, hi = (i + 1 < q.size() ? q[i + 1].u : 1.0) - bd::kRelGap;
        const double gh = std::max (s_.amp.back().v, 0.03);
        q[i].u = ex == 0 ? d.t0 : clampD (jsRound ((d.t0 + ex / G.pxPerMs() / std::max (s_.relMs, kEps)) * 1000) / 1000, lo, std::max (lo, hi));
        q[i].k = ey == 0 ? d.v0 : clampD (jsRound ((d.v0 + ey / (G.ampPx() * kOutline * gh)) * 100) / 100, 0.0, 1.0);
    }
    return make (before);
}

// part3 dragTo (bend): the level in the middle of the segment follows the hand; |c| < 0.03 is straight, 0.01 steps.
CurveEdit::Change CurveEdit::envBendDrag (Gesture& d)
{
    const State before = s_;
    const double ey = dz (d.ay, 2);
    if (ey == 0 && ! d.moved)
        return make (before);
    const int i = d.hit.index;
    if (i < 0 || i >= int (s_.amp.size()) + relCount())
        return make (before);
    if (! d.prepared)
    {
        // the segment at the press: the levels at its ends (t0 = g0, v0 = g1) and its bend
        const auto sg = ampSeg (i);
        if (! sg)
            return make (before);
        d.t0 = sg->g0;
        d.v0 = sg->g1;
        d.c0 = sg->c;
        d.prepared = true;
    }
    d.moved = true;
    const double dl = d.v0 - d.t0, dL = (dl < 0 ? -1 : 1) * std::max (std::abs (dl), 0.25);
    const double p = clampD (dsp::curveY (0.5, d.c0) + ey / (geom_.ampPx() * kOutline) / dL, 0.0067, 0.9933);
    double c = clampD (2 * std::log (1 / p - 1) / 10, -1, 1);
    c = std::abs (c) < 0.03 ? 0.0 : jsRound (c * 100) / 100;
    setBend (i, c);
    refresh();
    return make (before);
}

bool CurveEdit::release()
{
    const bool moved = g_.active && g_.moved && ! (g_.start == s_);
    g_ = {};
    if (sel_ && ! visible (sel_->env, sel_->index))
        sel_.reset();
    return moved;
}

CurveEdit::Change CurveEdit::cancel()
{
    const State before = s_;
    if (! g_.active)
        return make (before);
    s_ = g_.start;
    g_ = {};
    refresh();
    if (sel_ && ! visible (sel_->env, sel_->index))
        sel_.reset();
    return make (before);
}

CurveEdit::Change CurveEdit::doubleClick (juce::Point<float> p, Mods m)
{
    const State before = s_;
    if (g_.active)
        return make (before);
    const Hit h = hitTest (p, m);
    switch (h.kind)
    {
        case Hit::Kind::dot:
            return removeDot (h.env, h.index);   // an extra dot goes; attack / hold answer why not
        case Hit::Kind::rHandle:
            return make (before, kPermMsg);
        case Hit::Kind::rPoint:
            return removeRelPt (h.index);
        case Hit::Kind::rLine:
            return insertRelAt (h.u);
        case Hit::Kind::line:
        {
            const Change c = insertAt (Env::amp, rnd (h.t));
            if (! c.changed && c.message.empty())
                return make (before, kExtraMsg);   // part3 dblclick: envInsert refused (no room)
            return c;
        }
        case Hit::Kind::bend:
            if (h.env == Env::amp)
            {
                setBend (h.index, 0);   // double-click a bend: straight
                refresh();
                return make (before);
            }
            if (m.alt)   // Alt + double-click on the pitch line: straight again (S:1130)
            {
                s_.pitch[size_t (h.index)].c = 0;
                refresh();
                return make (before);
            }
            return insertAt (Env::pitch, clampD (geom_.tOf (p.x), 0, kLenMax));   // on the pitch line: a dot on the curve
        case Hit::Kind::empty:
        {
            double f = geom_.fOfY (p.y);
            if (snap_)
                f = snapHz (f);
            return insertAt (Env::pitch, h.t, f);
        }
        default:
            return make (before);
    }
}

CurveEdit::Change CurveEdit::deleteAt (juce::Point<float> p)
{
    const State before = s_;
    if (g_.active)
        return make (before);
    const Hit h = hitTest (p, {});
    if (h.kind == Hit::Kind::rHandle)
        return make (before, kPermMsg);
    if (h.kind == Hit::Kind::rPoint)
        return removeRelPt (h.index);
    if (h.kind == Hit::Kind::dot)
        return removeDot (h.env, h.index);
    return make (before);
}

// ---------------------------------------------------------------- keys (S:1151-1169)

CurveEdit::Change CurveEdit::key (Key k, Mods m)
{
    const State before = s_;
    if (! sel_ || g_.active)
        return make (before);
    const Env e = sel_->env;
    const int i = sel_->index;
    if (i < 0 || i >= int (dotsOf (e).size()))
    {
        sel_.reset();
        return make (before);
    }
    if (k == Key::del)
        return removeDot (e, i);
    const int dx = k == Key::right ? 1 : k == Key::left ? -1 : 0;
    const int dy = k == Key::up ? 1 : k == Key::down ? -1 : 0;
    const double fine = m.shift ? 0.1 : 1.0;
    auto& pts = dotsOf (e);
    const int n = int (pts.size());
    Dot& q = pts[size_t (i)];
    if (dx != 0)
    {
        const double step = dx * fine;
        if (e == Env::amp)
        {
            const Span lim = ampTLim (i);
            // an old hold past the sound limit (L6) is not pulled back: it only goes down
            q.t = clampD (q.t + step, lim.lo, i == n - 1 ? std::max (lim.hi, q.t) : lim.hi);
        }
        else if (i > 0)
        {
            const double lo = pts[size_t (i) - 1].t + kGap;
            const double hi = i < n - 1 ? pts[size_t (i) + 1].t - kGap : kLenMax;
            q.t = clampD (q.t + step, lo, std::max (lo, hi));
        }
    }
    if (dy != 0)
    {
        if (e == Env::amp)
            q.v = clampD ((q.v <= 0.0005 && dy > 0 ? 0.01 : q.v) * std::pow (10.0, dy * fine / 20), i == 1 ? kAttackLevelMin : 0.0, 1);
        else
        {
            const double mid = dsp::hzToMidi (q.v);
            q.v = clampD (dsp::midiToHz (m.shift ? mid + dy * 0.1 : jsRound (mid) + dy),
                          bd::uimath::StageGeom::kFmin, bd::uimath::StageGeom::kFmax);
        }
    }
    refresh();
    return make (before);
}

// ---------------------------------------------------------------- text (S:711-715, 552, 551)

std::string CurveEdit::fmtMs (double t)
{
    return trimZero (fixed (t >= 100 ? jsRound (t) : jsRound (t * 10) / 10, 1)) + " ms";
}

std::string CurveEdit::fmtDb (double g)
{
    if (g <= 0.0005)
        return "-inf dB";
    std::string s = fixed (20 * std::log10 (g), 1);
    if (s == "-0.0")
        s = "0.0";
    return s + " dB";
}

std::string CurveEdit::fmtHz (double f)
{
    if (f >= 1000)
        return fixed (f / 1000, 2) + " kHz";
    return (f >= 100 ? fixed (jsRound (f), 0) : fixed (f, 1)) + " Hz";
}

std::string CurveEdit::noteOf (double f)
{
    static const char* const names[] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const double m = dsp::hzToMidi (f);
    const int n = int (jsRound (m)), c = int (jsRound ((m - n) * 100));
    std::string s = std::string (names[((n % 12) + 12) % 12]) + std::to_string (int (std::floor (n / 12.0)) - 1);
    if (c != 0)
        s += (c > 0 ? " +" : " -") + std::to_string (std::abs (c));
    return s;
}

double CurveEdit::snapHz (double f) { return dsp::midiToHz (jsRound (dsp::hzToMidi (f))); }

std::string CurveEdit::readout (juce::Point<float> p, Mods m) const
{
    const Hit h = g_.active ? g_.hit : hitTest (p, m);
    switch (h.kind)
    {
        case Hit::Kind::dot:
        {
            const int i = g_.active ? g_.index : h.index;
            const auto& pts = shownOf (h.env);
            if (i < 0 || i >= int (pts.size()))
                return {};
            const Dot& q = pts[size_t (i)];
            return h.env == Env::amp ? fmtMs (q.t) + kGapTxt + fmtDb (q.v)
                                     : fmtMs (q.t) + kGapTxt + fmtHz (q.v) + kGapTxt + noteOf (q.v);
        }
        case Hit::Kind::line:
            return fmtMs (rnd (h.t)) + kGapTxt + fmtDb (ampAt (h.t));
        case Hit::Kind::bend:
        {
            const double cv = h.env == Env::pitch ? s_.pitch[size_t (h.index)].c : bendOf (h.index);
            const int c = int (jsRound (cv * 100));
            return "bend " + std::string (c > 0 ? "+" : "") + std::to_string (c);
        }
        case Hit::Kind::empty:
        {
            double f = geom_.fOfY (p.y);
            if (snap_)
                f = snapHz (f);
            return fmtMs (clampD (geom_.tOf (p.x), 0, kLenMax)) + kGapTxt + fmtHz (f) + kGapTxt + noteOf (f);
        }
        case Hit::Kind::rHandle:
            return "R " + fmtMs (s_.relMs);
        case Hit::Kind::rPoint:
        {
            const int i = g_.active ? g_.index : h.index;
            if (i < 0 || i >= relCount())
                return {};
            const bd::RelPt& q = s_.relPts[size_t (i)];
            return fmtMs (s_.amp.back().t + q.u * s_.relMs) + kGapTxt + fmtDb (s_.amp.back().v * q.k);
        }
        case Hit::Kind::rLine:
            return fmtMs (rnd (h.t)) + kGapTxt + fmtDb (relLevelAt (h.u));
        case Hit::Kind::none:
            break;
    }
    return {};
}

}  // namespace bd::plugin::ui
