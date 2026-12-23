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
#include <QSpinBox>
#include <QTabWidget>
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
    auto *right = new QWidget;
    auto *right_column = new QVBoxLayout(right);
    right_column->setContentsMargins(0, 0, 0, 0);
    right_column->addWidget(registers_, 2);
    watch_box_ = new QWidget;
    auto *watch_column = new QVBoxLayout(watch_box_);
    watch_column->setContentsMargins(4, 4, 4, 4);
    watch_list_ = new QListWidget;
    watch_list_->setFont(fixed);
    watch_list_->setToolTip("The chip stops after an instruction that reads or writes there. Delete removes one");
    watch_column->addWidget(watch_list_, 1);
    auto *watch_row = new QHBoxLayout;
    watch_space_ = new QComboBox;
    watch_first_ = new QLineEdit;
    watch_last_ = new QLineEdit;
    watch_first_->setPlaceholderText("from");
    watch_last_->setPlaceholderText("to");
    for (QLineEdit *e : {watch_first_, watch_last_}) {
        e->setFont(fixed);
        e->setFixedWidth(QFontMetrics(fixed).horizontalAdvance("0000000") + 12);
        e->setToolTip("Address in hexadecimal; \"to\" may stay empty for one address");
    }
    watch_kind_ = new QComboBox;
    watch_kind_->addItems({"write", "read", "read or write"});
    auto *add = new QPushButton("Add");
    watch_space_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    for (QWidget *x : std::initializer_list<QWidget *>{watch_space_, watch_first_, watch_last_, watch_kind_, add})
        watch_row->addWidget(x);
    watch_column->addLayout(watch_row);
    auto *watched_box = new QWidget;
    auto *watched_column = new QVBoxLayout(watched_box);
    watched_column->setContentsMargins(4, 4, 4, 4);
    watched_list_ = new QTableWidget(0, 2);
    watched_list_->setFont(fixed);
    watched_list_->setHorizontalHeaderLabels({"Where", "Value"});
    watched_list_->verticalHeader()->hide();
    watched_list_->horizontalHeader()->setStretchLastSection(true);
    watched_list_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    watched_list_->setSelectionBehavior(QAbstractItemView::SelectRows);
    watched_list_->verticalHeader()->setDefaultSectionSize(QFontMetrics(fixed).height() + 4);
    watched_list_->setToolTip("Bytes of a memory, read each time the chip stops. Delete removes one");
    watched_column->addWidget(watched_list_, 1);
    auto *watched_row = new QHBoxLayout;
    watched_memory_ = new QComboBox;
    watched_memory_->setSizeAdjustPolicy(QComboBox::AdjustToContents);
    watched_at_ = new QLineEdit;
    watched_at_->setPlaceholderText("address");
    watched_at_->setFont(fixed);
    watched_at_->setFixedWidth(QFontMetrics(fixed).horizontalAdvance("0000000") + 12);
    watched_at_->setToolTip("Address in hexadecimal, from the start of the memory");
    watched_count_ = new QSpinBox;
    watched_count_->setRange(1, 64);
    watched_count_->setToolTip("Bytes");
    auto *add_watched = new QPushButton("Add");
    for (QWidget *x : std::initializer_list<QWidget *>{watched_memory_, watched_at_, watched_count_, add_watched})
        watched_row->addWidget(x);
    watched_column->addLayout(watched_row);
    tabs_ = new QTabWidget;
    tabs_->addTab(watched_box, "Watch");
    tabs_->addTab(watch_box_, "Watchpoints");
    right_column->addWidget(tabs_, 1);
    auto add_one = [this] {
        bool ok = false;
        const std::uint64_t at = watched_at_->text().trimmed().toULongLong(&ok, 16);
        if (!ok || watched_memory_->currentText().isEmpty())
            return;
        watched_.push_back({watched_memory_->currentText().toStdString(), at, watched_count_->value()});
        watched_at_->clear();
        list_watched();
        Q_EMIT debugging_changed();
    };
    connect(add_watched, &QPushButton::clicked, this, add_one);
    connect(watched_at_, &QLineEdit::returnPressed, this, add_one);
    connect(new QShortcut(QKeySequence::Delete, watched_list_, nullptr, nullptr, Qt::WidgetShortcut),
            &QShortcut::activated, this, [this] {
                const int row = watched_list_->currentRow();
                if (row < 0 || row >= static_cast<int>(watched_.size()))
                    return;
                watched_.erase(watched_.begin() + row);
                list_watched();
                Q_EMIT debugging_changed();
            });
    top->addWidget(right);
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
    connect(over_, &QPushButton::clicked, this, [this] { // a jump goes where it goes, as with Step
        if (over_call_)
            Q_EMIT step_over(after_);
        else
            Q_EMIT step();
    });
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
        Q_EMIT debugging_changed();
    });
    connect(add, &QPushButton::clicked, this, &DebuggerWindow::add_watch);
    for (QLineEdit *e : {watch_first_, watch_last_})
        connect(e, &QLineEdit::returnPressed, this, &DebuggerWindow::add_watch);
    connect(new QShortcut(QKeySequence::Delete, watch_list_, nullptr, nullptr, Qt::WidgetShortcut),
            &QShortcut::activated, this, [this] {
                const int row = watch_list_->currentRow();
                if (row < 0 || row >= static_cast<int>(watches_.size()))
                    return;
                watches_.erase(watches_.begin() + row);
                list_watches();
                Q_EMIT debugging_changed();
            });
    connect(memory_, &QComboBox::currentIndexChanged, this, &DebuggerWindow::show_memory);
    connect(where_, &QLineEdit::editingFinished, this, &DebuggerWindow::show_memory);
}

Debugging DebuggerWindow::debugging() const {
    return {{breakpoints_.begin(), breakpoints_.end()}, watches_, watched_};
}

void DebuggerWindow::set_debugging(const Debugging &d) {
    breakpoints_ = {d.breakpoints.begin(), d.breakpoints.end()};
    watches_ = d.watches;
    watched_ = d.watched;
    list_watches();
    list_watched();
    list_program();
}

void DebuggerWindow::set_spaces(const std::vector<std::string> &spaces) {
    if (spaces.empty() && watch_space_->count() > 0)
        return; // not running: the chip had them
    watch_space_->clear();
    for (const std::string &s : spaces)
        watch_space_->addItem(QString::fromStdString(s));
    tabs_->setTabVisible(1, !spaces.empty() || !watches_.empty());
}

// Each watched place as it is now; values that changed since the last stop in another colour.
void DebuggerWindow::list_watched() {
    watched_list_->setRowCount(static_cast<int>(watched_.size()));
    for (int row = 0; row < static_cast<int>(watched_.size()); row++) {
        const Watched &w = watched_[static_cast<std::size_t>(row)];
        QString where = QString("%1 %2").arg(QString::fromStdString(w.memory)).arg(w.address, 4, 16, QChar('0')).toUpper();
        if (w.count > 1)
            where += QString(" +%1").arg(w.count);
        QString value = "?";
        const auto m = std::find_if(memories_.begin(), memories_.end(), [&](const auto &x) { return x.first == w.memory; });
        if (cpu_ && m != memories_.end() && w.address < m->second.bytes.size()) {
            value.clear();
            QString chars;
            for (std::uint64_t k = w.address; k < w.address + std::uint64_t(w.count) && k < m->second.bytes.size(); k++) {
                const std::uint8_t b = m->second.bytes[k];
                value += QString("%1 ").arg(b, 2, 16, QChar('0')).toUpper();
                chars += b >= 32 && b < 127 ? QChar(b) : QChar('.');
            }
            value = value.trimmed();
            if (w.count == 1)
                value += QString("  %1  %2").arg(m->second.bytes[w.address], 8, 2, QChar('0')).arg(m->second.bytes[w.address]);
            else
                value += "  " + chars;
        }
        auto *v = new QTableWidgetItem(value);
        const std::string key = where.toStdString();
        if (const auto it = last_watched_.find(key); cpu_ && it != last_watched_.end() && it->second != value)
            v->setForeground(Theme::current()["warning"]);
        if (cpu_)
            last_watched_[key] = value;
        watched_list_->setItem(row, 0, new QTableWidgetItem(where));
        watched_list_->setItem(row, 1, v);
    }
    watched_list_->resizeColumnToContents(0);
}

void DebuggerWindow::add_watch() {
    bool ok_first = false, ok_last = true;
    Watch w;
    w.space = watch_space_->currentText().toStdString();
    w.first = watch_first_->text().trimmed().toULongLong(&ok_first, 16);
    w.last = watch_last_->text().trimmed().isEmpty() ? w.first : watch_last_->text().trimmed().toULongLong(&ok_last, 16);
    if (w.space.empty() || !ok_first || !ok_last || w.last < w.first)
        return;
    w.write = watch_kind_->currentIndex() != 1;
    w.read = watch_kind_->currentIndex() != 0;
    watches_.push_back(w);
    watch_first_->clear();
    watch_last_->clear();
    list_watches();
    Q_EMIT debugging_changed();
}

void DebuggerWindow::list_watches() {
    watch_list_->clear();
    const std::optional<WatchHit> hit = cpu_ ? cpu_->hit : std::nullopt;
    const std::vector<std::string> spaces = cpu_ ? cpu_->spaces() : std::vector<std::string>{};
    for (const Watch &w : watches_) {
        QString text = QString("%1 %2").arg(w.write && w.read ? "R/W" : w.write ? "W  " : "R  ",
                                             QString::fromStdString(w.space).leftJustified(8));
        text += QString("%1").arg(w.first, 4, 16, QChar('0')).toUpper();
        if (w.last != w.first)
            text += QString("-%1").arg(w.last, 4, 16, QChar('0')).toUpper();
        auto *item = new QListWidgetItem(text);
        const bool caught = hit && static_cast<std::size_t>(hit->space) < spaces.size() &&
                            spaces[static_cast<std::size_t>(hit->space)] == w.space && hit->address <= w.last &&
                            hit->address >= w.first && (hit->write ? w.write : w.read);
        if (caught)
            item->setForeground(Theme::current()["error"]);
        watch_list_->addItem(item);
    }
    tabs_->setTabVisible(1, watch_space_->count() > 0 || !watches_.empty());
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
    QString state = running ? "Running" : cpu ? "Stopped" : "Not running";
    if (cpu && !running && cpu->hit) {
        const WatchHit &h = *cpu->hit;
        const auto spaces = cpu->spaces();
        const QString space = static_cast<std::size_t>(h.space) < spaces.size()
                                  ? QString::fromStdString(spaces[static_cast<std::size_t>(h.space)])
                                  : QString();
        auto hex = [](std::uint64_t v, int digits) { return QString("%1h").arg(v, digits, 16, QChar('0')).toUpper(); };
        state = QString("Stopped: %1 %2 %3 %4 of %5")
                    .arg(h.write ? "wrote" : "read", h.value < 0 ? QString("a value") : hex(std::uint64_t(h.value), 2),
                         h.write ? "to" : "at", hex(h.address, 4), space);
    }
    state_->setText(state);
    list_watches();
    if (!cpu)
        return;

    pc_ = cpu->pc();
    const Instruction now = cpu->disassemble(pc_);
    after_ = pc_ + static_cast<std::uint64_t>(std::max(now.length, 1));
    over_call_ = now.over;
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
    const QString watched_chosen = watched_memory_->currentText();
    watched_memory_->clear();
    for (const auto &[name, view] : memories)
        watched_memory_->addItem(QString::fromStdString(name));
    if (const int i = watched_memory_->findText(watched_chosen); i >= 0)
        watched_memory_->setCurrentIndex(i);
    list_watched();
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
        // Words of two bytes at byte addresses, as on the AVR and the MSP430, are at every other address.
        const int unit = digits == 4 && cpu_->code(a) >= 0 && cpu_->code(a + 1) < 0 ? 2 : 1;
        for (int i = 0; i < length && i < 4 * unit; i += unit) {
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
