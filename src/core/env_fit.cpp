#include "core/env_fit.h"

#include <algorithm>
#include <cmath>

#include "core/dsp/curves.h"

namespace bd {

namespace {

double clampd(double v, double lo, double hi) { return v < lo ? lo : v > hi ? hi : v; }
double round1(double v) { return std::round(v * 10) / 10; }
double round2(double v) { return std::round(v * 100) / 100; }

// The page rule of holdPoint (sound.cpp holdPoint without a mark) on the amp curve alone: th = min(pitch end, len, 2400),
// walked back by 1 ms while the level is under 25 % of the peak.
double pageHoldTime(const LengthResult& a) {
    constexpr double kFloor = 0.25, kMax = 2400;
    double th = std::min(std::min(a.pitch.back().t, a.length), kMax), peak = 0;
    for (double t = 0; t <= a.length; t += 1) peak = std::max(peak, envLevel(a.amp, t));
    while (th > 1 && envLevel(a.amp, th) < peak * kFloor) th -= 1;
    return std::max(1.0, th);
}

}  // namespace

double envLevel(const std::vector<Dot>& amp, double t) {
    const std::size_t n = amp.size();
    if (n == 0) return 0;
    if (t <= amp[0].t) return amp[0].v;  // the curve starts at 0 (the zero dot at 0 ms)
    if (t >= amp[n - 1].t) return amp[n - 1].v;
    std::size_t s = 0;
    while (s < n - 2 && t >= amp[s + 1].t) s++;
    const Dot& a = amp[s];
    const Dot& b = amp[s + 1];
    const double d = b.t - a.t, x = d > 0 ? (t - a.t) / d : 1, y = dsp::curveY(x, a.c);
    return a.v + (b.v - a.v) * y;
}

int envInsert(std::vector<Dot>& amp, double t) {
    if (amp.size() < 3 || amp.size() >= kEnvMaxDots) return -1;
    for (std::size_t i = 1; i + 1 < amp.size(); i++) {
        if (t > amp[i].t + kEnvGap && t < amp[i + 1].t - kEnvGap) {
            const double x = (t - amp[i].t) / (amp[i + 1].t - amp[i].t), c = amp[i].c;
            const double g = envLevel(amp, t);
            amp[i].c = c * x;
            amp.insert(amp.begin() + static_cast<std::ptrdiff_t>(i) + 1, Dot{t, g, c * (1 - x)});
            return static_cast<int>(i) + 1;
        }
    }
    return -1;
}

bool envRemove(std::vector<Dot>& amp, int i) {
    if (i < 2 || static_cast<std::size_t>(i) + 2 > amp.size()) return false;
    const std::size_t k = static_cast<std::size_t>(i);
    amp[k - 1].c = clampd(amp[k - 1].c + amp[k].c, -1, 1);
    amp.erase(amp.begin() + static_cast<std::ptrdiff_t>(k));
    return true;
}

EnvFit fitEnv(const std::vector<Dot>& amp, int hold, double relMs, double relC, EnvFitMode mode) {
    EnvFit out;
    out.release.mode = SoundSpec::Release::Mode::time;
    out.release.ms = clampd(round1(relMs > 0 ? relMs : kEnvReleaseDefault), kEnvReleaseMin, kEnvReleaseMax);
    out.release.c = relC > 1 ? kEnvReleaseCDefault : clampd(relC, -1, 1);
    if (amp.size() < 2) {  // never from a spec (2..8 dots): the factory envelope
        out.amp = {Dot{0, 0, 0}, Dot{kEnvAttackMin, 1, 0}, Dot{200, 0.9, -0.2}, Dot{1200, 0, 0}};
        out.hold = 3;
        return out;
    }
    const int n = static_cast<int>(amp.size());
    const Dot& last = amp.back();
    hold = std::max(1, std::min(hold, n - 1));
    const bool drum = mode == EnvFitMode::drum ||
                      (mode == EnvFitMode::guess && last.v < 0.02 && amp[static_cast<std::size_t>(hold)].t < 0.35 * last.t);
    const int si = drum ? n - 1 : hold;
    const Dot& a0 = amp[0];
    std::vector<Dot>& e = out.amp;
    int i0 = 1;
    double ca = 0;
    if (a0.v < 0.01 && si > 1) {
        e.push_back(Dot{std::max(kEnvAttackMin, amp[1].t), amp[1].v, amp[1].c});
        ca = clampd(a0.c, -1, 1);
        i0 = 2;
    } else {
        e.push_back(Dot{std::max(kEnvAttackMin, a0.t), a0.v, a0.c});
    }
    for (int i = i0; i < si; i++) e.push_back(amp[static_cast<std::size_t>(i)]);
    e.push_back(Dot{amp[static_cast<std::size_t>(si)].t, drum ? 0 : amp[static_cast<std::size_t>(si)].v, 0});
    e.front().t = std::min(e.front().t, kEnvAttackMax);
    e.front().v = std::max(e.front().v, kEnvAttackLevelMin);
    e.insert(e.begin(), Dot{0, 0, ca});
    // e = [zero, attack, extra..., sustain]; the gap pass runs over the dots after the zero dot
    auto gapPass = [&e]() {
        for (std::size_t i = 2; i < e.size(); i++) e[i].t = std::max(e[i].t, e[i - 1].t + kEnvGap);
    };
    gapPass();
    while (e.size() > kEnvMaxDots) {
        std::size_t bi = 2;
        double bd = 1e9;
        for (std::size_t i = 2; i + 1 < e.size(); i++) {
            const Dot& a = e[i - 1];
            const Dot& b = e[i + 1];
            const double y = a.v + (b.v - a.v) * (e[i].t - a.t) / (b.t - a.t), d = std::abs(e[i].v - y);
            if (d < bd) {
                bd = d;
                bi = i;
            }
        }
        envRemove(e, static_cast<int>(bi));
    }
    for (std::size_t i = 1; i < e.size(); i++) {
        e[i].t = round1(e[i].t);
        e[i].v = round2(e[i].v);
    }
    e.back().t = clampd(e.back().t, kEnvSustainMin, kEnvSustainMax);
    gapPass();
    out.hold = static_cast<int>(e.size()) - 1;
    return out;
}

void envFit3(SoundSpec& spec) {
    std::vector<Dot>& amp = spec.amp;
    if (amp.size() < 4) return;  // zero, attack, hold: nothing to drop
    const Dot a = amp[1], h = amp.back();
    double bestC = 0, bestErr = 1e9;
    for (int ci = -100; ci <= 100; ci++) {
        const double c = ci / 100.0;
        double s = 0;
        for (int j = 1; j < 96; j++) {
            const double x = j / 96.0, d = envLevel(amp, a.t + (h.t - a.t) * x) - (a.v + (h.v - a.v) * dsp::curveY(x, c));
            s += d * d;
        }
        if (s < bestErr) {
            bestErr = s;
            bestC = c;
        }
    }
    amp = {amp[0], Dot{a.t, a.v, bestC}, Dot{h.t, h.v, 0}};
    spec.ampHold = 2;
}

EnvFit fitEnv(const SoundSpec& spec, EnvFitMode mode) {
    const LengthResult a = applyLength(spec, spec.length);
    int hold = a.ampHold;
    if (hold < 1 || static_cast<std::size_t>(hold) >= a.amp.size()) {
        const double th = pageHoldTime(a);
        hold = 1;
        for (std::size_t i = 1; i < a.amp.size(); i++)
            if (a.amp[i].t <= th + 1e-6) hold = static_cast<int>(i);
    }
    const bool timed = spec.release.mode == SoundSpec::Release::Mode::time;
    return fitEnv(a.amp, hold, timed ? spec.release.ms : 0, timed ? spec.release.c : 2, mode);
}

}  // namespace bd
