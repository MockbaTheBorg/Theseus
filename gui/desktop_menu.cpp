// SPDX-License-Identifier: AGPL-3.0-or-later
#include "desktop_menu.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>

namespace desktop_menu {

namespace {

QString data() { return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation); }

struct Program {
    const char *name, *title, *generic, *comment, *categories;
    bool opens; // projects open in it
};
const Program kPrograms[] = {
    {"theseus-gui", "Theseus", "Circuit simulator", "Draw, simulate and build electronic circuits",
     "Development;Electronics;Engineering;", true},
    {"theseus-symbols", "Theseus symbols", "Symbol editor", "Look at and edit the symbols of the Theseus modules",
     "Development;Electronics;", false},
};

QString icon_of(const Program &p) { return p.opens ? "theseus" : "theseus-symbols"; }
QString entry_of(const Program &p) { return data() + "/applications/" + icon_of(p) + ".desktop"; }
QString program_of(const Program &p) { return QDir(QCoreApplication::applicationDirPath()).filePath(p.name); }

// A path in the Exec key of a desktop entry: quoted, with its special characters escaped twice.
QString exec_of(const QString &path) {
    QString out;
    for (const QChar c : path) {
        if (c == '"' || c == '`' || c == '$' || c == '\\')
            out += "\\\\";
        out += c;
    }
    return "\"" + out + "\"";
}

bool write(const QString &file, const QByteArray &text) {
    QDir().mkpath(QFileInfo(file).path());
    QFile f(file);
    return f.open(QIODevice::WriteOnly | QIODevice::Truncate) && f.write(text) == text.size();
}

void refresh() { // where the tools are there; the desktop finds the files without them too, a little later
    if (!QStandardPaths::findExecutable("update-desktop-database").isEmpty())
        QProcess::execute("update-desktop-database", {data() + "/applications"});
    if (!QStandardPaths::findExecutable("update-mime-database").isEmpty())
        QProcess::execute("update-mime-database", {data() + "/mime"});
}

} // namespace

bool available() {
#ifdef Q_OS_LINUX
    return true;
#else
    return false;
#endif
}

bool present() {
    QFile f(entry_of(kPrograms[0]));
    return f.open(QIODevice::ReadOnly) && f.readAll().contains(exec_of(program_of(kPrograms[0])).toUtf8());
}

QString add() {
    for (const Program &p : kPrograms) {
        if (!QFileInfo::exists(program_of(p)))
            continue;
        QFile icon(":/logos/app/" + icon_of(p) + ".svg");
        if (!icon.open(QIODevice::ReadOnly) || !write(data() + "/icons/hicolor/scalable/apps/" + icon_of(p) + ".svg", icon.readAll()))
            return "Cannot write the icon of " + QString(p.title);
        QString text = QString("[Desktop Entry]\nType=Application\nName=%1\nGenericName=%2\nComment=%3\nExec=%4%5\nIcon=%6\n"
                               "Terminal=false\nCategories=%7\n")
                           .arg(p.title, p.generic, p.comment, exec_of(program_of(p)), p.opens ? " %f" : "", icon_of(p), p.categories);
        if (p.opens)
            text += "MimeType=application/x-theseus;\n";
        if (!write(entry_of(p), text.toUtf8()))
            return "Cannot write " + entry_of(p);
    }
    const QByteArray type = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                            "<mime-info xmlns=\"http://www.freedesktop.org/standards/shared-mime-info\">\n"
                            "  <mime-type type=\"application/x-theseus\">\n"
                            "    <comment>Theseus project</comment>\n"
                            "    <sub-class-of type=\"application/json\"/>\n"
                            "    <icon name=\"theseus\"/>\n"
                            "    <glob pattern=\"*.theseus\"/>\n"
                            "  </mime-type>\n"
                            "</mime-info>\n";
    if (!write(data() + "/mime/packages/theseus.xml", type))
        return "Cannot write the type of .theseus files";
    refresh();
    return {};
}

QString remove() {
    for (const Program &p : kPrograms) {
        QFile::remove(entry_of(p));
        QFile::remove(data() + "/icons/hicolor/scalable/apps/" + icon_of(p) + ".svg");
    }
    QFile::remove(data() + "/mime/packages/theseus.xml");
    refresh();
    return present() ? "Cannot take away " + entry_of(kPrograms[0]) : QString();
}

} // namespace desktop_menu
