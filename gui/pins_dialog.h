// The pins and the package of a subcircuit. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QDialog>

#include "subcircuit.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QTableWidget;
class PinsDialog : public QDialog {
    Q_OBJECT
  public:
    // Pins of a real chip keep their numbers and kinds; they can only get names. `base` is null for others.
    PinsDialog(const theseus::Inside &, const theseus::ModuleInfo *base, QWidget *parent);
    const theseus::Inside &result() const { return inside_; }

    static theseus::Inside unnamed(); // where a new one starts

  private:
    void show_pins();
    void add_row(const theseus::PinInfo &);
    void take_package(int index); // the usual number of pins
    void look();                  // is it in order?

    theseus::Inside inside_;
    const theseus::ModuleInfo *base_;
    bool untouched_ = true; // the pins are still those that the package gave
    bool filling_ = false;
    QLineEdit *title_;
    QComboBox *package_;
    QTableWidget *table_;
    QLabel *problem_;
    QPushButton *ok_;
};
