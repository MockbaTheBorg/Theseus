// Colours, read from JSON files that the user can edit. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QColor>
#include <QMap>
#include <QString>
#include <QStringList>

// Looks first in the user's folder, then among the themes that come with Theseus.
class Theme {
  public:
    static QStringList available();
    static QString user_folder();
    // Copies a theme to the user's folder unless it is there already, and returns the file.
    static QString editable_file(const QString &name);

    // Throws if the file is broken. Colours it leaves out are taken from the dark theme.
    static Theme load(const QString &name);

    QColor operator[](const char *key) const { return colors_.value(QLatin1String(key), Qt::magenta); }
    void apply() const; // to every window, with the logo for its colours
    bool dark() const { return dark_; }

    // What is in use now. Widgets read it whenever they paint.
    static const Theme &current() { return current_; }

  private:
    void read(const QString &file);
    bool dark_ = true;
    QMap<QString, QColor> colors_;
    static Theme current_;
};
