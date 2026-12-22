#pragma once
#include <QPoint>
#include <cmath>

namespace hug {
// The path is sampled against elapsed time, never against a count of timer
// callbacks. The physical endpoint stays exact even at fractional DPI.
struct PointerMotion {
    enum Speed { Deliberate, Balanced, Instant };
    QPoint from, to;
    int durationMs=0;

    static PointerMotion plan(QPoint start,QPoint end,int speed,double scale) {
        if (speed==Instant || start==end) return {start,end,0};
        const auto delta=end-start;
        const double points=std::hypot(delta.x(),delta.y())/qMax(1.0,scale);
        const double rate=speed==Deliberate ? 2600.0 : 5200.0;
        const double calibrated=600.0*std::log1p(points/100.0)/std::log(7.0);
        return {start,end,qRound(1000.0*calibrated/rate)};
    }
    QPoint position(qint64 elapsedMs) const {
        if (elapsedMs>=durationMs || !durationMs) return to;
        const auto t=qMax(0.0,double(elapsedMs)/durationMs);
        const auto k=7.0*t;
        const auto fraction=(1.0-(1.0+k)*std::exp(-k))/(1.0-8.0*std::exp(-7.0));
        return from+(to-from)*fraction;
    }
};
}
