// A build sheet: everything needed to build a protoboard on the bench, in the order of the work.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QImage>
#include <QString>

#include "project.h"

// As HTML. `picture` is the address of a picture of the board, or empty for none.
QString build_sheet(const theseus::Project &, const theseus::SymbolStore &, double bare_end, const QString &picture);
// Writes a .html file, with the picture inside it, or a .pdf file. False if it cannot.
bool save_build_sheet(const QString &file, const theseus::Project &, const theseus::SymbolStore &, double bare_end,
                      const QImage &picture);
