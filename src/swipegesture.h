#pragma once

#include <QObject>
#include <QPointF>
#include <QPointer>
#include <QQuickItem>

// Two fingers on a touchpad take hold of a sheet sideways, before the page
// in it sees them: a scroll that starts toward `direction` (1: right, -1:
// left) over `area` is the sheet's until the fingers lift; any other scroll
// goes on to the page. Moves are in the fingers' direction, whichever way
// the desktop scrolls.
class SwipeGesture : public QObject {
    Q_OBJECT
    Q_PROPERTY(QQuickItem *area READ area WRITE setArea NOTIFY areaChanged)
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
    void enabledChanged();
    void directionChanged();
    void activeChanged();
    // The fingers moved this far sideways, in px; positive is toward `direction`.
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
    QPointer<QObject> m_window;
    bool m_enabled = false;
    int m_direction = 1;
    State m_state = Idle;
    QPointF m_travel;
};
