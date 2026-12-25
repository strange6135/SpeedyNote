// ============================================================================
// Standalone test for source/strokes/PressureCurve (no Qt needed)
// ============================================================================
// Build and run from the repository root, e.g.:
//   g++ -std=c++17 -O2 -Isource/strokes tests/strokes/PressureCurveTest.cpp
//       source/strokes/PressureCurve.cpp -o pressure_test        (one line)
// The expected values mirror ProCraft's own curve.rs tests.
// ============================================================================
#include "PressureCurve.h"

#include <cmath>
#include <cstdio>

using namespace StrokePressure;

static int failures = 0;
#define CHECK(c, msg) do { if (!(c)) { std::printf("  FAIL: %s\n", msg); ++failures; } } while (0)

int main()
{
    // Linear is the identity
    {
        PressureCurve c;
        bool ok = true;
        for (int i = 0; i <= 100; ++i) {
            const double x = i / 100.0;
            if (std::abs(c.eval(x) - x) > 1e-5) ok = false;
        }
        CHECK(ok, "linear curve is the identity");
        CHECK(c.isLinear(), "linear curve says so");
    }

    // ProCraft: passes near its points as a natural spline, swinging above the chord
    {
        PressureCurve c({{0.0, 0.0}, {0.3, 0.6}, {0.7, 0.7}, {1.0, 1.0}});
        std::printf("spline: f(0.3)=%.4f f(0.7)=%.4f f(0.5)=%.4f\n", c.eval(0.3), c.eval(0.7), c.eval(0.5));
        CHECK(std::abs(c.eval(0.3) - 0.6) < 2e-3, "passes through (0.3, 0.6)");
        CHECK(std::abs(c.eval(0.7) - 0.7) < 2e-3, "passes through (0.7, 0.7)");
        CHECK(c.eval(0.5) > 0.65 + 1e-3, "natural spline swings above the chord");
    }

    // Stock curves
    {
        PressureCurve firm(PressureCurve::firmPoints());
        PressureCurve soft(PressureCurve::softPoints());
        std::printf("firm: f(0.2)=%.3f f(0.5)=%.3f   soft: f(0.2)=%.3f f(0.5)=%.3f\n",
                    firm.eval(0.2), firm.eval(0.5), soft.eval(0.2), soft.eval(0.5));
        CHECK(firm.eval(0.2) > 0.2 && firm.eval(0.5) > 0.5, "firm gives more for a light touch");
        CHECK(soft.eval(0.2) < 0.2 && soft.eval(0.5) < 0.5, "soft keeps light touches light");
        CHECK(std::abs(firm.eval(0.0)) < 1e-6 && std::abs(firm.eval(1.0) - 1.0) < 1e-3, "ends held");
        bool mono = true;
        for (int i = 1; i <= 1000; ++i)
            if (firm.eval(i / 1000.0) + 1e-6 < firm.eval((i - 1) / 1000.0) ||
                soft.eval(i / 1000.0) + 1e-6 < soft.eval((i - 1) / 1000.0)) mono = false;
        CHECK(mono, "stock curves never fall");
    }

    // Degenerate input
    {
        PressureCurve one({{0.5, 0.5}});
        CHECK(one.isLinear(), "one point gives the linear curve");
        PressureCurve dup({{0.0, 0.0}, {0.5, 0.9}, {0.5, 0.1}, {1.0, 1.0}});
        CHECK(std::abs(dup.eval(0.5) - 0.9) < 3e-3, "of points sharing an x the first wins");
        PressureCurve wild({{-1.0, 2.0}, {0.5, std::nan("")}, {2.0, -1.0}});
        bool inRange = true;
        for (int i = 0; i <= 100; ++i) { double v = wild.eval(i / 100.0); if (!(v >= 0 && v <= 1)) inRange = false; }
        CHECK(inRange, "out-of-range points are clamped, NaN dropped");
        CHECK(PressureCurve().eval(std::nan("")) == 0.0, "NaN input reads as 0");
        CHECK(std::abs(PressureCurve().eval(3.0) - 1.0) < 1e-6, "input above 1 reads as 1");
    }

    // Full-pressure calibration
    {
        PressureResponse r;
        r.fullPressure = 0.6;
        CHECK(std::abs(r.scaled(0.3) - 0.5) < 1e-9, "half of the calibrated full is half");
        CHECK(r.scaled(0.9) == 1.0, "harder than full stays full");
        r.fullPressure = 0.0;
        CHECK(std::abs(r.scaled(0.1) - 0.5) < 1e-9, "full pressure is held at 0.2 or more");
    }

    // Pressure smoothing: off passes through; on, the same at any sample rate
    {
        PressureSmoother s;
        s.begin(0.0, 0.2, 0);
        CHECK(s.next(0.8, 4) == 0.8, "off passes the pressure through");

        // Integer ms timestamps: compare 100 Hz and 250 Hz (whole ms steps)
        auto settleMs = [](int stepMs) {
            PressureSmoother sm;
            sm.begin(0.5, 0.0, 0);
            double p = 0.0;
            for (int t = stepMs; t <= 40; t += stepMs) p = sm.next(1.0, t);
            return p;
        };
        const double a = settleMs(10), b = settleMs(4);
        std::printf("smoothing after 40 ms: 100 Hz %.4f, 250 Hz %.4f\n", a, b);
        CHECK(std::abs(a - b) < 1e-9, "the same after the same time at any rate");
        CHECK(a > 0.0 && a < 1.0, "smoothing lags the pressure");

        PressureSmoother st;
        st.begin(1.0, 0.0, 0);
        double p = st.next(1.0, 4);
        CHECK(p >= 0.0 && p < 0.01, "strongest smoothing barely moves");
        PressureSmoother back;
        back.begin(0.3, 0.5, 100);
        double q = back.next(0.7, 50);  // clock went back
        CHECK(q >= 0.5 && q <= 0.7, "clock going back stays between old and new");
        PressureSmoother pause;
        pause.begin(0.3, 0.0, 0);
        double r = pause.next(1.0, 100000);  // long pause: at most 24 steps
        const double keep = 0.999 * std::pow(0.3, 0.0625);
        CHECK(std::abs(r - (1.0 - std::pow(keep, 24.0))) < 1e-12, "a long pause counts as at most 24 steps");
    }

    std::printf(failures ? "\n%d FAILURE(S)\n" : "\nALL PASSED\n", failures);
    return failures ? 1 : 0;
}
