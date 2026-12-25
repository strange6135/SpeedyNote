#pragma once

// ============================================================================
// StrokeStabilizer - input smoothing for freehand strokes
// ============================================================================
// A port of Xournal++'s stroke stabilizer
// (src/core/control/tools/StrokeStabilizer.{h,cpp}, GPL-2.0-or-later,
// https://github.com/xournalpp/xournalpp), reworked into a single class without
// GLib or Qt so it can be unit-tested on its own.
//
// Two stages, each optional:
//   * a preprocessor that moves every raw input point:
//       - Deadzone: the painted point trails the pointer by a fixed radius, so
//         jitter smaller than that radius never reaches the stroke;
//       - Inertia:  the painted point is a mass pulled by a spring towards the
//         pointer and slowed by drag;
//   * an averaging stage over the recent (preprocessed) points:
//       - Arithmetic:       plain mean of the last N points;
//       - VelocityGaussian: Gaussian weights on the distance travelled, so
//         slow, shaky movement is smoothed a lot and fast strokes hardly at all.
//
// The stabilizer lags behind the pointer. On pen-up, finish() closes the gap
// with a quadratic spline that leaves the stroke tangentially, so the end of
// the stroke is where the pointer actually stopped.
//
// Coordinates fed in are in "stroke space" (page-local or document units);
// `scale` converts them to screen pixels, the space in which the radii, the
// masses and the velocities of the settings are expressed (as in Xournal++).
// ============================================================================

#include <cstdint>
#include <deque>

namespace StrokeStabilizer {

enum class Averaging : int { None = 0, Arithmetic = 1, VelocityGaussian = 2 };
enum class Preprocessor : int { None = 0, Deadzone = 1, Inertia = 2 };

struct Settings {
    Averaging averaging = Averaging::None;
    Preprocessor preprocessor = Preprocessor::None;
    int bufferSize = 20;          ///< Arithmetic: number of points averaged
    double sigma = 0.5;           ///< VelocityGaussian: in screen px per ms
    double deadzoneRadius = 1.3;  ///< Deadzone: in screen px
    bool cuspDetection = true;    ///< Deadzone: keep sharp turns sharp
    double drag = 0.4;            ///< Inertia: 0 (no drag) to 1
    double mass = 5.0;            ///< Inertia: higher = smoother, laggier
    bool finalizeStroke = true;   ///< Close the lag gap on pen-up

    bool isActive() const
    {
        return averaging != Averaging::None || preprocessor != Preprocessor::None;
    }
};

/**
 * @brief Where the stabilizer paints, and the stroke it reads back.
 *
 * The finishing spline and cusp handling look at the last points actually
 * stored in the stroke (after any decimation the owner applies), exactly as
 * Xournal++ reads them back from its Stroke.
 */
class Sink {
public:
    /// Append a point to the stroke (stroke space). The owner may decimate it.
    virtual void stabilizedPoint(double x, double y, double pressure) = 0;
    /// The stroke's final point (pen-up). The owner should keep it even when
    /// it would decimate it, or the stroke stops short of the pointer.
    virtual void stabilizedEndPoint(double x, double y, double pressure)
    {
        stabilizedPoint(x, y, pressure);
    }
    virtual int strokePointCount() const = 0;
    virtual void strokePointAt(int index, double& x, double& y, double& pressure) const = 0;
    virtual void setStrokePointPressure(int index, double pressure) = 0;

protected:
    ~Sink() = default;
};

class Stabilizer {
public:
    /**
     * @brief Start a stroke. The first point is painted by the caller.
     * @param scale Stroke-space units to screen pixels (the zoom).
     */
    void begin(const Settings& settings, double x, double y, double pressure,
               std::int64_t timeMs, double scale);

    /// Process one raw input point; paints zero or more points into @p sink.
    void feed(Sink& sink, double x, double y, double pressure, std::int64_t timeMs);

    /// Pen-up: paint the closing spline (if enabled) and stop.
    void finish(Sink& sink);

    /// Abandon the stroke without painting anything.
    void cancel() { m_active = false; }

    /// begin() was called with active settings and the stroke is not finished.
    bool isActive() const { return m_active; }

private:
    struct Event {
        double x = 0.0;
        double y = 0.0;
        double pressure = 0.0;
        bool operator!=(const Event& o) const
        {
            return x != o.x || y != o.y || pressure != o.pressure;
        }
    };
    struct VelocityEvent : Event {
        double velocity = 0.0;
    };

    void averageAndPaint(Sink& sink, const Event& ev, std::int64_t timeMs);
    void resetBuffer(const Event& ev, std::int64_t timeMs);
    void drawEvent(Sink& sink, const Event& ev);
    void quadraticSplineTo(Sink& sink, const Event& ev, bool endOfStroke = false);
    void rebalanceStrokePressures(Sink& sink);

    void processDeadzone(Sink& sink, std::int64_t timeMs);
    void processInertia(Sink& sink, std::int64_t timeMs);

    Settings m_settings;
    bool m_active = false;
    double m_scale = 1.0;

    // Shared by the preprocessors (screen space)
    Event m_lastEvent;         ///< Last raw event, the target of the closing spline
    Event m_lastPaintedEvent;  ///< Last painted point (centre of the dead zone)

    // Deadzone
    Event m_lastLiveEvent;     ///< Last event outside the dead zone
    double m_liveDirX = 0.0;   ///< Direction of that event
    double m_liveDirY = 0.0;

    // Inertia
    double m_speedX = 0.0;
    double m_speedY = 0.0;

    // Arithmetic: newest first, always bufferSize long
    std::deque<Event> m_arithmetic;

    // VelocityGaussian: newest first, trimmed to the points that still weigh
    std::deque<VelocityEvent> m_velocity;
    std::int64_t m_lastEventTime = 0;
};

/**
 * @brief Speed-based pressure for devices without any (mouse, touchpad).
 *
 * A port of Xournal++'s PenInputHandler::inferPressureValue ("pressure
 * guessing"): slow movement inks heavier, fast movement lighter, and a stroke
 * starts light and swells, like a felt pen touching down. Distances in screen
 * pixels, times in milliseconds. Returns a pressure in [0, 1].
 */
class PressureInference {
public:
    double begin(double x, double y, std::int64_t timeMs);
    double next(double x, double y, std::int64_t timeMs);

private:
    double m_lastPressure = 0.0;  ///< Unnormalised, as Xournal++ keeps it
    double m_lastX = 0.0;
    double m_lastY = 0.0;
    std::int64_t m_lastTime = 0;
};

}  // namespace StrokeStabilizer
