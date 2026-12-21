// A tool box that slides in from a side of the sheet. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QPropertyAnimation>
#include <QTimer>
#include <QToolButton>
#include <QWidget>

// Holds the sheet and one panel on each side. A panel appears when the mouse rests at its edge
// and leaves again with the mouse, unless it is pinned; then the sheet makes room for it.
class EdgePanel;
class Workspace : public QWidget {
    Q_OBJECT
  public:
    Workspace(QWidget *centre, QWidget *left, const QString &left_title, QWidget *right, const QString &right_title);
    EdgePanel *left, *right;
    void arrange();

  protected:
    void resizeEvent(QResizeEvent *) override { arrange(); }
    bool eventFilter(QObject *, QEvent *) override;

  private:
    QWidget *centre_;
};

class EdgePanel : public QWidget {
    Q_OBJECT
    Q_PROPERTY(double shown READ shown WRITE set_shown)
  public:
    EdgePanel(Workspace *, QWidget *content, const QString &title, bool on_left);

    double shown() const { return shown_; } // 0 hidden, 1 fully visible
    void set_shown(double);
    bool pinned() const { return pin_.isChecked(); }
    void set_pinned(bool on) { pin_.setChecked(on); }
    void open();
    void close_now();
    void mouse_at(QPoint in_workspace); // decides about opening and closing
    void set_allowed(bool on) { allowed_ = on; }
    int wanted_width() const { return width_; }
    void set_width(int);

  Q_SIGNALS:
    void pin_changed(bool);

  protected:
    void paintEvent(QPaintEvent *) override;
    void changeEvent(QEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;

  private:
    void draw_pin();
    bool busy() const; // a menu, an open list or a field in use keeps it open
    Workspace *space_;
    QToolButton pin_;
    QTimer open_, close_;
    QPropertyAnimation slide_;
    double shown_ = 0;
    int width_ = 290;
    bool on_left_, allowed_ = true;
    QString title_;
};
