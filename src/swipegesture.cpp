#include "swipegesture.h"

#include <QQuickWindow>
#include <QWheelEvent>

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
    auto *wheel = static_cast<QWheelEvent *>(event);

    // A mouse wheel has no phases, and never takes hold.
    switch (wheel->phase()) {
    case Qt::NoScrollPhase:
        return false;
    case Qt::ScrollBegin: {
        auto under = [wheel](QQuickItem *item) {
            return item && item->isVisible() && item->contains(item->mapFromScene(wheel->position()));
        };
        const bool over = m_enabled && under(m_area) && !under(m_exclude);
        m_travel = {};
        setState(over ? Deciding : Passing);
        return false;
    }
    case Qt::ScrollEnd: {
        // The page sees the end too, so a scroll it began always finishes.
        const bool held = active();
        setState(Idle);
        if (held)
            emit released();
        return false;
    }
    case Qt::ScrollUpdate:
    case Qt::ScrollMomentum:
        break;
    }

    if (m_state == Idle || m_state == Passing)
        return false;
    // Deltas are the way the content goes.
    const QPointF delta = wheel->pixelDelta().isNull() ? QPointF(wheel->angleDelta()) / 8.0 : QPointF(wheel->pixelDelta());
    const int sign = m_direction ? m_direction : 1;
    if (m_state == Holding) {
        emit moved(delta.x() * sign);
        return true;
    }

    // A few pixels tell a sideways swipe from any other scroll.
    m_travel += delta;
    if (qAbs(m_travel.x()) + qAbs(m_travel.y()) < 6)
        return false;
    if (qAbs(m_travel.x()) > 2 * qAbs(m_travel.y()) && (m_direction == 0 || m_travel.x() * m_direction > 0)) {
        setState(Holding);
        emit moved(m_travel.x() * sign);
        return true;
    }
    setState(Passing);
    return false;
}
