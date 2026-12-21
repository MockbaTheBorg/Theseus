// SPDX-License-Identifier: AGPL-3.0-or-later
#include "edge_panel.h"

#include <QApplication>
#include <QMouseEvent>
#include <QPainter>
#include <QVBoxLayout>
#include <algorithm>

#include "theme.h"

namespace {
constexpr int kEdge = 8, kGrip = 5, kHeader = 30;
}

Workspace::Workspace(QWidget *centre, QWidget *l, const QString &lt, QWidget *r, const QString &rt) : centre_(centre) {
    centre->setParent(this);
    left = new EdgePanel(this, l, lt, true);
    right = new EdgePanel(this, r, rt, false);
    qApp->installEventFilter(this); // the mouse is over a child most of the time
}

void Workspace::arrange() {
    const int lw = left->wanted_width(), rw = right->wanted_width();
    const int a = left->pinned() ? lw : 0, b = right->pinned() ? rw : 0;
    centre_->setGeometry(a, 0, std::max(50, width() - a - b), height());
    left->setGeometry(int(-lw * (1 - left->shown())), 0, lw, height());
    right->setGeometry(width() - int(rw * right->shown()), 0, rw, height());
}

bool Workspace::eventFilter(QObject *o, QEvent *e) {
    if (e->type() == QEvent::MouseMove || e->type() == QEvent::Leave || e->type() == QEvent::DragMove)
        if (auto *w = qobject_cast<QWidget *>(o); w && w->window() == window()) {
            const QPoint p = mapFromGlobal(e->type() == QEvent::MouseMove
                                               ? static_cast<QMouseEvent *>(e)->globalPosition().toPoint()
                                               : QCursor::pos());
            left->mouse_at(p);
            right->mouse_at(p);
        }
    return false;
}

EdgePanel::EdgePanel(Workspace *space, QWidget *content, const QString &title, bool on_left)
    : QWidget(space), space_(space), slide_(this, "shown"), on_left_(on_left), title_(title) {
    setMouseTracking(true);
    pin_.setCheckable(true);
    pin_.setAutoRaise(true);
    pin_.setIconSize({18, 18});
    draw_pin();
    pin_.setToolTip("Keep this panel open");
    auto *header = new QHBoxLayout;
    header->addStretch();
    header->addWidget(&pin_);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(on_left ? 8 : 8 + kGrip, 3, on_left ? 8 + kGrip : 8, 6);
    box->addLayout(header);
    box->addWidget(content, 1);

    slide_.setDuration(130);
    slide_.setEasingCurve(QEasingCurve::OutCubic);
    open_.setSingleShot(true);
    close_.setSingleShot(true);
    connect(&open_, &QTimer::timeout, this, &EdgePanel::open);
    connect(&close_, &QTimer::timeout, this, [this] {
        if (pinned() || busy())
            return;
        slide_.stop();
        slide_.setEndValue(0.0);
        slide_.start();
    });
    connect(&pin_, &QToolButton::toggled, this, [this](bool on) {
        if (on) {
            slide_.stop();
            shown_ = 1;
            show();
        } else {
            close_.start(350);
        }
        draw_pin();
        space_->arrange();
        Q_EMIT pin_changed(on);
    });
    hide();
}

// A drawing pin: lying on its side when loose, upright when it holds the panel.
void EdgePanel::draw_pin() {
    QPixmap m(36, 36);
    m.fill(Qt::transparent);
    QPainter p(&m);
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(18, 18);
    p.rotate(pinned() ? 0 : 90);
    const QColor c = Theme::current()[pinned() ? "accent" : "text_dim"];
    p.setPen(QPen(c, 2.5, Qt::SolidLine, Qt::RoundCap));
    p.setBrush(pinned() ? c : Qt::transparent);
    p.drawRect(QRectF(-5, -13, 10, 14));
    p.drawLine(-9, 1, 9, 1);
    p.drawLine(0, 1, 0, 14);
    pin_.setIcon(m);
}

void EdgePanel::changeEvent(QEvent *e) {
    if (e->type() == QEvent::PaletteChange)
        draw_pin();
    QWidget::changeEvent(e);
}

void EdgePanel::set_shown(double v) {
    shown_ = v;
    setVisible(v > 0);
    if (v > 0)
        raise();
    space_->arrange();
}

void EdgePanel::set_width(int w) {
    width_ = std::clamp(w, 200, 700);
    space_->arrange();
}

void EdgePanel::open() {
    close_.stop();
    if (shown_ >= 1)
        return;
    slide_.stop();
    slide_.setEndValue(1.0);
    slide_.start();
}

void EdgePanel::close_now() {
    if (!pinned()) {
        slide_.stop();
        set_shown(0);
    }
}

bool EdgePanel::busy() const {
    if (QApplication::activePopupWidget() || QApplication::activeModalWidget())
        return true;
    return geometry().contains(space_->mapFromGlobal(QCursor::pos()));
}

void EdgePanel::mouse_at(QPoint p) {
    if (pinned())
        return;
    const bool inside_space = space_->rect().contains(p);
    const bool at_edge = inside_space && (on_left_ ? p.x() < kEdge : p.x() >= space_->width() - kEdge);
    if (shown_ <= 0) {
        if (at_edge && allowed_ && !(QApplication::mouseButtons() & (Qt::LeftButton | Qt::MiddleButton))) {
            if (!open_.isActive())
                open_.start(180);
        } else {
            open_.stop();
        }
        return;
    }
    if (geometry().contains(p))
        close_.stop();
    else if (!close_.isActive())
        close_.start(350);
}

void EdgePanel::paintEvent(QPaintEvent *) {
    const Theme &t = Theme::current();
    QPainter p(this);
    p.fillRect(rect(), t["panel"]);
    p.setPen(t["border"]);
    const int x = on_left_ ? width() - 1 : 0;
    p.drawLine(x, 0, x, height());
    p.setPen(t["text"]);
    QFont f = font();
    f.setBold(true);
    p.setFont(f);
    p.drawText(QRect(on_left_ ? 10 : 10 + kGrip, 3, width() - 80, kHeader), Qt::AlignVCenter, title_);
}

void EdgePanel::mousePressEvent(QMouseEvent *e) { e->accept(); } // not for the sheet below

void EdgePanel::mouseMoveEvent(QMouseEvent *e) {
    const double x = e->position().x();
    const bool grip = on_left_ ? x >= width() - kGrip - 2 : x <= kGrip + 2;
    if (e->buttons() & Qt::LeftButton) {
        if (cursor().shape() == Qt::SizeHorCursor)
            set_width(on_left_ ? int(x) : int(width() - x));
        return;
    }
    setCursor(grip ? Qt::SizeHorCursor : Qt::ArrowCursor);
}
