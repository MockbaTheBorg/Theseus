// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QApplication>
#include <QCommandLineParser>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMessageBox>
#include <QSettings>
#include <QStyleFactory>
#include <QTimer>
#include <cstdio>

#include "main_window.h"
#include "theme.h"

int main(int argc, char **argv) {
    // Qt reports every change of focus between windows on Wayland as a problem. QT_LOGGING_RULES
    // in the environment still wins over this.
    QLoggingCategory::setFilterRules("qt.qpa.wayland.textinput.warning=false");
    QApplication app(argc, argv);
    QApplication::setOrganizationName("Theseus");
    QApplication::setApplicationName("theseus");
    QApplication::setApplicationVersion(THESEUS_VERSION);
    app.setProperty("logo", "theseus");
    QApplication::setStyle(QStyleFactory::create("Fusion"));

    QCommandLineParser args;
    args.setApplicationDescription("Electronic circuit simulator");
    args.addHelpOption();
    args.addVersionOption();
    args.addPositionalArgument("project", "Project to open (.theseus)", "[project]");
    const QCommandLineOption image("image", "Write a picture of the sheet to FILE and quit", "file");
    const QCommandLineOption run("run", "With --image: let the circuit run for MS milliseconds first", "ms");
    const QCommandLineOption board("board", "Show the protoboard of a project that also has a schematic");
    const QCommandLineOption pcb("pcb", "Show the printed circuit board of a project");
    const QCommandLineOption inside("open", "Show the contents of a subcircuit, such as U5 or U5/U2", "ref");
    const QCommandLineOption sheet("sheet", "Write the build sheet of the protoboard to FILE (.html or .pdf) and quit", "file");
    args.addOptions({image, run, board, pcb, inside, sheet});
    args.process(app);
    if (args.isSet(image) || args.isSet(sheet)) { // leave the settings of the user alone
        QApplication::setApplicationName("theseus-image");
        // Nobody is there to close a message.
        if (args.positionalArguments().isEmpty() || !QFileInfo(args.positionalArguments()[0]).isFile()) {
            std::fprintf(stderr, "error: --image and --sheet need a project file\n");
            return 1;
        }
    }

    try {
        Theme::load("dark").apply();
        try {
            Theme::load(QSettings().value("view/theme", "dark").toString()).apply();
        } catch (const std::exception &e) { // a broken file must not keep the program from starting
            QMessageBox::warning(nullptr, "Theseus", QString::fromUtf8(e.what()));
        }
        theseus::Library library;
        library.scan(QCoreApplication::applicationDirPath().toStdString() + "/modules");
        MainWindow window(library);
        window.show();
        // The window always works on a project; without one it asks for one.
        if (args.positionalArguments().isEmpty() || !window.open(args.positionalArguments().first())) {
            if (args.isSet(image) || args.isSet(sheet))
                return 1;
            if (!window.start())
                return 0;
        }
        if (args.isSet(board))
            window.document().set_view(theseus::View::Board);
        if (args.isSet(pcb))
            window.document().set_view(theseus::View::Pcb);
        if (args.isSet(inside) && !window.document().open(args.value(inside).toStdString()))
            throw std::runtime_error("there is no subcircuit " + args.value(inside).toStdString());
        if (args.isSet(sheet)) {
            if (!window.document().project().has_board || window.document().board().empty()) {
                std::fprintf(stderr, "error: the project has no protoboard\n");
                return 1;
            }
            return window.save_build_sheet(args.value(sheet)) ? 0 : 1;
        }
        if (args.isSet(image)) {
            if (args.isSet(run) && !window.run())
                return 1;
            QTimer::singleShot(args.value(run).toInt(), &window, [&] {
                const bool good = window.save_image(args.value(image));
                window.stop();
                QApplication::exit(good ? 0 : 1);
            });
        }
        return app.exec();
    } catch (const std::exception &e) {
        QMessageBox::critical(nullptr, "Theseus", QString::fromUtf8(e.what()));
        return 1;
    }
}
