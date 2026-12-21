// The afterglow of a picture tube: what was lit fades away after the beam has left it.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QImage>
#include <QTimer>
#include <functional>

class QPainter;
class QWidget;

class Phosphor {
  public:
    using Beam = std::function<void(QPainter &)>; // draws all that is lit now, on black

    explicit Phosphor(QWidget *screen);
    void set_persistence(const QString &); // off, short, medium, long or infinite
    void clear() { glow_ = {}; }           // at once

    // Lets the beam write without showing it: for a picture that another one follows before the screen is painted.
    void expose(const Beam &);
    // Shows what is lit and what still glows on top of what the painter has, and paints the screen again until
    // the glow is gone.
    void paint(QPainter &, const Beam &);

  private:
    QWidget *screen_;
    double seconds_ = 0; // until about a third is left; 0: no afterglow
    QImage now_, glow_;
    QElapsedTimer since_; // the last time that the glow faded
    QTimer again_;
};
