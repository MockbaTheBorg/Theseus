// The programs of a project: which source becomes which image, and with what tool. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QDialog>
#include <filesystem>

#include "build.h"

class QLabel;
class QPlainTextEdit;
class QTableWidget;
class ProgramsDialog : public QDialog {
    Q_OBJECT
  public:
    ProgramsDialog(const std::vector<theseus::Build> &, const std::filesystem::path &folder, QWidget *parent);
    std::vector<theseus::Build> result() const;
    void report(const QString &); // what making them gave

  Q_SIGNALS:
    void make(); // now, all of them

  private:
    void add_row(const theseus::Build &);
    void add_source();
    void look(); // the command column only matters for "command"

    std::filesystem::path folder_;
    QTableWidget *table_;
    QPlainTextEdit *output_;
};

// The tool that a source probably needs, from its name and first lines.
std::string guess_tool(const std::filesystem::path &source);
