#pragma once

#include <QList>
#include <QPair>
#include <algorithm>
#include <cmath>

// How a touchpad fling moves, as Chromium does it, for every scroll and swipe
// in Paper: the fingers' speed as they lift, then a curve down to rest.
namespace Fling {

// Fingers that came to rest this long before lifting meant to stop.
constexpr qint64 RestMs = 150;
// Chromium's fling curve (ui/events/gestures/fling_curve.cc): the speed
// falls as e^(-3.7 t), less a steady 172 px/s.
constexpr double Gamma = 3.7;
constexpr double Beta = 172;

// The fingers' speed as they lift, in px/s: Chromium's least-squares fit of
// where they were, anchored at their last move and counting back through
// the moves of the last 200 ms, the pause before lifting included. Each move
// is its time in ms and the distance it moved.
inline double liftSpeed(const QList<QPair<qint64, double>> &moves, qint64 now) {
    if (moves.isEmpty())
        return 0;
    qint64 elapsed = now - moves.last().first;
    if (elapsed > RestMs)
        return 0;
    int n = 1;
    double t = 0, x = 0, tt = 0, st = 0, tx = 0, sx = 0;
    for (qsizetype i = moves.size() - 1; i >= 0; --i) {
        // Each move took the time since the one before it.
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
    const double det = n * tt - st * st;
    if (n == 1 || det <= 0)
        return 0;
    return std::clamp((n * tx - st * sx) / det, -20000.0, 20000.0);
}

// The speed dt seconds on, along the curve; 0 once it has come to rest.
inline double decay(double speed, double dt) {
    const double sign = speed < 0 ? -1 : 1;
    const double next = (std::abs(speed) + Beta) * std::exp(-Gamma * dt) - Beta;
    return next > 0 ? sign * next : 0;
}

} // namespace Fling
