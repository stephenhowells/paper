#pragma once

#include <QElapsedTimer>
#include <QList>
#include <QObject>
#include <QPair>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>
#include <QTimer>
#include <QWheelEvent>

// Two fingers on a touchpad take hold of something sideways, before what
// is under them sees the gesture: a scroll that starts sideways over `area`
// (and not over `exclude`, while it shows), toward `direction` (1: right,
// -1: left, 0: either way), is the gesture's until the fingers lift; any
// other scroll goes on as usual. Right and left are the way the gesture
// drags the content, which on Omarchy's touchpad is the way the fingers go.
//
// With `chromiumScroll`, the scrolls it leaves over `area` reach a web page
// as Chromium's own would on Wayland: twelve times the touchpad's value, and
// carrying on after the fingers lift along Chromium's fling curve. Qt
// WebEngine on its own scrolls half as far, and stops dead.
class SwipeGesture : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *area READ area WRITE setArea NOTIFY areaChanged)
    Q_PROPERTY(QQuickItem *exclude MEMBER m_exclude NOTIFY excludeChanged)
    Q_PROPERTY(bool enabled MEMBER m_enabled NOTIFY enabledChanged)
    Q_PROPERTY(int direction MEMBER m_direction NOTIFY directionChanged)
    Q_PROPERTY(bool chromiumScroll MEMBER m_chromiumScroll NOTIFY chromiumScrollChanged)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

public:
    // Fingers still for longer than this before lifting have stopped.
    static constexpr qint64 RestMs = 150;
    // A touchpad's move as Wayland reports it, in its own units: Qt's
    // angle is twelve times it, and its pixels are rounded with the error
    // carried on, so only the angle is read.
    static QPointF delta(const QWheelEvent *wheel) {
        return wheel->angleDelta().isNull() ? QPointF(wheel->pixelDelta()) : QPointF(wheel->angleDelta()) / 12.0;
    }
    explicit SwipeGesture(QObject *parent = nullptr);
    QQuickItem *area() const { return m_area; }
    void setArea(QQuickItem *area);
    bool active() const { return m_state == Holding; }

signals:
    void areaChanged();
    void excludeChanged();
    void enabledChanged();
    void directionChanged();
    void chromiumScrollChanged();
    void activeChanged();
    // The fingers moved this far sideways, in px; positive is toward
    // `direction`, or right when it is 0.
    void moved(qreal distance);
    // The fingers lifted.
    void released();
    // The hold ended without the fingers lifting: its end never came, or
    // the gesture was turned off or lost its window. Nothing it moved
    // should be acted on.
    void cancelled();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum State { Idle, Deciding, Holding, Passing };
    void watchWindow();
    void setState(State state);
    // A scroll the page sees, in px of page; phase and position as the
    // touchpad's last event had them.
    void sendScroll(Qt::ScrollPhase phase, qreal pixels);
    void coastStep();
    void stopCoasting();
    void cancel();

    QPointer<QQuickItem> m_area;
    QPointer<QQuickItem> m_exclude;
    QPointer<QObject> m_window;
    bool m_enabled = false;
    int m_direction = 1;
    State m_state = Idle;
    QPointF m_travel;

    bool m_chromiumScroll = false;
    // The gesture over `area` is scrolling the page.
    bool m_scrolling = false;
    // Fingers came down while the page carried on: the page hears of them
    // once they move it, or never, if they only tick sideways and lift.
    bool m_beginHeld = false;
    // A scroll made here is on its way: every gesture lets it by.
    static inline bool s_sending = false;
    QPointF m_position, m_globalPosition;
    Qt::KeyboardModifiers m_modifiers;
    // Recent moves, at the compositor's time in ms, and px of page.
    QElapsedTimer m_clock;
    QList<QPair<qint64, qreal>> m_moves;
    // The page carrying on after the fingers, in px/s, a frame at a time.
    QTimer m_coast;
    qreal m_speed = 0;
    qint64 m_lastStep = 0;
    // What the page has not yet been sent of a step: angles are whole.
    qreal m_remainder = 0;
};
