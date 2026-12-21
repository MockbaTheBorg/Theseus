// SPDX-License-Identifier: AGPL-3.0-or-later
#include "pins_dialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <set>

using namespace theseus;

namespace {

struct Choice {
    const char *name, *footprint;
    int pins;
};
const Choice kPackages[] = {
    {"None, only a box", "", 0},
    {"DIP-8", "Package_DIP:DIP-8_W7.62mm", 8},
    {"DIP-14", "Package_DIP:DIP-14_W7.62mm", 14},
    {"DIP-16", "Package_DIP:DIP-16_W7.62mm", 16},
    {"DIP-18", "Package_DIP:DIP-18_W7.62mm", 18},
    {"DIP-20", "Package_DIP:DIP-20_W7.62mm", 20},
    {"DIP-24, wide", "Package_DIP:DIP-24_W15.24mm", 24},
    {"DIP-28, wide", "Package_DIP:DIP-28_W15.24mm", 28},
    {"DIP-32, wide", "Package_DIP:DIP-32_W15.24mm", 32},
    {"DIP-40, wide", "Package_DIP:DIP-40_W15.24mm", 40},
    {"PLCC-44", "Package_LCC:PLCC-44", 44},
    {"PLCC-68", "Package_LCC:PLCC-68", 68},
    {"PLCC-84", "Package_LCC:PLCC-84", 84},
};
const std::pair<const char *, const char *> kKinds[] = {
    {"Input", "in"}, {"Output", "out"}, {"Both ways", "bidir"}, {"Supply", "power"}, {"Ground", "ground"}};

enum Column { Number, Name, Kind };

} // namespace

Inside PinsDialog::unnamed() {
    Inside x;
    x.title = "Subcircuit";
    x.pins = {{"IN", "1", "in"}, {"OUT", "2", "out"}, {"VCC", "3", "power"}, {"GND", "4", "ground"}};
    return x;
}

PinsDialog::PinsDialog(const Inside &x, const ModuleInfo *base, QWidget *parent) : QDialog(parent), inside_(x), base_(base) {
    setWindowTitle("Pins of " + QString::fromStdString(x.title));
    resize(460, 620);
    auto *column = new QVBoxLayout(this);
    auto *form = new QFormLayout;
    column->addLayout(form);
    title_ = new QLineEdit(QString::fromStdString(x.title));
    form->addRow("Name", title_);
    package_ = new QComboBox;
    for (const Choice &c : kPackages)
        package_->addItem(c.name, c.footprint);
    if (base) { // the chip itself, or on a board with two rows of pins
        package_->clear();
        const QString chip = QString::fromStdString(base->footprint);
        const int n = static_cast<int>(base->pins.size());
        package_->addItem(QString("PLCC-%1").arg(n), chip);
        package_->addItem(QString("PLCC-%1 on an adapter with two rows, for protoboards").arg(n),
                          QString("Adapter:PLCC-%1_DIP-%1_W7.62mm").arg(n));
    }
    if (const int i = package_->findData(QString::fromStdString(x.footprint)); i >= 0) {
        package_->setCurrentIndex(i);
    } else {
        package_->addItem(QString::fromStdString(x.footprint), QString::fromStdString(x.footprint));
        package_->setCurrentIndex(package_->count() - 1);
    }
    form->addRow("Package", package_);
    if (base)
        column->addWidget(new QLabel("An empty name brings back the one of the data sheet."));

    table_ = new QTableWidget(0, 3);
    table_->setHorizontalHeaderLabels({"Pin", "Name", "Kind"});
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setSectionResizeMode(Name, QHeaderView::Stretch);
    table_->setSelectionBehavior(QAbstractItemView::SelectRows);
    column->addWidget(table_, 1);
    auto *row = new QHBoxLayout;
    auto *more = new QPushButton("Add pin"), *fewer = new QPushButton("Remove pin");
    more->setVisible(!base);
    fewer->setVisible(!base);
    more->setAutoDefault(false);
    fewer->setAutoDefault(false);
    row->addWidget(more);
    row->addWidget(fewer);
    row->addStretch();
    column->addLayout(row);
    problem_ = new QLabel;
    problem_->setWordWrap(true);
    column->addWidget(problem_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    ok_ = buttons->button(QDialogButtonBox::Ok);
    column->addWidget(buttons);

    untouched_ = !base && x.sheet.parts.empty();
    show_pins();
    connect(buttons, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(title_, &QLineEdit::textChanged, this, &PinsDialog::look);
    connect(package_, &QComboBox::activated, this, &PinsDialog::take_package);
    connect(table_, &QTableWidget::itemChanged, this, [this] {
        if (filling_)
            return;
        untouched_ = false;
        look();
    });
    connect(more, &QPushButton::clicked, this, [this] {
        std::set<int> used;
        for (const PinInfo &p : inside_.pins)
            used.insert(QString::fromStdString(p.number).toInt());
        int n = 1;
        while (used.contains(n))
            n++;
        untouched_ = false;
        add_row({"P" + std::to_string(n), std::to_string(n), "bidir"});
        table_->scrollToBottom();
        look();
    });
    connect(fewer, &QPushButton::clicked, this, [this] {
        if (table_->currentRow() >= 0)
            table_->removeRow(table_->currentRow());
        untouched_ = false;
        look();
    });
    look();
}

void PinsDialog::add_row(const PinInfo &p) {
    filling_ = true;
    const int r = table_->rowCount();
    table_->insertRow(r);
    auto *number = new QTableWidgetItem(QString::fromStdString(p.number));
    auto *name = new QTableWidgetItem(QString::fromStdString(p.name));
    if (base_) {
        number->setFlags(number->flags() & ~Qt::ItemIsEditable);
        if (const int i = base_->find_pin_number(p.number); i >= 0)
            name->setToolTip(QString::fromStdString(base_->pins[static_cast<std::size_t>(i)].name) + " in the data sheet");
    }
    table_->setItem(r, Number, number);
    table_->setItem(r, Name, name);
    auto *kind = new QComboBox;
    for (const auto &[text, type] : kKinds)
        kind->addItem(text, type);
    kind->setCurrentIndex(std::max(0, kind->findData(QString::fromStdString(p.type))));
    kind->setEnabled(!base_);
    connect(kind, &QComboBox::activated, this, [this] {
        untouched_ = false;
        look();
    });
    table_->setCellWidget(r, Kind, kind);
    filling_ = false;
}

void PinsDialog::show_pins() {
    table_->setRowCount(0);
    for (const PinInfo &p : inside_.pins)
        add_row(p);
}

void PinsDialog::take_package(int index) {
    if (const int n = !base_ && index < static_cast<int>(std::size(kPackages)) ? kPackages[index].pins : 0; untouched_ && n) {
        inside_.pins.clear(); // the supply at the corners, as most chips with this package have it
        for (int i = 1; i <= n; i++)
            inside_.pins.push_back(i == n       ? PinInfo{"VCC", std::to_string(i), "power"}
                                   : i == n / 2 ? PinInfo{"GND", std::to_string(i), "ground"}
                                                : PinInfo{"P" + std::to_string(i), std::to_string(i), "bidir"});
        show_pins();
    }
    look();
}

void PinsDialog::look() {
    inside_.title = title_->text().trimmed().toStdString();
    inside_.footprint = package_->currentData().toString().toStdString();
    inside_.pins.clear();
    for (int r = 0; r < table_->rowCount(); r++) {
        PinInfo p;
        p.number = table_->item(r, Number)->text().trimmed().toStdString();
        p.name = table_->item(r, Name)->text().trimmed().toStdString();
        p.type = qobject_cast<QComboBox *>(table_->cellWidget(r, Kind))->currentData().toString().toStdString();
        if (base_ && p.name.empty())
            if (const int i = base_->find_pin_number(p.number); i >= 0)
                p.name = base_->pins[static_cast<std::size_t>(i)].name;
        inside_.pins.push_back(std::move(p));
    }
    std::string why = inside_.title.empty() ? "it needs a name" : pins_problem(inside_.pins);
    const int i = package_->currentIndex(), n = !base_ && i < static_cast<int>(std::size(kPackages)) ? kPackages[i].pins : 0;
    if (why.empty() && n)
        for (const PinInfo &p : inside_.pins)
            if (bool number = false; QString::fromStdString(p.number).toInt(&number) < 1 || !number ||
                                     QString::fromStdString(p.number).toInt() > n ||
                                     QString::number(QString::fromStdString(p.number).toInt()).toStdString() != p.number) {
                why = "the package has no pin " + p.number;
                break;
            }
    problem_->setText(why.empty() ? QString() : "Not possible: " + QString::fromStdString(why));
    ok_->setEnabled(why.empty());
}
