#pragma once

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>

// Two fingers on a touchpad take hold of something sideways, before what
// is under them sees the gesture: a scroll that starts sideways over `area`
// (and not over `exclude`, while it shows), toward `direction` (1: right,
// -1: left, 0: either way), is the gesture's until the fingers lift; any
// other scroll goes on as usual. Right and left are the way the gesture
// drags the content, which on Omarchy's touchpad is the way the fingers go.
class SwipeGesture : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *area READ area WRITE setArea NOTIFY areaChanged)
    Q_PROPERTY(QQuickItem *exclude MEMBER m_exclude NOTIFY excludeChanged)
    Q_PROPERTY(bool enabled MEMBER m_enabled NOTIFY enabledChanged)
    Q_PROPERTY(int direction MEMBER m_direction NOTIFY directionChanged)
    Q_PROPERTY(bool active READ active NOTIFY activeChanged)

public:
    using QObject::QObject;
    QQuickItem *area() const { return m_area; }
    void setArea(QQuickItem *area);
    bool active() const { return m_state == Holding; }

signals:
    void areaChanged();
    void excludeChanged();
    void enabledChanged();
    void directionChanged();
    void activeChanged();
    // The fingers moved this far sideways, in px; positive is toward
    // `direction`, or right when it is 0.
    void moved(qreal distance);
    // The fingers lifted.
    void released();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    enum State { Idle, Deciding, Holding, Passing };
    void watchWindow();
    void setState(State state);

    QPointer<QQuickItem> m_area;
    QPointer<QQuickItem> m_exclude;
    QPointer<QObject> m_window;
    bool m_enabled = false;
    int m_direction = 1;
    State m_state = Idle;
    QPointF m_travel;
};
