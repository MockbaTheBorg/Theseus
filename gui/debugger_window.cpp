// SPDX-License-Identifier: AGPL-3.0-or-later
#include "debugger_window.h"

#include <QComboBox>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QShortcut>
#include <QSplitter>
#include <QTableWidget>
#include <QVBoxLayout>

#include "theme.h"

using namespace theseus;

namespace {
constexpr int kLines = 48; // of program shown
constexpr int kDumpLines = 64;
}

DebuggerWindow::DebuggerWindow(const QString &ref) {
    setWindowTitle(ref + " debugger - Theseus");
    resize(900, 640);
    const QFont fixed = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    auto *column = new QVBoxLayout(this);
    auto *buttons = new QHBoxLayout;
    go_ = new QPushButton("Go  F5");
    pause_ = new QPushButton("Pause");
    step_ = new QPushButton("Step  F11");
    over_ = new QPushButton("Step over  F10");
    cursor_ = new QPushButton("Run to line  F4");
    for (QPushButton *b : {go_, pause_, step_, over_, cursor_})
        buttons->addWidget(b);
    buttons->addStretch();
    state_ = new QLabel;
    buttons->addWidget(state_);
    column->addLayout(buttons);

    auto *split = new QSplitter(Qt::Vertical);
    auto *top = new QSplitter(Qt::Horizontal);
    program_ = new QListWidget;
    program_->setFont(fixed);
    program_->setToolTip("Double-click a line to set or clear a breakpoint");
    registers_ = new QTableWidget(0, 2);
    registers_->setFont(fixed);
    registers_->setHorizontalHeaderLabels({"Register", "Value"});
    registers_->verticalHeader()->hide();
    registers_->horizontalHeader()->setStretchLastSection(true);
    registers_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    registers_->verticalHeader()->setDefaultSectionSize(QFontMetrics(fixed).height() + 4);
    top->addWidget(program_);
    top->addWidget(registers_);
    top->setStretchFactor(0, 3);
    top->setStretchFactor(1, 1);
    split->addWidget(top);

    auto *bottom = new QWidget;
    auto *memory_column = new QVBoxLayout(bottom);
    memory_column->setContentsMargins(0, 0, 0, 0);
    auto *memory_row = new QHBoxLayout;
    memory_ = new QComboBox;
    where_ = new QLineEdit("0");
    where_->setMaximumWidth(120);
    where_->setToolTip("Address in hexadecimal");
    memory_row->addWidget(new QLabel("Memory"));
    memory_row->addWidget(memory_, 1);
    memory_row->addWidget(new QLabel("at"));
    memory_row->addWidget(where_);
    memory_column->addLayout(memory_row);
    dump_ = new QPlainTextEdit;
    dump_->setFont(fixed);
    dump_->setReadOnly(true);
    dump_->setLineWrapMode(QPlainTextEdit::NoWrap);
    memory_column->addWidget(dump_);
    split->addWidget(bottom);
    split->setStretchFactor(0, 3);
    split->setStretchFactor(1, 2);
    column->addWidget(split);

    connect(go_, &QPushButton::clicked, this, &DebuggerWindow::go);
    connect(pause_, &QPushButton::clicked, this, &DebuggerWindow::pause);
    connect(step_, &QPushButton::clicked, this, &DebuggerWindow::step);
    connect(over_, &QPushButton::clicked, this, [this] { Q_EMIT step_over(after_); });
    connect(cursor_, &QPushButton::clicked, this, [this] {
        if (QListWidgetItem *i = program_->currentItem())
            Q_EMIT run_to(i->data(Qt::UserRole).toULongLong());
    });
    for (const auto &[key, button] : {std::pair{"F5", go_}, {"F11", step_}, {"F10", over_}, {"F4", cursor_}})
        connect(new QShortcut(QKeySequence(key), this), &QShortcut::activated, button, &QPushButton::click);
    connect(program_, &QListWidget::itemDoubleClicked, this, [this](QListWidgetItem *i) {
        const std::uint64_t a = i->data(Qt::UserRole).toULongLong();
        if (!breakpoints_.erase(a))
            breakpoints_.insert(a);
        anchored_ = false;
        list_program();
        Q_EMIT breakpoints_changed();
    });
    connect(memory_, &QComboBox::currentIndexChanged, this, &DebuggerWindow::show_memory);
    connect(where_, &QLineEdit::editingFinished, this, &DebuggerWindow::show_memory);
}

QString DebuggerWindow::address_text(std::uint64_t a) const {
    const int digits = cpu_ && cpu_->code_size() > 0x10000 ? 6 : 4;
    return QString("%1").arg(a, digits, 16, QChar('0')).toUpper();
}

void DebuggerWindow::show_state(const CpuDebug *cpu, const Memories &memories, bool running) {
    cpu_ = cpu;
    memories_ = memories;
    for (QPushButton *b : {step_, over_, cursor_})
        b->setEnabled(cpu);
    go_->setEnabled(cpu);
    pause_->setEnabled(running);
    state_->setText(running ? "Running" : cpu ? "Stopped" : "Not running");
    if (!cpu)
        return;

    pc_ = cpu->pc();
    const Instruction now = cpu->disassemble(pc_);
    after_ = pc_ + static_cast<std::uint64_t>(std::max(now.length, 1));
    anchored_ = true;
    list_program();

    const auto regs = cpu->registers();
    registers_->setRowCount(static_cast<int>(regs.size()));
    for (int i = 0; i < static_cast<int>(regs.size()); i++) {
        const RegisterView &r = regs[static_cast<std::size_t>(i)];
        QString value = QString("%1").arg(r.value, (r.bits + 3) / 4, 16, QChar('0')).toUpper();
        if (r.bits == 8)
            value += QString("  %1").arg(r.value, 8, 2, QChar('0'));
        auto *name = new QTableWidgetItem(QString::fromStdString(r.name));
        auto *v = new QTableWidgetItem(value);
        if (const auto it = last_.find(r.name); it != last_.end() && it->second != r.value)
            v->setForeground(Theme::current()["warning"]);
        last_[r.name] = r.value;
        registers_->setItem(i, 0, name);
        registers_->setItem(i, 1, v);
    }
    registers_->resizeColumnToContents(0);

    const QString chosen = memory_->currentText();
    memory_->blockSignals(true);
    memory_->clear();
    for (const auto &[name, view] : memories)
        memory_->addItem(QString::fromStdString(name));
    if (const int i = memory_->findText(chosen); i >= 0)
        memory_->setCurrentIndex(i);
    memory_->blockSignals(false);
    show_memory();
}

// Instructions of differing lengths: start a little before the PC, at a place from where decoding reaches it.
void DebuggerWindow::list_program() {
    if (!cpu_)
        return;
    if (anchored_) {
        top_ = pc_;
        for (std::uint64_t back = 24; back > 0; back--) {
            if (back > pc_)
                continue;
            std::uint64_t a = pc_ - back;
            std::vector<std::uint64_t> starts;
            bool known = true; // what has never been read is no good place to begin
            while (a < pc_) {
                starts.push_back(a);
                const Instruction i = cpu_->disassemble(a);
                known &= !i.text.empty();
                a += static_cast<std::uint64_t>(std::max(i.length, 1));
            }
            if (a == pc_ && !starts.empty() && known) {
                top_ = starts[starts.size() > 6 ? starts.size() - 6 : 0];
                break;
            }
        }
    }
    const int digits = cpu_->code_digits();
    program_->clear();
    std::uint64_t a = top_;
    for (int line = 0; line < kLines && a < cpu_->code_size(); line++) {
        const Instruction ins = cpu_->disassemble(a);
        const int length = std::max(ins.length, 1);
        QString bytes;
        for (int i = 0; i < length && i < 4; i++) {
            const std::int64_t w = cpu_->code(a + static_cast<std::uint64_t>(i));
            bytes += w < 0 ? QString(digits, '?') : QString("%1").arg(w, digits, 16, QChar('0')).toUpper();
            bytes += ' ';
        }
        const QString mark = a == pc_ ? "▶" : breakpoints_.contains(a) ? "●" : " ";
        auto *item = new QListWidgetItem(QString("%1 %2  %3  %4")
                                             .arg(mark, address_text(a), bytes.leftJustified(digits == 4 ? 10 : 12),
                                                  ins.text.empty() ? QString("?") : QString::fromStdString(ins.text)));
        item->setData(Qt::UserRole, QVariant::fromValue<qulonglong>(a));
        if (breakpoints_.contains(a))
            item->setForeground(Theme::current()["error"]);
        program_->addItem(item);
        if (a == pc_) {
            QFont bold = item->font();
            bold.setBold(true);
            item->setFont(bold);
            item->setForeground(Theme::current()["selection"]);
            program_->setCurrentItem(item);
        }
        a += static_cast<std::uint64_t>(length);
    }
}

void DebuggerWindow::show_memory() {
    const int i = memory_->currentIndex();
    if (i < 0 || i >= static_cast<int>(memories_.size())) {
        dump_->clear();
        return;
    }
    const auto bytes = memories_[static_cast<std::size_t>(i)].second.bytes;
    bool ok = false;
    std::uint64_t from = where_->text().toULongLong(&ok, 16) & ~std::uint64_t(15);
    if (!ok || from >= bytes.size())
        from = 0;
    QString text;
    for (int line = 0; line < kDumpLines && from < bytes.size(); line++, from += 16) {
        QString hex, chars;
        for (std::uint64_t k = from; k < from + 16 && k < bytes.size(); k++) {
            hex += QString("%1 ").arg(bytes[k], 2, 16, QChar('0')).toUpper();
            chars += bytes[k] >= 32 && bytes[k] < 127 ? QChar(bytes[k]) : QChar('.');
        }
        text += QString("%1  %2 %3\n").arg(from, 6, 16, QChar('0')).arg(hex.leftJustified(48), chars);
    }
    dump_->setPlainText(text);
}
