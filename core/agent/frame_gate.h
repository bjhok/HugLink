#pragma once
#include <QImage>
#include <array>

namespace hug {
// A screen-wide score can miss a dialog or an updated field. Track both
// global change and local concentrations of RGB differences. Values here
// are HugLink sampling heuristics for a 160 x 90 preview.
class FrameGate {
public:
    static QImage thumbnail(const QImage &frame) {
        if (frame.isNull()) return {};
        return frame.scaled(160,90,Qt::IgnoreAspectRatio,Qt::FastTransformation)
                    .convertToFormat(QImage::Format_RGB32);
    }
    void reset(const QImage &frame) {
        anchor=thumbnail(frame);
        beginWindow();
    }
    // Never use a sample from before an action as evidence of settling.
    void beginWindow() { previous={}; }
    static bool similar(const QImage &a,const QImage &b) {
        return a.size()==QSize(160,90) && a.size()==b.size() && a.format()==QImage::Format_RGB32 &&
               b.format()==a.format() && !changed(a,b).visible();
    }
    // Used only for detecting longer repeating paths. Ignore a small animated
    // badge or clock, never relax the checks immediately before actual input.
    static bool nearlySamePage(const QImage &a,const QImage &b) {
        return a.size()==QSize(160,90) && a.size()==b.size() && a.format()==QImage::Format_RGB32 &&
               b.format()==a.format() && changed(a,b).total<120;
    }
    struct Change { bool settled=false; bool major=false; };
    Change accept(const QImage &sample) {
        if (anchor.isNull() || sample.size()!=anchor.size() || sample.format()!=QImage::Format_RGB32) {
            previous={};
            return {};
        }
        const auto delta=changed(anchor,sample);
        const bool stable=!previous.isNull() && changed(previous,sample).quiet();
        previous=sample;
        return {stable && delta.visible(),delta.major()};
    }
private:
    QImage anchor,previous;
    struct Delta {
        int total=0, peak=0, denseTiles=0;
        bool quiet() const { return total<18 && peak<6; }
        bool visible() const { return total>=36 || peak>=12; }
        bool major() const { return total>=1440 || denseTiles>=3; }
    };
    static Delta changed(const QImage &a,const QImage &b) {
        std::array<int,60> tiles{}; // 10 columns by 6 rows
        Delta result;
        for (int y=0;y<a.height();++y) {
            const auto p=reinterpret_cast<const QRgb *>(a.constScanLine(y));
            const auto q=reinterpret_cast<const QRgb *>(b.constScanLine(y));
            for (int x=0;x<a.width();++x) {
                if (qAbs(qRed(p[x])-qRed(q[x]))+qAbs(qGreen(p[x])-qGreen(q[x]))+
                    qAbs(qBlue(p[x])-qBlue(q[x]))<60) continue;
                ++result.total;
                int &n=tiles[(y/15)*10+x/16];
                ++n;
                if (n==120) ++result.denseTiles;
                result.peak=qMax(result.peak,n);
            }
        }
        return result;
    }
};
}
