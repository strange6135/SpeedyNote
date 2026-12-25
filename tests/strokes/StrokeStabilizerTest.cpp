// ============================================================================
// Standalone test for source/strokes/StrokeStabilizer (no Qt needed)
// ============================================================================
// Build and run from the repository root, e.g.:
//   g++ -std=c++17 -O2 -Isource/strokes tests/strokes/StrokeStabilizerTest.cpp
//       source/strokes/StrokeStabilizer.cpp -o stabilizer_test   (one line)
//   cl /std:c++17 /EHsc /O2 /Isource/strokes tests/strokes/StrokeStabilizerTest.cpp
//       source/strokes/StrokeStabilizer.cpp                      (one line)
// The sink below mimics PenController (1.5 px decimation, end point kept).
// ============================================================================
#include "StrokeStabilizer.h"

#include <cmath>
#include <cstdio>
#include <random>
#include <vector>

using namespace StrokeStabilizer;

struct Pt { double x, y, p; };

// Mimics PenController: decimation at 1.5 screen px, keeps pressure peak.
struct TestSink : Sink {
    std::vector<Pt> pts;
    double zoom = 1.0;
    bool keep = false;
    void stabilizedEndPoint(double x, double y, double p) override
    {
        keep = true; stabilizedPoint(x, y, p); keep = false;
    }
    void stabilizedPoint(double x, double y, double p) override
    {
        if (!std::isfinite(x) || !std::isfinite(y) || !std::isfinite(p)) { nonFinite = true; }
        if (!pts.empty()) {
            const double dx = x - pts.back().x, dy = y - pts.back().y;
            const double th = 1.5 / zoom;
            const double d2 = dx * dx + dy * dy;
            if (d2 < th * th && !(keep && d2 > 0)) {
                if (p > pts.back().p) pts.back().p = p;
                return;
            }
        }
        pts.push_back({x, y, p});
    }
    int strokePointCount() const override { return (int)pts.size(); }
    void strokePointAt(int i, double& x, double& y, double& p) const override
    {
        x = pts[i].x; y = pts[i].y; p = pts[i].p;
    }
    void setStrokePointPressure(int i, double p) override { pts[i].p = p; }
    bool nonFinite = false;
};

static int failures = 0;
#define CHECK(c, msg) do { if (!(c)) { std::printf("  FAIL: %s\n", msg); ++failures; } } while (0)

// Mean absolute deviation from the line y = 100 (for points away from the ends)
static double jitter(const std::vector<Pt>& pts)
{
    double s = 0; int n = 0;
    for (const Pt& p : pts) if (p.x > 20 && p.x < 380) { s += std::abs(p.y - 100); ++n; }
    return n ? s / n : 0;
}

// Sum of absolute turning angles: a measure of wiggliness
static double turning(const std::vector<Pt>& pts)
{
    double t = 0;
    for (size_t i = 2; i < pts.size(); ++i) {
        double a1 = std::atan2(pts[i-1].y - pts[i-2].y, pts[i-1].x - pts[i-2].x);
        double a2 = std::atan2(pts[i].y - pts[i-1].y, pts[i].x - pts[i-1].x);
        double d = a2 - a1;
        while (d > 3.14159265) d -= 2 * 3.14159265;
        while (d < -3.14159265) d += 2 * 3.14159265;
        t += std::abs(d);
    }
    return t;
}

static std::vector<Pt> run(const Settings& s, const std::vector<Pt>& input, double zoom = 1.0,
                           int dtMs = 8, bool* nonFinite = nullptr)
{
    TestSink sink;
    sink.zoom = zoom;
    Stabilizer st;
    sink.stabilizedPoint(input[0].x, input[0].y, input[0].p);  // first point, as PenController
    st.begin(s, input[0].x, input[0].y, input[0].p, 1000, zoom);
    for (size_t i = 1; i < input.size(); ++i) {
        if (st.isActive())
            st.feed(sink, input[i].x, input[i].y, input[i].p, 1000 + (int64_t)i * dtMs);
        else
            sink.stabilizedPoint(input[i].x, input[i].y, input[i].p);  // PenController's direct path
    }
    st.finish(sink);
    if (nonFinite) *nonFinite = sink.nonFinite;
    return sink.pts;
}

int main()
{
    std::mt19937 rng(42);
    std::normal_distribution<double> noise(0.0, 1.2);

    // A touchpad-like jittery horizontal line, 4 px per event, ending at (400, 100)
    std::vector<Pt> line;
    for (int i = 0; i <= 100; ++i) line.push_back({4.0 * i, 100 + (i == 0 || i == 100 ? 0 : noise(rng)), 1.0});

    Settings off;
    Settings rec;  rec.averaging = Averaging::VelocityGaussian; rec.preprocessor = Preprocessor::Deadzone;

    std::printf("Raw vs stabilized jitter / turning:\n");
    auto raw = run(off, line);
    std::printf("  raw:                 points=%zu jitter=%.3f turning=%.2f\n", raw.size(), jitter(raw), turning(raw));
    CHECK(raw.size() == line.size(), "inactive stabilizer leaves input to the caller (nothing added)" );

    struct Combo { const char* name; Averaging a; Preprocessor p; };
    Combo combos[] = {
        {"none+deadzone", Averaging::None, Preprocessor::Deadzone},
        {"none+inertia", Averaging::None, Preprocessor::Inertia},
        {"arith", Averaging::Arithmetic, Preprocessor::None},
        {"arith+deadzone", Averaging::Arithmetic, Preprocessor::Deadzone},
        {"arith+inertia", Averaging::Arithmetic, Preprocessor::Inertia},
        {"gauss", Averaging::VelocityGaussian, Preprocessor::None},
        {"gauss+deadzone", Averaging::VelocityGaussian, Preprocessor::Deadzone},
        {"gauss+inertia", Averaging::VelocityGaussian, Preprocessor::Inertia},
    };
    for (const Combo& c : combos) {
        Settings s; s.averaging = c.a; s.preprocessor = c.p;
        bool nf = false;
        auto out = run(s, line, 1.0, 8, &nf);
        std::printf("  %-20s points=%zu jitter=%.3f turning=%.2f end=(%.2f,%.2f)\n", c.name, out.size(),
                    jitter(out), turning(out), out.back().x, out.back().y);
        CHECK(!nf, "all coordinates finite");
        CHECK(std::abs(out.back().x - 400) < 1e-6 && std::abs(out.back().y - 100) < 1e-6,
              "finish() ends the stroke exactly at the last input point");
        CHECK(turning(out) < turning(raw), "smoother than the raw input");
        // Without finishing, the stroke stops short (the stabilizer lags)
        s.finalizeStroke = false;
        auto open = run(s, line);
        CHECK(open.back().x <= 400 + 1e-9, "no overshoot without finishing");
    }

    // Monotonic x for the recommended combo on a straight line (no backtracking)
    {
        auto out = run(rec, line);
        bool mono = true;
        for (size_t i = 1; i < out.size(); ++i) if (out[i].x < out[i-1].x - 1e-9) mono = false;
        CHECK(mono, "recommended stabilizer never moves backwards on a straight stroke");
    }

    // Zoom invariance: same screen-space input at zoom 2 gives the same shape scaled by 1/2
    {
        std::vector<Pt> half;
        for (const Pt& p : line) half.push_back({p.x / 2, p.y / 2, p.p});
        auto a = run(rec, line, 1.0);
        auto b = run(rec, half, 2.0);
        bool same = a.size() == b.size();
        for (size_t i = 0; same && i < a.size(); ++i)
            if (std::abs(a[i].x - 2 * b[i].x) > 1e-6 || std::abs(a[i].y - 2 * b[i].y) > 1e-6) same = false;
        CHECK(same, "parameters are in screen pixels (zoom-invariant)");
    }

    // Cusp: a V. With cusp detection the stroke reaches the tip; without, it rounds it.
    {
        std::vector<Pt> v;
        for (int i = 0; i <= 30; ++i) v.push_back({100.0 + 3 * i, 100.0 + 3 * i, 1.0});
        for (int i = 1; i <= 30; ++i) v.push_back({190.0 + 3 * i, 190.0 - 3 * i, 1.0});
        Settings s = rec; s.deadzoneRadius = 4.0;
        auto tipDist = [](const std::vector<Pt>& pts) {
            double best = 1e9;
            for (const Pt& p : pts) best = std::min(best, std::hypot(p.x - 190, p.y - 190));
            return best;
        };
        // A V turns by 90 degrees exactly; make it sharper so the 90-degree test fires
        std::vector<Pt> sharp;
        for (int i = 0; i <= 30; ++i) sharp.push_back({100.0 + 3 * i, 100.0 + 3 * i, 1.0});
        for (int i = 1; i <= 30; ++i) sharp.push_back({190.0 - 1.0 * i, 190.0 - 3 * i, 1.0});
        s.cuspDetection = true;
        auto withCusp = run(s, sharp);
        s.cuspDetection = false;
        auto noCusp = run(s, sharp);
        std::printf("Cusp: tip distance with detection %.2f, without %.2f\n", tipDist(withCusp), tipDist(noCusp));
        CHECK(tipDist(withCusp) < tipDist(noCusp), "cusp detection keeps the corner sharper");
        CHECK(tipDist(withCusp) < 1.6, "cusp detection reaches the tip");
        (void)v;
    }

    // Degenerate inputs: all events identical, identical timestamps, tiny strokes
    {
        std::vector<Pt> still(20, Pt{50, 50, 0.5});
        for (const Combo& c : combos) {
            Settings s; s.averaging = c.a; s.preprocessor = c.p;
            bool nf = false;
            auto out = run(s, still, 1.0, 0, &nf);
            CHECK(!nf && out.size() == 1, "a stroke that never moves stays one point");
        }
        std::vector<Pt> click = {{10, 10, 1}};
        auto out = run(rec, click);
        CHECK(out.size() == 1, "a click is one point");
        std::vector<Pt> two = {{10, 10, 1}, {10.5, 10, 1}};
        out = run(rec, two);
        CHECK(out.size() == 2 && out.back().x == 10.5, "a tiny stroke still ends at the pointer");
        bool nf = false;
        out = run(rec, line, 0.0, 0, &nf);  // zoom 0 guarded, zero time steps
        CHECK(!nf, "zero zoom and zero time steps stay finite");
    }

    // Pressure inference
    {
        PressureInference pi;
        double p0 = pi.begin(0, 0, 0);
        std::printf("Pressure: touch-down %.3f\n", p0);
        CHECK(p0 > 0.1 && p0 < 0.4, "a stroke starts light");
        // Slow: 1 px per 8 ms
        double p = 0; for (int i = 1; i <= 60; ++i) p = pi.next(i * 1.0, 0, i * 8);
        double slow = p;
        // Fast: 25 px per 8 ms
        for (int i = 1; i <= 60; ++i) p = pi.next(60 + i * 25.0, 0, 480 + i * 8);
        double fast = p;
        std::printf("Pressure: slow %.3f fast %.3f\n", slow, fast);
        CHECK(slow > 0.9 && slow <= 1.0, "slow movement inks at about full width");
        CHECK(fast > 0.4 && fast < 0.7, "fast movement inks at about half width");
        // A zero-distance move keeps the pressure
        double before = pi.next(1600, 0, 1000);
        double same = pi.next(1600, 0, 1008);
        CHECK(std::abs(before - same) < 1e-12, "a move that does not move keeps the pressure");
        // Clock going backwards stays in range
        double back = pi.next(1610, 0, 0);
        CHECK(back >= 0 && back <= 1, "clock going backwards stays in range");
        // Swell: pressure rises over the first events of a steady slow stroke
        PressureInference pj; pj.begin(0, 0, 0);
        double a1 = pj.next(2, 0, 8), a5 = 0;
        for (int i = 2; i <= 5; ++i) a5 = pj.next(2.0 * i, 0, 8 * i);
        CHECK(a5 > a1, "pressure swells at the start of a stroke");
    }

    std::printf(failures ? "\n%d FAILURE(S)\n" : "\nALL PASSED\n", failures);
    return failures ? 1 : 0;
}
