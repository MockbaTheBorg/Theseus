// SPDX-License-Identifier: AGPL-3.0-or-later
#include "programs_dialog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFileDialog>
#include <QHeaderView>
#include <QLabel>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QTableWidget>
#include <QVBoxLayout>
#include <algorithm>
#include <fstream>

#include "firmware.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {
enum Column { Source, ToolColumn, Output, Command };
}

std::string guess_tool(const fs::path &source) {
    std::string ext = source.extension().string(), text;
    std::transform(ext.begin(), ext.end(), ext.begin(), ::tolower);
    std::ifstream in(source);
    for (std::string line; text.size() < 8000 && std::getline(in, line);)
        text += line + "\n";
    std::transform(text.begin(), text.end(), text.begin(), ::tolower);
    auto has = [&](const char *s) { return text.find(s) != std::string::npos; };
    if (has("avr/io.h"))
        return has("8515") ? "avr-gcc-atmega8515" : "avr-gcc-atmega328p";
    if (has("msp430.h")) {
        for (const char *chip : {"msp430g2231", "msp430f1122", "msp430f1222", "msp430f2132"})
            if (has(chip) || has(std::string(chip).substr(6).c_str()))
                return std::string("msp430-gcc-") + chip;
        return "msp430-gcc-msp430g2452";
    }
    if (has("xc.h"))
        return "xc8-pic18f4550";
    if (ext == ".c")
        return has("pic") ? "sdcc-pic14" : has("z80") ? "sdcc-z80" : "sdcc-8051";
    if ((has("list") && has("p=")) || has("__config") || has(".inc\""))
        return "gpasm";
    if (has(".module") || has(".area"))
        return has("z80") ? "sdasz80" : "sdas8051";
    return "pasmo";
}

ProgramsDialog::ProgramsDialog(const std::vector<Build> &builds, const fs::path &folder, QWidget *parent)
    : QDialog(parent), folder_(folder) {
    setWindowTitle("Programs");
    resize(820, 460);
    auto *column = new QVBoxLayout(this);
    column->addWidget(new QLabel("Before each run, the sources that changed are made into the files that chips load. "
                                 "Give such a file to the image of a chip. Files are relative to the project."));
    table_ = new QTableWidget(0, 4);
    table_->setHorizontalHeaderLabels({"Source", "Tool", "Output", "Command, for the tool \"command\""});
    table_->horizontalHeader()->setStretchLastSection(true);
    table_->verticalHeader()->hide();
    column->addWidget(table_, 2);
    for (const Build &b : builds)
        add_row(b);
    auto *buttons = new QHBoxLayout;
    auto *add = new QPushButton("Add source...");
    auto *remove = new QPushButton("Remove");
    auto *make_now = new QPushButton("Make all now");
    buttons->addWidget(add);
    buttons->addWidget(remove);
    buttons->addStretch();
    buttons->addWidget(make_now);
    column->addLayout(buttons);
    output_ = new QPlainTextEdit;
    output_->setReadOnly(true);
    output_->setPlaceholderText("What the tools say");
    column->addWidget(output_, 1);
    auto *box = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    column->addWidget(box);
    connect(box, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(box, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(add, &QPushButton::clicked, this, &ProgramsDialog::add_source);
    connect(remove, &QPushButton::clicked, this, [this] {
        if (table_->currentRow() >= 0)
            table_->removeRow(table_->currentRow());
    });
    connect(make_now, &QPushButton::clicked, this, [this] {
        output_->setPlainText("Making...");
        Q_EMIT make();
    });
    if (folder.empty()) {
        add->setEnabled(false);
        make_now->setEnabled(false);
        output_->setPlainText("Save the project first: its programs live in its folder.");
    }
}

void ProgramsDialog::add_row(const Build &b) {
    const int r = table_->rowCount();
    table_->insertRow(r);
    table_->setItem(r, Source, new QTableWidgetItem(QString::fromStdString(b.source)));
    table_->setItem(r, Output, new QTableWidgetItem(QString::fromStdString(b.output)));
    table_->setItem(r, Command, new QTableWidgetItem(QString::fromStdString(b.command)));
    auto *tool = new QComboBox;
    for (const theseus::Tool &t : tools())
        tool->addItem(QString("%1  (%2)").arg(t.name, t.what), t.name);
    tool->addItem("command  (your own)", "command");
    tool->setCurrentIndex(std::max(0, tool->findData(QString::fromStdString(b.tool))));
    table_->setCellWidget(r, ToolColumn, tool);
    connect(tool, &QComboBox::currentIndexChanged, this, &ProgramsDialog::look);
    table_->resizeColumnToContents(ToolColumn);
    look();
}

void ProgramsDialog::add_source() {
    const QString file = QFileDialog::getOpenFileName(this, "Source of a program", QString::fromStdString(folder_.string()),
                                                      "Programs (*.asm *.a51 *.s *.z80 *.c);;All files (*)");
    if (file.isEmpty())
        return;
    const fs::path source = fs::path(file.toStdString()).lexically_relative(folder_);
    if (source.empty() || source.begin()->string() == "..") {
        report("The source must be inside the folder of the project.");
        return;
    }
    fs::path output = source;
    output.replace_extension(".hex");
    add_row({source.string(), output.string(), guess_tool(folder_ / source), ""});
}

void ProgramsDialog::look() {
    for (int r = 0; r < table_->rowCount(); r++) {
        const bool own = static_cast<QComboBox *>(table_->cellWidget(r, ToolColumn))->currentData() == "command";
        if (QTableWidgetItem *c = table_->item(r, Command))
            c->setFlags(own ? c->flags() | Qt::ItemIsEnabled | Qt::ItemIsEditable : c->flags() & ~Qt::ItemIsEnabled);
    }
}

std::vector<Build> ProgramsDialog::result() const {
    std::vector<Build> out;
    for (int r = 0; r < table_->rowCount(); r++) {
        Build b;
        b.source = table_->item(r, Source)->text().trimmed().toStdString();
        b.output = table_->item(r, Output)->text().trimmed().toStdString();
        b.tool = static_cast<QComboBox *>(table_->cellWidget(r, ToolColumn))->currentData().toString().toStdString();
        if (b.tool == "command")
            b.command = table_->item(r, Command)->text().trimmed().toStdString();
        if (!b.source.empty() && !b.output.empty())
            out.push_back(b);
    }
    return out;
}

void ProgramsDialog::report(const QString &text) { output_->setPlainText(text); }
