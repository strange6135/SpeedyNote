// ============================================================================
// StrokeStabilizer - Implementation
// ============================================================================
// Ported from Xournal++ (GPL-2.0-or-later):
//   src/core/control/tools/StrokeStabilizer.cpp   (Deadzone, Inertia,
//       Arithmetic, VelocityGaussian, finishing spline)
//   src/core/gui/inputdevices/PenInputHandler.cpp (inferPressureValue)
// The algorithms and their constants are Xournal++'s; the class layout (one
// class with switches instead of a diamond of virtual bases) and the noted
// guards are SpeedyNote's.
// ============================================================================

#include "StrokeStabilizer.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace StrokeStabilizer {

namespace {
constexpr double kPi = 3.14159265358979323846;
constexpr double kEpsilon = std::numeric_limits<double>::epsilon();
}  // namespace

// ============================================================================
// Stabilizer
// ============================================================================

void Stabilizer::begin(const Settings& settings, double x, double y, double pressure,
                       std::int64_t timeMs, double scale)
{
    m_settings = settings;
    m_settings.bufferSize = std::max(1, m_settings.bufferSize);
    m_settings.mass = std::max(1e-3, m_settings.mass);
    m_settings.drag = std::clamp(m_settings.drag, 0.0, 1.0);
    m_scale = (scale > 0.0 && std::isfinite(scale)) ? scale : 1.0;
    m_active = m_settings.isActive();
    if (!m_active) {
        return;
    }

    const Event first{x * m_scale, y * m_scale, pressure};
    m_lastEvent = first;
    m_lastPaintedEvent = first;
    m_lastLiveEvent = first;
    m_liveDirX = m_liveDirY = 0.0;
    m_speedX = m_speedY = 0.0;

    m_arithmetic.assign(static_cast<size_t>(m_settings.bufferSize), first);

    m_velocity.clear();
    VelocityEvent v;
    static_cast<Event&>(v) = first;
    m_velocity.push_front(v);
    m_lastEventTime = timeMs;
}

void Stabilizer::feed(Sink& sink, double x, double y, double pressure, std::int64_t timeMs)
{
    if (!m_active) {
        return;
    }
    m_lastEvent = Event{x * m_scale, y * m_scale, pressure};

    switch (m_settings.preprocessor) {
        case Preprocessor::Deadzone:
            processDeadzone(sink, timeMs);
            break;
        case Preprocessor::Inertia:
            processInertia(sink, timeMs);
            break;
        case Preprocessor::None:
            averageAndPaint(sink, m_lastEvent, timeMs);
            break;
    }
}

void Stabilizer::finish(Sink& sink)
{
    if (!m_active) {
        return;
    }
    m_active = false;
    if (!m_settings.finalizeStroke) {
        return;
    }
    rebalanceStrokePressures(sink);
    quadraticSplineTo(sink, m_lastEvent, /*endOfStroke=*/true);
}

// ----- Preprocessors --------------------------------------------------------

void Stabilizer::processDeadzone(Sink& sink, std::int64_t timeMs)
{
    const double radius = std::max(0.0, m_settings.deadzoneRadius);
    const double mx = m_lastEvent.x - m_lastPaintedEvent.x;
    const double my = m_lastEvent.y - m_lastPaintedEvent.y;
    const double norm = std::hypot(mx, my);

    if (norm <= radius) {
        // Inside the dead zone: drop it. Flush the averaging buffer so that a
        // change of direction after the pause is sharp.
        resetBuffer(m_lastPaintedEvent, timeMs);
        return;
    }
    const double ratio = (norm > 0.0) ? radius / norm : 0.0;

    if (m_settings.cuspDetection && (mx * m_liveDirX + my * m_liveDirY) < 0.0) {
        // Turned by more than 90 degrees: a cusp. Paint all the way to its tip
        // instead of letting the dead zone round it off ...
        quadraticSplineTo(sink, m_lastLiveEvent);

        // ... then the way back, through an artificial point one radius
        // behind the pointer on the line from the tip.
        const double dx = m_lastEvent.x - m_lastLiveEvent.x;
        const double dy = m_lastEvent.y - m_lastLiveEvent.y;
        const double dn = std::hypot(dx, dy);
        // SpeedyNote: clamped to 1 so the artificial point stays between the
        // tip and the pointer (Xournal++ divides unguarded).
        const double coeff = (dn > 0.0) ? std::min(1.0, radius / dn) : 0.0;

        m_liveDirX = coeff * dx;
        m_liveDirY = coeff * dy;

        m_lastPaintedEvent.x = m_lastEvent.x - m_liveDirX;
        m_lastPaintedEvent.y = m_lastEvent.y - m_liveDirY;
        m_lastPaintedEvent.pressure =
            coeff * m_lastLiveEvent.pressure + (1.0 - coeff) * m_lastEvent.pressure;

        drawEvent(sink, m_lastPaintedEvent);
        m_lastLiveEvent = m_lastEvent;
        resetBuffer(m_lastPaintedEvent, timeMs);
        return;
    }

    // Normal case: the painted point trails the pointer by the radius.
    m_lastLiveEvent = m_lastEvent;
    m_liveDirX = mx;
    m_liveDirY = my;

    const Event ev{m_lastEvent.x - ratio * mx, m_lastEvent.y - ratio * my, m_lastEvent.pressure};
    averageAndPaint(sink, ev, timeMs);
}

void Stabilizer::processInertia(Sink& sink, std::int64_t timeMs)
{
    // A spring pulls the painted point towards the pointer; drag slows it.
    const double ax = (m_lastEvent.x - m_lastPaintedEvent.x) / m_settings.mass;
    const double ay = (m_lastEvent.y - m_lastPaintedEvent.y) / m_settings.mass;
    const double oneMinusDrag = 1.0 - m_settings.drag;

    m_speedX = oneMinusDrag * m_speedX + ax;
    m_speedY = oneMinusDrag * m_speedY + ay;

    const Event ev{m_lastPaintedEvent.x + m_speedX, m_lastPaintedEvent.y + m_speedY,
                   m_lastEvent.pressure};
    averageAndPaint(sink, ev, timeMs);
}

// ----- Averaging -------------------------------------------------------------

void Stabilizer::averageAndPaint(Sink& sink, const Event& ev, std::int64_t timeMs)
{
    switch (m_settings.averaging) {
        case Averaging::None: {
            m_lastPaintedEvent = ev;
            drawEvent(sink, ev);
            return;
        }

        case Averaging::Arithmetic: {
            m_arithmetic.push_front(ev);
            m_arithmetic.pop_back();  // fixed length: overwrite the oldest

            Event sum{0.0, 0.0, 0.0};
            for (const Event& e : m_arithmetic) {
                sum.x += e.x;
                sum.y += e.y;
                sum.pressure += e.pressure;
            }
            const double d = static_cast<double>(m_arithmetic.size());
            sum.x /= d;
            sum.y /= d;
            sum.pressure /= d;

            m_lastPaintedEvent = sum;
            drawEvent(sink, sum);
            return;
        }

        case Averaging::VelocityGaussian: {
            VelocityEvent v;
            static_cast<Event&>(v) = ev;
            if (!m_velocity.empty()) {
                // Timestamps are whole milliseconds: several events can share
                // one. Never divide by zero (nor by a clock that went back).
                const VelocityEvent& last = m_velocity.front();
                std::int64_t lapse = timeMs - m_lastEventTime;
                if (lapse <= 0) {
                    lapse = 1;
                }
                v.velocity = std::hypot(ev.x - last.x, ev.y - last.y) / static_cast<double>(lapse);
            }
            m_velocity.push_front(v);
            m_lastEventTime = timeMs;

            // GIMP-like weights: Gaussian in the distance travelled since each
            // buffered event, so fast movement forgets the past quickly.
            const double sigma = m_settings.sigma;
            const double twoSigmaSquared = 2.0 * sigma * sigma;
            Event weighted{0.0, 0.0, 0.0};
            double sumOfWeights = 0.0;
            double sumOfVelocities = 0.0;

            auto it = m_velocity.cbegin();
            for (; it != m_velocity.cend(); ++it) {
                // The first weight is always 1.
                const double weight = (twoSigmaSquared > 0.0)
                    ? std::exp(-sumOfVelocities * sumOfVelocities / twoSigmaSquared)
                    : (it == m_velocity.cbegin() ? 1.0 : 0.0);
                if (weight < 0.01) {
                    break;
                }
                sumOfVelocities += it->velocity;
                weighted.x += weight * it->x;
                weighted.y += weight * it->y;
                weighted.pressure += weight * it->pressure;
                sumOfWeights += weight;
            }
            m_velocity.erase(it, m_velocity.cend());

            weighted.x /= sumOfWeights;
            weighted.y /= sumOfWeights;
            weighted.pressure /= sumOfWeights;

            m_lastPaintedEvent = weighted;
            drawEvent(sink, weighted);
            return;
        }
    }
}

void Stabilizer::resetBuffer(const Event& ev, std::int64_t timeMs)
{
    switch (m_settings.averaging) {
        case Averaging::None:
            return;
        case Averaging::Arithmetic:
            if (m_arithmetic.back() != ev) {
                m_arithmetic.assign(m_arithmetic.size(), ev);
            }
            return;
        case Averaging::VelocityGaussian:
            if (m_velocity.size() != 1 || m_lastEventTime != timeMs || m_velocity.front() != ev) {
                m_velocity.clear();
                m_lastEventTime = timeMs;
                VelocityEvent v;
                static_cast<Event&>(v) = ev;
                m_velocity.push_front(v);
            }
            return;
    }
}

// ----- Painting ----------------------------------------------------------------

void Stabilizer::drawEvent(Sink& sink, const Event& ev)
{
    sink.stabilizedPoint(ev.x / m_scale, ev.y / m_scale, ev.pressure);
}

void Stabilizer::quadraticSplineTo(Sink& sink, const Event& ev, bool endOfStroke)
{
    // Using the last two points of the stroke, A and B, paint a quadratic
    // spline segment from B to ev that leaves B along AB, so the stroke stays
    // smooth at its former end point. Works in stroke space.
    const int n = sink.strokePointCount();
    if (n <= 0) {
        return;
    }
    auto paintEnd = [&](double x, double y, double pressure) {
        if (endOfStroke) {
            sink.stabilizedEndPoint(x, y, pressure);
        } else {
            sink.stabilizedPoint(x, y, pressure);
        }
    };
    if (n == 1) {
        paintEnd(ev.x / m_scale, ev.y / m_scale, ev.pressure);
        return;
    }

    double ax, ay, az, bx, by, bz;
    sink.strokePointAt(n - 2, ax, ay, az);
    sink.strokePointAt(n - 1, bx, by, bz);
    const double cx = ev.x / m_scale;
    const double cy = ev.y / m_scale;
    const double cz = ev.pressure;

    const double abx = bx - ax;
    const double aby = by - ay;
    const double bcx = cx - bx;
    const double bcy = cy - by;
    const double squaredNormBC = bcx * bcx + bcy * bcy;
    const double normBC = std::sqrt(squaredNormBC);
    const double normAB = std::hypot(abx, aby);

    if (normBC < kEpsilon) {
        return;
    }
    if (normAB < kEpsilon) {
        // The last two points coincide: no tangent to follow.
        paintEnd(cx, cy, cz);
        return;
    }

    // The first term gives a symmetric quadratic segment; the min keeps the
    // control point reasonably close to the nodes.
    const double dot = abx * bcx + aby * bcy;
    double distance = normBC;
    if (dot != 0.0) {
        distance = std::min(std::abs(squaredNormBC * normAB / (2.0 * dot)), normBC);
    }

    // Rebalance B's pressure along the (roughly estimated) spline length.
    const double coeff = normBC / 2.0 + distance;
    bz = (coeff * az + normAB * cz) / (normAB + coeff);
    sink.setStrokePointPressure(n - 1, bz);

    // Quadratic control point Q, on the extension of AB beyond B ...
    const double qx = bx + abx / normAB * distance;
    const double qy = by + aby / normAB * distance;
    // ... turned into the two control points of the equivalent cubic.
    const double p1x = bx + (qx - bx) * (2.0 / 3.0);
    const double p1y = by + (qy - by) * (2.0 / 3.0);
    const double p2x = cx + (qx - cx) * (2.0 / 3.0);
    const double p2y = cy + (qy - cy) * (2.0 / 3.0);

    // Flatten: about one point per 2 screen pixels of control polygon.
    const double polygon = std::hypot(p1x - bx, p1y - by) + std::hypot(p2x - p1x, p2y - p1y)
        + std::hypot(cx - p2x, cy - p2y);
    const int segments = std::clamp(static_cast<int>(std::ceil(polygon * m_scale / 2.0)), 1, 32);

    for (int i = 1; i <= segments; ++i) {  // B itself is already painted
        const double t = static_cast<double>(i) / segments;
        const double u = 1.0 - t;
        const double b0 = u * u * u;
        const double b1 = 3.0 * u * u * t;
        const double b2 = 3.0 * u * t * t;
        const double b3 = t * t * t;
        const double px = b0 * bx + b1 * p1x + b2 * p2x + b3 * cx;
        const double py = b0 * by + b1 * p1y + b2 * p2y + b3 * cy;
        if (i == segments) {
            paintEnd(cx, cy, cz);  // exactly C, whatever the rounding
        } else {
            sink.stabilizedPoint(px, py, bz + (cz - bz) * t);
        }
    }
}

void Stabilizer::rebalanceStrokePressures(Sink& sink)
{
    // Only the preprocessors smooth the pressure of the stroke's tail.
    if (m_settings.preprocessor == Preprocessor::None) {
        return;
    }
    const int n = sink.strokePointCount();
    if (n < 3) {
        return;
    }
    double x, y, p1, p2;
    sink.strokePointAt(n - 2, x, y, p1);
    sink.strokePointAt(n - 3, x, y, p2);
    sink.setStrokePointPressure(n - 2, (p1 + p2) / 2.0);
}

// ============================================================================
// PressureInference
// ============================================================================

double PressureInference::begin(double x, double y, std::int64_t timeMs)
{
    m_lastPressure = 0.0;
    m_lastX = x;
    m_lastY = y;
    m_lastTime = timeMs;

    // Xournal++'s single-point case with no time elapsed: a light touch-down.
    const double p = -0.1;
    m_lastPressure = p;
    return std::clamp((p * 1.1 + 0.8) / 2.0 / 1.5, 0.0, 1.0);
}

double PressureInference::next(double x, double y, std::int64_t timeMs)
{
    const double distance = std::hypot(x - m_lastX, y - m_lastY);
    if (distance == 0.0) {
        // SpeedyNote: a move event that did not move (Windows sends these)
        // keeps the current pressure. Xournal++'s dwell formula would reset
        // the running average and pinch the line. Keeping the old time stamp
        // makes the pause count as slow movement on the next real move.
        return std::clamp((m_lastPressure * 1.1 + 0.8) / 2.0 / 1.5, 0.0, 1.0);
    }

    const double dt = static_cast<double>(std::max<std::int64_t>(0, timeMs - m_lastTime)) / 10.0;
    const double inverseSpeed = dt / (distance + 0.001);

    // Arctan for its sigmoid shape: the pressure stays finite as the speed
    // goes to zero.
    double p = kPi / 2.0 + std::atan(inverseSpeed * 3.14 - 1.3);

    // The weighted average smooths abrupt changes and makes the pressure
    // swell at the start of the stroke.
    p = std::min(p, 2.0) / 5.0 + m_lastPressure * 4.0 / 5.0;

    m_lastPressure = p;
    m_lastX = x;
    m_lastY = y;
    m_lastTime = timeMs;

    // Xournal++ returns (p * 1.1 + 0.8) / 2, about 0.76 (fast) to 1.5 (slow),
    // as a width multiplier. SpeedyNote's pressure tops out at 1 = full
    // thickness, so the slow end is mapped to 1 and fast movement to about half.
    return std::clamp((p * 1.1 + 0.8) / 2.0 / 1.5, 0.0, 1.0);
}

}  // namespace StrokeStabilizer
