// SPDX-License-Identifier: AGPL-3.0-or-later
#include "theme.h"

#include "about.h"

#include <QApplication>
#include <QDir>
#include <QFileInfo>
#include <QPalette>
#include <QStandardPaths>
#include <QWidget>

#include "circuit.h"

Theme Theme::current_;

namespace {
QString builtin_folder() { return QCoreApplication::applicationDirPath() + "/themes"; }

QString find(const QString &name) {
    for (const QString &folder : {Theme::user_folder(), builtin_folder()})
        if (QString f = folder + '/' + name + ".json"; QFileInfo::exists(f))
            return f;
    throw std::runtime_error("no theme '" + name.toStdString() + "'");
}
} // namespace

QString Theme::user_folder() {
    return QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation) + "/themes";
}

QStringList Theme::available() {
    QStringList names;
    for (const QString &folder : {builtin_folder(), user_folder()})
        for (const QFileInfo &f : QDir(folder).entryInfoList({"*.json"}, QDir::Files, QDir::Name))
            if (!names.contains(f.completeBaseName()))
                names << f.completeBaseName();
    return names;
}

QString Theme::editable_file(const QString &name) {
    const QString to = user_folder() + '/' + name + ".json";
    if (!QFileInfo::exists(to)) {
        QDir().mkpath(user_folder());
        if (!QFile::copy(find(name), to))
            throw std::runtime_error("cannot write '" + to.toStdString() + "'");
        QFile::setPermissions(to, QFile::permissions(to) | QFile::WriteOwner);
    }
    return to;
}

void Theme::read(const QString &file) {
    const theseus::Json j = theseus::read_json(file.toStdString());
    for (const auto &[key, value] : j.items()) {
        if (key == "dark" && value.is_boolean()) {
            dark_ = value;
        } else if (key != "name") {
            const QColor c(QString::fromStdString(value.is_string() ? value.get<std::string>() : ""));
            if (!c.isValid())
                throw std::runtime_error(file.toStdString() + ": '" + key + "' is not a colour");
            colors_[QString::fromStdString(key)] = c;
        }
    }
}

Theme Theme::load(const QString &name) {
    Theme t;
    t.read(builtin_folder() + "/dark.json");
    if (const QString f = find(name); f != builtin_folder() + "/dark.json")
        t.read(f);
    return t;
}

void Theme::apply() const {
    current_ = *this;
    const Theme &t = current_;
    QPalette p;
    p.setColor(QPalette::Window, t["window"]);
    p.setColor(QPalette::WindowText, t["text"]);
    p.setColor(QPalette::Base, t["field"]);
    p.setColor(QPalette::AlternateBase, t["panel"]);
    p.setColor(QPalette::Text, t["text"]);
    p.setColor(QPalette::PlaceholderText, t["text_dim"]);
    p.setColor(QPalette::Button, t["panel"]);
    p.setColor(QPalette::ButtonText, t["text"]);
    p.setColor(QPalette::BrightText, t["error"]);
    p.setColor(QPalette::ToolTipBase, t["panel"]);
    p.setColor(QPalette::ToolTipText, t["text"]);
    p.setColor(QPalette::Highlight, t["accent"]);
    p.setColor(QPalette::HighlightedText, Qt::white);
    p.setColor(QPalette::Link, t["accent"]);
    p.setColor(QPalette::Light, t["border"].lighter(120));
    p.setColor(QPalette::Midlight, t["border"]);
    p.setColor(QPalette::Mid, t["border"]);
    p.setColor(QPalette::Dark, t["border"].darker(140));
    p.setColor(QPalette::Shadow, t["border"].darker(200));
    for (auto role : {QPalette::WindowText, QPalette::Text, QPalette::ButtonText})
        p.setColor(QPalette::Disabled, role, t["text_dim"]);
    QApplication::setPalette(p);
    QApplication::setWindowIcon(logo_icon());
    for (QWidget *w : QApplication::allWidgets())
        w->update();
}
