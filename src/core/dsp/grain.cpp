#include "core/dsp/grain.h"

#include "core/jsmath.h"

#include <algorithm>

namespace bd::dsp
{

namespace
{
    constexpr double kPi = 3.141592653589793; // Math.PI
}

// kick.js:431-440
int grainEnv (double* env, int n, double delayMs, double attackMs, double decayMs, double holdMs, double sr) noexcept
{
    std::fill (env, env + n, 0.0);
    const int d = static_cast<int> (jsRound ((delayMs / 1000) * sr));
    const int a = static_cast<int> (jsRound ((attackMs / 1000) * sr));
    const double k = -3 / ((decayMs / 1000) * sr);
    const int hd = static_cast<int> (jsRound ((holdMs / 1000) * sr));
    int last = 0;
    for (int i = d; i < n; i++)
    {
        const int j = i - d;
        double v;
        if (j < a)
            v = 0.5 - 0.5 * jsm::cos ((kPi * (j + 1)) / (a + 1));
        else if (j < a + hd)
            v = 1;
        else
        {
            v = jsm::pow (10, (j - a - hd) * k);
            if (v < 1e-5)
                break;
        }
        if (i >= 0) // a typed array ignores a write at a negative index
            env[i] = v;
        last = i;
    }
    return last;
}

// kick.js:441-447
void normGrain (double* f, int n, const double* env, int last, double gain) noexcept
{
    double s = 0, e = 0;
    for (int i = 0; i <= last; i++)
    {
        const double w = env[i] * env[i];
        s += f[i] * f[i] * w;
        e += w;
    }
    const double g = e > 0 && s > 0 ? gain / jsm::sqrt (s / e) : 0;
    for (int i = 0; i <= last; i++)
        f[i] *= env[i] * g;
    for (int i = last + 1; i < n; i++)
        f[i] = 0;
}

} // namespace bd::dsp
