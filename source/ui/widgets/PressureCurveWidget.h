#pragma once

// ============================================================================
// PressureCurveWidget / PressureTestPad - stylus pressure settings UI
// ============================================================================
// PressureCurveWidget: the response curve, with draggable control points
//   (double-click adds or removes one) and a dot where the pen is now.
// PressureTestPad: write here to see the ink the current settings give, what
//   Qt receives (stylus or mouse, Windows Ink or WinTab, raw pressure), and to
//   record your usual pressure for calibration.
// ============================================================================

#include "../../strokes/PressureCurve.h"

#include <QPointF>
#include <QString>
#include <QVector>
#include <QWidget>

#include <functional>
#include <vector>

class QTabletEvent;

class PressureCurveWidget : public QWidget {
    Q_OBJECT

public:
    explicit PressureCurveWidget(QWidget* parent = nullptr);

    void setPoints(const std::vector<StrokePressure::CurvePoint>& points);
    const std::vector<StrokePressure::CurvePoint>& points() const { return m_points; }
    double eval(double x) const { return m_curve.eval(x); }

    /// Show where the pen is on the curve (curve input 0..1), or hide with < 0.
    void showLiveInput(double x);

    QSize sizeHint() const override { return QSize(220, 220); }
    QSize minimumSizeHint() const override { return QSize(160, 160); }

signals:
    void pointsEdited();  ///< The user moved, added or removed a point

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void tabletEvent(QTabletEvent* event) override;

private:
    QRectF plotRect() const;
    QPointF toWidget(const StrokePressure::CurvePoint& p) const;
    StrokePressure::CurvePoint fromWidget(const QPointF& pos) const;
    int pointAt(const QPointF& pos) const;  ///< Interior point under @p pos, or -1
    void press(const QPointF& pos);
    void drag(const QPointF& pos);
    void toggleAt(const QPointF& pos);
    void rebuild();

    std::vector<StrokePressure::CurvePoint> m_points;
    StrokePressure::PressureCurve m_curve;
    int m_dragIndex = -1;
    double m_liveInput = -1.0;
};

class PressureTestPad : public QWidget {
    Q_OBJECT

public:
    /// raw pressure -> curve input (calibration applied)
    using ScaleFn = std::function<double(double raw)>;
    /// curve input -> output pressure
    using CurveFn = std::function<double(double x)>;

    explicit PressureTestPad(QWidget* parent = nullptr);

    void setResponse(ScaleFn scale, CurveFn curve);
    /// Thickness of the test ink at full pressure, and its minimum width.
    void setPen(double thickness, double minWidth);
    void clear();

    /// The 90th percentile of the raw pressures written here, or -1 if too few.
    double suggestedFullPressure() const;
    int sampleCount() const { return static_cast<int>(m_samples.size()); }

    QSize sizeHint() const override { return QSize(360, 180); }
    QSize minimumSizeHint() const override { return QSize(200, 120); }

signals:
    /// What arrived: a description for the user, and the curve input (or -1).
    void inputSeen(const QString& description, double curveInput);
    void samplesChanged();

protected:
    void paintEvent(QPaintEvent* event) override;
    void tabletEvent(QTabletEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;

private:
    struct Dot {
        QPointF pos;
        double width = 1.0;
    };
    void addDot(const QPointF& pos, double raw, bool stylus);
    double widthFor(double output) const;

    ScaleFn m_scale;
    CurveFn m_curve;
    double m_thickness = 6.0;
    double m_minWidth = 0.6;
    QVector<QVector<Dot>> m_strokes;
    std::vector<double> m_samples;  ///< Raw stylus pressures written (pen down)
    bool m_down = false;
    QString m_deviceName;  ///< Of the last pen down
};
