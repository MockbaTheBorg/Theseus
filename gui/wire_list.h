// The wires to cut for a protoboard. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QDialog>

#include "board.h"

// How much of each end is bare, in millimetres. Kept for all projects.
double bare_end();
void set_bare_end(double);
// "38 mm seen, cut 52 mm", or the size of a jumper
QString wire_text(const theseus::BoardWire &);

class WireList : public QDialog {
    Q_OBJECT
  public:
    WireList(const theseus::Protoboard &, QWidget *parent);
    QString text(char between) const; // the table, with a line for each kind of wire

  private:
    void fill();

    const theseus::Protoboard board_;
    std::vector<theseus::CutLine> lines_;
    class QTableWidget *table_;
    class QLabel *sum_;
};
