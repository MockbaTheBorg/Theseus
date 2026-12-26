// SPDX-License-Identifier: AGPL-3.0-or-later
#include "terminal.h"

#include <QApplication>
#include <QClipboard>
#include <QContextMenuEvent>
#include <QFontDatabase>
#include <QInputMethodEvent>
#include <QMenu>
#include <QPainter>
#include <QScrollBar>
#include <algorithm>
#include <cmath>
#include <map>

#include "panel.h"

namespace {

constexpr int kSide = 18, kTop = 30; // of the case around the screen

} // namespace

Terminal::Terminal(QWidget *parent) : QAbstractScrollArea(parent) {
    setFocusPolicy(Qt::StrongFocus);
    setFrameShape(QFrame::NoFrame);
    setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    setViewportMargins(kSide, kTop, kSide, kSide);
    verticalScrollBar()->setStyleSheet(QString("QScrollBar:vertical { background: %1; width: 10px; margin: 0; }"
                                               "QScrollBar::handle:vertical { background: %2; border-radius: 4px; min-height: 24px; }"
                                               "QScrollBar::add-line, QScrollBar::sub-line { height: 0; }"
                                               "QScrollBar::add-page, QScrollBar::sub-page { background: none; }")
                                           .arg(panel::colours().face_dark.name(), panel::colours().face.lighter(150).name()));
    set_phosphor("green");
    set_persistence("short");
    setAttribute(Qt::WA_InputMethodEnabled);
    viewport()->setCursor(Qt::IBeamCursor);
    font_ = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    connect(&blink_, &QTimer::timeout, this, [this] {
        blink_on_ = !blink_on_;
        viewport()->update();
    });
    blink_.start(530);
    update_font();
}

QSize Terminal::sizeHint() const { return {873, 535}; }

void Terminal::set_phosphor(const QString &name) {
    phosphor_name_ = name;
    phosphor_ = QColor(name == "amber" ? "#ffb12e" : name == "white" ? "#e4ecef" : "#45ff86");
    glass_ = QColor::fromHsvF(phosphor_.hsvHueF() < 0 ? 0 : phosphor_.hsvHueF(), name == "white" ? 0.1 : 0.6, 0.06);
    viewport()->update();
}

void Terminal::set_persistence(const QString &name) {
    persistence_ = name;
    afterglow_.set_persistence(name);
}

// A grey case with the name of the terminal, and a dark rim around the glass.
bool Terminal::event(QEvent *e) {
    if (e->type() != QEvent::Paint)
        return QAbstractScrollArea::event(e);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const panel::Colours &c = panel::colours();
    QLinearGradient g(0, 0, 0, height());
    g.setColorAt(0, c.face.lighter(112));
    g.setColorAt(1, c.face);
    p.fillRect(rect(), g);
    const QRectF glass = QRectF(viewport()->geometry()).adjusted(-6, -6, 6, 6);
    p.setPen(Qt::NoPen);
    p.setBrush(c.face_dark);
    p.drawRoundedRect(glass, 10, 10);
    p.setBrush(glass_);
    p.drawRoundedRect(QRectF(viewport()->geometry()).adjusted(-2, -2, 2, 2), 6, 6);
    QFont f("Sans");
    f.setPixelSize(11);
    f.setBold(true);
    p.setFont(f);
    p.setPen(c.print_on_face);
    p.drawText(QRectF(kSide, 4, width() - 2 * kSide, kTop - 10), Qt::AlignLeft | Qt::AlignVCenter, "THESEUS   TT-80   VIDEO TERMINAL");
    const QPointF lamp(width() - kSide - 6, kTop / 2.0 - 2); // the power lamp
    p.setBrush(phosphor_);
    p.drawEllipse(lamp, 3, 3);
    return true;
}

// The largest font that shows 80 x 24 characters.
void Terminal::update_font() {
    const QSize area = viewport()->size();
    int size = 6;
    for (int next = size; next < 60; next++) {
        font_.setPixelSize(next);
        const QFontMetricsF m(font_);
        if (m.horizontalAdvance('M') * Vt100::kCols > area.width() - 8 || m.height() * Vt100::kRows > area.height() - 8)
            break;
        size = next;
    }
    font_.setPixelSize(size);
    const QFontMetricsF m(font_);
    cell_w_ = m.horizontalAdvance('M');
    cell_h_ = std::ceil(m.height());
    origin_ = {std::max(4.0, (area.width() - cell_w_ * Vt100::kCols) / 2), 4};
}

void Terminal::resizeEvent(QResizeEvent *) {
    update_font();
    update_scroll();
}

void Terminal::update_scroll() {
    QScrollBar *bar = verticalScrollBar();
    const bool at_end = bar->value() >= bar->maximum();
    bar->setRange(0, int(vt_.history().size()));
    bar->setPageStep(Vt100::kRows);
    if (at_end)
        bar->setValue(bar->maximum());
    viewport()->update();
}

void Terminal::write(const std::string &bytes) {
    vt_.write(bytes);
    if (const std::string a = vt_.take_answers(); !a.empty())
        Q_EMIT typed(QByteArray::fromStdString(a));
    blink_on_ = true;
    update_scroll();
}

void Terminal::reset() {
    vt_ = {};
    vt_.set_new_line(new_line_);
    from_ = to_ = {};
    update_scroll();
}

const Vt100::Row &Terminal::line(int i) const {
    const int old = int(vt_.history().size());
    return i < old ? vt_.history()[i] : vt_.row(i - old);
}

void Terminal::paintEvent(QPaintEvent *) {
    QPainter p(viewport());
    p.fillRect(viewport()->rect(), glass_);
    afterglow_.paint(p, [this](QPainter &beam) { draw_text(beam); });
    const QColor line(0, 0, 0, 40); // the lines of the picture tube
    for (int y = 0; y < viewport()->height(); y += 3)
        p.fillRect(QRect(0, y, viewport()->width(), 1), line);
}

void Terminal::draw_text(QPainter &p) const {
    static const QRgb kNormal[8] = {0x000000, 0xaa0000, 0x00aa00, 0xaa5500, 0x2a2ad0, 0xaa00aa, 0x00aaaa, 0xaaaaaa};
    static const QRgb kBright[8] = {0x555555, 0xff5555, 0x55ff55, 0xffff55, 0x7070ff, 0xff55ff, 0x55ffff, 0xffffff};
    p.setFont(font_);
    const double ascent = QFontMetricsF(font_).ascent();
    const int first = verticalScrollBar()->value();
    const Place a = std::min(from_, to_), b = std::max(from_, to_);

    for (int r = 0; r < Vt100::kRows; r++) {
        const Vt100::Row &row = line(first + r);
        for (int c = 0; c < Vt100::kCols; c++) {
            const Vt100::Cell &x = row[c];
            QColor fg = x.fg == Vt100::kDefault ? (x.bold ? phosphor_.lighter(125) : phosphor_.darker(112))
                                                : QColor((x.bold ? kBright : kNormal)[x.fg & 7]);
            QColor bg = x.bg == Vt100::kDefault ? glass_ : QColor(kNormal[x.bg & 7]);
            const Place here{first + r, c};
            const bool cursor = vt_.cursor_on() && here.line == int(vt_.history().size()) + vt_.cursor_row() &&
                                c == vt_.cursor_col();
            if (x.reverse != (cursor && hasFocus() && blink_on_))
                std::swap(fg, bg);
            if (a != b && here >= a && here < b)
                bg = phosphor_.darker(260);
            const QRectF cell(origin_.x() + c * cell_w_, origin_.y() + r * cell_h_, cell_w_, cell_h_);
            if (bg != glass_)
                p.fillRect(cell, bg);
            p.setPen(fg);
            if (x.ch > ' ')
                p.drawText(QPointF(cell.x(), cell.y() + ascent), QString(QChar(x.ch)));
            if (x.under)
                p.drawLine(cell.bottomLeft() - QPointF(0, 1), cell.bottomRight() - QPointF(0, 1));
            if (cursor && !hasFocus())
                p.drawRect(cell.adjusted(0, 0, -1, -1));
        }
    }
}

void Terminal::keyPressEvent(QKeyEvent *e) {
    const bool ctrl = e->modifiers() & Qt::ControlModifier, shift = e->modifiers() & Qt::ShiftModifier;
    if (ctrl && shift && e->key() == Qt::Key_C)
        return copy();
    if (ctrl && shift && e->key() == Qt::Key_V)
        return paste();
    if (shift && (e->key() == Qt::Key_PageUp || e->key() == Qt::Key_PageDown)) {
        verticalScrollBar()->triggerAction(e->key() == Qt::Key_PageUp ? QAbstractSlider::SliderPageStepSub
                                                                      : QAbstractSlider::SliderPageStepAdd);
        return;
    }
    const QByteArray arrow = vt_.application_keys() ? "\x1bO" : "\x1b[";
    QByteArray out;
    switch (e->key()) {
    case Qt::Key_Up:
        out = arrow + 'A';
        break;
    case Qt::Key_Down:
        out = arrow + 'B';
        break;
    case Qt::Key_Right:
        out = arrow + 'C';
        break;
    case Qt::Key_Left:
        out = arrow + 'D';
        break;
    case Qt::Key_Home:
        out = "\x1b[H";
        break;
    case Qt::Key_End:
        out = "\x1b[F";
        break;
    case Qt::Key_Delete:
        out = "\x7f";
        break;
    case Qt::Key_Backspace:
        out = "\b";
        break;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        out = "\r";
        break;
    case Qt::Key_Backtab:
        break;
    default:
        out = e->text().toLatin1();
    }
    send(out);
}

void Terminal::send(const QByteArray &bytes) {
    if (bytes.isEmpty())
        return;
    from_ = to_ = {};
    verticalScrollBar()->setValue(verticalScrollBar()->maximum());
    Q_EMIT typed(bytes);
}

// Text composed with dead keys arrives here. The circuit expects ASCII, so a composed letter is sent
// as the two keys that made it: on such keyboards "A gives an A with diaeresis, and BASIC wants "A.
void Terminal::inputMethodEvent(QInputMethodEvent *e) {
    QByteArray out;
    for (const QChar c : e->commitString()) {
        const QString parts = c.unicode() < 0x80 ? QString(c) : QString(c).normalized(QString::NormalizationForm_D);
        static const std::map<char16_t, char> kAccents{{0x300, '`'}, {0x301, '\''}, {0x302, '^'}, {0x303, '~'},
                                                       {0x308, '"'}, {0x327, '\''}};
        const auto accent = parts.size() == 2 ? kAccents.find(parts[1].unicode()) : kAccents.end();
        if (accent != kAccents.end())
            out += accent->second;
        if (accent != kAccents.end() || parts.size() == 1)
            out += parts.left(1).toLatin1();
        else
            out += QString(c).toLatin1();
    }
    send(out);
    e->accept();
}

QVariant Terminal::inputMethodQuery(Qt::InputMethodQuery q) const {
    if (q == Qt::ImEnabled)
        return true;
    if (q == Qt::ImCursorRectangle) // where the input method shows its window
        return QRectF(origin_.x() + vt_.cursor_col() * cell_w_, origin_.y() + vt_.cursor_row() * cell_h_, cell_w_, cell_h_)
            .toRect();
    return QAbstractScrollArea::inputMethodQuery(q);
}

Terminal::Place Terminal::place_at(QPointF p) const {
    const int r = std::clamp(int((p.y() - origin_.y()) / cell_h_), 0, Vt100::kRows - 1);
    const int c = std::clamp(int(std::lround((p.x() - origin_.x()) / cell_w_)), 0, Vt100::kCols);
    return {verticalScrollBar()->value() + r, c};
}

void Terminal::mousePressEvent(QMouseEvent *e) {
    if (e->button() == Qt::LeftButton)
        from_ = to_ = place_at(e->position());
    viewport()->update();
}

void Terminal::mouseMoveEvent(QMouseEvent *e) {
    if (e->buttons() & Qt::LeftButton)
        to_ = place_at(e->position());
    viewport()->update();
}

QString Terminal::selected_text() const {
    const Place a = std::min(from_, to_), b = std::max(from_, to_);
    QString out;
    for (int i = a.line; i <= b.line && i < lines(); i++) {
        QString s;
        for (int c = i == a.line ? a.col : 0; c < (i == b.line ? b.col : Vt100::kCols); c++)
            s += QChar(line(i)[c].ch);
        while (i != b.line && s.endsWith(' '))
            s.chop(1);
        out += s + (i == b.line ? "" : "\n");
    }
    return out;
}

void Terminal::copy() {
    if (from_ != to_)
        QApplication::clipboard()->setText(selected_text());
}

void Terminal::paste() {
    QString s = QApplication::clipboard()->text();
    s.replace("\r\n", "\r").replace('\n', '\r');
    if (!s.isEmpty())
        Q_EMIT typed(s.toLatin1());
}

void Terminal::contextMenuEvent(QContextMenuEvent *e) {
    QMenu menu;
    menu.addAction("Copy", this, &Terminal::copy)->setEnabled(from_ != to_);
    menu.addAction("Paste", this, &Terminal::paste);
    menu.addSeparator();
    QMenu *afterglow = menu.addMenu("Persistence");
    for (const QString name : {"off", "short", "medium", "long"}) {
        QAction *a = afterglow->addAction(name.left(1).toUpper() + name.mid(1), this, [this, name] {
            set_persistence(name);
            Q_EMIT changed("persist", name);
        });
        a->setCheckable(true);
        a->setChecked(name == persistence_);
    }
    QMenu *colour = menu.addMenu("Colour");
    for (const QString name : {"green", "amber", "white"}) {
        QAction *a = colour->addAction(name.left(1).toUpper() + name.mid(1), this, [this, name] {
            set_phosphor(name);
            Q_EMIT changed("phosphor", name);
        });
        a->setCheckable(true);
        a->setChecked(name == phosphor_name_);
    }
    QAction *lf = menu.addAction("New line on line feed", this, [this](bool on) {
        set_new_line(on);
        Q_EMIT changed("newline", on ? "true" : "false");
    });
    lf->setCheckable(true);
    lf->setChecked(new_line_);
    menu.addAction("Clear", this, &Terminal::reset);
    menu.exec(e->globalPos());
}
