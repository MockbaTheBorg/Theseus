// SPDX-License-Identifier: AGPL-3.0-or-later
#include "net_classes.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>

using namespace theseus;

namespace {

QString mm(int units) { return QString::number(units / 100.0, 'f', 2); }
int units(const QString &text, int fallback) {
    bool ok = false;
    const double v = text.trimmed().toDouble(&ok);
    return ok && v > 0 ? static_cast<int>(std::lround(v * 100)) : fallback;
}

} // namespace

bool edit_net_classes(QWidget *parent, Rules &rules, const std::vector<std::string> &nets) {
    QDialog d(parent);
    d.setWindowTitle("Net classes");
    auto *layout = new QVBoxLayout(&d);
    QStringList all;
    for (const std::string &n : nets)
        all << QString::fromStdString(n);
    auto *help = new QLabel("Each class gives its nets a track width and a clearance, in millimetres. The router and the "
                            "rules check use them, and so do new tracks drawn by hand. Other nets have a width of " +
                            mm(rules.track) + " and a clearance of " + mm(rules.clearance) + ".\nNets of the schematic: " +
                            all.join(", "));
    help->setWordWrap(true);
    layout->addWidget(help);
    auto *table = new QTableWidget(0, 4);
    table->setHorizontalHeaderLabels({"Class", "Track", "Clearance", "Nets, separated by commas"});
    table->horizontalHeader()->setStretchLastSection(true);
    auto add_row = [table](const NetClass &c) {
        const int row = table->rowCount();
        table->insertRow(row);
        QStringList names;
        for (const std::string &n : c.nets)
            names << QString::fromStdString(n);
        table->setItem(row, 0, new QTableWidgetItem(QString::fromStdString(c.name)));
        table->setItem(row, 1, new QTableWidgetItem(mm(c.track)));
        table->setItem(row, 2, new QTableWidgetItem(mm(c.clearance)));
        table->setItem(row, 3, new QTableWidgetItem(names.join(", ")));
    };
    for (const NetClass &c : rules.classes)
        add_row(c);
    layout->addWidget(table);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    QPushButton *more = buttons->addButton("Add a class", QDialogButtonBox::ActionRole);
    QPushButton *less = buttons->addButton("Remove the class", QDialogButtonBox::ActionRole);
    QObject::connect(more, &QPushButton::clicked, &d, [&] {
        add_row({"Power", std::max(rules.track, 50), rules.clearance, {}});
    });
    QObject::connect(less, &QPushButton::clicked, &d, [table] {
        if (table->currentRow() >= 0)
            table->removeRow(table->currentRow());
    });
    QObject::connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    QObject::connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    layout->addWidget(buttons);
    d.resize(640, 320);
    if (d.exec() != QDialog::Accepted)
        return false;
    std::vector<NetClass> classes;
    auto text = [table](int row, int column) {
        const QTableWidgetItem *item = table->item(row, column);
        return item ? item->text() : QString();
    };
    for (int row = 0; row < table->rowCount(); row++) {
        NetClass c;
        c.name = text(row, 0).trimmed().toStdString();
        if (c.name.empty())
            c.name = "Class " + std::to_string(row + 1);
        c.track = units(text(row, 1), rules.track);
        c.clearance = units(text(row, 2), rules.clearance);
        for (const QString &n : text(row, 3).split(',', Qt::SkipEmptyParts))
            if (!n.trimmed().isEmpty())
                c.nets.push_back(n.trimmed().toStdString());
        classes.push_back(std::move(c));
    }
    rules.classes = std::move(classes);
    return true;
}
