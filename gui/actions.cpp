// SPDX-License-Identifier: AGPL-3.0-or-later
#include "actions.h"

#include <stdexcept>

using theseus::View;

namespace {

unsigned bit(View v) {
    return v == View::Board ? kOnBoard : v == View::Pcb ? kOnPcb : kOnSheet;
}

} // namespace

QAction *Commands::make(const Command &c) {
    if (by_name_.count(c.name))
        throw std::logic_error("two commands are named " + c.name);
    auto *a = new QAction(c.text, owner_);
    a->setObjectName(QString::fromStdString(c.name));
    QList<QKeySequence> keys; // a standard key may be one of the others already
    for (const QKeySequence &k : c.keys)
        if (!k.isEmpty() && !keys.contains(k))
            keys.push_back(k);
    a->setShortcuts(keys);
    if (c.in_view)
        a->setShortcutContext(Qt::WidgetShortcut);
    entries_.push_back({c, a});
    by_name_[c.name] = a;
    return a;
}

QAction *Commands::add(const Command &c, std::function<void()> run) {
    QAction *a = make(c);
    QObject::connect(a, &QAction::triggered, owner_, [run = std::move(run)] { run(); });
    return a;
}

QAction *Commands::add_toggle(const Command &c, std::function<void(bool)> run) {
    QAction *a = make(c);
    a->setCheckable(true);
    QObject::connect(a, &QAction::triggered, owner_, std::move(run));
    return a;
}

void Commands::limit(QAction *a, unsigned where) {
    limited_.push_back({a, where});
}

QList<QAction *> Commands::view_actions() const {
    QList<QAction *> out;
    for (const auto &[c, a] : entries_)
        if (c.in_view)
            out.push_back(a);
    return out;
}

QAction *Commands::operator[](const std::string &name) const {
    const auto it = by_name_.find(name);
    if (it == by_name_.end())
        throw std::out_of_range("no command " + name);
    return it->second;
}

void Commands::fill(QMenu *menu, std::initializer_list<const char *> names) const {
    for (const char *n : names)
        if (std::string(n) == "-")
            menu->addSeparator();
        else
            menu->addAction((*this)[n]);
}

void Commands::update(const State &s) const {
    const unsigned here = bit(s.view);
    for (const auto &[c, a] : entries_) {
        const bool shown = c.where & here;
        const bool still = !s.running || (!(c.needs & kStill) && c.where == kEverywhere);
        a->setVisible(shown);
        a->setEnabled(shown && still && (!(c.needs & kSelection) || s.selection) &&
                      (!(c.needs & kSheetAndBoard) || s.sheet_and_board));
    }
    for (const auto &[a, where] : limited_) {
        a->setVisible(where & here);
        a->setEnabled((where & here) && !s.running);
    }
}
