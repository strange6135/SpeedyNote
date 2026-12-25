// ============================================================================
// PressureCurve / PressureSmoother - Implementation
// ============================================================================
// Ported from ProCraft (MIT, see thirdparty/procraft/LICENSE-MIT):
//   crates/engine/src/curve.rs   - sampled(), second_derivatives(), spline(),
//                                  eval(), the firm and soft stock curves
//   crates/engine/src/stroke.rs  - pressure_keep() and the per-sample step
//                                  count (PEN_RATE, BATCHED_MS, MOST_STEPS)
// ============================================================================

#include "PressureCurve.h"

#include <algorithm>
#include <cmath>

namespace StrokePressure {

namespace {

constexpr double kPenRate = 240.0;   ///< Samples a second the smoothing is tuned at
constexpr double kBatchedMs = 0.5;   ///< Closer than this: one batch, one step
constexpr double kMostSteps = 24.0;  ///< A long pause counts for no more than this

/// A natural cubic spline's second derivatives at the knots (none at either end).
std::vector<double> secondDerivatives(const std::vector<CurvePoint>& knots)
{
    const size_t n = knots.size();
    std::vector<double> m(n, 0.0);
    if (n < 3) {
        return m;
    }
    // The tridiagonal system for the inner knots, solved forward then back
    std::vector<double> diag(n, 0.0);
    std::vector<double> rhs(n, 0.0);
    for (size_t i = 1; i + 1 < n; ++i) {
        const CurvePoint& p0 = knots[i - 1];
        const CurvePoint& p1 = knots[i];
        const CurvePoint& p2 = knots[i + 1];
        const double h0 = p1.x - p0.x;
        const double h1 = p2.x - p1.x;
        double d = 2.0 * (h0 + h1);
        double r = 6.0 * ((p2.y - p1.y) / h1 - (p1.y - p0.y) / h0);
        if (i > 1) {
            const double w = h0 / diag[i - 1];
            d -= w * h0;
            r -= w * rhs[i - 1];
        }
        diag[i] = d;
        rhs[i] = r;
    }
    for (size_t i = n - 2; i >= 1; --i) {
        const double h1 = knots[i + 1].x - knots[i].x;
        const double next = (i + 1 < n - 1) ? m[i + 1] : 0.0;
        m[i] = (rhs[i] - h1 * next) / diag[i];
        if (i == 1) {
            break;
        }
    }
    return m;
}

/// The spline through the knots with second derivatives @p bends at @p x,
/// level beyond its ends.
double spline(const std::vector<CurvePoint>& knots, const std::vector<double>& bends, double x)
{
    if (knots.empty()) {
        return x;
    }
    if (x <= knots.front().x) {
        return knots.front().y;
    }
    if (x >= knots.back().x) {
        return knots.back().y;
    }
    const auto upper = std::partition_point(knots.begin(), knots.end(),
                                            [x](const CurvePoint& p) { return p.x <= x; });
    const size_t i = static_cast<size_t>(std::max<std::ptrdiff_t>(0, (upper - knots.begin()) - 1));
    if (i + 1 >= knots.size()) {
        return knots.back().y;
    }
    const CurvePoint& p0 = knots[i];
    const CurvePoint& p1 = knots[i + 1];
    const double h = p1.x - p0.x;
    if (h <= 0.0) {
        return p0.y;
    }
    const double a = (p1.x - x) / h;
    const double b = 1.0 - a;
    return a * p0.y + b * p1.y
        + ((a * a * a - a) * bends[i] + (b * b * b - b) * bends[i + 1]) * h * h / 6.0;
}

}  // namespace

// ============================================================================
// PressureCurve
// ============================================================================

PressureCurve::PressureCurve() : PressureCurve(linearPoints()) {}

PressureCurve::PressureCurve(const std::vector<CurvePoint>& points)
{
    std::vector<CurvePoint> pts;
    pts.reserve(points.size());
    for (const CurvePoint& p : points) {
        if (std::isfinite(p.x) && std::isfinite(p.y)) {
            pts.push_back({std::clamp(p.x, 0.0, 1.0), std::clamp(p.y, 0.0, 1.0)});
        }
    }
    std::stable_sort(pts.begin(), pts.end(),
                     [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
    // Of points sharing an x, the first wins
    std::vector<CurvePoint> unique;
    for (const CurvePoint& p : pts) {
        if (unique.empty() || std::abs(p.x - unique.back().x) >= 1e-6) {
            unique.push_back(p);
        }
    }
    if (unique.size() < 2) {
        unique = linearPoints();
    }
    m_points = unique;

    // Sample: the points scaled up by the steps, the spline read at each
    // whole step, and that taken over one step less (so a curve ending below
    // the top comes out a little higher), held to 0..1.
    const double n = static_cast<double>(STEPS);
    std::vector<CurvePoint> knots;
    knots.reserve(m_points.size());
    for (const CurvePoint& p : m_points) {
        knots.push_back({p.x * n, p.y * n});
    }
    const std::vector<double> bends = secondDerivatives(knots);
    for (int i = 0; i < STEPS; ++i) {
        const double v = spline(knots, bends, static_cast<double>(i)) / (n - 1.0);
        m_table[static_cast<size_t>(i)] = static_cast<float>(std::clamp(v, 0.0, 1.0));
    }
}

double PressureCurve::eval(double x) const
{
    x = std::isfinite(x) ? std::clamp(x, 0.0, 1.0) : 0.0;
    const double f = x * (STEPS - 1);
    const int i = static_cast<int>(std::floor(f));
    auto at = [this](int k) { return static_cast<double>(m_table[static_cast<size_t>(std::min(k, STEPS - 1))]); };
    const double a = at(i);
    const double b = at(i + 1);
    return a + (b - a) * (f - i);
}

bool PressureCurve::isLinear() const
{
    for (const CurvePoint& p : m_points) {
        if (std::abs(p.x - p.y) > 1e-6) {
            return false;
        }
    }
    return true;
}

std::vector<CurvePoint> PressureCurve::linearPoints()
{
    return {{0.0, 0.0}, {1.0, 1.0}};
}

std::vector<CurvePoint> PressureCurve::firmPoints()
{
    return {{0.0, 0.0}, {0.35, 0.6}, {1.0, 1.0}};
}

std::vector<CurvePoint> PressureCurve::softPoints()
{
    return {{0.0, 0.0}, {0.5, 0.3}, {1.0, 1.0}};
}

// ============================================================================
// PressureSmoother
// ============================================================================

double PressureSmoother::begin(double amount, double pressure, std::int64_t timeMs)
{
    // ProCraft's pressure_keep(): how much of the old pressure one 240 Hz
    // sample keeps.
    const double a = std::clamp(amount, 0.0, 1.0);
    m_keep = (a > 0.0) ? 0.999 * std::pow(a, 0.0625) : 0.0;
    m_pressure = pressure;
    m_lastTime = timeMs;
    return m_pressure;
}

double PressureSmoother::next(double pressure, std::int64_t timeMs)
{
    if (m_keep <= 0.0) {
        m_lastTime = timeMs;
        m_pressure = pressure;
        return pressure;
    }
    const double interval = 1000.0 / kPenRate;
    const double since = std::abs(static_cast<double>(timeMs - m_lastTime));
    const bool batched = since < kBatchedMs;
    const double steps = (batched || since <= 0.0) ? 1.0 : std::min(since / interval, kMostSteps);
    m_lastTime = timeMs;
    m_pressure += (pressure - m_pressure) * (1.0 - std::pow(m_keep, steps));
    return m_pressure;
}

// ============================================================================
// PressureResponse
// ============================================================================

double PressureResponse::scaled(double raw) const
{
    const double full = std::clamp(fullPressure, 0.2, 1.0);
    const double r = std::isfinite(raw) ? std::clamp(raw, 0.0, 1.0) : 0.0;
    return std::min(1.0, r / full);
}

}  // namespace StrokePressure
