// The logo of each program, and its About box. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QIcon>
#include <QString>

class QWidget;

// The logo of this program, as the property "logo" of the application names it: "theseus" for Theseus and
// its instruments, "theseus-boat" for the symbol editor. Light on a dark theme, dark on a light one.
QString logo_file(const QString &variant = {}); // variant: "", "-wordmark" or "-wordmark-right"
QIcon logo_icon();
// The logo with its name below, the version, and `text`.
void show_about(QWidget *parent, const QString &title, const QString &text);
