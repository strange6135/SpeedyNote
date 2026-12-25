#include "PressureCurveWidget.h"

#include "../../platform/TabletApi.h"

#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QTabletEvent>
#include <QtGlobal>

#include <algorithm>
#include <cmath>

#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
#include <QPointingDevice>
#endif

using StrokePressure::CurvePoint;

namespace {
constexpr double kHandleRadius = 6.0;
constexpr double kMinGap = 0.02;  ///< Closest two control points may come in x
constexpr int kMaxInteriorPoints = 4;

QPointF eventPos(QMouseEvent* e)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return e->position();
#else
    return e->localPos();
#endif
}

QPointF eventPos(QTabletEvent* e)
{
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    return e->position();
#else
    return e->posF();
#endif
}
}  // namespace

// ============================================================================
// PressureCurveWidget
// ============================================================================

PressureCurveWidget::PressureCurveWidget(QWidget* parent) : QWidget(parent)
{
    setMouseTracking(false);
    setAttribute(Qt::WA_TabletTracking, false);
    setToolTip(tr("Drag a point to bend the curve. Double-click to add a point, or to remove one."));
    rebuild();
}

void PressureCurveWidget::setPoints(const std::vector<CurvePoint>& points)
{
    m_points = StrokePressure::PressureCurve(points).points();  // cleaned and sorted
    // The ends stay at (0, 0) and (1, 1): the minimum width and the full
    // width are set elsewhere (pen preset, calibration).
    if (m_points.front().x > 0.0) {
        m_points.insert(m_points.begin(), {0.0, 0.0});
    }
    if (m_points.back().x < 1.0) {
        m_points.push_back({1.0, 1.0});
    }
    m_points.front() = {0.0, 0.0};
    m_points.back() = {1.0, 1.0};
    m_dragIndex = -1;
    rebuild();
}

void PressureCurveWidget::showLiveInput(double x)
{
    m_liveInput = x;
    update();
}

void PressureCurveWidget::rebuild()
{
    if (m_points.size() < 2) {
        m_points = StrokePressure::PressureCurve::linearPoints();
    }
    m_curve = StrokePressure::PressureCurve(m_points);
    update();
}

QRectF PressureCurveWidget::plotRect() const
{
    const qreal margin = 12.0;
    const qreal side = qMax<qreal>(10.0, qMin(width(), height()) - 2 * margin);
    return QRectF((width() - side) / 2.0, (height() - side) / 2.0, side, side);
}

QPointF PressureCurveWidget::toWidget(const CurvePoint& p) const
{
    const QRectF r = plotRect();
    return QPointF(r.left() + p.x * r.width(), r.bottom() - p.y * r.height());
}

CurvePoint PressureCurveWidget::fromWidget(const QPointF& pos) const
{
    const QRectF r = plotRect();
    return {std::clamp((pos.x() - r.left()) / r.width(), 0.0, 1.0),
            std::clamp((r.bottom() - pos.y()) / r.height(), 0.0, 1.0)};
}

int PressureCurveWidget::pointAt(const QPointF& pos) const
{
    for (int i = 1; i + 1 < static_cast<int>(m_points.size()); ++i) {
        const QPointF d = toWidget(m_points[static_cast<size_t>(i)]) - pos;
        if (std::hypot(d.x(), d.y()) <= kHandleRadius + 4.0) {
            return i;
        }
    }
    return -1;
}

void PressureCurveWidget::press(const QPointF& pos)
{
    m_dragIndex = pointAt(pos);
}

void PressureCurveWidget::drag(const QPointF& pos)
{
    if (m_dragIndex < 1 || m_dragIndex + 1 >= static_cast<int>(m_points.size())) {
        return;
    }
    CurvePoint p = fromWidget(pos);
    const double lo = m_points[static_cast<size_t>(m_dragIndex - 1)].x + kMinGap;
    const double hi = m_points[static_cast<size_t>(m_dragIndex + 1)].x - kMinGap;
    p.x = std::clamp(p.x, lo, std::max(lo, hi));
    m_points[static_cast<size_t>(m_dragIndex)] = p;
    rebuild();
    emit pointsEdited();
}

void PressureCurveWidget::toggleAt(const QPointF& pos)
{
    const int hit = pointAt(pos);
    if (hit >= 0) {
        m_points.erase(m_points.begin() + hit);
    } else {
        if (static_cast<int>(m_points.size()) - 2 >= kMaxInteriorPoints) {
            return;
        }
        const CurvePoint p = fromWidget(pos);
        if (p.x <= kMinGap || p.x >= 1.0 - kMinGap) {
            return;
        }
        for (const CurvePoint& q : m_points) {
            if (std::abs(q.x - p.x) < kMinGap) {
                return;
            }
        }
        m_points.push_back(p);
        std::sort(m_points.begin(), m_points.end(),
                  [](const CurvePoint& a, const CurvePoint& b) { return a.x < b.x; });
    }
    m_dragIndex = -1;
    rebuild();
    emit pointsEdited();
}

void PressureCurveWidget::mousePressEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        press(eventPos(event));
    }
}

void PressureCurveWidget::mouseMoveEvent(QMouseEvent* event)
{
    if (event->buttons() & Qt::LeftButton) {
        drag(eventPos(event));
    }
}

void PressureCurveWidget::mouseReleaseEvent(QMouseEvent*)
{
    m_dragIndex = -1;
}

void PressureCurveWidget::mouseDoubleClickEvent(QMouseEvent* event)
{
    if (event->button() == Qt::LeftButton) {
        toggleAt(eventPos(event));
    }
}

void PressureCurveWidget::tabletEvent(QTabletEvent* event)
{
    // A pen drags the points as a mouse would (Qt's mouse emulation of a
    // pen gives no double-clicks reliably, so adding stays a mouse thing).
    switch (event->type()) {
        case QEvent::TabletPress:
            press(eventPos(event));
            break;
        case QEvent::TabletMove:
            if (m_dragIndex >= 0) {
                drag(eventPos(event));
            }
            break;
        case QEvent::TabletRelease:
            m_dragIndex = -1;
            break;
        default:
            break;
    }
    event->accept();
}

void PressureCurveWidget::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    const QRectF r = plotRect();
    const QColor text = palette().color(QPalette::WindowText);
    QColor grid = text;
    grid.setAlphaF(0.15);
    QColor faint = text;
    faint.setAlphaF(0.35);

    painter.fillRect(r, palette().color(QPalette::Base));
    painter.setPen(QPen(grid, 1));
    for (int i = 1; i < 4; ++i) {
        const qreal x = r.left() + r.width() * i / 4.0;
        const qreal y = r.top() + r.height() * i / 4.0;
        painter.drawLine(QPointF(x, r.top()), QPointF(x, r.bottom()));
        painter.drawLine(QPointF(r.left(), y), QPointF(r.right(), y));
    }
    painter.setPen(QPen(faint, 1, Qt::DashLine));
    painter.drawLine(r.bottomLeft(), r.topRight());  // linear reference
    painter.setPen(QPen(grid, 1));
    painter.drawRect(r);

    QPainterPath path;
    const int steps = 128;
    for (int i = 0; i <= steps; ++i) {
        const double x = static_cast<double>(i) / steps;
        const QPointF p = toWidget({x, m_curve.eval(x)});
        if (i == 0) {
            path.moveTo(p);
        } else {
            path.lineTo(p);
        }
    }
    const QColor accent = palette().color(QPalette::Highlight);
    painter.setPen(QPen(accent, 2.0));
    painter.drawPath(path);

    painter.setPen(QPen(accent, 1.5));
    painter.setBrush(palette().color(QPalette::Base));
    for (size_t i = 1; i + 1 < m_points.size(); ++i) {
        painter.drawEllipse(toWidget(m_points[i]), kHandleRadius, kHandleRadius);
    }

    if (m_liveInput >= 0.0) {
        const double x = std::clamp(m_liveInput, 0.0, 1.0);
        const QPointF p = toWidget({x, m_curve.eval(x)});
        QColor live = accent;
        live.setAlphaF(0.5);
        painter.setPen(QPen(live, 1, Qt::DotLine));
        painter.drawLine(QPointF(p.x(), r.bottom()), p);
        painter.drawLine(QPointF(r.left(), p.y()), p);
        painter.setPen(Qt::NoPen);
        painter.setBrush(accent);
        painter.drawEllipse(p, 4.0, 4.0);
    }

    painter.setPen(faint);
    QFont f = font();
    f.setPointSizeF(f.pointSizeF() * 0.85);
    painter.setFont(f);
    painter.drawText(QRectF(r.left(), r.bottom() + 1, r.width(), 12), Qt::AlignRight | Qt::AlignTop,
                     tr("pen pressure"));
    painter.save();
    painter.translate(r.left() - 2, r.top());
    painter.rotate(-90);
    painter.drawText(QRectF(-r.height(), -12, r.height(), 12), Qt::AlignRight | Qt::AlignBottom,
                     tr("ink width"));
    painter.restore();
}

// ============================================================================
// PressureTestPad
// ============================================================================

PressureTestPad::PressureTestPad(QWidget* parent) : QWidget(parent)
{
    setAttribute(Qt::WA_TabletTracking, false);
    setCursor(Qt::CrossCursor);
}

void PressureTestPad::setResponse(ScaleFn scale, CurveFn curve)
{
    m_scale = std::move(scale);
    m_curve = std::move(curve);
}

void PressureTestPad::setPen(double thickness, double minWidth)
{
    m_thickness = qMax(0.5, thickness);
    m_minWidth = qBound(0.0, minWidth, m_thickness);
    update();
}

void PressureTestPad::clear()
{
    m_strokes.clear();
    m_samples.clear();
    m_down = false;
    update();
    emit samplesChanged();
}

double PressureTestPad::suggestedFullPressure() const
{
    if (m_samples.size() < 30) {
        return -1.0;
    }
    std::vector<double> sorted = m_samples;
    std::sort(sorted.begin(), sorted.end());
    const size_t at = static_cast<size_t>(std::floor(0.9 * (sorted.size() - 1)));
    return sorted[at];
}

double PressureTestPad::widthFor(double output) const
{
    // As PenController: width = thickness x pressure, pressure floored at
    // minWidth / thickness (and at 0.1), so the test ink matches real ink.
    const double floor = qBound(0.1, m_minWidth / m_thickness, 1.0);
    return m_thickness * qBound(floor, output, 1.0);
}

void PressureTestPad::addDot(const QPointF& pos, double raw, bool stylus)
{
    double x = 1.0;
    double out = 1.0;
    if (stylus) {
        x = m_scale ? m_scale(raw) : raw;
        out = m_curve ? m_curve(x) : x;
    }
    if (m_strokes.isEmpty()) {
        m_strokes.append(QVector<Dot>());
    }
    m_strokes.last().append(Dot{pos, widthFor(out)});
    update();

    QString what;
    if (stylus) {
        const QString api = TabletApi::isWinTabEnabled() ? QStringLiteral("WinTab")
                                                         : QStringLiteral("Windows Ink");
        const QString device = m_deviceName.isEmpty() ? tr("Stylus") : m_deviceName;
        what = tr("%1 via %2 · raw pressure %3 → ink %4%")
                   .arg(device, api)
                   .arg(raw, 0, 'f', 3)
                   .arg(qRound(out * 100));
    } else {
        what = tr("Mouse events: no pressure. If this is your pen, the tablet driver is not "
                  "sending pen input: turn on Windows Ink in the tablet driver, or choose "
                  "WinTab above.");
    }
    emit inputSeen(what, stylus ? x : -1.0);
}

void PressureTestPad::tabletEvent(QTabletEvent* event)
{
    const QPointF pos = eventPos(event);
    const double raw = qBound(0.0, static_cast<double>(event->pressure()), 1.0);
#if QT_VERSION >= QT_VERSION_CHECK(6, 0, 0)
    if (event->type() == QEvent::TabletPress && event->pointingDevice()) {
        m_deviceName = event->pointingDevice()->name();
    }
#endif
    switch (event->type()) {
        case QEvent::TabletPress:
            m_down = true;
            m_strokes.append(QVector<Dot>());
            addDot(pos, raw, true);
            break;
        case QEvent::TabletMove:
            if (m_down) {
                addDot(pos, raw, true);
                if (raw > 0.02) {
                    m_samples.push_back(raw);
                }
            }
            break;
        case QEvent::TabletRelease:
            m_down = false;
            emit samplesChanged();
            break;
        default:
            break;
    }
    event->accept();  // no mouse events are synthesized from an accepted pen
}

void PressureTestPad::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton) {
        return;
    }
    m_down = true;
    m_strokes.append(QVector<Dot>());
    addDot(eventPos(event), 1.0, false);
}

void PressureTestPad::mouseMoveEvent(QMouseEvent* event)
{
    if (m_down && (event->buttons() & Qt::LeftButton)) {
        addDot(eventPos(event), 1.0, false);
    }
}

void PressureTestPad::mouseReleaseEvent(QMouseEvent*)
{
    m_down = false;
}

void PressureTestPad::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    update();
}

void PressureTestPad::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.fillRect(rect(), palette().color(QPalette::Base));
    QColor border = palette().color(QPalette::WindowText);
    border.setAlphaF(0.25);
    painter.setPen(QPen(border, 1, Qt::DashLine));
    painter.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));

    if (m_strokes.isEmpty()) {
        painter.setPen(border.darker());
        QColor hint = palette().color(QPalette::WindowText);
        hint.setAlphaF(0.45);
        painter.setPen(hint);
        painter.drawText(rect().adjusted(8, 8, -8, -8), Qt::AlignCenter | Qt::TextWordWrap,
                         tr("Write here with your pen to test the pressure"));
        return;
    }

    const QColor ink = palette().color(QPalette::Text);
    for (const QVector<Dot>& stroke : m_strokes) {
        if (stroke.size() == 1) {
            painter.setPen(Qt::NoPen);
            painter.setBrush(ink);
            painter.drawEllipse(stroke[0].pos, stroke[0].width / 2, stroke[0].width / 2);
            continue;
        }
        for (int i = 1; i < stroke.size(); ++i) {
            const double w = (stroke[i - 1].width + stroke[i].width) / 2.0;
            painter.setPen(QPen(ink, w, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            painter.drawLine(stroke[i - 1].pos, stroke[i].pos);
        }
    }
}
