// ============================================================================
// PenController - Implementation
// ============================================================================
// R1 Phase 4. Moved out of DocumentViewport (startStroke, continueStroke,
// finishStroke, finishStrokeEdgeless, createStraightLineStroke,
// addPointToStroke, applyPenPressureFloor, the pen branches of the pointer
// dispatch, and the live-stroke and straight-line overlays) unchanged, with the
// viewport reached through ViewportServices.
// ============================================================================

#include "PenController.h"

#include "StrokeTiles.h"
#include "../InputRouter.h"
#include "../UndoSink.h"
#include "../ViewportCamera.h"
#include "../../core/Document.h"
#include "../../core/Page.h"
#include "../../layers/VectorLayer.h"

#include <QGuiApplication>
#include <QRegion>
#include <QSettings>
#include <QStringList>
#include <QTransform>
#include <QUuid>

#include <cmath>

#ifdef SPEEDYNOTE_DEBUG
#include <QDebug>
#endif

// ============================================================================
// Pointer
// ============================================================================

void PenController::press(const PointerEvent& pe)
{
    // Task 2.9: Straight line mode - record start point instead of normal stroke
    if (m_straightLineMode) {
        // Use document coords for edgeless, page coords for paged mode
        if (document()->isEdgeless()) {
            m_straightLineStart = camera().viewportToDocument(pe.viewportPos);
            m_straightLinePageIndex = -1;  // Not used in edgeless
        } else if (pe.pageHit.valid()) {
            m_straightLineStart = pe.pageHit.pagePoint;
            m_straightLinePageIndex = pe.pageHit.pageIndex;
        } else {
            return;  // No valid page hit in paged mode
        }
        m_straightLinePreviewEnd = m_straightLineStart;
        m_isDrawingStraightLine = true;
        m_services.input().setPointerActive(true);  // Keep pointer active for move/release
        return;
    }

    startStroke(pe);
}

void PenController::move(const PointerEvent& pe)
{
    // Task 2.9: Straight line mode - update preview end point
    if (m_isDrawingStraightLine) {
        // Use document coords for edgeless, page coords for paged mode
        if (document()->isEdgeless()) {
            m_straightLinePreviewEnd = camera().viewportToDocument(pe.viewportPos);
        } else if (pe.pageHit.valid() && pe.pageHit.pageIndex == m_straightLinePageIndex) {
            m_straightLinePreviewEnd = pe.pageHit.pagePoint;
        } else {
            // Moved off the original page - extrapolate position
            const QPointF docPos = camera().viewportToDocument(pe.viewportPos);
            const QPointF pageOrigin = camera().pagePosition(m_straightLinePageIndex);
            m_straightLinePreviewEnd = docPos - pageOrigin;
        }
        m_services.requestRepaint();  // Trigger repaint for preview
        return;
    }

    // For stroke drawing, require an active drawing page
    if (m_services.activeDrawingPage() < 0) {
        return;
    }

    const ToolType tool = m_services.currentTool();
    if (m_isDrawing && (tool == ToolType::Pen || tool == ToolType::Marker)) {
        continueStroke(pe);
    }
}

void PenController::release(const PointerEvent& pe)
{
    // Task 2.9: Straight line mode - create the actual stroke
    if (m_isDrawingStraightLine) {
        // Get final end point
        QPointF endPoint;
        if (document()->isEdgeless()) {
            endPoint = camera().viewportToDocument(pe.viewportPos);
        } else if (pe.pageHit.valid() && pe.pageHit.pageIndex == m_straightLinePageIndex) {
            endPoint = pe.pageHit.pagePoint;
        } else {
            // Moved off the original page - extrapolate position
            const QPointF docPos = camera().viewportToDocument(pe.viewportPos);
            const QPointF pageOrigin = camera().pagePosition(m_straightLinePageIndex);
            endPoint = docPos - pageOrigin;
        }

        createStraightLineStroke(m_straightLineStart, endPoint);

        m_isDrawingStraightLine = false;
        m_straightLinePageIndex = -1;
        m_services.input().endPointer();

        m_services.requestRepaint();
        m_services.preloadStrokeCaches();
        return;
    }

    // Finish stroke if we were drawing
    if (m_isDrawing) {
        finishStroke();
    }
    m_services.finishPointerSequence();
}

// ============================================================================
// Frame
// ============================================================================

void PenController::contributeOverlays(OverlayList& out, OverlaySlot slot)
{
    // Straight line preview (Task 2.9)
    if (slot == OverlaySlot::BelowSelection && m_isDrawingStraightLine) {
        addStraightLinePreview(out);
    }
    if (slot == OverlaySlot::Cursor) {
        addBrushCursor(out);
    }
}

// ============================================================================
// Brush cursor
// ============================================================================
// After ProCraft's brush cursor (android/.../ui/Chrome.kt, BrushCursor and
// cursorRingRadius; MIT, see thirdparty/procraft): a ring of the brush's size
// where the stylus hovers, a thin dark line with a light edge just outside it
// so the two read as one line on light paper and dark ink alike, and never
// smaller than 2 px. The mouse keeps the ordinary arrow.

namespace {
constexpr qreal kBrushCursorLeast = 2.0;  ///< Least ring radius, px (ProCraft's CURSOR_LEAST)
constexpr qreal kBrushCursorLine = 1.0;   ///< Dark line width, px
constexpr qreal kBrushCursorEdge = 1.0;   ///< Light edge width, px (ProCraft's CURSOR_EDGE)
constexpr qreal kBrushCursorPad = 4.0;    ///< Repaint margin around the ring
}  // namespace

bool PenController::penToolActive() const
{
    const ToolType tool = m_services.currentTool();
    return tool == ToolType::Pen || tool == ToolType::Marker;
}

qreal PenController::brushCursorRadius() const
{
    const qreal thickness =
        (m_services.currentTool() == ToolType::Marker) ? m_markerThickness : m_penThickness;
    return qMax(kBrushCursorLeast, thickness * camera().zoom() / 2.0);
}

QRegion PenController::brushCursorRegion(QPointF centre) const
{
    const qreal r = brushCursorRadius() + kBrushCursorEdge + kBrushCursorPad;
    return QRegion(QRectF(centre.x() - r, centre.y() - r, 2 * r, 2 * r).toAlignedRect());
}

void PenController::addBrushCursor(OverlayList& out) const
{
    if (!m_brushCursorShown || m_isDrawing || !penToolActive() || !s_inputSmoothing.brushCursor
        || !m_services.pointerInViewport()) {
        return;
    }
    const qreal r = brushCursorRadius();
    QPen edge(QColor(255, 255, 255, 220), kBrushCursorEdge);
    edge.setCosmetic(true);
    QPen line(QColor(0, 0, 0, 230), kBrushCursorLine);
    line.setCosmetic(true);
    const qreal edgeR = r + (kBrushCursorLine + kBrushCursorEdge) / 2.0;
    out << Overlay::ellipse(m_brushCursorPos, edgeR, edgeR, edge, Qt::NoBrush, true);
    out << Overlay::ellipse(m_brushCursorPos, r, r, line, Qt::NoBrush, true);
}

PenController::~PenController()
{
    showSystemCursor();
}

void PenController::updateCursor()
{
    // The widget's own cursor stays the arrow. A hovering stylus hides the
    // system cursor with an application override instead: Qt picks a widget's
    // cursor from the widget it last saw the *mouse* over, and a pen sends
    // tablet events, not mouse moves. After the pen crossed the split-view
    // divider, Qt kept showing the divider's resize cursor over the page
    // until the mouse moved; an override applies at once, whatever Qt thinks
    // is underneath.
    m_services.setToolCursor(QCursor(Qt::ArrowCursor));
}

void PenController::hideSystemCursor()
{
    if (s_cursorOwner == this) {
        return;
    }
    if (s_cursorOwner == nullptr) {
        QGuiApplication::setOverrideCursor(QCursor(Qt::BlankCursor));
    }
    // From one pane straight into the other: the override passes over.
    s_cursorOwner = this;
}

void PenController::showSystemCursor()
{
    if (s_cursorOwner != this) {
        return;
    }
    s_cursorOwner = nullptr;
    QGuiApplication::restoreOverrideCursor();
}

void PenController::stylusHover(QPointF pos, bool eraserEnd)
{
    if (eraserEnd || !penToolActive() || !s_inputSmoothing.brushCursor) {
        hideBrushCursor(true);
        return;
    }
    QRegion dirty = brushCursorRegion(pos);
    if (m_brushCursorShown) {
        dirty += brushCursorRegion(m_brushCursorPos);
    }
    m_brushCursorPos = pos;
    m_brushCursorShown = true;
    // The ring is the cursor now: the system cursor would sit on top of it.
    hideSystemCursor();
    m_services.requestRepaint(dirty);
}

void PenController::mouseHover()
{
    hideBrushCursor(true);
}

void PenController::pointerLeft()
{
    hideBrushCursor(true);
}

void PenController::hideBrushCursor(bool restoreArrow)
{
    if (m_brushCursorShown) {
        m_brushCursorShown = false;
        m_services.requestRepaint(brushCursorRegion(m_brushCursorPos));
    }
    if (restoreArrow) {
        showSystemCursor();
    }
}

bool PenController::contributeLiveStroke(LiveStroke& out)
{
    // In-progress stroke, from the incremental cache (Task 2.3)
    if (m_isDrawing && !m_currentStroke.points.isEmpty() && m_services.activeDrawingPage() >= 0) {
        addLiveStroke(out);
        return out.active();
    }
    return false;
}

// ============================================================================
// Settings
// ============================================================================

void PenController::setPenColor(const QColor& color)
{
    m_penColor = color;
}

void PenController::setPenThickness(qreal thickness)
{
    m_penThickness = qBound(0.5, thickness, 100.0);
    if (m_brushCursorShown) {
        m_services.requestRepaint(QRegion(m_services.viewportRect()));
    }
}

void PenController::setPenMinStrokeWidth(qreal minWidth)
{
    // The preset editor bounds it to [0, thickness]; guard malformed callers.
    // No repaint: the floor only affects strokes captured after this point.
    m_penMinStrokeWidth = qBound(0.0, minWidth, 100.0);
}

void PenController::setMarkerColor(const QColor& color)
{
    m_markerColor = color;
}

void PenController::setMarkerThickness(qreal thickness)
{
    // Marker is typically wider than the pen
    m_markerThickness = qBound(1.0, thickness, 100.0);
    if (m_brushCursorShown) {
        m_services.requestRepaint(QRegion(m_services.viewportRect()));
    }
}

void PenController::cancelStraightLine()
{
    m_isDrawingStraightLine = false;
}

// ============================================================================
// Strokes (moved from DocumentViewport)
// ============================================================================

void PenController::startStroke(const PointerEvent& pe)
{
    // The stroke itself shows the width now; the ring comes back on hover.
    // A mouse stroke brings the arrow back.
    hideBrushCursor(pe.source != PointerEvent::Stylus);

    if (!document()) return;

    // Only drawing tools start strokes (Pen, Marker)
    if (m_services.currentTool() != ToolType::Pen && m_services.currentTool() != ToolType::Marker) {
        return;
    }

    // Determine stroke properties based on current tool (Task 2.8: Marker support)
    QColor strokeColor;
    qreal strokeThickness;
    bool useFixedPressure = false;  // Marker uses fixed thickness (ignores pressure)

    if (m_services.currentTool() == ToolType::Marker) {
        strokeColor = m_markerColor;        // Includes alpha for opacity
        strokeThickness = m_markerThickness;
        useFixedPressure = true;            // Fixed thickness, no pressure variation
    } else {
        strokeColor = m_penColor;
        strokeThickness = m_penThickness;
        useFixedPressure = false;           // Pen uses pressure for thickness
    }

    // Edgeless mode needs no page hit: it uses document coordinates.
    // Paged mode requires one.
    const bool edgeless = document()->isEdgeless();
    if (!edgeless && !pe.pageHit.valid()) return;

    m_isDrawing = true;
    // CR-4: active drawing page 0 is used for edgeless mode to satisfy
    // the activeDrawingPage() >= 0 checks of the live-stroke overlay (addLiveStroke).
    // The actual tile is tracked in m_edgelessDrawingTile.
    m_services.setActiveDrawingPage(edgeless ? 0 : pe.pageHit.pageIndex);

    // Initialize new stroke
    m_currentStroke = VectorStroke();
    m_currentStroke.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    m_currentStroke.color = strokeColor;
    m_currentStroke.baseThickness = strokeThickness;

    // Reset incremental rendering cache (Task 2.3)
    resetLiveStrokeCache();

    // First point: document coordinates for edgeless, page-local for paged
    QPointF firstPos;
    if (edgeless) {
        firstPos = camera().viewportToDocument(pe.viewportPos);
        // Store the tile coordinate where stroke starts
        m_edgelessDrawingTile = document()->tileCoordForPoint(firstPos);
    } else {
        firstPos = pe.pageHit.pagePoint;
    }

    // ----- Input smoothing (Xournal++ port, see StrokeStabilizer.h) -----
    // Clock: the Qt event time when the platform gives one, else wall clock.
    // Chosen once per stroke so that two clocks are never mixed.
    m_useEventTime = pe.eventTime > 0;
    m_lastInputTime = m_useEventTime ? pe.eventTime : pe.timestamp;
    m_currentEventTimestamp = pe.timestamp;

    const InputSmoothing& smoothing = s_inputSmoothing;
    const bool pointerSource = (pe.source == PointerEvent::Mouse || pe.source == PointerEvent::Touch);

    // A mouse or touchpad has no pressure: infer it from the speed so the pen
    // still gets a living line. The Marker keeps its fixed pressure.
    m_inferPressure = !useFixedPressure && pe.source == PointerEvent::Mouse
                      && smoothing.inferPointerPressure;

    qreal pressure = useFixedPressure ? 1.0 : pe.pressure;
    if (m_inferPressure) {
        pressure = m_pressureInference.begin(pe.viewportPos.x(), pe.viewportPos.y(), m_lastInputTime);
    }

    // A stylus: its reading through the calibration and the response curve,
    // then smoothed (ProCraft port, see PressureCurve.h).
    m_shapeStylusPressure = !useFixedPressure && pe.source == PointerEvent::Stylus;
    if (m_shapeStylusPressure) {
        pressure = m_pressureSmoother.begin(smoothing.stylusPressure.smoothing,
                                            stylusResponse(pe.pressure), m_lastInputTime);
    }

    // Marker uses fixed pressure (1.0) for consistent thickness.
    // Pen applies the preset's min-width floor at capture time.
    appendStrokePoint(firstPos, pressure);

    const StrokeStabilizer::Settings* stabilizer = nullptr;
    if (pe.source == PointerEvent::Stylus) {
        stabilizer = &smoothing.stylus;
    } else if (pointerSource) {
        stabilizer = &smoothing.pointer;
    }
    if (stabilizer && stabilizer->isActive()) {
        // Tuned in screen pixels: stroke space times the zoom
        m_stabilizer.begin(*stabilizer, firstPos.x(), firstPos.y(), pressure, m_lastInputTime,
                           camera().zoom());
    } else {
        m_stabilizer.cancel();
    }
}

void PenController::continueStroke(const PointerEvent& pe)
{
    if (!m_isDrawing || !document()) return;

    // Paged mode needs its drawing page. Even if the pointer moves off it,
    // drawing continues on that page (no page switches mid-stroke).
    if (!document()->isEdgeless() && m_services.activeDrawingPage() < 0) return;

    // Task 2.8: Marker uses fixed pressure (1.0) for consistent thickness.
    // Pen applies the active preset's min-width floor (appendStrokePoint).
    const bool useFixedPressure = (m_services.currentTool() == ToolType::Marker);
    const qint64 time = inputTime(pe);
    qreal pressure = useFixedPressure ? 1.0 : pe.pressure;
    if (m_inferPressure && !useFixedPressure) {
        pressure = m_pressureInference.next(pe.viewportPos.x(), pe.viewportPos.y(), time);
    } else if (m_shapeStylusPressure && !useFixedPressure) {
        pressure = m_pressureSmoother.next(stylusResponse(pe.pressure), time);
    }

    const QPointF pos = strokePosition(pe);
    m_currentEventTimestamp = pe.timestamp;

    if (m_stabilizer.isActive()) {
        // Paints zero or more points through stabilizedPoint()
        m_stabilizer.feed(*this, pos.x(), pos.y(), pressure, time);
    } else {
        appendStrokePoint(pos, pressure);
    }
}

QPointF PenController::strokePosition(const PointerEvent& pe) const
{
    if (document()->isEdgeless()) {
        return camera().viewportToDocument(pe.viewportPos);
    }
    if (pe.pageHit.valid() && pe.pageHit.pageIndex == m_services.activeDrawingPage()) {
        return pe.pageHit.pagePoint;
    }
    // Pointer moved off active page - extrapolate position
    const QPointF docPos = camera().viewportToDocument(pe.viewportPos);
    const QPointF pageOrigin = camera().pagePosition(m_services.activeDrawingPage());
    return docPos - pageOrigin;
}

void PenController::setInputSmoothing(const InputSmoothing& smoothing)
{
    s_inputSmoothing = smoothing;
    s_stylusCurve = StrokePressure::PressureCurve(smoothing.stylusPressure.curve);
}

qreal PenController::stylusResponse(qreal rawPressure)
{
    return s_stylusCurve.eval(s_inputSmoothing.stylusPressure.scaled(rawPressure));
}

qint64 PenController::inputTime(const PointerEvent& pe)
{
    if (!m_useEventTime) {
        m_lastInputTime = pe.timestamp;
    } else if (pe.eventTime > 0) {
        m_lastInputTime = pe.eventTime;
    }
    // (an event without a time on the event clock keeps the previous one)
    return m_lastInputTime;
}

void PenController::appendStrokePoint(const QPointF& strokePos, qreal pressure)
{
    if (document() && document()->isEdgeless()) {
        addPointToStrokeEdgeless(strokePos, pressure, m_currentEventTimestamp);
    } else {
        addPointToStroke(strokePos, pressure, m_currentEventTimestamp);
    }
}

void PenController::addPointToStrokeEdgeless(const QPointF& docPt, qreal pressure, qint64 timestamp)
{
    const qreal effectivePressure = applyPenPressureFloor(pressure);

    // Point decimation (same logic as addPointToStroke but for document coords)
    // Zoom-aware: threshold is constant in screen pixels, not document space.
    if (!m_currentStroke.points.isEmpty()) {
        const QPointF& lastPos = m_currentStroke.points.last().pos;
        qreal dx = docPt.x() - lastPos.x();
        qreal dy = docPt.y() - lastPos.y();
        qreal distSq = dx * dx + dy * dy;

        qreal docThreshold = MIN_SCREEN_DISTANCE / camera().zoom();
        // (the stroke's end point is kept unless it repeats the last one)
        if (distSq < docThreshold * docThreshold && !(m_keepNextPoint && distSq > 0.0)) {
            // Point too close - but update pressure peak if higher.
            // Compare the floored effective pressure, not the raw reading,
            // so the stored pressure can never slip below the min-width floor.
            if (effectivePressure > m_currentStroke.points.last().pressure) {
                m_currentStroke.points.last().pressure = effectivePressure;
            }
            return;
        }
    }

    StrokePoint pt;
    pt.pos = docPt;
    pt.pressure = effectivePressure;
    pt.timestamp = timestamp;
    m_currentStroke.points.append(pt);

    // Dirty region update for edgeless (document coords → viewport coords)
    // Use current stroke thickness (may be pen or marker)
    qreal padding = m_currentStroke.baseThickness * 2 * camera().zoom();
    QPointF vpPos = camera().documentToViewport(docPt);
    QRectF dirtyRect(vpPos.x() - padding, vpPos.y() - padding, padding * 2, padding * 2);

    if (m_currentStroke.points.size() > 1) {
        const auto& prevPt = m_currentStroke.points[m_currentStroke.points.size() - 2];
        QPointF prevVpPos = camera().documentToViewport(prevPt.pos);
        dirtyRect = dirtyRect.united(QRectF(prevVpPos.x() - padding, prevVpPos.y() - padding,
                                             padding * 2, padding * 2));
    }

    m_services.requestRepaint(dirtyRect.toAlignedRect());
}

// ----- StrokeStabilizer::Sink ------------------------------------------------

void PenController::stabilizedPoint(double x, double y, double pressure)
{
    appendStrokePoint(QPointF(x, y), pressure);
}

void PenController::stabilizedEndPoint(double x, double y, double pressure)
{
    // The stabilizer trails the pointer by up to a few pixels; decimating the
    // closing point would leave the stroke short of where the pointer stopped.
    m_keepNextPoint = true;
    appendStrokePoint(QPointF(x, y), pressure);
    m_keepNextPoint = false;
}

int PenController::strokePointCount() const
{
    return static_cast<int>(m_currentStroke.points.size());
}

void PenController::strokePointAt(int index, double& x, double& y, double& pressure) const
{
    const StrokePoint& pt = m_currentStroke.points.at(index);
    x = pt.pos.x();
    y = pt.pos.y();
    pressure = pt.pressure;
}

void PenController::setStrokePointPressure(int index, double pressure)
{
    if (index < 0 || index >= m_currentStroke.points.size()) {
        return;
    }
    m_currentStroke.points[index].pressure = applyPenPressureFloor(pressure);
}

// ----- Settings persistence ----------------------------------------------------

QString PenController::curvePointsToString(const std::vector<StrokePressure::CurvePoint>& points)
{
    QStringList parts;
    for (const StrokePressure::CurvePoint& p : points) {
        parts << QString::number(p.x, 'g', 6) + QLatin1Char(',') + QString::number(p.y, 'g', 6);
    }
    return parts.join(QLatin1Char(';'));
}

std::vector<StrokePressure::CurvePoint> PenController::curvePointsFromString(
    const QString& text, const std::vector<StrokePressure::CurvePoint>& fallback)
{
    std::vector<StrokePressure::CurvePoint> points;
    const QStringList parts = text.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    for (const QString& part : parts) {
        const QStringList xy = part.split(QLatin1Char(','));
        bool okX = false, okY = false;
        if (xy.size() != 2) {
            continue;
        }
        const double x = xy[0].toDouble(&okX);
        const double y = xy[1].toDouble(&okY);
        if (okX && okY) {
            points.push_back({x, y});
        }
    }
    return points.size() >= 2 ? points : fallback;
}

PenController::InputSmoothing PenController::loadInputSmoothing()
{
    QSettings settings(QStringLiteral("SpeedyNote"), QStringLiteral("App"));
    settings.beginGroup(QStringLiteral("tools/smoothing"));

    InputSmoothing s;  // defaults
    auto averaging = [&](const char* key, StrokeStabilizer::Averaging fallback) {
        const int v = settings.value(QLatin1String(key), static_cast<int>(fallback)).toInt();
        return (v >= 0 && v <= 2) ? static_cast<StrokeStabilizer::Averaging>(v) : fallback;
    };
    auto preprocessor = [&](const char* key, StrokeStabilizer::Preprocessor fallback) {
        const int v = settings.value(QLatin1String(key), static_cast<int>(fallback)).toInt();
        return (v >= 0 && v <= 2) ? static_cast<StrokeStabilizer::Preprocessor>(v) : fallback;
    };
    s.pointer.averaging = averaging("pointerAveraging", s.pointer.averaging);
    s.pointer.preprocessor = preprocessor("pointerPreprocessor", s.pointer.preprocessor);
    s.stylus.averaging = averaging("stylusAveraging", s.stylus.averaging);
    s.stylus.preprocessor = preprocessor("stylusPreprocessor", s.stylus.preprocessor);

    // Shared tuning
    StrokeStabilizer::Settings& p = s.pointer;
    p.bufferSize = qBound(1, settings.value(QStringLiteral("bufferSize"), p.bufferSize).toInt(), 100);
    p.sigma = qBound(0.01, settings.value(QStringLiteral("sigma"), p.sigma).toDouble(), 10.0);
    p.deadzoneRadius =
        qBound(0.0, settings.value(QStringLiteral("deadzoneRadius"), p.deadzoneRadius).toDouble(), 20.0);
    p.cuspDetection = settings.value(QStringLiteral("cuspDetection"), p.cuspDetection).toBool();
    p.drag = qBound(0.0, settings.value(QStringLiteral("drag"), p.drag).toDouble(), 1.0);
    p.mass = qBound(1.0, settings.value(QStringLiteral("mass"), p.mass).toDouble(), 100.0);
    p.finalizeStroke = settings.value(QStringLiteral("finalizeStroke"), p.finalizeStroke).toBool();
    const StrokeStabilizer::Averaging stylusAveraging = s.stylus.averaging;
    const StrokeStabilizer::Preprocessor stylusPreprocessor = s.stylus.preprocessor;
    s.stylus = p;
    s.stylus.averaging = stylusAveraging;
    s.stylus.preprocessor = stylusPreprocessor;

    s.inferPointerPressure =
        settings.value(QStringLiteral("inferPointerPressure"), s.inferPointerPressure).toBool();
    s.brushCursor = settings.value(QStringLiteral("brushCursor"), s.brushCursor).toBool();

    // Stylus pressure response
    StrokePressure::PressureResponse& r = s.stylusPressure;
    r.curve = curvePointsFromString(
        settings.value(QStringLiteral("stylusPressureCurve")).toString(), r.curve);
    r.fullPressure =
        qBound(0.2, settings.value(QStringLiteral("stylusFullPressure"), r.fullPressure).toDouble(), 1.0);
    r.smoothing =
        qBound(0.0, settings.value(QStringLiteral("stylusPressureSmoothing"), r.smoothing).toDouble(), 1.0);
    settings.endGroup();
    return s;
}

void PenController::saveInputSmoothing(const InputSmoothing& s)
{
    QSettings settings(QStringLiteral("SpeedyNote"), QStringLiteral("App"));
    settings.beginGroup(QStringLiteral("tools/smoothing"));
    settings.setValue(QStringLiteral("pointerAveraging"), static_cast<int>(s.pointer.averaging));
    settings.setValue(QStringLiteral("pointerPreprocessor"), static_cast<int>(s.pointer.preprocessor));
    settings.setValue(QStringLiteral("stylusAveraging"), static_cast<int>(s.stylus.averaging));
    settings.setValue(QStringLiteral("stylusPreprocessor"), static_cast<int>(s.stylus.preprocessor));
    settings.setValue(QStringLiteral("bufferSize"), s.pointer.bufferSize);
    settings.setValue(QStringLiteral("sigma"), s.pointer.sigma);
    settings.setValue(QStringLiteral("deadzoneRadius"), s.pointer.deadzoneRadius);
    settings.setValue(QStringLiteral("cuspDetection"), s.pointer.cuspDetection);
    settings.setValue(QStringLiteral("drag"), s.pointer.drag);
    settings.setValue(QStringLiteral("mass"), s.pointer.mass);
    settings.setValue(QStringLiteral("finalizeStroke"), s.pointer.finalizeStroke);
    settings.setValue(QStringLiteral("inferPointerPressure"), s.inferPointerPressure);
    settings.setValue(QStringLiteral("brushCursor"), s.brushCursor);
    settings.setValue(QStringLiteral("stylusPressureCurve"), curvePointsToString(s.stylusPressure.curve));
    settings.setValue(QStringLiteral("stylusFullPressure"), s.stylusPressure.fullPressure);
    settings.setValue(QStringLiteral("stylusPressureSmoothing"), s.stylusPressure.smoothing);
    settings.endGroup();
}

void PenController::finishStroke()
{
    if (!m_isDrawing) return;

    // The stabilizer trails the pointer: paint the closing spline to where
    // the pointer actually stopped.
    if (m_stabilizer.isActive()) {
        m_stabilizer.finish(*this);
    }
    
    // Don't save empty strokes
    if (m_currentStroke.points.isEmpty()) {
        m_isDrawing = false;
        m_currentStroke = VectorStroke();
        m_liveStroke.release();  // Release cache memory
        return;
    }
    
    // Finalize stroke
    m_currentStroke.updateBoundingBox();
    
    // Branch for edgeless mode
    if (document() && document()->isEdgeless()) {
        finishStrokeEdgeless();
        return;
    }
    
    // Paged mode: add to page's active layer
    Page* page = document() ? document()->page(m_services.activeDrawingPage()) : nullptr;
    if (page) {
        VectorLayer* layer = page->activeLayer();
        if (layer) {
            layer->addStroke(m_currentStroke);
            
            // Mark page dirty for lazy save (BUG FIX: was missing, causing strokes to not save)
            document()->markPageDirty(m_services.activeDrawingPage());
            
            // Push to undo stack
            m_services.undoSink().pushPageStroke(m_services.activeDrawingPage(), UndoAction::AddStroke, m_currentStroke, page->activeLayerIndex);
        }
    }
    
    // Clear stroke state
    m_currentStroke = VectorStroke();
    m_isDrawing = false;
    m_liveStroke.restartStroke();  // Reset incremental rendering state
    
    // Keep the live-stroke pixmap allocated for reuse by the next stroke.
    // resetLiveStrokeCache() will clear it with fill(Qt::transparent).
    // This avoids a costly 4MB+ dealloc+realloc cycle on every stroke start,
    // which matters on bandwidth-limited devices (Cortex-A9, etc.).
    // The cache is released on resize or when the widget is hidden.
    
    m_services.notify(ViewportEvent::DocumentModified);
}

void PenController::finishStrokeEdgeless()
{
    // In edgeless mode, stroke points are in DOCUMENT coordinates.
    // We split the stroke at tile boundaries so each segment is stored in its home tile.
    // This allows the stroke cache to work per-tile while strokes can span multiple tiles.
    
    if (m_currentStroke.points.isEmpty()) {
        m_isDrawing = false;
        m_currentStroke = VectorStroke();
        m_liveStroke.release();
        return;
    }
    
    // ========== STROKE SPLITTING AT TILE BOUNDARIES ==========
    // Strategy: Walk through all points, group consecutive points by tile.
    // Split stroke into tile segments using the common helper
    // (handles boundary crossings with overlapping points for visual continuity)
    QVector<StrokeTiles::TileSegment> segments = StrokeTiles::splitIntoTileSegments(document(), m_currentStroke.points);
    
#ifdef SPEEDYNOTE_DEBUG
    qDebug() << "Edgeless: Stroke split into" << segments.size() << "segments";
#endif
    
    // ========== ADD EACH SEGMENT TO ITS TILE ==========
    QVector<QPair<Document::TileCoord, VectorStroke>> addedStrokes;  // For undo
    
    for (const StrokeTiles::TileSegment& seg : segments) {
        // Get or create tile
        Page* tile = document()->getOrCreateTile(seg.coord.first, seg.coord.second);
        if (!tile) continue;
        
        // Ensure tile has enough layers
        while (tile->layerCount() <= m_services.edgelessActiveLayer()) {
            tile->addLayer(QString("Layer %1").arg(tile->layerCount() + 1));
        }
        
        VectorLayer* layer = tile->layer(m_services.edgelessActiveLayer());
        if (!layer) continue;
        
        // Create local stroke (convert from document coords to tile-local)
        VectorStroke localStroke = m_currentStroke;  // Copy base properties (color, width, etc.)
        localStroke.id = QUuid::createUuid().toString(QUuid::WithoutBraces);  // New unique ID for each segment
        localStroke.points.clear();
        
        QPointF tileOrigin(seg.coord.first * Document::EDGELESS_TILE_SIZE,
                           seg.coord.second * Document::EDGELESS_TILE_SIZE);
        
        for (const StrokePoint& pt : seg.points) {
            StrokePoint localPt = pt;
            localPt.pos -= tileOrigin;
            localStroke.points.append(localPt);
        }
        localStroke.updateBoundingBox();
        
        // Add to tile's layer (addStroke handles cache update incrementally)
        layer->addStroke(localStroke);
        
        // Mark tile as dirty for persistence (Phase E5)
        document()->markTileDirty(seg.coord);
        
        addedStrokes.append({seg.coord, localStroke});
        
#ifdef SPEEDYNOTE_DEBUG
        qDebug() << "  -> Tile" << seg.coord.first << "," << seg.coord.second
                 << "points:" << localStroke.points.size();
#endif
    }
    
    if (!addedStrokes.isEmpty()) {
        UndoAction undoAction;
        undoAction.type = UndoAction::AddStroke;
        undoAction.layerIndex = m_services.edgelessActiveLayer();
        for (const auto& pair : addedStrokes) {
            UndoAction::StrokeSegment seg;
            seg.tileCoord = pair.first;
            seg.stroke = pair.second;
            undoAction.segments.append(seg);
            m_services.markOcrDirtyTile(pair.first);
        }
        m_services.undoSink().push(undoAction);
        m_services.notify(ViewportEvent::StrokesChanged);
    }
    
    // Clear stroke state
    m_currentStroke = VectorStroke();
    m_isDrawing = false;
    m_liveStroke.restartStroke();
    // Keep the live-stroke pixmap for reuse (see finishStroke() comment)
    
    // Trigger repaint
    m_services.requestRepaint();
    
    m_services.notify(ViewportEvent::DocumentModified);
}

void PenController::createStraightLineStroke(const QPointF& start, const QPointF& end)
{
    if (!document()) return;
    
    // Don't create zero-length lines
    if ((start - end).manhattanLength() < 1.0) {
        return;
    }
    
    // Determine color and thickness based on current tool
    QColor strokeColor;
    qreal strokeThickness;
    if (m_services.currentTool() == ToolType::Marker) {
        strokeColor = m_markerColor;
        strokeThickness = m_markerThickness;
    } else {
        strokeColor = m_penColor;
        strokeThickness = m_penThickness;
    }
    
    // Create stroke with just two points (start and end)
    VectorStroke stroke;
    stroke.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    stroke.color = strokeColor;
    stroke.baseThickness = strokeThickness;
    
    // Both points have pressure 1.0 (no pressure variation for straight lines)
    StrokePoint startPt;
    startPt.pos = start;
    startPt.pressure = 1.0;
    stroke.points.append(startPt);
    
    StrokePoint endPt;
    endPt.pos = end;
    endPt.pressure = 1.0;
    stroke.points.append(endPt);
    
    stroke.updateBoundingBox();
    
    if (document()->isEdgeless()) {
        // ========== EDGELESS MODE: Handle tile splitting ==========
        // A straight line may cross multiple tiles. We use a simplified approach:
        // Find all tiles the line passes through and add the appropriate segment.
        
        Document::TileCoord startTile = document()->tileCoordForPoint(start);
        Document::TileCoord endTile = document()->tileCoordForPoint(end);
        
        if (startTile == endTile) {
            // Simple case: line is within one tile
            Page* tile = document()->getOrCreateTile(startTile.first, startTile.second);
            if (!tile) return;
            
            // Ensure tile has enough layers
            while (tile->layerCount() <= m_services.edgelessActiveLayer()) {
                tile->addLayer(QString("Layer %1").arg(tile->layerCount() + 1));
            }
            
            VectorLayer* layer = tile->layer(m_services.edgelessActiveLayer());
            if (!layer) return;
            
            // Convert to tile-local coordinates
            QPointF tileOrigin(startTile.first * Document::EDGELESS_TILE_SIZE,
                               startTile.second * Document::EDGELESS_TILE_SIZE);
            VectorStroke localStroke = stroke;
            localStroke.points[0].pos -= tileOrigin;
            localStroke.points[1].pos -= tileOrigin;
            localStroke.updateBoundingBox();
            
            layer->addStroke(localStroke);
            document()->markTileDirty(startTile);
            
            {
                UndoAction undoAction;
                undoAction.type = UndoAction::AddStroke;
                undoAction.layerIndex = m_services.edgelessActiveLayer();
                UndoAction::StrokeSegment seg;
                seg.tileCoord = startTile;
                seg.stroke = localStroke;
                undoAction.segments.append(seg);
                m_services.markOcrDirtyTile(startTile);
                m_services.undoSink().push(undoAction);
                m_services.notify(ViewportEvent::StrokesChanged);
            }
        } else {
            // Line crosses tile boundaries - sample points along the line
            // and split at tile boundaries (same algorithm as freehand strokes)
            
            // Generate intermediate points along the line
            qreal lineLength = std::sqrt(std::pow(end.x() - start.x(), 2) + 
                                         std::pow(end.y() - start.y(), 2));
            int numPoints = qMax(2, static_cast<int>(lineLength / 10.0));  // ~10px spacing
            
            QVector<StrokePoint> linePoints;
            for (int i = 0; i <= numPoints; ++i) {
                qreal t = static_cast<qreal>(i) / numPoints;
                StrokePoint pt;
                pt.pos = start + t * (end - start);
                pt.pressure = 1.0;
                linePoints.append(pt);
            }
            
            // Split at tile boundaries using the common helper
            // (handles boundary crossings with overlapping points for visual continuity)
            QVector<StrokeTiles::TileSegment> segments = StrokeTiles::splitIntoTileSegments(document(), linePoints);
            
            // Add each segment to its tile
            QVector<QPair<Document::TileCoord, VectorStroke>> addedStrokes;
            
            for (const StrokeTiles::TileSegment& seg : segments) {
                Page* tile = document()->getOrCreateTile(seg.coord.first, seg.coord.second);
                if (!tile) continue;
                
                while (tile->layerCount() <= m_services.edgelessActiveLayer()) {
                    tile->addLayer(QString("Layer %1").arg(tile->layerCount() + 1));
                }
                
                VectorLayer* layer = tile->layer(m_services.edgelessActiveLayer());
                if (!layer) continue;
                
                VectorStroke localStroke;
                localStroke.id = QUuid::createUuid().toString(QUuid::WithoutBraces);
                localStroke.color = strokeColor;
                localStroke.baseThickness = strokeThickness;
                
                QPointF tileOrigin(seg.coord.first * Document::EDGELESS_TILE_SIZE,
                                   seg.coord.second * Document::EDGELESS_TILE_SIZE);
                
                for (const StrokePoint& pt : seg.points) {
                    StrokePoint localPt = pt;
                    localPt.pos -= tileOrigin;
                    localStroke.points.append(localPt);
                }
                localStroke.updateBoundingBox();
                
                layer->addStroke(localStroke);
                document()->markTileDirty(seg.coord);
                
                addedStrokes.append({seg.coord, localStroke});
            }
            
            if (!addedStrokes.isEmpty()) {
                UndoAction undoAction;
                undoAction.type = UndoAction::AddStroke;
                undoAction.layerIndex = m_services.edgelessActiveLayer();
                for (const auto& pair : addedStrokes) {
                    UndoAction::StrokeSegment seg;
                    seg.tileCoord = pair.first;
                    seg.stroke = pair.second;
                    undoAction.segments.append(seg);
                    m_services.markOcrDirtyTile(pair.first);
                }
                m_services.undoSink().push(undoAction);
                m_services.notify(ViewportEvent::StrokesChanged);
            }
        }
    } else {
        // ========== PAGED MODE: Add directly to page ==========
        if (m_straightLinePageIndex < 0 || m_straightLinePageIndex >= document()->pageCount()) {
            return;
        }
        
        Page* page = document()->page(m_straightLinePageIndex);
        if (!page) return;
        
        VectorLayer* layer = page->activeLayer();
        if (!layer) return;
        
        layer->addStroke(stroke);
        
        // Mark page dirty for lazy save (BUG FIX: was missing)
        document()->markPageDirty(m_straightLinePageIndex);
        
        // Push to undo stack (same pattern as finishStroke)
        m_services.undoSink().pushPageStroke(m_straightLinePageIndex, UndoAction::AddStroke, stroke, page->activeLayerIndex);
    }
    
    m_services.notify(ViewportEvent::DocumentModified);
}

void PenController::addPointToStroke(const QPointF& pagePos, qreal pressure, qint64 timestamp)
{
    // ========== OPTIMIZATION: Point Decimation ==========
    // At 360Hz, consecutive points are often <1 pixel apart.
    // Skip points that are too close to reduce memory and rendering work.
    // This typically reduces point count by 50-70% with no visible quality loss.
    // The threshold is zoom-aware: MIN_SCREEN_DISTANCE screen pixels mapped to
    // document space, so decimation granularity stays constant on screen.
    
    // Apply the pen preset's min-width floor here as well so callers that
    // forward raw pressure (e.g. paged-mode startStroke) inherit the floor
    // without every call site having to remember.  For markers this is a
    // no-op since useFixedPressure already clamps pressure to 1.0 upstream.
    const qreal flooredPressure = applyPenPressureFloor(pressure);

    if (!m_currentStroke.points.isEmpty()) {
        const QPointF& lastPos = m_currentStroke.points.last().pos;
        qreal dx = pagePos.x() - lastPos.x();
        qreal dy = pagePos.y() - lastPos.y();
        qreal distSq = dx * dx + dy * dy;

        qreal docThreshold = MIN_SCREEN_DISTANCE / camera().zoom();
        // (the stroke's end point is kept unless it repeats the last one)
        if (distSq < docThreshold * docThreshold && !(m_keepNextPoint && distSq > 0.0)) {
            // Point too close - but update pressure peak if higher.
            // Compare the *floored* pressure so the stored peak never slips
            // below the preset's min-width floor.
            if (flooredPressure > m_currentStroke.points.last().pressure) {
                m_currentStroke.points.last().pressure = flooredPressure;
            }
            return;  // Skip this point
        }
    }

    StrokePoint pt;
    pt.pos = pagePos;
    pt.pressure = flooredPressure;
    pt.timestamp = timestamp;
    m_currentStroke.points.append(pt);
    
    // ========== OPTIMIZATION: Dirty Region Update ==========
    // Only repaint the small region around the new point instead of the entire widget.
    // This significantly improves performance, especially on lower-end hardware.
    
    // Use current stroke's thickness (may be pen or marker - marker is typically larger)
    qreal padding = m_currentStroke.baseThickness * 2 * camera().zoom();  // Extra padding for stroke width
    
    // Convert page position to viewport coordinates
    QPointF vpPos = camera().pageToViewport(m_services.activeDrawingPage(), pagePos);
    QRectF dirtyRect(vpPos.x() - padding, vpPos.y() - padding, padding * 2, padding * 2);
    
    // Include line from previous point if exists
    if (m_currentStroke.points.size() > 1) {
        const auto& prevPt = m_currentStroke.points[m_currentStroke.points.size() - 2];
        QPointF prevVpPos = camera().pageToViewport(m_services.activeDrawingPage(), prevPt.pos);
        QRectF prevRect(prevVpPos.x() - padding, prevVpPos.y() - padding, padding * 2, padding * 2);
        dirtyRect = dirtyRect.united(prevRect);
    }
    
    // Update only the dirty region (much faster than full widget repaint)
    m_services.requestRepaint(dirtyRect.toRect().adjusted(-2, -2, 2, 2));
}

qreal PenController::applyPenPressureFloor(qreal rawPressure) const
{
    // Marker uses a fixed pressure of 1.0; no floor needed and no division
    // concerns.  Callers still wrap marker handling with useFixedPressure,
    // but handle it here defensively so the helper is symmetric.
    if (m_services.currentTool() == ToolType::Marker) {
        return qBound(0.1, rawPressure, 1.0);
    }

    const qreal base = m_currentStroke.baseThickness;
    const qreal minP = (base > 0.0)
        ? qBound(0.1, m_penMinStrokeWidth / base, 1.0)
        : 0.1;
    return qBound(minP, rawPressure, 1.0);
}

void PenController::resetLiveStrokeCache()
{
    if (m_services.overlaysAsGeometry()) {
        return;  // the GPU draws the stroke itself
    }
    // Viewport size at the device pixel ratio; the cache remembers the view
    // it was built for and keeps its pixmap when the size still matches.
    const qreal dpr = m_services.viewportDpr();
    const QSize physicalSize(static_cast<int>(m_services.viewportRect().width() * dpr),
                             static_cast<int>(m_services.viewportRect().height() * dpr));
    m_liveStroke.reset(physicalSize, dpr, camera().zoom(), camera().pan());
}

void PenController::addLiveStroke(LiveStroke& out)
{
    const int n = static_cast<int>(m_currentStroke.points.size());
    if (n < 1) return;

    // Paged mode needs a valid drawing page
    const bool isEdgeless = document() && document()->isEdgeless();
    if (!isEdgeless && m_services.activeDrawingPage() < 0) return;

    if (m_services.overlaysAsGeometry()) {
        out.stroke = &m_currentStroke;
        if (isEdgeless) {
            const qreal tile = Document::EDGELESS_TILE_SIZE;
            const QPointF& start = m_currentStroke.points[0].pos;
            out.base = QPointF(std::floor(start.x() / tile), std::floor(start.y() / tile)) * tile;
        }
        out.toViewport = camera().toViewport(
            isEdgeless ? QPointF() : camera().pagePosition(m_services.activeDrawingPage()));
        return;
    }

    // Rebuild after a resize or a transform change during drawing
    const qreal dpr = m_services.viewportDpr();
    const QSize expectedSize(static_cast<int>(m_services.viewportRect().width() * dpr),
                             static_cast<int>(m_services.viewportRect().height() * dpr));
    if (m_liveStroke.needsReset(expectedSize, camera().zoom(), camera().pan())) {
        resetLiveStrokeCache();
    }

    // ========== Sub-Pixel Grid Alignment ==========
    // The layer zoom cache rasterizes strokes in page-local coordinates where
    // the page origin is always at physical pixel (0,0). This live cache
    // rasterizes in viewport coordinates where the page origin lands at
    // physical pixel (pagePos - pan) * zoom * dpr, which is generally
    // fractional. The resulting anti-aliasing mismatch causes a visible
    // sub-pixel shift on pen-up. Fix: snap the page/tile origin to the
    // nearest integer physical pixel so both caches produce identical
    // anti-aliasing for every polygon vertex.
    QPointF snapOrigin;
    if (isEdgeless) {
        const int tileSize = Document::EDGELESS_TILE_SIZE;
        const int tx = static_cast<int>(std::floor(m_currentStroke.points[0].pos.x() / tileSize));
        const int ty = static_cast<int>(std::floor(m_currentStroke.points[0].pos.y() / tileSize));
        snapOrigin = QPointF(tx * tileSize, ty * tileSize);
    } else {
        snapOrigin = camera().pagePosition(m_services.activeDrawingPage());
    }
    const qreal zoom = camera().zoom();
    const QPointF pan = camera().pan();
    const QPointF originPhysical = (snapOrigin - pan) * zoom * dpr;
    const QPointF snapCorrection(std::round(originPhysical.x()) - originPhysical.x(),
                                 std::round(originPhysical.y()) - originPhysical.y());
    const qreal snapTxLogical = snapCorrection.x() / dpr;
    const qreal snapTyLogical = snapCorrection.y() / dpr;

    // Stroke coordinates to cache pixels; also the end cap's mapping
    QTransform toCache;
    toCache.translate(snapTxLogical, snapTyLogical);
    toCache.translate(-pan.x() * zoom, -pan.y() * zoom);
    toCache.scale(zoom, zoom);
    if (!isEdgeless) {
        toCache.translate(snapOrigin.x(), snapOrigin.y());
    }

    m_liveStroke.update(m_currentStroke, toCache, m_services.viewportRect());

    out.cache = &m_liveStroke.pixmap();
    const int strokeAlpha = m_currentStroke.color.alpha();
    out.opacity = (strokeAlpha < 255) ? strokeAlpha / 255.0 : 1.0;

    // End cap at the current position (always moving, so never cached)
    out.hasEndCap = true;
    out.endCapTransform = toCache;
    out.endCapCentre = m_currentStroke.points[n - 1].pos;
    out.endCapRadius =
        qMax(m_currentStroke.baseThickness * m_currentStroke.points[n - 1].pressure, 1.0) / 2.0;
    out.endCapColor = m_currentStroke.color;
}

void PenController::addStraightLinePreview(OverlayList& out) const
{
    QPointF vpStart, vpEnd;
    if (document() && document()->isEdgeless()) {
        // Edgeless: coordinates are in document space
        vpStart = camera().documentToViewport(m_straightLineStart);
        vpEnd = camera().documentToViewport(m_straightLinePreviewEnd);
    } else {
        // Paged: coordinates are in page-local space
        const QPointF pageOrigin = camera().pagePosition(m_straightLinePageIndex);
        vpStart = camera().documentToViewport(m_straightLineStart + pageOrigin);
        vpEnd = camera().documentToViewport(m_straightLinePreviewEnd + pageOrigin);
    }

    // Current tool's color and thickness
    const QColor previewColor = (m_services.currentTool() == ToolType::Marker) ? m_markerColor : m_penColor;
    const qreal previewThickness =
        (m_services.currentTool() == ToolType::Marker) ? m_markerThickness : m_penThickness;

    out << Overlay::line(QLineF(vpStart, vpEnd),
                         QPen(previewColor, previewThickness * camera().zoom(),
                              Qt::SolidLine, Qt::RoundCap));
}
