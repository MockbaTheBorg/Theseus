// The parts cabinet. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QLineEdit>
#include <QScrollArea>
#include <QStringList>
#include <QWidget>

#include "symbol.h"

class Cabinet;
class Drawers : public QWidget {
    Q_OBJECT
  public:
    explicit Drawers(const theseus::SymbolStore &);
    void focus_search();
    void used(const QString &module); // goes to the front of the Recent drawer

  Q_SIGNALS:
    void picked(const QString &module);

  private:
    QLineEdit search_;
    QScrollArea scroll_;
    Cabinet *cabinet_;
};

// Draws the fronts of the drawers, and the parts inside the open ones.
class Cabinet : public QWidget {
    Q_OBJECT
  public:
    explicit Cabinet(const theseus::SymbolStore &);
    void set_filter(const QString &);
    QString first_match() const;
    void used(const QString &module);

  Q_SIGNALS:
    void picked(const QString &module);

  protected:
    void paintEvent(QPaintEvent *) override;
    void resizeEvent(QResizeEvent *) override { arrange(); }
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void contextMenuEvent(QContextMenuEvent *) override;
    void leaveEvent(QEvent *) override;
    bool event(QEvent *) override;

  private:
    struct Drawer {
        QString name;
        QStringList modules;
        QRect front;
        bool open = false;
    };
    struct Slot {
        QString module;
        QRect area;
    };
    void fill();
    void arrange();
    void draw_part(QPainter &, const QString &module, QRect) const;
    QPixmap picture(const QString &module, QSize) const;

    const theseus::SymbolStore &store_;
    std::vector<Drawer> drawers_;
    std::vector<Slot> slots_;
    QString filter_, open_, pressed_;
    QStringList recent_, favourites_;
    QPoint press_, mouse_{-1, -1};
};
