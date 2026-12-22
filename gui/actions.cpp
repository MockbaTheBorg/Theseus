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

std::vector<Commands::Keyed> Commands::keyed() const {
    static const std::map<std::string, QString> menus{
        {"file", "File"},   {"edit", "Edit"},         {"view", "View"},   {"place", "Place"}, {"route", "Route"},
        {"board", "Board"}, {"simulate", "Simulate"}, {"tools", "Tools"}, {"help", "Help"}};
    std::vector<Keyed> out;
    for (const auto &[c, a] : entries_) {
        if (a->shortcuts().isEmpty())
            continue;
        QStringList keys;
        for (const QKeySequence &k : a->shortcuts())
            keys << k.toString(QKeySequence::PortableText);
        QString text = c.text;
        text.remove('&');
        if (text.endsWith("..."))
            text.chop(3);
        const unsigned w = c.where;
        const QString where = w == kOnSheet ? "schematic" : w == kOnBoard ? "protoboard" : w == kOnPcb ? "printed circuit board"
                              : w == kNotOnPcb ? "schematic and protoboard" : "";
        const auto menu = menus.find(c.name.substr(0, c.name.find('.')));
        out.push_back({menu == menus.end() ? QString() : menu->second, keys.join("  "), text, where});
    }
    return out;
}

namespace {

std::vector<Commands::Keyed> by_menu(std::vector<Commands::Keyed> all) {
    std::stable_sort(all.begin(), all.end(), [](const Commands::Keyed &a, const Commands::Keyed &b) {
        static const QStringList order{"File", "Edit", "View", "Place", "Route", "Board", "Simulate", "Tools", "Help"};
        return order.indexOf(a.menu) < order.indexOf(b.menu);
    });
    return all;
}

} // namespace

QString Commands::keys_markdown() const {
    QString md, menu;
    for (const Keyed &k : by_menu(keyed())) {
        if (k.menu != menu)
            md += "\n" + (menu = k.menu) + ":\n\n| Keys | Command |\n| --- | --- |\n";
        QStringList keys = k.keys.split("  ");
        for (QString &x : keys)
            x = "`" + x + "`";
        md += "| " + keys.join(" ") + " | " + k.text + (k.where.isEmpty() ? "" : " (" + k.where + ")") + " |\n";
    }
    return md.mid(1);
}

QString Commands::keys_html() const {
    const std::vector<Keyed> all = by_menu(keyed());
    QString html = "<table cellpadding=2>";
    QString menu;
    for (const Keyed &k : all) {
        if (k.menu != menu)
            html += "<tr><td colspan=3><br><b>" + (menu = k.menu) + "</b></td></tr>";
        html += "<tr><td><b>" + k.keys.toHtmlEscaped() + "</b>&nbsp;&nbsp;</td><td>" + k.text.toHtmlEscaped() +
                "&nbsp;&nbsp;</td><td><i>" + k.where + "</i></td></tr>";
    }
    return html + "</table>";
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
