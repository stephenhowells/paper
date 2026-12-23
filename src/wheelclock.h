#pragma once

#include <QCoreApplication>
#include <QEvent>
#include <QInputEvent>
#include <QLoggingCategory>
#include <QWheelEvent>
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

    // Every wheel and touchpad event as it arrives, for telling how a
    // compositor reports them: QT_LOGGING_RULES="paper.scroll=true".
    static const QLoggingCategory &log() {
        static const QLoggingCategory category("paper.scroll", QtWarningMsg);
        return category;
    }

protected:
    bool eventFilter(QObject *watched, QEvent *event) override {
        if (event->type() == QEvent::Wheel) {
            const auto *wheel = static_cast<QWheelEvent *>(event);
            // Paper's own scrolls, made for a web page, carry no time.
            if (wheel->timestamp() != 0)
                m_last = wheel->timestamp();
            qCDebug(log()) << "wheel" << wheel->phase() << "t" << wheel->timestamp() << "px" << wheel->pixelDelta()
                           << "angle" << wheel->angleDelta() << "source" << wheel->source()
                           << (wheel->spontaneous() ? "" : "synthetic") << watched->metaObject()->className();
        }
        return QObject::eventFilter(watched, event);
    }

private:
    quint64 m_last = 0;
};
