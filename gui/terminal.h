// Window of a serial terminal. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QAbstractScrollArea>
#include <QTimer>

#include "phosphor.h"
#include "vt100.h"

class Terminal : public QAbstractScrollArea {
    Q_OBJECT
  public:
    explicit Terminal(QWidget *parent = nullptr);

    void write(const std::string &bytes);
    void reset();
    void set_phosphor(const QString &); // green, amber or white: the colour of the screen
    void set_persistence(const QString &); // off, short, medium or long: the afterglow
    void set_new_line(bool on) { new_line_ = on, vt_.set_new_line(on); } // a line feed also goes to the start of the line
    const Vt100 &screen() const { return vt_; }
    QSize sizeHint() const override;

  Q_SIGNALS:
    void typed(const QByteArray &);
    void changed(const QString &param, const QString &value); // in its menu

  protected:
    bool event(QEvent *) override; // paints the case around the screen
    void paintEvent(QPaintEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void inputMethodEvent(QInputMethodEvent *) override;
    QVariant inputMethodQuery(Qt::InputMethodQuery) const override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    bool focusNextPrevChild(bool) override { return false; } // Tab goes to the circuit
    void focusInEvent(QFocusEvent *) override { viewport()->update(); }
    void focusOutEvent(QFocusEvent *) override { viewport()->update(); }

  private:
    struct Place {
        int line = 0, col = 0; // line counts from the start of the history
        friend auto operator<=>(const Place &, const Place &) = default;
    };
    int lines() const { return int(vt_.history().size()) + Vt100::kRows; }
    const Vt100::Row &line(int i) const;
    Place place_at(QPointF) const;
    QString selected_text() const;
    void send(const QByteArray &);
    void copy();
    void paste();
    void update_scroll();
    void update_font();
    void draw_text(QPainter &) const;

    Vt100 vt_;
    bool new_line_ = false; // kept when the screen is cleared
    QFont font_;
    double cell_w_ = 9, cell_h_ = 18;
    QPointF origin_;
    Place from_, to_; // selection
    QColor phosphor_, glass_; // the text, and the screen behind it
    Phosphor afterglow_{viewport()};
    QString persistence_, phosphor_name_;
    QTimer blink_;
    bool blink_on_ = true;
};
