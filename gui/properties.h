// Shows and changes the selected part. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QWidget>

#include "document.h"

class QFormLayout;
class QVBoxLayout;
class Properties : public QWidget {
    Q_OBJECT
  public:
    explicit Properties(Document &);
    void set_running(bool);
    void edit(); // puts the keyboard in the first value

  Q_SIGNALS:
    void choose_file(const QString &ref, const QString &param);
    void restore_file(const QString &ref, const QString &param);
    void failed(const QString &message);
    void open_contents(const QString &ref);
    void edit_pins(const QString &key);

  private:
    void rebuild();
    void show_part(const theseus::Part &, QFormLayout *);
    void show_subcircuit(const theseus::Part &, QFormLayout *);
    void show_pin(const theseus::Part &, QFormLayout *);
    void show_text(bool label, int index, QFormLayout *);
    void show_plot(int index, QFormLayout *);
    void show_wires(QFormLayout *);
    void show_tracks(QFormLayout *); // of a printed circuit board
    void show_pcb_text(int index, QFormLayout *);
    void show_holes(QFormLayout *); // for screws
    void show_boards(QFormLayout *);
    void show_project(QFormLayout *);

    Document &doc_;
    QVBoxLayout *box_;
    QWidget *form_ = nullptr;
    QWidget *first_ = nullptr;
    bool running_ = false;
};
