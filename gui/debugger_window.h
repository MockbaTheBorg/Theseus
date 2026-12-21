// Registers, program and memories of a CPU, with breakpoints and steps. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QWidget>
#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

#include "theseus/module.h"

class QComboBox;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;

class DebuggerWindow : public QWidget {
    Q_OBJECT
  public:
    using Memories = std::vector<std::pair<std::string, theseus::MemoryView>>; // by "chip: name"
    explicit DebuggerWindow(const QString &ref);
    // Shows the chip as it is now. `cpu` is null while the circuit runs or after it ended.
    void show_state(const theseus::CpuDebug *cpu, const Memories &, bool running);
    const std::set<std::uint64_t> &breakpoints() const { return breakpoints_; }

  Q_SIGNALS:
    void go();
    void pause();
    void step();
    void step_over(std::uint64_t next); // stops at the next instruction after this one, also after a call
    void run_to(std::uint64_t address);
    void breakpoints_changed();

  private:
    void list_program();
    void show_memory();
    QString address_text(std::uint64_t) const;

    const theseus::CpuDebug *cpu_ = nullptr;
    Memories memories_;
    std::set<std::uint64_t> breakpoints_;
    std::map<std::string, std::uint64_t> last_;     // register values, to show what changed
    std::uint64_t pc_ = 0, after_ = 0, top_ = 0;   // the instruction after the current one; first line shown
    bool anchored_ = false;                          // the list follows the PC
    QLabel *state_;
    QPushButton *go_, *pause_, *step_, *over_, *cursor_;
    QListWidget *program_;
    QTableWidget *registers_;
    QComboBox *memory_;
    QLineEdit *where_;
    QPlainTextEdit *dump_;
};
