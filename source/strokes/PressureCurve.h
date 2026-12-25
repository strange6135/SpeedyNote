#pragma once

// ============================================================================
// PressureCurve / PressureSmoother - how stylus pressure becomes ink width
// ============================================================================
// Ported from ProCraft (https://github.com/bearcraft-studios/procraft),
// crates/engine/src/curve.rs (the response curve) and the pressure smoothing
// of crates/engine/src/stroke.rs. ProCraft is MIT OR Apache-2.0; used here
// under the MIT licence, see thirdparty/procraft/LICENSE-MIT.
// Copyright (c) 2026 ArtCraft Team and the ProCraft contributors.
//
// No Qt: unit-tested on its own (tests/strokes/PressureCurveTest.cpp).
// ============================================================================

#include <array>
#include <cstdint>
#include <vector>

namespace StrokePressure {

struct CurvePoint {
    double x = 0.0;
    double y = 0.0;
};

/**
 * @brief A response curve [0, 1] -> [0, 1] through control points.
 *
 * A natural cubic spline through the points (it may swing past them), held
 * level beyond the first and the last, sampled at STEPS places and read in a
 * straight line between them, as ProCraft (and brush files) bend theirs.
 */
class PressureCurve {
public:
    static constexpr int STEPS = 1024;

    PressureCurve();  ///< Linear
    /// Points are clamped to the unit square and sorted by x; of points
    /// sharing an x the first wins. Fewer than two give the linear curve.
    explicit PressureCurve(const std::vector<CurvePoint>& points);

    double eval(double x) const;
    const std::vector<CurvePoint>& points() const { return m_points; }
    bool isLinear() const;

    // ProCraft's two stock curves, and the identity
    static std::vector<CurvePoint> linearPoints();
    /// Rises fast: a light touch already gives most of the line.
    static std::vector<CurvePoint> firmPoints();
    /// Eases in: light touches stay light.
    static std::vector<CurvePoint> softPoints();

private:
    std::vector<CurvePoint> m_points;
    std::array<float, STEPS> m_table{};
};

/**
 * @brief Smooths pressure changes the same at any sample rate.
 *
 * ProCraft's pressure streamline: each sample moves the pressure towards the
 * new reading by 1 - keep^steps, where steps is how many samples at 240 Hz the
 * time since the last one stands for. So a 100 Hz and a 266 Hz tablet feel the
 * same. @p amount 0 = off, 1 = strongest.
 */
class PressureSmoother {
public:
    double begin(double amount, double pressure, std::int64_t timeMs);
    double next(double pressure, std::int64_t timeMs);

private:
    double m_keep = 0.0;
    double m_pressure = 0.0;
    std::int64_t m_lastTime = 0;
};

/**
 * @brief The whole stylus pressure response.
 *
 * raw -> divided by @p fullPressure (the reading that already means full
 * width, from calibration; harder presses stay full) -> curve.
 */
struct PressureResponse {
    std::vector<CurvePoint> curve = PressureCurve::linearPoints();
    double fullPressure = 1.0;  ///< 0.2..1
    double smoothing = 0.0;     ///< 0..1

    /// The curve's input for a raw reading.
    double scaled(double raw) const;
};

}  // namespace StrokePressure
