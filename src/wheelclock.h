#pragma once

#include <QCoreApplication>
#include <QEvent>
#include <QInputEvent>
#include <QObject>

// When the last wheel or touchpad event happened, by the compositor's clock,
// in ms. QML's wheel events carry no time, and the time one is handled says
// little: a busy frame handles several of a touchpad's events at once, and
// the fingers' speed worked out from that is nonsense.
class WheelClock : public QObject {
    Q_OBJECT

public:
    explicit WheelClock(QObject *parent = nullptr) : QObject(parent) {
        QCoreApplication::instance()->installEventFilter(this);
    }
    Q_INVOKABLE double last() const { return double(m_last); }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::Wheel)
            m_last = static_cast<QInputEvent *>(event)->timestamp();
        return QObject::eventFilter(watched, event);
    }

private:
    quint64 m_last = 0;
};
