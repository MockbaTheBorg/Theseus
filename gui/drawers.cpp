// SPDX-License-Identifier: AGPL-3.0-or-later
#include "drawers.h"

#include <QApplication>
#include <QContextMenuEvent>
#include <QDrag>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QMenu>
#include <QMimeData>
#include <QPainter>
#include <QSettings>
#include <QToolTip>
#include <QVBoxLayout>
#include <map>

#include "render.h"
#include "theme.h"

using namespace theseus;

namespace {
constexpr int kFront = 44, kGap = 6, kSlot = 88;
const char *const kRecent = "Recent", *const kFavourites = "Favourites", *const kFound = "Found";
} // namespace

Drawers::Drawers(const SymbolStore &store) : cabinet_(new Cabinet(store)) {
    search_.setPlaceholderText("Search parts");
    search_.setClearButtonEnabled(true);
    scroll_.setWidget(cabinet_);
    scroll_.setWidgetResizable(true);
    scroll_.setFrameShape(QFrame::NoFrame);
    scroll_.setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto *box = new QVBoxLayout(this);
    box->setContentsMargins(0, 0, 0, 0);
    box->addWidget(&search_);
    box->addWidget(&scroll_, 1);
    connect(&search_, &QLineEdit::textChanged, cabinet_, &Cabinet::set_filter);
    connect(&search_, &QLineEdit::returnPressed, this, [this] {
        if (const QString m = cabinet_->first_match(); !m.isEmpty())
            Q_EMIT picked(m);
    });
    connect(cabinet_, &Cabinet::picked, this, &Drawers::picked);
}

void Drawers::focus_search() {
    search_.setFocus();
    search_.selectAll();
}

void Drawers::used(const QString &module) { cabinet_->used(module); }

Cabinet::Cabinet(const SymbolStore &store) : store_(store) {
    setMouseTracking(true);
    QSettings s;
    recent_ = s.value("drawers/recent").toStringList();
    favourites_ = s.value("drawers/favourites").toStringList();
    open_ = s.value("drawers/open").toString();
    fill();
}

void Cabinet::fill() {
    drawers_.clear();
    auto known = [&](const QStringList &l) {
        QStringList out;
        for (const QString &m : l)
            if (store_.module(m.toStdString()))
                out << m;
        return out;
    };
    if (!filter_.isEmpty()) {
        Drawer found{kFound, {}, {}, true};
        const QStringList words = filter_.toLower().split(' ', Qt::SkipEmptyParts);
        for (const auto &[name, m] : store_.library().modules()) {
            if (m.size != m.default_size)
                continue; // a part of several sizes is there once
            const QString text = QString::fromStdString(name + " " + m.title + " " + m.drawer).toLower();
            if (std::all_of(words.begin(), words.end(), [&](const QString &w) { return text.contains(w); }))
                found.modules << QString::fromStdString(name);
        }
        drawers_.push_back(found);
        arrange();
        return;
    }
    if (const QStringList l = known(favourites_); !l.isEmpty())
        drawers_.push_back({kFavourites, l, {}, open_ == kFavourites});
    if (const QStringList l = known(recent_); !l.isEmpty())
        drawers_.push_back({kRecent, l, {}, open_ == kRecent});
    std::map<QString, QStringList> by_name;
    for (const auto &[name, m] : store_.library().modules())
        if (m.size == m.default_size)
            by_name[QString::fromStdString(m.drawer)] << QString::fromStdString(name);
    for (const auto &[name, list] : by_name)
        drawers_.push_back({name, list, {}, open_ == name});
    arrange();
}

void Cabinet::arrange() {
    slots_.clear();
    const int w = std::max(width(), 180), columns = std::max(2, w / 150), front_w = (w - kGap * (columns - 1)) / columns;
    int y = kGap;
    auto open = [&](const Drawer &d) {
        const int across = std::max(2, (w - 8) / kSlot), slot_w = (w - 8) / across;
        for (int i = 0; i < d.modules.size(); i++)
            slots_.push_back({d.modules[i], QRect(4 + i % across * slot_w, y + 4 + i / across * kSlot, slot_w, kSlot)});
        y += (int(d.modules.size()) + across - 1) / across * kSlot + 8 + kGap;
    };
    if (!filter_.isEmpty()) {
        drawers_[0].front = {};
        open(drawers_[0]);
    } else {
        for (std::size_t i = 0; i < drawers_.size(); i += columns) {
            const std::size_t end = std::min(drawers_.size(), i + columns);
            for (std::size_t k = i; k < end; k++)
                drawers_[k].front = QRect(int(k - i) * (front_w + kGap), y, front_w, kFront);
            y += kFront + kGap;
            for (std::size_t k = i; k < end; k++)
                if (drawers_[k].open)
                    open(drawers_[k]);
        }
    }
    setMinimumHeight(y);
    update();
}

void Cabinet::set_filter(const QString &f) {
    filter_ = f.trimmed();
    fill();
}

QString Cabinet::first_match() const { return filter_.isEmpty() || slots_.empty() ? QString() : slots_[0].module; }

void Cabinet::used(const QString &module) {
    recent_.removeAll(module);
    recent_.prepend(module);
    while (recent_.size() > 12)
        recent_.removeLast();
    QSettings().setValue("drawers/recent", recent_);
    fill();
}

void Cabinet::draw_part(QPainter &p, const QString &module, QRect r) const {
    const std::string name = module.toStdString();
    const Symbol &s = store_.symbol(name);
    const Box b = s.bounds(1);
    const double w = std::max(b.right - b.left, 500), h = std::max(b.bottom - b.top, 500);
    const double scale = std::min(r.width() / w, r.height() / h);
    p.save();
    p.setRenderHint(QPainter::Antialiasing);
    p.translate(QRectF(r).center());
    p.scale(scale, scale);
    p.translate(-(b.left + b.right) / 2.0, -(b.top + b.bottom) / 2.0);
    render::symbol(p, s, 1, {}, {});
    p.restore();
}

QPixmap Cabinet::picture(const QString &module, QSize size) const {
    const double ratio = devicePixelRatioF();
    QPixmap m(size * ratio);
    m.setDevicePixelRatio(ratio);
    m.fill(Qt::transparent);
    QPainter p(&m);
    draw_part(p, module, QRect(QPoint(), size));
    return m;
}

void Cabinet::paintEvent(QPaintEvent *) {
    const Theme &t = Theme::current();
    QPainter p(this);
    p.fillRect(rect(), t["panel"]);
    p.setRenderHint(QPainter::Antialiasing);
    for (const Drawer &d : drawers_) {
        if (d.front.isNull())
            continue;
        // A drawer front: a card in its holder, and a handle.
        const bool hot = d.front.contains(mouse_);
        const QRectF f = QRectF(d.front).adjusted(0.5, 0.5, -0.5, -0.5);
        p.setPen(d.open ? t["accent"] : t["border"]);
        p.setBrush(hot || d.open ? t["drawer"].lighter(115) : t["drawer"]);
        p.drawRoundedRect(f, 4, 4);
        p.setPen(t["border"]);
        p.setBrush(t["field"]);
        const QRectF card(f.x() + 8, f.y() + 6, f.width() - 16, 18);
        p.drawRoundedRect(card, 2, 2);
        p.setPen(t["text"]);
        p.drawText(card, Qt::AlignCenter, p.fontMetrics().elidedText(d.name, Qt::ElideRight, int(card.width()) - 6));
        p.setPen(Qt::NoPen);
        p.setBrush(t["text_dim"]);
        p.drawRoundedRect(QRectF(f.center().x() - 14, f.y() + 31, 28, 5), 2.5, 2.5);
    }
    if (!filter_.isEmpty() && slots_.empty()) {
        p.setPen(t["text_dim"]);
        p.drawText(rect().adjusted(0, 20, 0, 0), Qt::AlignHCenter | Qt::AlignTop, "No part matches");
    }
    for (const Slot &s : slots_) {
        const QRect r = s.area.adjusted(2, 2, -2, -2);
        p.setPen(r.contains(mouse_) ? t["accent"] : t["border"]);
        p.setBrush(t["background"]);
        p.drawRoundedRect(QRectF(r).adjusted(0.5, 0.5, -0.5, -0.5), 3, 3);
        draw_part(p, s.module, r.adjusted(6, 5, -6, -20));
        p.setPen(t["text"]);
        p.drawText(r.adjusted(2, 0, -2, -3), Qt::AlignHCenter | Qt::AlignBottom,
                   p.fontMetrics().elidedText(s.module.toUpper(), Qt::ElideRight, r.width() - 4));
    }
}

void Cabinet::mousePressEvent(QMouseEvent *e) {
    if (e->button() != Qt::LeftButton)
        return;
    press_ = e->pos();
    pressed_.clear();
    for (const Slot &s : slots_)
        if (s.area.contains(press_))
            pressed_ = s.module;
    for (const Drawer &d : drawers_)
        if (d.front.contains(press_)) {
            open_ = d.open ? QString() : d.name;
            QSettings().setValue("drawers/open", open_);
            fill();
            break;
        }
}

void Cabinet::mouseMoveEvent(QMouseEvent *e) {
    mouse_ = e->pos();
    if (!pressed_.isEmpty() && (e->buttons() & Qt::LeftButton) &&
        (mouse_ - press_).manhattanLength() >= QApplication::startDragDistance()) {
        auto *drag = new QDrag(this);
        auto *data = new QMimeData;
        const QString module = std::exchange(pressed_, {});
        data->setData("application/x-theseus-module", module.toUtf8());
        drag->setMimeData(data);
        drag->setPixmap(picture(module, {64, 64}));
        drag->setHotSpot({32, 32});
        if (drag->exec(Qt::CopyAction) == Qt::CopyAction)
            used(module);
    }
    update();
}

void Cabinet::mouseReleaseEvent(QMouseEvent *) {
    if (const QString m = std::exchange(pressed_, {}); !m.isEmpty())
        Q_EMIT picked(m);
}

void Cabinet::leaveEvent(QEvent *) {
    mouse_ = {-1, -1};
    update();
}

void Cabinet::contextMenuEvent(QContextMenuEvent *e) {
    for (const Slot &s : slots_) {
        if (!s.area.contains(e->pos()))
            continue;
        const QString module = s.module;
        const bool is = favourites_.contains(module);
        QMenu menu;
        menu.addAction(is ? "Remove from favourites" : "Add to favourites");
        if (menu.exec(e->globalPos())) {
            if (is)
                favourites_.removeAll(module);
            else
                favourites_ << module;
            QSettings().setValue("drawers/favourites", favourites_);
            fill();
        }
        return;
    }
}

bool Cabinet::event(QEvent *e) {
    if (e->type() == QEvent::ToolTip) {
        const auto *h = static_cast<QHelpEvent *>(e);
        for (const Slot &s : slots_)
            if (s.area.contains(h->pos())) {
                const ModuleInfo *m = store_.module(s.module.toStdString());
                QToolTip::showText(h->globalPos(), QString::fromStdString(m->title), this, s.area);
                return true;
            }
        QToolTip::hideText();
        return true;
    }
    return QWidget::event(e);
}
