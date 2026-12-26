#pragma once

#include <QCoreApplication>
#include <QEvent>
#include <QInputEvent>
#include <QLoggingCategory>
#include <QWheelEvent>
#include <QObject>
#include <QVariantList>

#include "fling.h"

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
    // Fling's speed and curve for QML's scrolling, the same as a swipe's:
    // moves are [time in ms, distance] pairs.
    Q_INVOKABLE double liftSpeed(const QVariantList &moves, double now) const {
        QList<QPair<qint64, double>> list;
        for (const QVariant &move : moves) {
            const QVariantList pair = move.toList();
            if (pair.size() == 2)
                list.append({qint64(pair[0].toDouble()), pair[1].toDouble()});
        }
        return Fling::liftSpeed(list, qint64(now));
    }
    Q_INVOKABLE double decay(double speed, double dt) const { return Fling::decay(speed, dt); }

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
