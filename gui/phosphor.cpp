// SPDX-License-Identifier: AGPL-3.0-or-later
#include "phosphor.h"

#include <QPainter>
#include <QWidget>
#include <algorithm>
#include <cmath>

Phosphor::Phosphor(QWidget *screen) : screen_(screen) {
    again_.setSingleShot(true);
    again_.setInterval(25);
    QObject::connect(&again_, &QTimer::timeout, screen, [screen] { screen->update(); });
}

void Phosphor::set_persistence(const QString &name) {
    seconds_ = name == "short" ? 0.1 : name == "medium" ? 0.4 : name == "long" ? 2 : name == "infinite" ? INFINITY : 0;
    clear();
    screen_->update();
}

void Phosphor::expose(const Beam &beam) {
    if (!seconds_)
        return;
    const double ratio = screen_->devicePixelRatioF();
    const QSize size = (QSizeF(screen_->size()) * ratio).toSize();
    if (now_.size() != size)
        now_ = QImage(size, QImage::Format_RGB32);
    now_.setDevicePixelRatio(ratio);
    now_.fill(Qt::black);
    {
        QPainter p(&now_);
        beam(p);
    }
    if (glow_.size() != size) {
        glow_ = now_.copy();
        since_.start();
        return;
    }
    glow_.setDevicePixelRatio(ratio);
    // The beam kept the last picture lit until now, however long ago it was painted.
    const double passed = std::min(double(since_.elapsed()) / 1000, 0.05);
    const unsigned keep = unsigned(std::lround(256 * std::exp(-passed / seconds_)));
    if (keep < 256)
        since_.start();
    unsigned fading = 0;
    for (int y = 0; y < size.height(); y++) {
        uchar *glow = glow_.scanLine(y);
        const uchar *now = now_.constScanLine(y);
        for (int x = 0; x < 4 * size.width(); x++) {
            const uchar old = uchar(glow[x] * keep >> 8);
            fading |= old > now[x];
            glow[x] = std::max(old, now[x]);
        }
    }
    if (fading && std::isfinite(seconds_))
        again_.start();
}

void Phosphor::paint(QPainter &p, const Beam &beam) {
    if (!seconds_) {
        beam(p);
        return;
    }
    expose(beam);
    p.save();
    p.setCompositionMode(QPainter::CompositionMode_Lighten);
    p.drawImage(0, 0, glow_);
    p.restore();
}
