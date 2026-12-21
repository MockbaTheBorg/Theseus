// SPDX-License-Identifier: AGPL-3.0-or-later
#include "wire_list.h"

#include <QApplication>
#include <QClipboard>
#include <QDialogButtonBox>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QMessageBox>
#include <QPushButton>
#include <QSaveFile>
#include <QSettings>
#include <QTableWidget>
#include <QVBoxLayout>
#include <cmath>
#include <map>

#include "board_render.h"

using namespace theseus;

double bare_end() { return std::clamp(QSettings().value("wires/bare_end", kBareEnd).toDouble(), 0.0, 30.0); }
void set_bare_end(double mm) { QSettings().setValue("wires/bare_end", mm); }

QString wire_text(const BoardWire &w) {
    if (!w.flat)
        return QString("Jumper of %1 cm").arg(jumper_mm(w) / 10);
    const double seen = length_mm(w), bare = bare_end();
    return QString("%1 mm + 2 x %2 mm bare, cut %3 mm").arg(std::lround(seen)).arg(bare).arg(std::lround(seen + 2 * bare));
}

WireList::WireList(const Protoboard &b, QWidget *parent) : QDialog(parent), board_(b) {
    setWindowTitle("Wires to cut");
    resize(620, 520);
    auto *column = new QVBoxLayout(this);
    auto *row = new QHBoxLayout;
    row->addWidget(new QLabel("Bare end"));
    auto *bare = new QDoubleSpinBox;
    bare->setRange(0, 30);
    bare->setDecimals(1);
    bare->setSuffix(" mm");
    bare->setValue(bare_end());
    row->addWidget(bare);
    row->addStretch();
    column->addLayout(row);
    table_ = new QTableWidget(0, 5);
    table_->setHorizontalHeaderLabels({"Number", "Colour", "Cut", "Seen", "From - to"});
    table_->verticalHeader()->hide();
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    table_->setWordWrap(true);
    column->addWidget(table_, 1);
    sum_ = new QLabel;
    sum_->setWordWrap(true);
    column->addWidget(sum_);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton *copy = buttons->addButton("Copy", QDialogButtonBox::ActionRole);
    QPushButton *save = buttons->addButton("Save as CSV...", QDialogButtonBox::ActionRole);
    column->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(bare, &QDoubleSpinBox::valueChanged, this, [this](double v) {
        set_bare_end(v);
        fill();
    });
    connect(copy, &QPushButton::clicked, this, [this] { QApplication::clipboard()->setText(text('\t')); });
    connect(save, &QPushButton::clicked, this, [this] {
        QString f = QFileDialog::getSaveFileName(this, "Save the wire list", "wires.csv", "Tables (*.csv)");
        if (f.isEmpty())
            return;
        if (!f.endsWith(".csv", Qt::CaseInsensitive))
            f += ".csv";
        QSaveFile out(f);
        if (!out.open(QIODevice::WriteOnly) || out.write(text(',').toUtf8()) < 0 || !out.commit())
            QMessageBox::warning(this, "Theseus", "Cannot write '" + f + "'");
    });
    fill();
}

void WireList::fill() {
    lines_ = cut_list(board_, bare_end());
    table_->setRowCount(static_cast<int>(lines_.size()));
    std::map<int, int> jumpers;
    for (const BoardWire &w : board_.wires)
        if (!w.flat)
            jumpers[jumper_mm(w) / 10]++;
    std::map<std::string, int> total;
    for (int r = 0; r < static_cast<int>(lines_.size()); r++) {
        const CutLine &l = lines_[static_cast<std::size_t>(r)];
        QStringList places;
        for (const std::string &p : l.places)
            places << QString::fromStdString(p);
        const QString cells[] = {QString::number(l.places.size()), QString::fromStdString(l.colour), QString::number(l.cut) + " mm",
                                 QString::number(l.visible) + " mm", places.join(", ")};
        for (int c = 0; c < 5; c++)
            table_->setItem(r, c, new QTableWidgetItem(cells[c]));
        QPixmap m(16, 16);
        m.fill(render::wire_colour(l.colour));
        table_->item(r, 1)->setIcon(m);
        total[l.colour] += l.cut * static_cast<int>(l.places.size());
    }
    table_->resizeColumnsToContents();
    table_->resizeRowsToContents();
    QStringList words;
    for (const auto &[colour, mm] : total)
        words << QString("%1 m %2").arg(mm / 1000.0, 0, 'f', 2).arg(QString::fromStdString(colour));
    QString text = words.isEmpty() ? "There are no flat wires." : "Together: " + words.join(", ") + ".";
    words.clear();
    for (const auto &[cm, n] : jumpers)
        words << QString("%1 of %2 cm").arg(n).arg(cm);
    if (!words.isEmpty())
        text += " Jumpers: " + words.join(", ") + ".";
    sum_->setText(text);
}

QString WireList::text(char between) const {
    QString out = QStringList{"number", "colour", "cut_mm", "visible_mm", "places"}.join(between) + "\n";
    for (const CutLine &l : lines_) {
        QStringList places;
        for (const std::string &p : l.places)
            places << QString::fromStdString(p);
        out += QStringList{QString::number(l.places.size()), QString::fromStdString(l.colour), QString::number(l.cut),
                           QString::number(l.visible), "\"" + places.join("; ") + "\""}
                   .join(between) +
               "\n";
    }
    return out;
}
