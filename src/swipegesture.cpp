#include "swipegesture.h"
#include "wheelclock.h"

#include <QGuiApplication>
#include <QQuickWindow>
#include <QStyleHints>
#include <QWheelEvent>
#include <cmath>

namespace {

// Chromium on Wayland reads a compositor's 10 per wheel click as 120 px.
constexpr qreal ChromiumGain = 12;
// Chromium's fling curve (ui/events/gestures/fling_curve.cc): the speed
// falls as e^(-3.7 t), less a steady 172 px/s.
constexpr qreal FlingGamma = 3.7;
constexpr qreal FlingBeta = 172;

// The fingers' speed as they lift, in px/s: Chromium's least-squares fit of
// where they were, anchored at their last move and counting back through
// the moves of the last 200 ms, the pause before lifting included.
qreal liftSpeed(const QList<QPair<qint64, qreal>> &moves, qint64 now) {
    if (moves.isEmpty())
        return 0;
    qint64 elapsed = now - moves.last().first;
    // Fingers that came to rest before lifting meant to stop.
    if (elapsed > SwipeGesture::RestMs)
        return 0;
    int n = 1;
    qreal t = 0, x = 0, tt = 0, st = 0, tx = 0, sx = 0;
    for (qsizetype i = moves.size() - 1; i >= 0; --i) {
        const qint64 dt = i > 0 ? moves[i].first - moves[i - 1].first : 16;
        elapsed += dt;
        if (elapsed > 200)
            break;
        t += dt / 1000.0;
        x += moves[i].second;
        ++n;
        tt += t * t;
        st += t;
        tx += t * x;
        sx += x;
    }
    const qreal det = n * tt - st * st;
    if (n == 1 || det <= 0)
        return 0;
    return std::clamp((n * tx - st * sx) / det, -20000.0, 20000.0);
}

} // namespace

SwipeGesture::SwipeGesture(QObject *parent) : QObject(parent) {
    m_clock.start();
    m_coast.setInterval(16);
    m_coast.setTimerType(Qt::PreciseTimer);
    connect(&m_coast, &QTimer::timeout, this, &SwipeGesture::coastStep);
    connect(this, &SwipeGesture::enabledChanged, this, [this] {
        if (!m_enabled)
            cancel();
    });
}

void SwipeGesture::sendScroll(Qt::ScrollPhase phase, qreal pixels) {
    if (!m_window)
        return;
    // Qt WebEngine scrolls a page by the angle alone: wheelScrollLines lines
    // of 20 px for every 120.
    const qreal pxPerAngle = QGuiApplication::styleHints()->wheelScrollLines() * 20 / 120.0;
    const qreal angle = pixels / pxPerAngle + m_remainder;
    const int whole = int(std::round(angle));
    m_remainder = angle - whole;
    QWheelEvent event(m_position, m_globalPosition, QPoint(0, int(std::round(pixels))), QPoint(0, whole),
                      Qt::NoButton, m_modifiers, phase, false, Qt::MouseEventSynthesizedBySystem);
    s_sending = true;
    QCoreApplication::sendEvent(m_window, &event);
    s_sending = false;
}

void SwipeGesture::coastStep() {
    const qint64 now = m_clock.elapsed();
    const qreal dt = std::min<qint64>(now - m_lastStep, 50) / 1000.0;
    m_lastStep = now;
    const bool shown = m_enabled && m_area && m_area->isVisible();
    const qreal sign = m_speed < 0 ? -1 : 1;
    const qreal step = m_speed * dt;
    m_speed = sign * ((std::abs(m_speed) + FlingBeta) * std::exp(-FlingGamma * dt) - FlingBeta);
    if (!shown || m_speed * sign <= 0) {
        stopCoasting();
        return;
    }
    sendScroll(Qt::ScrollUpdate, step);
}

void SwipeGesture::cancel() {
    if (!active())
        return;
    setState(Idle);
    emit cancelled();
}

void SwipeGesture::stopCoasting() {
    if (!m_coast.isActive())
        return;
    m_coast.stop();
    m_speed = 0;
    sendScroll(Qt::ScrollEnd, 0);
}

void SwipeGesture::setArea(QQuickItem *area) {
    if (m_area == area)
        return;
    if (m_area)
        disconnect(m_area, nullptr, this, nullptr);
    m_area = area;
    if (m_area)
        connect(m_area, &QQuickItem::windowChanged, this, &SwipeGesture::watchWindow);
    watchWindow();
    emit areaChanged();
}

void SwipeGesture::watchWindow() {
    QObject *window = m_area ? m_area->window() : nullptr;
    if (window == m_window)
        return;
    if (m_window)
        m_window->removeEventFilter(this);
    cancel();
    m_window = window;
    if (m_window)
        m_window->installEventFilter(this);
}

void SwipeGesture::setState(State state) {
    const bool was = active();
    m_state = state;
    if (was != active())
        emit activeChanged();
}

bool SwipeGesture::eventFilter(QObject *watched, QEvent *event) {
    if (event->type() != QEvent::Wheel)
        return QObject::eventFilter(watched, event);
    if (s_sending)
        return false;
    auto *wheel = static_cast<QWheelEvent *>(event);

    // A mouse wheel has no phases, and never takes hold.
    switch (wheel->phase()) {
    case Qt::NoScrollPhase:
        stopCoasting();
        return false;
    case Qt::ScrollBegin: {
        auto under = [wheel](QQuickItem *item) {
            return item && item->isVisible() && item->contains(item->mapFromScene(wheel->position()));
        };
        const bool over = m_enabled && under(m_area) && !under(m_exclude);
        // A hold whose end never came lets go first.
        if (active())
            cancel();
        // New fingers stop the page that was carrying on once they move it
        // up or down; a sideways tick as they lift leaves it going.
        m_travel = {};
        m_scrolling = over && m_chromiumScroll;
        m_moves.clear();
        m_remainder = 0;
        setState(over ? Deciding : Passing);
        qCDebug(WheelClock::log()) << "swipe begin" << objectName() << "over" << over << "chromium" << m_scrolling;
        m_beginHeld = m_scrolling && m_coast.isActive();
        return m_beginHeld;
    }
    case Qt::ScrollEnd: {
        // The page sees the end too, so a scroll it began always finishes;
        // one at Chromium's scale ends once it has carried on.
        const bool held = active();
        qCDebug(WheelClock::log()) << "swipe end" << objectName() << "state" << m_state << "scrolling" << m_scrolling
                                   << "moves" << m_moves.size();
        // An end with no moves before it (the same end handed on again, or
        // a sideways tick's), while the page carries on: it already has
        // the end it needs.
        if (!held && m_moves.isEmpty() && m_coast.isActive()) {
            m_scrolling = false;
            m_beginHeld = false;
            setState(Idle);
            return true;
        }
        setState(Idle);
        if (held)
            emit released();
        if (m_scrolling && !held) {
            m_scrolling = false;
            // Timed by the compositor's clock, as Chromium does: the time
            // an event is handled says little when several come at once.
            m_speed = liftSpeed(m_moves, qint64(wheel->timestamp()));
            if (m_speed != 0) {
                m_lastStep = m_clock.elapsed();
                m_coast.start();
                return true;
            }
        }
        m_scrolling = false;
        return false;
    }
    case Qt::ScrollUpdate:
    case Qt::ScrollMomentum:
        break;
    }

    // A scroll of the page goes on to it at Chromium's scale.
    const auto scrollPage = [&] {
        if (!m_scrolling)
            return false;
        m_position = wheel->position();
        m_globalPosition = wheel->globalPosition();
        m_modifiers = wheel->modifiers();
        const QPointF delta = SwipeGesture::delta(wheel);
        const qreal pixels = delta.y() * ChromiumGain;
        if (pixels == 0)
            return true;
        if (m_moves.isEmpty()) {
            stopCoasting();
            if (std::exchange(m_beginHeld, false)) {
                m_remainder = 0;
                sendScroll(Qt::ScrollBegin, 0);
            }
        }
        m_moves.append({qint64(wheel->timestamp()), pixels});
        while (m_moves.size() > 64)
            m_moves.removeFirst();
        sendScroll(wheel->phase(), pixels);
        return true;
    };
    if (m_state == Idle || m_state == Passing)
        return scrollPage();
    // Deltas are the way the content goes.
    const QPointF delta = SwipeGesture::delta(wheel);
    const int sign = m_direction ? m_direction : 1;
    if (m_state == Holding) {
        emit moved(delta.x() * sign);
        return true;
    }

    // A few pixels tell a sideways swipe from any other scroll.
    m_travel += delta;
    if (qAbs(m_travel.x()) + qAbs(m_travel.y()) < 6)
        return scrollPage();
    if (qAbs(m_travel.x()) > 2 * qAbs(m_travel.y()) && (m_direction == 0 || m_travel.x() * m_direction > 0)) {
        stopCoasting();
        m_beginHeld = false;
        setState(Holding);
        emit moved(m_travel.x() * sign);
        return true;
    }
    setState(Passing);
    return scrollPage();
}
