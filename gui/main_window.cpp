// SPDX-License-Identifier: AGPL-3.0-or-later
#include "main_window.h"
#include "about.h"
#include "desktop_menu.h"
#include "kicad.h"
#include "copper_pdf.h"
#include "specctra.h"

#include <QActionGroup>
#include <QApplication>
#include <QCloseEvent>
#include <QDesktopServices>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileInfo>
#include <QFileDialog>
#include <QFormLayout>
#include <QImage>
#include <QInputDialog>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMenuBar>
#include <QMessageBox>
#include <QPainter>
#include <QProcess>
#include <QPushButton>
#include <QRadioButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStatusBar>
#include <QTextBrowser>
#include <QUrl>
#include <QVBoxLayout>
#include <cstring>

#include "board_render.h"
#include "firmware.h"
#include "pins_dialog.h"
#include "programs_dialog.h"
#include "build_sheet.h"
#include "wire_list.h"
#include "theme.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

enum class Shape { Play, Pause, Stop };

QIcon icon(Shape s, const QColor &c) {
    QPixmap m(40, 40);
    m.fill(Qt::transparent);
    QPainter p(&m);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    if (s == Shape::Play) {
        const QPointF t[] = {{11, 7}, {33, 20}, {11, 33}};
        p.drawPolygon(t, 3);
    } else if (s == Shape::Pause) {
        p.drawRect(10, 8, 7, 24);
        p.drawRect(23, 8, 7, 24);
    } else {
        p.drawRect(9, 9, 22, 22);
    }
    return m;
}

QString time_text(Time t) {
    const double a = std::abs(double(t));
    if (a >= kSec)
        return QString::number(double(t) / kSec, 'f', 3) + " s";
    if (a >= kMs)
        return QString::number(double(t) / kMs, 'g', 4) + " ms";
    if (a >= kUs)
        return QString::number(double(t) / kUs, 'g', 4) + QString::fromUtf8(" µs");
    return QString::number(double(t) / kNs, 'g', 4) + " ns";
}

constexpr int kFixedTabs = 3; // schematic, protoboard and PCB; then the contents of subcircuits

} // namespace

MainWindow::MainWindow(const Library &lib) : doc_(lib) {
    canvas_ = new Canvas(doc_);
    board_ = new BoardView(doc_);
    pcb_ = new PcbView(doc_);
    view_ = canvas_;
    auto *centre = new QWidget;
    auto *column = new QVBoxLayout(centre);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    tabs_ = new QTabBar;
    tabs_->addTab("Schematic");
    tabs_->addTab("Protoboard");
    tabs_->addTab("PCB");
    tabs_->setTabsClosable(true);
    for (int i : {0, 1, 2}) // these always stay
        for (auto side : {QTabBar::LeftSide, QTabBar::RightSide})
            tabs_->setTabButton(i, side, nullptr);
    tabs_->setDrawBase(false);
    tabs_->setExpanding(false);
    tabs_->setFocusPolicy(Qt::NoFocus);
    tabs_->hide();
    views_ = new QStackedWidget;
    views_->addWidget(canvas_);
    views_->addWidget(board_);
    views_->addWidget(pcb_);
    column->addWidget(tabs_);
    column->addWidget(views_, 1);
    drawers_ = new Drawers(doc_.store);
    properties_ = new Properties(doc_);
    messages_ = new QListWidget;
    messages_->setWordWrap(true);
    messages_->setFrameShape(QFrame::NoFrame);
    messages_->setSelectionMode(QAbstractItemView::NoSelection);
    auto *page = new QWidget;
    auto *box = new QVBoxLayout(page);
    box->setContentsMargins(6, 4, 6, 4);
    box->addWidget(properties_);
    box->addStretch();
    tools_ = new QTabWidget;
    tools_->setDocumentMode(true);
    tools_->addTab(page, "Properties");
    tools_->addTab(messages_, "Messages");
    space_ = new Workspace(centre, drawers_, "Parts", tools_, "Tools");
    setCentralWidget(space_);

    hint_ = new QLabel;
    place_ = new QLabel;
    statusBar()->addWidget(hint_, 1);
    statusBar()->addPermanentWidget(place_);
    statusBar()->setSizeGripEnabled(false);

    build_menus();
    build_strip();

    connect(&doc_, &Document::state_changed, this, &MainWindow::update_state);
    connect(&doc_, &Document::selection_changed, this, &MainWindow::update_state);
    for (EditView *view : {static_cast<EditView *>(canvas_), static_cast<EditView *>(board_), static_cast<EditView *>(pcb_)}) {
        connect(view, &EditView::hover, hint_, &QLabel::setText);
        connect(view, &EditView::button, this, [this](const QString &ref, bool down) {
            press(QString::fromStdString(doc_.prefix()) + ref, down);
        });
        connect(view, &EditView::knob, this, [this](const QString &local, const QString &param, const QString &value) {
            operate(QString::fromStdString(doc_.prefix()) + local, param, value);
        });
        connect(view, &EditView::edit_requested, this, [this] {
            tools_->setCurrentIndex(0);
            space_->right->open();
            properties_->edit();
        });
        connect(view, &EditView::open_requested, this, [this](const QString &ref) {
            const std::string full = doc_.prefix() + ref.toStdString();
            if (!instrument(full).empty())
                open_window(full);
            else
                doc_.open(full);
        });
        connect(view, &EditView::menu_requested, this, [this](QPoint at) {
            QMenu *menu = sheet_menu();
            menu->setAttribute(Qt::WA_DeleteOnClose);
            menu->popup(at);
        });
        connect(view, &EditView::refused, this, [this](const QString &why) { statusBar()->showMessage(why, 5000); });
    }
    connect(tabs_, &QTabBar::currentChanged, this, [this](int i) {
        if (i < kFixedTabs)
            doc_.set_view(i == 0 ? View::Sheet : i == 1 ? View::Board : View::Pcb);
        else if (i - kFixedTabs < static_cast<int>(doc_.tabs().size()))
            doc_.open(std::string(doc_.tabs()[static_cast<std::size_t>(i - kFixedTabs)]));
        show_view(); // if nothing has changed, the old tab stays
    });
    connect(tabs_, &QTabBar::tabCloseRequested, this, [this](int i) {
        if (i >= kFixedTabs && i - kFixedTabs < static_cast<int>(doc_.tabs().size()))
            doc_.close(std::string(doc_.tabs()[static_cast<std::size_t>(i - kFixedTabs)]));
    }, Qt::QueuedConnection);
    connect(properties_, &Properties::open_contents, this, [this](const QString &ref) {
        doc_.open(doc_.prefix() + ref.toStdString());
    }, Qt::QueuedConnection);
    connect(properties_, &Properties::edit_pins, this, [this](const QString &key) { edit_pins(key.toStdString()); },
            Qt::QueuedConnection);
    connect(&doc_, &Document::view_changed, this, &MainWindow::show_view);
    connect(&doc_, &Document::changed, this, &MainWindow::show_view);
    connect(drawers_, &Drawers::picked, this, [this](const QString &module) {
        if (runner_.active())
            return;
        drawers_->used(module);
        space_->left->close_now();
        view_->place_module(module.toStdString());
        view_->setFocus();
    });
    connect(properties_, &Properties::failed, this, [this](const QString &m) { statusBar()->showMessage(m, 6000); });
    connect(properties_, &Properties::choose_file, this, &MainWindow::load_memory);
    connect(properties_, &Properties::restore_file, this, &MainWindow::restore_memory);
    connect(&poll_, &QTimer::timeout, this, &MainWindow::poll);
    poll_.setInterval(33);

    QSettings s;
    resize(1400, 900);
    restoreGeometry(s.value("window/geometry").toByteArray());
    for (auto [panel, key] : {std::pair{space_->left, "left"}, std::pair{space_->right, "right"}}) {
        panel->set_width(s.value(QString("window/") + key + "_width", 300).toInt());
        panel->set_pinned(s.value(QString("window/") + key + "_pinned", false).toBool());
    }
    Project untitled;
    untitled.name = "Untitled";
    doc_.reset(std::move(untitled));
    update_state();
}

// ---------------------------------------------------------------- menus

void MainWindow::build_menus() {
    using K = QKeySequence;
    Commands &c = commands_;

    // ---- the commands

    c.add({"file.new", "&New project...", {K::New}}, [this] { new_project(); });
    c.add({"file.open", "&Open...", {K::Open}}, [this] {
        if (!keep_changes())
            return;
        const QString f = QFileDialog::getOpenFileName(this, "Open project", QSettings().value("files/folder").toString(),
                                                       "Theseus projects (*.theseus)");
        if (!f.isEmpty())
            open(f);
    });
    save_ = c.add({"file.save", "&Save", {K::Save}}, [this] { save(); });
    c.add({"file.save_as", "Save &as...", {K::SaveAs}}, [this] { save_as("Save project as", "Save"); });
    c.add({"file.export_image", "&Export image..."}, [this] { export_image(); });
    c.add({"file.export_build_sheet", "&Build sheet..."}, [this] { export_build_sheet(); });
    c.add({"file.export_fabrication", "&Fabrication files...", {}, kOnPcb}, [this] { export_fabrication(); });
    c.add({"file.export_copper", "&Copper to print and etch (.pdf)...", {}, kOnPcb}, [this] { export_copper(); });
    c.add({"file.export_kicad", "Board for &KiCad...", {}, kOnPcb}, [this] { export_kicad(); });
    c.add({"file.export_dsn", "Board for an outside &router (.dsn)...", {}, kOnPcb}, [this] { export_dsn(); });
    c.add({"file.export", "Export for this &view...", {K("Ctrl+E")}}, [this] {
        if (doc_.view() == View::Pcb)
            export_fabrication();
        else if (doc_.view() == View::Board)
            export_build_sheet();
        else
            export_image();
    });
    c.add({"file.quit", "&Quit", {K("Ctrl+Q")}}, [this] { close(); });

    undo_ = c.add({"edit.undo", "&Undo", {K::Undo}}, [this] { doc_.undo(); });
    redo_ = c.add({"edit.redo", "&Redo", {K("Ctrl+Shift+Z"), K("Ctrl+Y")}}, [this] { doc_.redo(); });
    c.add({"edit.cut", "Cu&t", {K::Cut}, kEverywhere, kStill | kSelection}, [this] {
        doc_.copy_selected();
        doc_.remove_selected();
    });
    c.add({"edit.copy", "&Copy", {K::Copy}, kEverywhere, kSelection}, [this] { doc_.copy_selected(); });
    c.add({"edit.paste", "&Paste", {K::Paste}, kEverywhere, kStill}, [this] { view_->paste(); });
    c.add({"edit.duplicate", "&Duplicate", {K("Ctrl+D")}, kEverywhere, kStill | kSelection}, [this] { view_->duplicate(); });
    c.add({"edit.delete", "D&elete", {K::Delete}, kEverywhere, kStill | kSelection}, [this] {
        const bool some = !doc_.selection().empty(), undo = doc_.can_undo();
        const auto before = doc_.parts().size();
        doc_.remove_selected();
        if (some && undo == doc_.can_undo() && doc_.parts().size() == before && !doc_.path().empty())
            statusBar()->showMessage("Pins are taken away with Pins... in the properties of the subcircuit", 5000);
    });
    c.add({"edit.select_all", "Select &all", {K::SelectAll}}, [this] { doc_.select(view_->everything()); });
    c.add({"edit.move", "&Move", {K("M")}, kEverywhere, kStill | kSelection}, [this] { view_->start_move(); });
    c.add({"edit.rotate", "R&otate", {K("R")}, kEverywhere, kStill}, [this] { view_->transform(false); });
    c.add({"edit.mirror", "M&irror", {K("X")}, kEverywhere, kStill}, [this] { view_->transform(true); });
    c.add({"edit.properties", "Properties", {K("E")}, kEverywhere, kStill | kSelection}, [this] {
        tools_->setCurrentIndex(0);
        space_->right->open();
        properties_->edit();
    });
    c.add({"edit.cancel", "Cancel", {K("Esc")}}, [this] { view_->cancel(); });
    c.add({"edit.find", "&Find part...", {K::Find}}, [this] {
        QStringList refs;
        for (const Part *p : doc_.parts())
            if (!p->ref.starts_with("#") && !refs.contains(QString::fromStdString(p->ref)))
                refs << QString::fromStdString(p->ref);
        std::sort(refs.begin(), refs.end(), [](const QString &a, const QString &b) {
            return QString::compare(a, b, Qt::CaseInsensitive) < 0;
        });
        bool ok = false;
        const QString ref = QInputDialog::getItem(this, "Find part", "Reference", refs, 0, true, &ok).trimmed();
        if (!ok || ref.isEmpty())
            return;
        Selection sel;
        const auto parts = doc_.parts();
        for (std::size_t i = 0; i < parts.size(); i++)
            if (QString::fromStdString(parts[i]->ref).compare(ref, Qt::CaseInsensitive) == 0)
                sel.insert({ItemId::Part, int(i)});
        if (sel.empty()) {
            statusBar()->showMessage("No part " + ref + " in this view", 5000);
            return;
        }
        doc_.select(sel);
        view_->fit_selection();
    });

    show_sheet_ = c.add_toggle({"view.sheet", "&Schematic", {K("Ctrl+1")}}, [this](bool) { doc_.set_view(View::Sheet); });
    show_board_ = c.add_toggle({"view.board", "Proto&board", {K("Ctrl+2")}}, [this](bool) {
        if (doc_.project().has_board)
            doc_.set_view(View::Board);
        else
            doc_.add_board();
    });
    show_pcb_ = c.add_toggle({"view.pcb", "Printed &circuit board", {K("Ctrl+3")}}, [this](bool) {
        if (doc_.project().has_pcb)
            doc_.set_view(View::Pcb);
        else
            doc_.add_pcb();
    });
    c.add({"view.reload_symbols", "Re&load symbols", {K("Ctrl+Shift+L")}}, [this] {
        if (runner_.active())
            return;
        doc_.reload_symbols();
        statusBar()->showMessage("Symbols read again from the modules", 4000);
    });
    c.add({"view.fit", "Zoom to &fit", {K("Home")}}, [this] { view_->fit(); });
    c.add({"view.fit_selection", "Zoom to the &selection", {K("Shift+Home")}}, [this] { view_->fit_selection(); });
    c.add_toggle({"view.grid", "&Grid", {K("G")}}, [this](bool on) {
        QSettings().setValue("view/grid", on);
        for (EditView *v : {static_cast<EditView *>(canvas_), static_cast<EditView *>(board_), static_cast<EditView *>(pcb_)})
            v->set_grid(on);
    });
    {
        const bool on = QSettings().value("view/grid", true).toBool();
        c["view.grid"]->setChecked(on);
        for (EditView *v : {static_cast<EditView *>(canvas_), static_cast<EditView *>(board_), static_cast<EditView *>(pcb_)})
            v->set_grid(on);
    }
    c.add({"view.zoom_in", "Zoom &in", {K::ZoomIn, K("Ctrl++"), K("Ctrl+="), K("F1")}}, [this] { view_->zoom(1.25); });
    c.add({"view.zoom_out", "Zoom &out", {K::ZoomOut, K("Ctrl+-"), K("F2")}}, [this] { view_->zoom(0.8); });
    levels_ = c.add_toggle({"view.levels", "Colour wires by &level"}, [this](bool on) {
        QSettings().setValue("view/levels", on);
        if (!on)
            view_->set_levels({});
    });
    levels_->setChecked(QSettings().value("view/levels", false).toBool());
    levels_->setToolTip("While a simulation runs");
    missing_ = c.add_toggle({"view.missing", "Show &missing connections"}, [this](bool on) {
        QSettings().setValue("view/missing", on);
        board_->show_missing(on);
        pcb_->show_missing(on);
    });
    missing_->setChecked(QSettings().value("view/missing", true).toBool());
    board_->show_missing(missing_->isChecked());
    pcb_->show_missing(missing_->isChecked());
    c.add({"tools.wires_to_cut", "&Wires to cut...", {}, kOnBoard}, [this] { WireList(doc_.board(), this).exec(); });
    c.add({"view.parts", "&Parts", {K("F3")}}, [this] { space_->left->set_pinned(!space_->left->pinned()); });
    c.add({"view.tools", "&Tools", {K("F4")}}, [this] { space_->right->set_pinned(!space_->right->pinned()); });
    c.add({"view.control_panel", "&Control panel", {K("F6")}}, [this] {
        ControlPanel *p = control_panel();
        if (const QString key = project_key(); !key.isEmpty())
            QSettings().remove("panels/" + key);
        p->show();
        p->raise();
        p->activateWindow();
    });

    c.add({"place.part", "&Part...", {K("A")}, kNotOnPcb, kStill}, [this] {
        space_->left->open();
        drawers_->focus_search();
    });
    c.add({"place.wire", "&Wire", {K("W")}, kNotOnPcb, kStill}, [this] { view_->draw_wire(); });
    c.add({"place.flat_wire", "&Flat wire", {K("Shift+W")}, kOnBoard, kStill}, [this] { board_->begin_wire(true); });
    c.add({"place.flip_corner", "Flip wire &corner", {K("/")}, kEverywhere, kStill}, [this] { view_->flip_corner(); });
    c.add({"place.label", "&Label", {K("L")}, kOnSheet, kStill}, [this] { canvas_->set_tool(Canvas::AddLabel); });
    c.add({"place.no_connect", "Pin left &open", {K("Q")}, kOnSheet, kStill}, [this] { canvas_->set_tool(Canvas::AddNoConnect); });
    c.add({"place.subcircuit", "New &subcircuit...", {}, kNotOnPcb, kStill}, [this] { new_subcircuit(); });
    c.add({"place.text", "&Text", {K("T")}, kEverywhere, kStill}, [this] { view_->add_note(); });
    c.add({"place.plot", "Pl&ot", {}, kOnSheet, kStill}, [this] { canvas_->add_plot(); });
    c.add({"place.via", "Vi&a", {K("D")}, kOnPcb, kStill}, [this] { pcb_->place_via(); });
    c.add({"place.hole", "Mounting &hole", {K("H")}, kOnPcb, kStill}, [this] { pcb_->place_hole(); });
    c.add({"place.next_part", "&Next part of the schematic", {K("N")}, kOnBoard, kStill | kSheetAndBoard}, [this] {
        if (!board_->place_next())
            statusBar()->showMessage("Every part of the schematic is on the board", 5000);
    });
    c.add({"place.rest", "Place the &rest for me", {}, kOnBoard, kStill | kSheetAndBoard}, [this] { board_->place_rest(); });
    c.add({"place.wire_rest", "Wire the r&est for me", {}, kOnBoard, kStill | kSheetAndBoard}, [this] { board_->wire_rest(); });
    c.add({"place.vcc", "&VCC", {K("P")}, kNotOnPcb, kStill}, [this] { view_->place_module("vcc"); });
    c.add({"place.gnd", "&GND", {K("Shift+P")}, kNotOnPcb, kStill}, [this] { view_->place_module("gnd"); });

    c.add({"place.track", "&Track", {K("W")}, kOnPcb, kStill}, [this] { pcb_->draw_wire(); });
    c.add({"place.other_side", "Other &side", {K("V")}, kOnPcb, kStill}, [this] { pcb_->switch_layer(); });
    c.add({"place.finish_here", "&End here", {K("Return"), K("Enter")}, kEverywhere, kStill, true},
          [this] { view_->finish_here(); });
    c.add({"place.take_back", "Take &back the last segment", {K("Backspace")}, kEverywhere, kStill, true},
          [this] { view_->take_back(); });
    c.add({"place.finish_track", "&Finish the track to its pad", {K("End")}, kOnPcb, kStill, true},
          [this] { pcb_->finish_track(); });
    c.add({"place.front", "To the &front", {K("PgUp")}, kOnPcb, kStill, true}, [this] { pcb_->set_side(Front); });
    c.add({"place.back", "To the bac&k", {K("PgDown")}, kOnPcb, kStill, true}, [this] { pcb_->set_side(Back); });
    c.add({"place.narrower", "&Narrower track", {K(",")}, kOnPcb, kStill, true}, [this] { pcb_->step_width(-1); });
    c.add({"place.wider", "Wi&der track", {K(".")}, kOnPcb, kStill, true}, [this] { pcb_->step_width(1); });
    c.add({"edit.select_net", "Select the &net", {K("U")}}, [this] { view_->select_net(); });
    c.add({"board.net_classes", "Net &classes...", {}, kOnPcb, kStill}, [this] { pcb_->edit_classes(); });
    c.add({"route.update", "&Update from the schematic", {}, kOnPcb, kStill}, [this] { pcb_->update_from_sheet(); });
    c.add({"route.fit_outline", "&Fit the board to the parts", {}, kOnPcb, kStill}, [this] { pcb_->fit_outline(); });
    c.add({"edit.lock", "&Lock or unlock the parts", {K("Ctrl+L")}, kOnPcb, kStill}, [this] { pcb_->lock_parts(); });
    c.add({"route.arrange", "&Arrange the parts", {}, kOnPcb, kStill}, [this] { pcb_->arrange(); });
    c.add({"route.missing", "&Route the missing connections", {K("Ctrl+R")}, kOnPcb, kStill}, [this] { pcb_->autoroute(); });
    c.add({"route.again_and_move", "Route all again and &move parts", {K("Ctrl+Shift+R")}, kOnPcb, kStill}, [this] { pcb_->route_and_move(); });
    c.add({"route.time", "Router &time...", {}, kOnPcb, kStill}, [this] { pcb_->edit_route_time(); });
    c.add({"route.tidy", "Tid&y the tracks", {}, kOnPcb, kStill}, [this] { pcb_->tidy(); });
    c.add({"file.import_ses", "Take the routes of an outside router (.ses)...", {}, kOnPcb, kStill}, [this] { import_ses(); });
    c.add({"route.remove_all", "Remove all &tracks and vias", {}, kOnPcb, kStill}, [this] { pcb_->unroute(); });
    c.add({"place.plane", "Add a copper &plane...", {}, kOnPcb, kStill}, [this] { pcb_->add_zone(); });
    c.add({"board.remove_planes", "Remove the copper planes", {}, kOnPcb, kStill}, [this] { pcb_->remove_zones(); });
    for (const auto &[name, title, member] : {std::tuple{"board.rounded", "R&ound corners", &Pcb::rounded},
                                               {"board.teardrops", "Tear&drops", &Pcb::teardrops},
                                               {"board.names", "Names of the parts on the silkscreen", &Pcb::names}})
        c.add_toggle({name, title, {}, kOnPcb, kStill}, [this, member](bool) {
            Pcb b = doc_.pcb();
            b.*member = !(b.*member);
            doc_.commit(std::move(b), doc_.selection());
        });
    c.add({"board.settings", "&Board settings...", {}, kOnPcb, kStill}, [this] {
        doc_.select({});
        tools_->setCurrentIndex(0);
        space_->right->open();
        properties_->edit();
    });

    run_ = c.add({"simulate.run", "&Run", {K("F5")}}, [this] {
        if (runner_.active() && !runner_.paused()) {
            runner_.set_paused(true);
            for (auto &[ref, w] : recorders_)
                w->set_paused(true);
            update_state();
        } else {
            run();
        }
    });
    stop_ = c.add({"simulate.stop", "&Stop", {K("Shift+F5")}}, [this] { stop(); });
    restart_ = c.add({"simulate.restart", "Power off and &on", {K("Ctrl+F5")}}, [this] {
        stop();
        run();
    });
    c.add({"tools.programs", "&Programs..."}, [this] {
        ProgramsDialog d(doc_.project().builds, doc_.project().folder(), this);
        connect(&d, &ProgramsDialog::make, this, [this, &d] {
            doc_.set_builds(d.result());
            try {
                make_programs(true);
                d.report("Made.");
            } catch (const std::exception &e) {
                d.report(QString::fromUtf8(e.what()));
            }
        });
        if (d.exec() == QDialog::Accepted)
            doc_.set_builds(d.result());
    });
    c.add({"tools.check", "&Check design", {K("F8")}}, [this] { check(); });
    c.add({"simulate.plots", "&Compute the plots", {K("F9")}, kOnSheet, kStill}, [this] {
        if (doc_.sheet().plots.empty()) {
            statusBar()->showMessage("This sheet has no plots. Place > Plot adds one", 5000);
            return;
        }
        const Selection &sel = doc_.selection();
        const bool chosen = std::any_of(sel.begin(), sel.end(), [](const ItemId &i) { return i.kind == ItemId::Plot; });
        const int failed = doc_.compute_plots(chosen);
        statusBar()->showMessage(failed == 0 ? QString("Computed")
                                 : failed == 1 ? QString("A plot could not be computed: it says why")
                                               : QString::number(failed) + " plots could not be computed: they say why",
                                 5000);
    });

    c.add({"help.keys", "&Keys and mouse", {K("Shift+F1")}}, [this] { show_keys(); });
    c.add({"help.about", "&About Theseus"}, [this] {
        show_about(this, "Theseus",
                   "<p>Designs and simulates electronic circuits at the level of real pins and delays.</p>"
                   "<p>GNU AGPL, version 3 or later. Symbols from the KiCad libraries (CC BY-SA 4.0); "
                   "see THIRD_PARTY.md.</p>");
    });

    for (const auto &[name, title, layers, jumpers] :
         {std::tuple{"board.two_layers", "&Two layers", 2, true}, {"board.one_layer", "&One layer, with wire jumpers", 1, true},
          {"board.one_layer_no_jumpers", "One layer, &without jumpers", 1, false}}) {
        c.add_toggle({name, title, {}, kOnPcb, kStill}, [this, layers, jumpers](bool) {
            Pcb b = doc_.pcb();
            set_layers(b, doc_.store, layers, jumpers);
            doc_.commit(std::move(b), {});
        });
    }
    c.add({"tools.make_programs", "&Make the programs", {K("F7")}}, [this] {
        try {
            make_programs(false);
            statusBar()->showMessage("The programs are made", 4000);
        } catch (const std::exception &e) {
            complain(QString::fromUtf8(e.what()));
        }
    });
    c.add({"tools.symbol_editor", "&Symbol editor"}, [this] {
        if (!QProcess::startDetached(QCoreApplication::applicationDirPath() + "/theseus-symbols", {}))
            complain("The symbol editor theseus-symbols is not next to this program");
    });
    if (desktop_menu::available()) {
        c.add_toggle({"help.desktop_menu", "Theseus in the &menu of the desktop"}, [this](bool on) {
            const QString wrong = on ? desktop_menu::add() : desktop_menu::remove();
            if (!wrong.isEmpty())
                complain(wrong);
            else
                statusBar()->showMessage(on ? "Theseus is in the menu of the desktop, for the programs of this folder"
                                            : "Theseus is no longer in the menu of the desktop", 5000);
            commands_["help.desktop_menu"]->setChecked(desktop_menu::present());
        })->setChecked(desktop_menu::present());
    }
    c.add({"help.manual", "&Manual"}, [this] {
        const QDir here(QCoreApplication::applicationDirPath());
        for (const QString &f : {here.filePath("docs/manual.md"), here.filePath("../docs/manual.md"),
                                 here.filePath("../share/doc/theseus/manual.md")})
            if (QFileInfo::exists(f)) {
                QDesktopServices::openUrl(QUrl::fromLocalFile(QFileInfo(f).canonicalFilePath()));
                return;
            }
        complain("The manual docs/manual.md is not found next to this program");
    });

    c.add({"edit.select_track", "Select the &track", {}, kOnPcb}, [this] { pcb_->select_tracks(); });
    c.add({"route.track_again", "Route the track &again", {}, kOnPcb, kStill}, [this] { pcb_->reroute(PcbView::Tracks); });
    c.add({"route.net_again", "Route the &net again", {}, kOnPcb, kStill}, [this] { pcb_->reroute(PcbView::Nets); });
    c.add({"route.remove_track", "Remove the trac&k", {}, kOnPcb, kStill}, [this] { pcb_->remove_tracks(PcbView::Tracks); });
    c.add({"route.remove_net_tracks", "Remove the tracks of the n&et", {}, kOnPcb, kStill},
          [this] { pcb_->remove_tracks(PcbView::Nets); });

    // ---- the menus. A command that does not belong to the view is hidden, and so are separators that come together.

    QMenu *file = menuBar()->addMenu("&File");
    c.fill(file, {"file.new", "file.open"});
    recent_ = file->addMenu("Open &recent");
    connect(recent_, &QMenu::aboutToShow, this, &MainWindow::fill_recent);
    c.fill(file, {"-", "file.save", "file.save_as", "-"});
    QMenu *exports = file->addMenu("&Export");
    c.fill(exports, {"file.export", "-", "file.export_image", "file.export_build_sheet", "file.export_fabrication", "file.export_copper",
                     "file.export_kicad", "file.export_dsn"});
    QMenu *imports = file->addMenu("&Import");
    c.limit(imports->menuAction(), kOnPcb);
    c.fill(imports, {"file.import_ses"});
    c.fill(file, {"-", "file.quit"});

    QMenu *edit = menuBar()->addMenu("&Edit");
    c.fill(edit, {"edit.undo", "edit.redo", "-", "edit.cut", "edit.copy", "edit.paste", "edit.duplicate", "edit.delete",
                  "-", "edit.select_all", "edit.select_net", "edit.find", "-", "edit.move", "edit.rotate", "edit.mirror",
                  "edit.lock", "-", "edit.properties", "-", "edit.cancel"});

    QMenu *view = menuBar()->addMenu("&View");
    c.fill(view, {"view.sheet", "view.board", "view.pcb", "-", "view.fit", "view.fit_selection", "view.zoom_in",
                  "view.zoom_out", "view.grid", "-", "view.levels", "view.missing", "-"});
    QMenu *panels = view->addMenu("&Panels");
    c.fill(panels, {"view.parts", "view.tools", "view.control_panel"});
    instrument_menu_ = view->addMenu("&Instruments");
    connect(instrument_menu_, &QMenu::aboutToShow, this, [this] {
        instrument_menu_->clear();
        std::set<std::string> refs;
        for (const Instance &x : doc_.everything())
            if (!instrument(x.ref).empty())
                refs.insert(x.ref);
        for (const std::string &r : refs)
            instrument_menu_->addAction(QString::fromStdString(r), this, [this, r] { open_window(r); });
        if (refs.empty())
            instrument_menu_->addAction("The sheet has no instrument with a window")->setEnabled(false);
    });
    c.fill(view, {"-", "view.reload_symbols"});

    QMenu *place = menuBar()->addMenu("&Place");
    c.fill(place, {"place.part", "place.next_part", "place.wire", "place.track", "place.flat_wire", "place.label",
                   "place.vcc", "place.gnd", "place.no_connect", "place.via", "place.hole", "place.text", "place.plot", "place.plane", "place.subcircuit", "-"});
    QMenu *boards = place->addMenu("Proto&board");
    boards_ = boards->menuAction();
    c.limit(boards_, kOnBoard);
    for (const auto &[name, text] : kBoardPresets) {
        boards->addAction(QString::fromStdString(text), this, [this, name] {
            board_->place_board(name);
            board_->setFocus();
        });
        if (name == "bb-105")
            boards->addSeparator();
    }
    boards->addSeparator();
    QAction *standing = boards->addAction("New boards stand upright", this, [](bool on) { set_vertical_boards(on); });
    standing->setCheckable(true);
    connect(boards, &QMenu::aboutToShow, standing, [standing] { standing->setChecked(vertical_boards()); });
    c.fill(place, {"place.rest", "place.wire_rest", "-"});
    // What is done while drawing a wire or a track.
    QMenu *drawing = place->addMenu("While &drawing");
    c.fill(drawing, {"place.finish_here", "place.finish_track", "place.take_back", "-", "place.flip_corner",
                     "place.other_side", "place.front", "place.back", "-", "place.narrower", "place.wider"});
    for (EditView *v : {static_cast<EditView *>(canvas_), static_cast<EditView *>(board_), static_cast<EditView *>(pcb_)})
        v->addActions(c.view_actions());

    QMenu *route = menuBar()->addMenu("&Route");
    c.limit(route->menuAction(), kOnPcb);
    c.fill(route, {"route.missing", "route.again_and_move", "route.time", "-", "route.tidy", "route.remove_all", "-",
                   "route.arrange", "route.fit_outline", "route.update"});

    QMenu *pcb = menuBar()->addMenu("&Board");
    c.limit(pcb->menuAction(), kOnPcb);
    c.fill(pcb, {"board.settings", "-", "board.two_layers", "board.one_layer", "board.one_layer_no_jumpers", "-",
                 "board.net_classes", "-", "board.rounded", "board.teardrops", "board.names", "-", "board.remove_planes"});
    connect(pcb, &QMenu::aboutToShow, this, [this] {
        const bool has = doc_.project().has_pcb;
        const Pcb &b = doc_.pcb();
        commands_["board.rounded"]->setChecked(has && b.rounded);
        commands_["board.teardrops"]->setChecked(has && b.teardrops);
        commands_["board.names"]->setChecked(has && b.names);
        commands_["board.two_layers"]->setChecked(has && !b.single());
        commands_["board.one_layer"]->setChecked(has && b.single() && b.jumpers);
        commands_["board.one_layer_no_jumpers"]->setChecked(has && b.single() && !b.jumpers);
    });

    QMenu *simulate = menuBar()->addMenu("&Simulate");
    c.fill(simulate, {"simulate.run", "simulate.stop", "simulate.restart", "-", "simulate.plots", "-"});
    QMenu *speed = simulate->addMenu("Speed &limit");
    auto *group = new QActionGroup(this);
    for (double x : {0.01, 0.1, 0.25, 0.5, 1.0, 2.0, 0.0}) {
        QAction *a = speed->addAction(x > 0 ? QString::number(x) + "x" : "None");
        a->setCheckable(true);
        group->addAction(a);
        connect(speed, &QMenu::aboutToShow, a, [this, a, x] { a->setChecked(x == doc_.project().speed); });
        connect(a, &QAction::triggered, this, [this, x] {
            doc_.set_speed(x);
            runner_.set_speed(x);
        });
    }
    QMenu *debuggers = simulate->addMenu("&Debugger");
    connect(debuggers, &QMenu::aboutToShow, this, [this, debuggers] {
        debuggers->clear();
        for (const std::string &ref : runner_.cpus())
            debuggers->addAction(QString::fromStdString(ref), this, [this, ref] {
                DebuggerWindow *w = debugger(ref);
                w->show();
                w->raise();
            });
        if (debuggers->isEmpty())
            debuggers->addAction(runner_.active() ? "No chip of this circuit has a debugger" : "Run the circuit first")
                ->setEnabled(false);
    });

    QMenu *tools = menuBar()->addMenu("&Tools");
    c.fill(tools, {"tools.check", "tools.programs", "tools.make_programs", "-", "tools.wires_to_cut", "-",
                   "tools.symbol_editor"});

    QMenu *preferences = menuBar()->addMenu("P&references");
    QMenu *colours = preferences->addMenu("&Colours");
    connect(colours, &QMenu::aboutToShow, this, [this, colours] {
        colours->clear();
        const QString now = QSettings().value("view/theme", "dark").toString();
        for (const QString &name : Theme::available()) {
            QAction *a = colours->addAction(name, this, [this, name] { apply_theme(name); });
            a->setCheckable(true);
            a->setChecked(name == now);
        }
        colours->addSeparator();
        colours->addAction("Edit these colours...", this, [this, now] {
            try {
                QDesktopServices::openUrl(QUrl::fromLocalFile(Theme::editable_file(now)));
            } catch (const std::exception &e) {
                complain(QString::fromUtf8(e.what()));
            }
        });
        colours->addAction("Read the file again", this, [this, now] { apply_theme(now); });
        colours->addAction("Open the colours folder", this, [] {
            QDir().mkpath(Theme::user_folder());
            QDesktopServices::openUrl(QUrl::fromLocalFile(Theme::user_folder()));
        });
    });

    QMenu *help = menuBar()->addMenu("&Help");
    c.fill(help, {"help.keys", "help.manual", "-"});
    if (desktop_menu::available()) {
        c.fill(help, {"help.desktop_menu", "-"});
        // The entry may have been made or taken away by another copy of Theseus since.
        connect(help, &QMenu::aboutToShow, this, [this] { commands_["help.desktop_menu"]->setChecked(desktop_menu::present()); });
    }
    c.fill(help, {"help.about"});
}

void MainWindow::show_keys() {
    QDialog box(this);
    box.setWindowTitle("Keys and mouse");
    auto *text = new QTextBrowser;
    text->setHtml("<h3>Mouse</h3><table cellpadding=2>"
                  "<tr><td><b>Left or right edge</b></td><td>Rest the mouse there to open parts or tools</td></tr>"
                  "<tr><td><b>Wheel</b></td><td>Zoom</td></tr>"
                  "<tr><td><b>Middle or right button</b></td><td>Drag to pan</td></tr>"
                  "<tr><td><b>Click an open pin</b></td><td>Starts a wire</td></tr>"
                  "<tr><td><b>Drag a part</b></td><td>Wires follow; with Alt, a copy</td></tr>"
                  "<tr><td><b>Right click</b></td><td>Menu of what is there; while drawing, of the drawing</td></tr>"
                  "<tr><td><b>Double click</b></td><td>Properties of a part, the contents of a subcircuit; while "
                  "drawing, ends here; while running, opens an instrument</td></tr>"
                  "<tr><td><b>While running</b></td><td>Click push buttons on the sheet to press them</td></tr>"
                  "<tr><td><b>On a protoboard</b></td><td>Click a free hole to start a wire, drag the end of a wire or "
                  "lead to another hole. On flat wires Shift+click makes corners, dragging the middle moves them aside, "
                  "and 0 to 9 are their colours</td></tr>"
                  "<tr><td><b>On a printed circuit board</b></td><td>Drag the edge of the board to size it</td></tr>"
                  "<tr><td><b>Scope and analyzer</b></td><td>Space runs or stops, S records once, the wheel changes the "
                  "time or zooms, left and right click set cursors A and B; on the analyzer Shift+click sets B, and "
                  "right click opens the menu of a trace</td></tr>"
                  "</table><h3>Keys</h3>" +
                  commands_.keys_html());
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    connect(buttons, &QDialogButtonBox::rejected, &box, &QDialog::reject);
    auto *column = new QVBoxLayout(&box);
    column->addWidget(text);
    column->addWidget(buttons);
    box.resize(780, 720);
    box.exec();
}

void MainWindow::build_strip() {
    auto *strip = new QWidget;
    auto *row = new QHBoxLayout(strip);
    row->setContentsMargins(0, 0, 8, 0);
    row->setSpacing(2);
    speed_label_ = new QLabel;
    speed_label_->setMinimumWidth(170);
    speed_label_->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
    speed_label_->setToolTip("Simulated time, and speed compared with the real circuit");
    run_button_ = new QToolButton;
    stop_button_ = new QToolButton;
    for (QToolButton *b : {run_button_, stop_button_})
        b->setAutoRaise(true);
    run_button_->setToolTip("Run or pause (F5)");
    stop_button_->setToolTip("Stop (Shift+F5)");
    connect(run_button_, &QToolButton::clicked, run_, &QAction::trigger);
    connect(stop_button_, &QToolButton::clicked, stop_, &QAction::trigger);
    row->addWidget(speed_label_);
    row->addWidget(run_button_);
    row->addWidget(stop_button_);
    menuBar()->setCornerWidget(strip);
}

void MainWindow::apply_theme(const QString &name) {
    try {
        Theme::load(name).apply();
        QSettings().setValue("view/theme", name);
        update_state();
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
    }
}

void MainWindow::show_view() {
    view_ = doc_.view() == View::Board ? static_cast<EditView *>(board_)
            : doc_.view() == View::Pcb ? static_cast<EditView *>(pcb_)
                                       : canvas_;
    if (views_->currentWidget() != view_) {
        canvas_->stop();
        board_->stop();
        pcb_->stop();
        views_->setCurrentWidget(view_);
        view_->setFocus();
    }
    const QSignalBlocker quiet(tabs_);
    const auto &open = doc_.tabs();
    while (tabs_->count() - kFixedTabs > static_cast<int>(open.size()))
        tabs_->removeTab(tabs_->count() - 1);
    int current = doc_.view() == View::Board ? 1 : doc_.view() == View::Pcb ? 2 : 0;
    for (int i = 0; i < static_cast<int>(open.size()); i++) {
        const std::string &path = open[static_cast<std::size_t>(i)];
        const QString text = QString::fromStdString(path);
        if (i + kFixedTabs == tabs_->count())
            tabs_->addTab(text);
        else if (tabs_->tabText(i + kFixedTabs) != text)
            tabs_->setTabText(i + kFixedTabs, text);
        const Part *p = doc_.find(path);
        const ModuleInfo *m = p ? doc_.store.module(p->module) : nullptr;
        tabs_->setTabToolTip(i + kFixedTabs, m ? QString::fromStdString(m->title) : QString());
        if (path == doc_.path())
            current = i + kFixedTabs;
    }
    tabs_->setCurrentIndex(current);
}

void MainWindow::new_subcircuit() {
    PinsDialog d(PinsDialog::unnamed(), nullptr, this);
    d.setWindowTitle("New subcircuit");
    if (d.exec() != QDialog::Accepted)
        return;
    view_->place_module("sub:" + doc_.add_inside(d.result()));
    view_->setFocus();
}

void MainWindow::edit_pins(const std::string &key) {
    const auto it = doc_.project().insides.find(key);
    if (runner_.active() || it == doc_.project().insides.end())
        return;
    const ModuleInfo *base = doc_.store.module(it->second.base);
    PinsDialog d(it->second, base, this);
    if (d.exec() != QDialog::Accepted)
        return;
    try {
        doc_.set_pins(key, d.result());
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
    }
}

void MainWindow::update_state() {
    const bool running = runner_.active(), paused = runner_.paused();
    setWindowTitle(QString::fromStdString(doc_.project().name) + "[*] - Theseus");
    setWindowModified(doc_.modified());
    const Project &project = doc_.project();
    const bool board = doc_.view() == View::Board, pcb = doc_.view() == View::Pcb, sheet = !board && !pcb;
    const bool both = project.has_sheet && project.has_board;
    const View root = doc_.root();
    const bool main = doc_.path().empty();
    commands_.update({doc_.view(), running, !doc_.selection().empty(), both});
    undo_->setEnabled(!running && doc_.can_undo());
    redo_->setEnabled(!running && doc_.can_redo());
    missing_->setVisible(both || project.has_pcb);
    // While it runs, only the view that runs can be shown, and the contents of its subcircuits.
    show_sheet_->setChecked(sheet && main);
    show_sheet_->setEnabled(project.has_sheet && (!running || root == View::Sheet));
    show_board_->setChecked(board);
    show_board_->setEnabled(!running || root == View::Board);
    show_board_->setText(project.has_board ? "Proto&board" : "Build on a proto&board");
    show_pcb_->setChecked(pcb);
    show_pcb_->setEnabled(project.has_sheet && (!running || root == View::Pcb));
    show_pcb_->setText(project.has_pcb ? "Printed &circuit board" : "Make a printed &circuit board");
    {
        const QSignalBlocker quiet(tabs_);
        tabs_->setTabVisible(0, project.has_sheet);
        tabs_->setTabVisible(1, project.has_board);
        tabs_->setTabVisible(2, project.has_pcb);
        tabs_->setTabEnabled(0, !running || root == View::Sheet);
        tabs_->setTabEnabled(1, !running || root == View::Board);
        tabs_->setTabEnabled(2, !running || root == View::Pcb);
    }
    tabs_->setVisible(project.has_sheet + project.has_board + project.has_pcb > 1 || !doc_.tabs().empty());

    run_->setText(running && !paused ? "&Pause" : running ? "&Continue" : "&Run");
    stop_->setEnabled(running);
    restart_->setEnabled(running);

    const Theme &t = Theme::current();
    run_button_->setIcon(running && !paused ? icon(Shape::Pause, t["text"]) : icon(Shape::Play, t["wire"]));
    stop_button_->setIcon(icon(Shape::Stop, running ? t["error"] : t["text_dim"]));
    stop_button_->setEnabled(running);
    if (!running)
        speed_label_->clear();
    else if (paused)
        speed_label_->setText("Paused");
}

// ---------------------------------------------------------------- files

void MainWindow::complain(const QString &text) { QMessageBox::warning(this, "Theseus", text); }

bool MainWindow::keep_changes() {
    if (!doc_.modified())
        return true;
    const auto answer = QMessageBox::question(this, "Theseus",
                                              "Save the changes to '" + QString::fromStdString(doc_.project().name) + "'?",
                                              QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
    return answer == QMessageBox::Discard || (answer == QMessageBox::Save && save());
}

bool MainWindow::open(const QString &file) {
    stop();
    try {
        Project p;
        p.load(file.toStdString());
        doc_.reset(std::move(p));
        close_windows();
        messages_->clear();
        canvas_->fit();
        board_->fit();
        remember(file);
        return true;
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
        return false;
    }
}

bool MainWindow::start() {
    while (true) {
        QDialog d(this);
        d.setWindowTitle("Theseus");
        auto *layout = new QVBoxLayout(&d);
        layout->addWidget(new QLabel("Every circuit lives in a project folder, which also holds its memories and programs."));
        auto *recent = new QListWidget;
        for (const QString &f : recent_projects())
            recent->addItem(f);
        if (recent->count()) {
            layout->addWidget(new QLabel("Recent projects:"));
            layout->addWidget(recent);
            recent->setCurrentRow(0);
        } else {
            recent->hide();
        }
        auto *buttons = new QDialogButtonBox;
        QPushButton *create = buttons->addButton("&New project...", QDialogButtonBox::ActionRole);
        QPushButton *browse = buttons->addButton("Open &other...", QDialogButtonBox::ActionRole);
        QPushButton *chosen = recent->count() ? buttons->addButton("&Open", QDialogButtonBox::AcceptRole) : nullptr;
        buttons->addButton("&Quit", QDialogButtonBox::RejectRole);
        layout->addWidget(buttons);
        enum { Quit, New, Browse, Recent } what = Quit;
        connect(create, &QPushButton::clicked, &d, [&] { what = New, d.accept(); });
        connect(browse, &QPushButton::clicked, &d, [&] { what = Browse, d.accept(); });
        if (chosen)
            connect(chosen, &QPushButton::clicked, &d, [&] { what = Recent, d.accept(); });
        connect(recent, &QListWidget::itemActivated, &d, [&] { what = Recent, d.accept(); });
        connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
        if (d.exec() != QDialog::Accepted || what == Quit)
            return false;
        if (what == New && new_project())
            return true;
        if (what == Recent && recent->currentItem() && open(recent->currentItem()->text()))
            return true;
        if (what == Browse) {
            const QString f = QFileDialog::getOpenFileName(this, "Open project", QSettings().value("files/folder").toString(),
                                                           "Theseus projects (*.theseus)");
            if (!f.isEmpty() && open(f))
                return true;
        }
    }
}

bool MainWindow::save() {
    if (doc_.project().file.empty())
        return save_as("Save project", "Save");
    try {
        doc_.saved(doc_.project().file, doc_.project().name);
        return true;
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
        return false;
    }
}

// Every project has its own folder, which also holds the contents of its memories.
bool MainWindow::save_as(const QString &title, const QString &button) {
    QDialog d(this);
    d.setWindowTitle(title);
    auto *f = new QFormLayout(&d);
    auto *name = new QLineEdit(QString::fromStdString(doc_.project().name));
    name->selectAll();
    f->addRow("Name", name);
    auto *where = new QLineEdit(QSettings().value("files/folder", QDir::homePath()).toString());
    where->setMinimumWidth(360);
    auto *browse = new QPushButton("Browse...");
    auto *row = new QHBoxLayout;
    row->addWidget(where, 1);
    row->addWidget(browse);
    f->addRow("Create in", row);
    connect(browse, &QPushButton::clicked, &d, [&] {
        const QString s = QFileDialog::getExistingDirectory(&d, "Create in", where->text());
        if (!s.isEmpty())
            where->setText(s);
    });
    auto *schematic = new QRadioButton("Schematic"), *board = new QRadioButton("Protoboard");
    // Something that has been drawn cannot change its kind; a board can be added to a schematic at any time.
    (doc_.project().has_sheet ? schematic : board)->setChecked(true);
    const bool fixed = !doc_.project().schematic.empty() || doc_.project().has_board;
    schematic->setEnabled(!fixed || doc_.project().has_sheet);
    board->setEnabled(!fixed || !doc_.project().has_sheet);
    f->addRow("Design by", schematic);
    f->addRow("", board);
    auto *result = new QLabel;
    result->setEnabled(false);
    f->addRow(result);
    auto *buttons = new QDialogButtonBox(QDialogButtonBox::Cancel);
    QPushButton *ok = buttons->addButton(button, QDialogButtonBox::AcceptRole);
    f->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &d, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &d, &QDialog::reject);
    auto target = [&] { return QDir(where->text()).filePath(name->text().trimmed()); };
    auto look = [&] {
        const QString n = name->text().trimmed();
        const bool good = !n.isEmpty() && !n.contains('/') && !n.startsWith('.') && QDir(where->text()).exists();
        const bool taken = good && QFileInfo::exists(target());
        ok->setEnabled(good && !taken);
        result->setText(!good ? "Give a name and an existing folder"
                        : taken ? target() + " exists already"
                                : target());
    };
    connect(name, &QLineEdit::textChanged, &d, look);
    connect(where, &QLineEdit::textChanged, &d, look);
    look();
    if (d.exec() != QDialog::Accepted)
        return false;

    const fs::path folder = target().toStdString(), old = doc_.project().file.empty() ? fs::path() : doc_.project().folder();
    const std::string n = name->text().trimmed().toStdString();
    try {
        fs::create_directories(folder / "memory");
        if (!old.empty() && fs::is_directory(old / "memory"))
            fs::copy(old / "memory", folder / "memory", fs::copy_options::recursive);
        if (!fixed && board->isChecked()) {
            Project p = doc_.project();
            p.has_sheet = false;
            p.has_board = true;
            p.board.boards.push_back({.at = {}, .vertical = vertical_boards()});
            doc_.reset(std::move(p));
            board_->fit();
        }
        doc_.saved(folder / (n + ".theseus"), n);
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
        return false;
    }
    QSettings().setValue("files/folder", where->text());
    remember(QString::fromStdString(doc_.project().file.string()));
    return true;
}

bool MainWindow::new_project() {
    if (!keep_changes())
        return false;
    stop();
    const Project before = doc_.project();
    Project p;
    p.name = "Untitled";
    doc_.reset(std::move(p));
    messages_->clear();
    canvas_->fit();
    board_->fit();
    if (save_as("New project", "Create"))
        return true;
    // Back to what was open. Unsaved changes were given up above.
    if (!before.file.empty())
        open(QString::fromStdString(before.file.string()));
    return false;
}

void MainWindow::load_memory(const QString &ref, const QString &param) {
    const QString from = QFileDialog::getOpenFileName(this, "Contents of " + ref, QSettings().value("files/images").toString(),
                                                      "Memory images (*.bin *.hex *.rom *.ihx);;All files (*)");
    if (from.isEmpty())
        return;
    QSettings().setValue("files/images", QFileInfo(from).path());
    if (doc_.project().file.empty() && !save_as("Save the project first", "Save"))
        return;
    QString ending = QFileInfo(from).suffix().toLower();
    if (ending.isEmpty())
        ending = "bin";
    const fs::path folder = doc_.project().folder() / "memory";
    const std::string name = (doc_.key().empty() ? "" : doc_.key() + ".") + ref.toStdString() + "." + ending.toStdString();
    try {
        fs::create_directories(folder);
        if (!fs::exists(folder / name) || !fs::equivalent(from.toStdString(), folder / name))
            fs::copy_file(from.toStdString(), folder / name, fs::copy_options::overwrite_existing);
        fs::create_directories(folder / "original");
        fs::copy_file(folder / name, folder / "original" / name, fs::copy_options::overwrite_existing);
        doc_.set_param(ref.toStdString(), param.toStdString(), "memory/" + name);
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
    }
}

void MainWindow::restore_memory(const QString &ref, const QString &param) {
    const Part *part = doc_.part(ref.toStdString());
    const auto value = part ? part->params.find(param.toStdString()) : decltype(part->params.find("")){};
    if (!part || value == part->params.end())
        return;
    const fs::path file = doc_.project().folder() / value->second, original = file.parent_path() / "original" / file.filename();
    try {
        if (!fs::exists(original)) {
            complain("The project holds no original contents for " + ref);
            return;
        }
        fs::copy_file(original, file, fs::copy_options::overwrite_existing);
        statusBar()->showMessage("Original contents of " + ref + " restored", 6000);
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
    }
}

void MainWindow::export_image() {
    if (doc_.parts().empty())
        return;
    QString f = QFileDialog::getSaveFileName(this, "Export image", QString::fromStdString(doc_.project().name) + ".png",
                                             "PNG image (*.png)");
    if (f.isEmpty())
        return;
    if (!f.endsWith(".png", Qt::CaseInsensitive))
        f += ".png";
    if (!save_image(f))
        complain("Cannot write '" + f + "'");
}

void MainWindow::export_fabrication() {
    if (!doc_.project().has_pcb)
        return;
    const QString folder = QFileDialog::getExistingDirectory(this, "Folder for the fabrication files",
                                                             QString::fromStdString(doc_.project().folder().string()));
    if (folder.isEmpty())
        return;
    try {
        const std::string name = doc_.project().file.empty() ? "board" : doc_.project().file.stem().string();
        const Netlist sheet = extract_netlist(doc_.project().schematic, doc_.store);
        const auto files = write_fabrication(doc_.pcb(), doc_.store, folder.toStdString(), name, &sheet);
        check();
        statusBar()->showMessage(QString("Wrote %1 files to %2. Look at the messages before you order the board.")
                                     .arg(files.size())
                                     .arg(folder),
                                 8000);
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
    }
}

void MainWindow::export_copper() {
    if (!doc_.project().has_pcb)
        return;
    const std::optional<bool> ink_down = ask_ink_down(this);
    if (!ink_down)
        return;
    const std::string name = doc_.project().file.empty() ? "board" : doc_.project().file.stem().string();
    QString f = QFileDialog::getSaveFileName(this, "Copper to print and etch",
                                             QString::fromStdString((doc_.project().folder() / (name + "-copper.pdf")).string()),
                                             "PDF (*.pdf)");
    if (f.isEmpty())
        return;
    if (!f.endsWith(".pdf", Qt::CaseInsensitive))
        f += ".pdf";
    try {
        write_copper_pdf(f, doc_.pcb(), doc_.store, extract_netlist(doc_.project().schematic, doc_.store), *ink_down);
        statusBar()->showMessage("Wrote " + f + ". Print it at 100%.", 8000);
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
    }
}

void MainWindow::export_kicad() {
    if (!doc_.project().has_pcb)
        return;
    const std::string name = doc_.project().file.empty() ? "board" : doc_.project().file.stem().string();
    QString f = QFileDialog::getSaveFileName(this, "Board for KiCad",
                                             QString::fromStdString((doc_.project().folder() / (name + ".kicad_pcb")).string()),
                                             "KiCad board (*.kicad_pcb)");
    if (f.isEmpty())
        return;
    if (!f.endsWith(".kicad_pcb"))
        f += ".kicad_pcb";
    try {
        const Netlist sheet = extract_netlist(doc_.project().schematic, doc_.store);
        write_kicad_pcb(doc_.pcb(), doc_.store, &sheet, f.toStdString());
        statusBar()->showMessage("Wrote " + f + ". KiCad fills the copper planes again with B.", 8000);
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
    }
}

void MainWindow::export_dsn() {
    if (!doc_.project().has_pcb)
        return;
    const std::string name = doc_.project().file.empty() ? "board" : doc_.project().file.stem().string();
    QString f = QFileDialog::getSaveFileName(this, "Board for an outside router",
                                             QString::fromStdString((doc_.project().folder() / (name + ".dsn")).string()),
                                             "Specctra design (*.dsn)");
    if (f.isEmpty())
        return;
    if (!f.endsWith(".dsn"))
        f += ".dsn";
    try {
        write_dsn(doc_.pcb(), doc_.store, extract_netlist(doc_.project().schematic, doc_.store), f.toStdString());
        statusBar()->showMessage("Wrote " + f + ". Route it, then take the .ses back from the PCB menu.", 8000);
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
    }
}

void MainWindow::import_ses() {
    if (!doc_.project().has_pcb)
        return;
    const QString f = QFileDialog::getOpenFileName(this, "Routes of an outside router",
                                                   QString::fromStdString(doc_.project().folder().string()),
                                                   "Specctra session (*.ses)");
    if (f.isEmpty())
        return;
    try {
        Pcb b = doc_.pcb();
        const int nets = read_ses(b, f.toStdString());
        const std::size_t tracks = b.tracks.size(), vias = b.vias.size();
        doc_.commit(std::move(b));
        const Comparison c = compare(doc_.project().schematic, doc_.pcb(), doc_.store);
        statusBar()->showMessage(QString("Took %1 nets: %2 tracks, %3 vias; %4 connections missing")
                                     .arg(nets).arg(tracks).arg(vias).arg(c.missing.size()), 8000);
    } catch (const std::exception &e) {
        complain(QString::fromUtf8(e.what()));
    }
}

void MainWindow::export_build_sheet() {
    if (!doc_.project().has_board || doc_.board().empty()) {
        complain("The project has no protoboard: a build sheet tells how to build one on the bench.");
        return;
    }
    QString f = QFileDialog::getSaveFileName(this, "Build sheet", QString::fromStdString(doc_.project().name) + ".html",
                                             "Web page, to print from a browser (*.html);;PDF (*.pdf)");
    if (f.isEmpty())
        return;
    if (!f.endsWith(".html", Qt::CaseInsensitive) && !f.endsWith(".pdf", Qt::CaseInsensitive))
        f += ".html";
    if (!save_build_sheet(f))
        complain("Cannot write '" + f + "'");
}

bool MainWindow::save_build_sheet(const QString &file) {
    // The picture shows the board without the state of a run, on white, which prints well.
    const Box b = board_->content();
    const double scale = 0.12, margin = 2 * kGrid;
    QImage image(QSize(int((b.right - b.left + 2 * margin) * scale), int((b.bottom - b.top + 2 * margin) * scale)),
                 QImage::Format_RGB32);
    image.fill(Qt::white);
    {
        const Selection keep = doc_.selection();
        if (doc_.view() == View::Board)
            doc_.select({});
        QPainter p(&image);
        board_->draw(p, image.size(), scale, QPointF(margin - b.left, margin - b.top) * scale, false);
        p.end();
        if (doc_.view() == View::Board)
            doc_.select(keep);
    }
    return ::save_build_sheet(file, doc_.project(), doc_.store, bare_end(), image);
}

bool MainWindow::save_image(const QString &file) {
    const Box b = view_->content();
    const double scale = 0.12, margin = 6 * kGrid;
    QImage image(QSize(int((b.right - b.left + 2 * margin) * scale), int((b.bottom - b.top + 2 * margin) * scale)),
                 QImage::Format_RGB32);
    image.fill(Theme::current()["background"]);
    {
        const Selection keep = doc_.selection();
        doc_.select({});
        QPainter p(&image);
        view_->draw(p, image.size(), scale, QPointF(margin - b.left, margin - b.top) * scale, false);
        p.end();
        doc_.select(keep);
    }
    return image.save(file);
}

void MainWindow::remember(const QString &file) {
    QSettings s;
    QStringList l = s.value("files/recent").toStringList();
    const QString path = QFileInfo(file).absoluteFilePath();
    l.removeAll(path);
    l.prepend(path);
    while (l.size() > 10)
        l.removeLast();
    s.setValue("files/recent", l);
}

// The recent projects that are still there; the others are forgotten, so they leave room for new ones.
QStringList MainWindow::recent_projects() {
    QSettings s;
    const QStringList all = s.value("files/recent").toStringList();
    QStringList there;
    for (const QString &f : all)
        if (QFileInfo(f).isFile())
            there.append(f);
    if (there != all)
        s.setValue("files/recent", there);
    return there;
}

void MainWindow::fill_recent() {
    recent_->clear();
    for (const QString &f : recent_projects())
        recent_->addAction(f, this, [this, f] {
            if (keep_changes())
                open(f);
        });
    if (recent_->isEmpty())
        recent_->addAction("Nothing yet")->setEnabled(false);
}

void MainWindow::closeEvent(QCloseEvent *e) {
    if (!keep_changes()) {
        e->ignore();
        return;
    }
    stop();
    QSettings s;
    s.setValue("window/geometry", saveGeometry());
    for (auto [panel, key] : {std::pair{space_->left, "left"}, std::pair{space_->right, "right"}}) {
        s.setValue(QString("window/") + key + "_width", panel->wanted_width());
        s.setValue(QString("window/") + key + "_pinned", panel->pinned());
    }
    close_windows();
    e->accept();
}

// ---------------------------------------------------------------- simulation

std::string MainWindow::instrument(const std::string &ref) const {
    if (const Part *p = doc_.find(ref))
        if ((p->module == "serial-terminal" || p->module == "oscilloscope" ||
                              p->module == "logic-analyzer" || p->module == "bench-supply" || p->module == "signal-generator" ||
                              p->module == "function-generator"))
            return p->module;
    return {};
}

void MainWindow::open_window(const std::string &ref) {
    const std::string module = instrument(ref);
    QWidget *w = recorders_.contains(ref) ? recorders_.at(ref) : nullptr;
    if (module == "serial-terminal")
        w = terminal(ref);
    else if (module == "bench-supply")
        w = supply(ref);
    else if (module == "signal-generator")
        w = generator(ref);
    else if (module == "function-generator")
        w = function_generator(ref);
    else if (!w)
        w = recorder(ref);
    w->show();
    w->raise();
    w->activateWindow();
}

// A window opens in the usual size of its kind, or where it was left if it was resized in this project.
void MainWindow::find_place(const std::string &ref, QWidget &w) {
    if (!w.testAttribute(Qt::WA_Resized))
        w.resize(w.sizeHint());
    const QString project = project_key();
    w.setProperty("usual_size", w.size());
    if (project.isEmpty())
        return;
    const QString key = "instruments/" + project + "/" + QString::fromStdString(ref);
    w.setProperty("place", key);
    w.restoreGeometry(QSettings().value(key).toByteArray());
}

QString MainWindow::project_key() const {
    return QString::fromLatin1(QUrl::toPercentEncoding(QString::fromStdString(doc_.project().file.string())));
}

// The front panel of the circuit. It opens by itself, unless it was closed in this project.
ControlPanel *MainWindow::control_panel() {
    if (!control_panel_) {
        control_panel_ = new ControlPanel(doc_);
        control_panel_->setParent(this, Qt::Window);
        control_panel_->setWindowTitle("Control panel - Theseus");
        control_panel_->setAttribute(Qt::WA_ShowWithoutActivating); // the terminal keeps the keyboard
        control_panel_->set_running(runner_.active());
        connect(control_panel_, &ControlPanel::button, this, &MainWindow::press);
        connect(control_panel_, &ControlPanel::knob, this, &MainWindow::operate);
        connect(control_panel_, &ControlPanel::media, this, &MainWindow::change_media);
        connect(control_panel_, &ControlPanel::closed, this, [this] {
            if (const QString key = project_key(); !key.isEmpty())
                QSettings().setValue("panels/" + key, "closed");
        });
        find_place("control panel", *control_panel_);
    }
    return control_panel_;
}

void MainWindow::operate(const QString &ref, const QString &param, const QString &value) {
    if (param == "turn") { // the clicks of an encoder
        runner_.input(ref.toStdString(), "turn", value.toStdString());
        control_panel()->turned(ref.toStdString(), value.toInt()); // also if it was turned on the sheet
        return;
    }
    doc_.set_knob(ref.toStdString(), param.toStdString(), value.toStdString());
    if (runner_.active() && param == "shunts") { // as a jumper is moved with the power off
        statusBar()->showMessage("Moved the shunts of " + ref + ": the circuit starts again", 5000);
        stop();
        run();
    } else if (runner_.active()) {
        if (param == "closed")
            press(ref, value == "true");
        else
            runner_.input(ref.toStdString(), "set", (param + "=" + value).toStdString());
    }
    view_->update();
}

void MainWindow::change_media(const QString &ref, const QString &file) {
    const std::string r = ref.toStdString();
    const fs::path folder = doc_.project().folder();
    if (!file.isEmpty()) {
        fs::path name = file.toStdString();
        if (!folder.empty()) // inside the project: as a path from it
            if (const fs::path near = name.lexically_relative(folder); !near.empty() && *near.begin() != "..")
                name = near;
        doc_.set_knob(r, "image", name.generic_string());
    }
    doc_.set_knob(r, "inserted", file.isEmpty() ? "false" : "true");
    if (runner_.active())
        runner_.change_media(r, file.isEmpty() ? fs::path() : fs::path(file.toStdString()));
    statusBar()->showMessage(file.isEmpty() ? "Took the disk out of " + ref : "Put " + QFileInfo(file).fileName() + " into " + ref, 5000);
}

void MainWindow::save_place(QWidget &w) {
    const QString key = w.property("place").toString();
    if (key.isEmpty())
        ;
    else if (w.size() == w.property("usual_size").toSize())
        QSettings().remove(key);
    else
        QSettings().setValue(key, w.saveGeometry());
    w.hide();
    w.deleteLater();
}

void MainWindow::close_windows() {
    for (auto &[ref, w] : terminals_)
        save_place(*w);
    for (auto &[ref, w] : recorders_)
        save_place(*w);
    for (auto &[ref, w] : supplies_)
        save_place(*w);
    for (auto &[ref, w] : generators_)
        save_place(*w);
    for (auto &[ref, w] : functions_)
        save_place(*w);
    for (auto &[ref, w] : debuggers_)
        save_place(*w);
    if (control_panel_)
        save_place(*std::exchange(control_panel_, nullptr));
    debuggers_.clear();
    terminals_.clear();
    recorders_.clear();
    supplies_.clear();
    generators_.clear();
    functions_.clear();
}

// What only wires and boards have.
void MainWindow::board_menu(QMenu *menu) {
    const Items items = doc_.selected_items();
    const Protoboard &b = doc_.board();
    const bool only_wires = !items.wires.empty() && items.parts.empty() && items.boards.empty() && items.notes.empty();
    if (only_wires) {
        if (items.wires.size() == 1)
            menu->addAction(wire_text(b.wires[*items.wires.begin()]))->setEnabled(false);
        menu->addAction("Wires to cut...", this, [this] { WireList(doc_.board(), this).exec(); });
        if (!runner_.active()) {
            QMenu *colours = menu->addMenu("Colour");
            int digit = 0;
            for (const char *c : {"black", "brown", "red", "orange", "yellow", "green", "blue", "purple", "grey", "white"}) {
                QPixmap m(16, 16);
                m.fill(render::wire_colour(c));
                colours->addAction(m, QString("%1  %2").arg(digit++).arg(c), this, [this, c] { board_->choose_colour(c); });
            }
            menu->addAction("Same colour for the whole net", this, [this, i = *items.wires.begin()] {
                Protoboard next = doc_.board();
                const std::vector<std::string> nets = extract_netlist(next, doc_.store).wire_nets;
                for (std::size_t k = 0; k < next.wires.size(); k++)
                    if (!nets[k].empty() && nets[k] == nets[static_cast<std::size_t>(i)])
                        next.wires[k].colour = next.wires[static_cast<std::size_t>(i)].colour;
                doc_.commit(std::move(next), doc_.selection());
            });
        }
        menu->addSeparator();
    }
    if (items.boards.size() != 1 || runner_.active())
        return;
    const int i = *items.boards.begin();
    if (const auto rail = board_->rail_clicked(); rail && rail->first == i && b.boards[i].columns == Board::kColumns) {
        const bool second = rail->second == 1;
        QAction *a = menu->addAction("Rail interrupted in the middle", this, [this, i, second](bool on) {
            Protoboard next = doc_.board();
            (second ? next.boards[i].split_second : next.boards[i].split) = on;
            doc_.commit(std::move(next), doc_.selection());
        });
        a->setCheckable(true);
        a->setChecked(second ? b.boards[i].split_second : b.boards[i].split);
    }
    if (b.boards[i].group && snapped_together(b, {i}).size() > 1)
        menu->addAction("Separate from the others", this, [this, i] {
            Protoboard next = doc_.board();
            next.boards[i].group = 0;
            doc_.commit(std::move(next), doc_.selection());
        });
    if (b.boards[i].first + b.boards[i].strips + b.boards[i].second > 1)
        menu->addAction("Take apart into strip and rails", this, [this, i] { doc_.commit(taken_apart(doc_.board(), i)); });
    menu->addSeparator();
}

QMenu *MainWindow::sheet_menu() {
    auto *menu = new QMenu(this);
    if (view_->drawing()) { // a wire or track on the way
        for (const char *n : {"place.finish_here", "place.finish_track", "place.take_back", "-", "place.flip_corner",
                              "place.other_side", "place.narrower", "place.wider", "-", "edit.cancel"})
            if (std::string(n) == "-")
                menu->addSeparator();
            else if (QAction *a = commands_[n]; a->isVisible())
                menu->addAction(a);
        menu->setDefaultAction(commands_["place.finish_here"]);
        return menu;
    }
    const Selection &sel = doc_.selection();
    if (sel.size() == 1 && sel.begin()->kind == ItemId::Part) {
        const std::string ref = doc_.parts()[sel.begin()->index]->ref, full = doc_.prefix() + ref;
        if (const std::string module = instrument(full); !module.empty()) {
            const char *name = module == "serial-terminal" ? "Open terminal"
                               : module == "oscilloscope"  ? "Open oscilloscope"
                               : module == "bench-supply"  ? "Open power supply"
                               : module == "signal-generator" ? "Open signal generator"
                               : module == "function-generator" ? "Open function generator"
                                                           : "Open logic analyzer";
            menu->setDefaultAction(menu->addAction(name, this, [this, full] { open_window(full); }));
            menu->addSeparator();
        }
        if (const std::string module = doc_.parts()[sel.begin()->index]->module; is_subcircuit(module)) {
            menu->setDefaultAction(menu->addAction("Open contents", this, [this, full] { doc_.open(full); }));
            if (!runner_.active()) {
                menu->addAction("Pins...", this, [this, key = inside_key(module)] { edit_pins(key); });
                if (doc_.uses(inside_key(module)) > 1)
                    menu->addAction("Make independent", this, [this, ref] { doc_.make_independent(ref); });
            }
            menu->addSeparator();
        }
        // Parameters with a few choices, such as the colour of an LCD.
        if (const ModuleInfo *m = doc_.store.module(doc_.parts()[sel.begin()->index]->module)) {
            const Part &part = *doc_.parts()[sel.begin()->index];
            bool any = false;
            for (const ParamInfo &p : m->params) {
                if (!p.menu || p.choices.empty())
                    continue;
                QString title = QString::fromStdString(p.name);
                title[0] = title[0].toUpper();
                QMenu *choices = menu->addMenu(title);
                choices->setEnabled(!runner_.active() || p.looks);
                const auto now = part.params.find(p.name);
                const std::string current = now == part.params.end() ? p.value : now->second;
                for (std::size_t i = 0; i < p.choices.size(); i++) {
                    const std::string &c = p.choices[i];
                    QAction *a = choices->addAction(QString::fromStdString(i < p.labels.size() ? p.labels[i] : c), this, [this, ref, full, name = p.name, c] {
                        if (runner_.active())
                            doc_.set_knob(full, name, c);
                        else
                            doc_.set_param(ref, name, c);
                    });
                    a->setCheckable(true);
                    a->setChecked(c == current);
                }
                any = true;
            }
            if (any)
                menu->addSeparator();
            if (is_jumper(*m)) { // where the shunts are
                QMenu *shunts = menu->addMenu("Shunts");
                const std::string now = param_of(part, doc_.store, "shunts");
                auto set = [this, ref, full](const std::string &value) {
                    if (runner_.active())
                        operate(QString::fromStdString(full), "shunts", QString::fromStdString(value));
                    else
                        doc_.set_param(ref, "shunts", value);
                };
                const auto pairs = shunts_of(part, doc_.store);
                const bool two = m->size.starts_with("2x");
                for (std::size_t i = 0; i + 1 < m->pins.size(); i += two ? 2 : 1) {
                    const int a = static_cast<int>(i);
                    QAction *x = shunts->addAction(QString::fromStdString("On " + m->pins[i].number + "-" + m->pins[i + 1].number),
                                                   this, [set, m, now, a, two] {
                                                       set(two ? next_shunts(*m, now, a)
                                                               : m->pins[a].number + "-" + m->pins[a + 1].number);
                                                   });
                    x->setCheckable(true);
                    x->setChecked(std::find(pairs.begin(), pairs.end(), std::pair{a, a + 1}) != pairs.end());
                }
                if (!two) {
                    QAction *off = shunts->addAction("Off", this, [set] { set(""); });
                    off->setCheckable(true);
                    off->setChecked(pairs.empty());
                }
                menu->addSeparator();
            }
        }
        // Units of the same chip that are not on the sheet yet.
        const std::string &module = doc_.parts()[sel.begin()->index]->module;
        const Symbol &symbol = doc_.store.symbol(module);
        if (const ModuleInfo *m = doc_.store.module(module); m && symbol.units > 1 && !runner_.active() && doc_.view() == View::Sheet) {
            std::set<int> placed;
            for (const Part &p : doc_.sheet().parts)
                if (p.ref == ref)
                    placed.insert(p.unit);
            auto add_unit = [&](QMenu *to, int u, const QString &text) {
                to->addAction(text, this, [this, ref, u] {
                    canvas_->place_unit(ref, u);
                    canvas_->setFocus();
                });
            };
            QMenu *units = nullptr;
            for (int u = 1; u <= symbol.units; u++) {
                if (placed.contains(u))
                    continue;
                if (symbol.is_power_unit(u, *m)) {
                    add_unit(menu, u, "Place supply pins");
                    continue;
                }
                if (!units)
                    units = new QMenu("Place unit", menu);
                add_unit(units, u, QString::fromStdString(ref) + QChar('A' + u - 1));
            }
            if (units)
                menu->addMenu(units);
            menu->addSeparator();
        }
    }
    if (doc_.view() == View::Board)
        board_menu(menu);
    auto add = [&](std::initializer_list<const char *> names) {
        for (const char *n : names)
            if (QAction *a = commands_[n]; a->isVisible() && (a->isEnabled() || runner_.active())) // while it runs, greyed
                menu->addAction(a);
        menu->addSeparator();
    };
    const bool parts = std::any_of(sel.begin(), sel.end(), [](const ItemId &i) { return i.kind == ItemId::Part; });
    if (sel.empty()) {
        if (doc_.view() == View::Board)
            menu->addAction(boards_);
        add({"place.part", "place.next_part", "place.wire", "place.track", "place.flat_wire", "place.label",
             "place.subcircuit", "place.text", "place.plot", "place.plane"});
        add({"place.rest", "place.wire_rest", "route.missing"});
        add({"edit.paste"});
        add({"view.fit", "tools.check"});
    } else if (doc_.view() == View::Pcb &&
               std::all_of(sel.begin(), sel.end(), [](const ItemId &i) { return i.kind == ItemId::Wire || i.kind == ItemId::Via; })) {
        add({"edit.select_track", "edit.select_net"});
        add({"route.track_again", "route.net_again"});
        add({"route.remove_track", "route.remove_net_tracks"});
        add({"edit.properties"});
    } else {
        // Only what applies to the kinds of things selected: wires have no properties and do not turn.
        const bool shaped = std::any_of(sel.begin(), sel.end(), [](const ItemId &i) {
            return i.kind == ItemId::Part || i.kind == ItemId::Label || i.kind == ItemId::Note;
        });
        const bool plots = std::any_of(sel.begin(), sel.end(), [](const ItemId &i) { return i.kind == ItemId::Plot; });
        const bool described = shaped || plots || std::any_of(sel.begin(), sel.end(), [](const ItemId &i) {
            return i.kind == ItemId::Board || i.kind == ItemId::Hole;
        });
        if (plots)
            add({"simulate.plots"});
        if (described)
            add({"edit.properties"});
        if (!shaped)
            add({"edit.move"});
        else if (doc_.view() == View::Board) // parts on a protoboard are not mirrored
            add({"edit.move", "edit.rotate"});
        else
            add({"edit.move", "edit.rotate", "edit.mirror"});
        if (parts)
            add({"edit.lock"});
        add({"edit.cut", "edit.copy", "edit.duplicate", "edit.delete"});
    }
    return menu;
}

static void set_look(Terminal &t, const Part *p) {
    const auto param = [p](const char *key, const char *usual) {
        return QString::fromStdString(p && p->params.contains(key) ? p->params.at(key) : usual);
    };
    t.set_phosphor(param("phosphor", "green"));
    t.set_persistence(param("persist", "short"));
    t.set_new_line(param("newline", "false") == "true" || param("newline", "false") == "1");
}

Terminal *MainWindow::terminal(const std::string &ref) {
    Terminal *&t = terminals_[ref];
    if (!t) {
        t = new Terminal(this);
        t->setWindowFlag(Qt::Window);
        t->setWindowTitle(QString::fromStdString(ref) + " - Theseus");
        connect(t, &Terminal::typed, this,
                [this, ref](const QByteArray &b) { runner_.input(ref, "tty", b.toStdString()); });
        connect(t, &Terminal::changed, this, [this, ref](const QString &param, const QString &value) {
            doc_.set_knob(ref, param.toStdString(), value.toStdString());
        });
        set_look(*t, doc_.find(ref));
        find_place(ref, *t);
    }
    return t;
}

RecorderWindow *MainWindow::recorder(const std::string &ref) {
    RecorderWindow *&w = recorders_[ref];
    if (!w) {
        const Part *part = doc_.find(ref);
        w = new RecorderWindow(part->module == "oscilloscope", part->params);
        w->setParent(this, Qt::Window);
        w->setWindowTitle(QString::fromStdString(ref) + " - Theseus");
        connect(w, &RecorderWindow::send, this,
                [this, ref](const QByteArray &b) { runner_.input(ref, "arm", b.toStdString()); });
        connect(w, &RecorderWindow::changed, this, [this, ref](const QString &param, const QString &value) {
            doc_.set_knob(ref, param.toStdString(), value.toStdString());
        });
        find_place(ref, *w);
    }
    return w;
}

DebuggerWindow *MainWindow::debugger(const std::string &ref) {
    DebuggerWindow *&w = debuggers_[ref];
    if (!w) {
        w = new DebuggerWindow(QString::fromStdString(ref));
        w->setParent(this, Qt::Window);
        auto go_on = [this] {
            for (auto &[r, rec] : recorders_)
                rec->set_paused(false);
            update_state();
            show_debuggers();
        };
        connect(w, &DebuggerWindow::go, this, [this, go_on] {
            runner_.set_paused(false);
            go_on();
        });
        connect(w, &DebuggerWindow::pause, this, [this] {
            runner_.set_paused(true);
            for (auto &[r, rec] : recorders_)
                rec->set_paused(true);
            update_state();
        });
        connect(w, &DebuggerWindow::step, this, [this, ref, go_on] {
            runner_.resume(ref, true);
            go_on();
        });
        connect(w, &DebuggerWindow::step_over, this, [this, ref, go_on](std::uint64_t next) {
            runner_.resume(ref, false, next);
            go_on();
        });
        connect(w, &DebuggerWindow::run_to, this, [this, ref, go_on](std::uint64_t at) {
            runner_.resume(ref, false, at);
            go_on();
        });
        w->set_spaces(runner_.spaces(ref));
        if (const auto d = doc_.project().debugging.find(ref); d != doc_.project().debugging.end())
            w->set_debugging(d->second);
        connect(w, &DebuggerWindow::debugging_changed, this, [this, ref, w = w] {
            doc_.set_debugging(ref, w->debugging());
            debug_with(ref);
        });
        show_debuggers();
        find_place(ref + " debugger", *w);
    }
    return w;
}

// The breakpoints and watchpoints that the project keeps for a chip, given to the running chip.
void MainWindow::debug_with(const std::string &ref) {
    const auto d = doc_.project().debugging.find(ref);
    const Debugging none, &kept = d == doc_.project().debugging.end() ? none : d->second;
    runner_.set_breakpoints(ref, kept.breakpoints);
    const std::vector<std::string> spaces = runner_.spaces(ref);
    std::vector<Watchpoint> w;
    for (const Watch &x : kept.watches)
        if (const auto s = std::find(spaces.begin(), spaces.end(), x.space); s != spaces.end())
            w.push_back({static_cast<int>(s - spaces.begin()), x.first, x.last, x.read, x.write});
    runner_.set_watchpoints(ref, w);
}

void MainWindow::show_debuggers() {
    debuggers_still_ = runner_.still();
    const auto memories = runner_.memories();
    for (auto &[ref, w] : debuggers_)
        w->show_state(runner_.cpu(ref), memories, runner_.active() && !runner_.still());
}

SupplyWindow *MainWindow::supply(const std::string &ref) {
    auto load = [this, ref](SupplyWindow *w) {
        if (const Part *p = doc_.find(ref))
            w->load(p->params);
    };
    SupplyWindow *&w = supplies_[ref];
    if (!w) {
        w = new SupplyWindow;
        w->setParent(this, Qt::Window);
        w->setWindowTitle(QString::fromStdString(ref) + " - Theseus");
        w->set_running(runner_.active());
        connect(w, &SupplyWindow::changed, this, [this, ref](const QString &param, const QString &value) {
            doc_.set_knob(ref, param.toStdString(), value.toStdString());
            runner_.input(ref, "set", (param + "=" + value).toStdString());
        });
        connect(&doc_, &Document::changed, w, [load, w = w] { load(w); });
        load(w);
        find_place(ref, *w);
    }
    return w;
}

GeneratorWindow *MainWindow::generator(const std::string &ref) {
    auto load = [this, ref](GeneratorWindow *w) {
        if (const Part *p = doc_.find(ref))
            w->load(p->params);
    };
    GeneratorWindow *&w = generators_[ref];
    if (!w) {
        w = new GeneratorWindow;
        w->setParent(this, Qt::Window);
        w->setWindowTitle(QString::fromStdString(ref) + " - Theseus");
        connect(w, &GeneratorWindow::changed, this, [this, ref](const QString &param, const QString &value) {
            doc_.set_knob(ref, param.toStdString(), value.toStdString());
            runner_.input(ref, "set", (param + "=" + value).toStdString());
        });
        connect(&doc_, &Document::changed, w, [load, w = w] { load(w); });
        load(w);
        find_place(ref, *w);
    }
    return w;
}

FunctionWindow *MainWindow::function_generator(const std::string &ref) {
    auto load = [this, ref](FunctionWindow *w) {
        if (const Part *p = doc_.find(ref))
            w->load(p->params);
    };
    FunctionWindow *&w = functions_[ref];
    if (!w) {
        w = new FunctionWindow;
        w->setParent(this, Qt::Window);
        w->setWindowTitle(QString::fromStdString(ref) + " - Theseus");
        const auto send = [this, ref](const QString &param, const QString &value) {
            runner_.input(ref, "set", (param + "=" + value).toStdString());
        };
        connect(w, &FunctionWindow::changed, this, [this, ref, send](const QString &param, const QString &value) {
            doc_.set_knob(ref, param.toStdString(), value.toStdString());
            send(param, value);
        });
        connect(w, &FunctionWindow::action, this, send);
        connect(&doc_, &Document::changed, w, [load, w = w] { load(w); });
        load(w);
        find_place(ref, *w);
    }
    return w;
}

// Windows open when the power goes on. Those of parts that are gone or were changed go away.
void MainWindow::begin_instruments(const Netlist &net) {
    for (auto it = terminals_.begin(); it != terminals_.end();) {
        const bool stays = instrument(it->first) == "serial-terminal";
        if (!stays)
            save_place(*it->second);
        it = stays ? std::next(it) : terminals_.erase(it);
    }
    for (auto it = supplies_.begin(); it != supplies_.end();) {
        const bool stays = instrument(it->first) == "bench-supply";
        if (!stays)
            save_place(*it->second);
        it = stays ? std::next(it) : supplies_.erase(it);
    }
    for (auto it = generators_.begin(); it != generators_.end();) {
        const bool stays = instrument(it->first) == "signal-generator";
        if (!stays)
            save_place(*it->second);
        it = stays ? std::next(it) : generators_.erase(it);
    }
    for (auto it = functions_.begin(); it != functions_.end();) {
        const bool stays = instrument(it->first) == "function-generator";
        if (!stays)
            save_place(*it->second);
        it = stays ? std::next(it) : functions_.erase(it);
    }
    for (auto &[ref, w] : recorders_) // made anew, because Properties may have changed the knobs
        save_place(*w);
    recorders_.clear();
    probes_.clear();
    drives_.clear();
    readings_.clear();
    lights_.clear();
    displays_.clear();
    for (const auto &[ref, part] : doc_.everything()) {
        const Part &p = *part;
        const ModuleInfo *m = doc_.store.module(p.module);
        if (p.module == "logic-probe" || p.module == "led" || p.module == "bench-supply" ||
            (m && m->behavior.contains("instrument")))
            probes_.push_back(ref);
        if (m && m->behavior.contains("media"))
            drives_[ref] = 0;
        if (m && m->behavior.contains("display")) {
            probes_.push_back(ref);
            displays_[ref];
        }
        if (p.module == "serial-terminal") {
            Terminal *t = terminal(ref);
            auto param = [&](const char *key, const char *otherwise) {
                const auto it = p.params.find(key);
                return QString::fromStdString(it == p.params.end() ? otherwise : it->second);
            };
            QString title = QString::fromStdString(ref);
            if (const QString bridge = param("bridge", "none"); bridge == "port")
                title += ", joined to " + param("port", "/dev/ttyUSB0");
            else if (bridge == "pty")
                title += param("link", "ttyTheseus").isEmpty() ? ", pseudo terminal"
                                                               : ", pseudo terminal at " + param("link", "ttyTheseus");
            t->setWindowTitle(title + " - Theseus");
            set_look(*t, &p);
            t->reset();
            t->show();
        }
        if (p.module == "bench-supply") {
            SupplyWindow *w = supply(ref);
            w->set_running(true);
            w->show();
        }
        if (p.module == "oscilloscope" || p.module == "logic-analyzer") {
            std::vector<QString> names;
            for (const PinInfo &pin : doc_.store.module(p.module)->pins) {
                if (!pin.name.starts_with("CH"))
                    continue;
                const auto it = net.pin_nets.find({ref, pin.name});
                names.push_back(it == net.pin_nets.end() ? QString() : QString::fromStdString(it->second));
            }
            RecorderWindow *w = recorder(ref);
            w->show();
            w->begin(std::move(names));
        }
    }
}

void MainWindow::make_programs(bool all) {
    const Project &p = doc_.project();
    if (p.builds.empty())
        return;
    if (p.file.empty())
        throw std::runtime_error("Save the project first: its programs are made in its folder.");
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const std::vector<Built> made = run_builds(p.builds, p.folder(), all);
    QApplication::restoreOverrideCursor();
    for (const Built &b : made)
        if (!b.ok)
            throw std::runtime_error(b.build->source + (b.ran ? " cannot be made:\n" : ": ") + b.text);
}

bool MainWindow::run() {
    if (runner_.active()) {
        runner_.set_paused(false);
        for (auto &[ref, w] : recorders_)
            w->set_paused(false);
        update_state();
        return true;
    }
    view_->stop();
    messages_->clear();
    shown_warnings_ = 0;
    Netlist net;
    try {
        net = doc_.netlist();
        if (net.circuit.at("components").empty())
            throw std::runtime_error("There is no part yet. Open the parts drawers at the left edge, or press A.");
        if (!net.without_supply.empty()) {
            QStringList refs;
            for (const std::string &r : net.without_supply)
                refs << QString::fromStdString(r);
            throw std::runtime_error((refs.join(", ") + ": " + kNoSupply).toStdString());
        }
        Runner::Options o;
        const std::string &c = doc_.project().corner;
        o.simulator.corner = c == "min" ? Corner::Min : c == "max" ? Corner::Max : Corner::Typ;
        o.simulator.strict = doc_.project().strict;
        o.speed = doc_.project().speed;
        o.builds = doc_.project().builds;
        make_programs(false);
        wiring_ = runner_.start(net.circuit, doc_.project().folder(), doc_.store.library(), o);
    } catch (const std::exception &e) {
        wiring_.clear();
        show_messages({});
        add_message("Cannot run", QString::fromUtf8(e.what()), "error");
        tools_->setCurrentIndex(1);
        space_->right->open();
        return false;
    }
    wiring_.insert(wiring_.begin(), net.warnings.begin(), net.warnings.end());
    show_messages({});
    for (EditView *view : {static_cast<EditView *>(canvas_), static_cast<EditView *>(board_), static_cast<EditView *>(pcb_)}) {
        view->set_inner(net.inner);
        view->set_running(true);
    }
    properties_->set_running(true);
    begin_instruments(net);
    if (control_panel_)
        control_panel_->set_running(true);
    if (ControlPanel::useful(doc_) && !QSettings().contains("panels/" + project_key()))
        control_panel()->show();
    for (const std::string &ref : runner_.cpus()) // the breakpoints and watchpoints of the project
        debug_with(ref);
    for (auto &[ref, w] : debuggers_) // they stay open from one run to the next
        w->set_spaces(runner_.spaces(ref));
    show_debuggers();
    poll_.start();
    update_state();
    return true;
}

void MainWindow::stop() {
    if (!runner_.active())
        return;
    runner_.stop();
    poll(); // what came last
    sound_.silence();
    poll_.stop();
    for (auto &[ref, w] : recorders_)
        w->end();
    for (auto &[ref, w] : supplies_)
        w->set_running(false);
    show_debuggers();
    canvas_->set_running(false);
    board_->set_running(false);
    pcb_->set_running(false);
    if (control_panel_)
        control_panel_->set_running(false);
    properties_->set_running(false);
    update_state();
}

void MainWindow::press(const QString &button, bool down) {
    runner_.input(button.toStdString(), "press", std::string(1, down ? '\1' : '\0'));
}

void MainWindow::poll() {
    const Runner::News n = runner_.take_news(levels_->isChecked());
    if (!n.halted.empty()) { // a breakpoint or a step
        for (auto &[ref, w] : recorders_)
            w->set_paused(true);
        update_state();
        DebuggerWindow *w = debugger(n.halted);
        w->show();
        w->raise();
        speed_label_->setText(time_text(n.now));
    }
    if (runner_.still() != debuggers_still_ || !n.halted.empty())
        show_debuggers();
    for (const auto &[ref, bytes] : n.output)
        terminal(ref)->write(bytes);
    for (const auto &[ref, samples] : n.sound)
        sound_.add(ref, samples);
    for (const auto &[ref, bytes] : n.latest) {
        if (const auto it = recorders_.find(ref); it != recorders_.end()) {
            it->second->frame(bytes);
        } else if (const auto d = drives_.find(ref); d != drives_.end() && bytes.size() == 1) {
            d->second = static_cast<unsigned char>(bytes[0]);
        } else if (const auto d = displays_.find(ref); d != displays_.end()) {
            d->second = bytes;
        } else if (bytes.size() == 1) {
            lights_[ref] = static_cast<unsigned char>(bytes[0]);
        } else if (SupplyReading s; bytes.size() == sizeof s && bytes.compare(bytes.size() - 5, 3, "PSU") == 0) {
            std::memcpy(&s, bytes.data(), sizeof s);
            if (const auto w = supplies_.find(ref); w != supplies_.end())
                w->second->show_reading(s);
        } else if (ProbeReading r; bytes.size() == sizeof r) {
            std::memcpy(&r, bytes.data(), sizeof r);
            readings_[ref] = r.level == 'A' || r.level == 'V' ? volts_text(r.value, r.level == 'A' ? "A" : "V")
                             : r.hertz > 0                  ? hertz_text(r.hertz)
                             : r.analog                     ? volts_text(r.value)
                                                            : QString(QChar(r.level));
        }
    }
    if (runner_.active() && (!probes_.empty() || !drives_.empty())) {
        view_->set_readings(readings_);
        view_->set_lights(lights_);
        view_->set_displays(displays_);
        if (control_panel_ && control_panel_->isVisible()) {
            auto lights = lights_;
            lights.insert(drives_.begin(), drives_.end());
            control_panel_->show_news(lights, displays_, readings_);
        }
        if (polls_++ % 2 == 0)
            for (const std::string &ref : probes_)
                runner_.input(ref, "look", {});
    }
    if (levels_->isChecked() && runner_.active())
        view_->set_levels(n.levels);
    if (runner_.active() && !runner_.paused()) {
        speed_label_->setText(time_text(n.now) + "    " + (n.speed > 0 ? QString::number(n.speed, 'f', 2) + "x" : ""));
        const double limit = doc_.project().speed;
        const bool slow = n.speed > 0 && n.speed < 0.97 * (limit > 0 ? std::min(limit, 1.0) : 1.0);
        QPalette p = speed_label_->palette();
        p.setColor(QPalette::WindowText, Theme::current()[slow ? "warning" : "text"]);
        speed_label_->setPalette(p);
    }
    if (n.warnings.size() != shown_warnings_ || (n.error && runner_.active()))
        show_messages(n.warnings);
    if (n.error) {
        add_message("Stopped", QString::fromStdString(*n.error), "error");
        tools_->setCurrentIndex(1);
        space_->right->open();
        stop();
    }
}

void MainWindow::changeEvent(QEvent *e) {
    if (e->type() == QEvent::PaletteChange || e->type() == QEvent::ApplicationPaletteChange)
        for (int k = 0; k < messages_->count(); k++) {
            QListWidgetItem *i = messages_->item(k);
            i->setForeground(Theme::current()[i->data(Qt::UserRole).toString().toStdString().c_str()]);
        }
    QMainWindow::changeEvent(e);
}

void MainWindow::add_message(const QString &where, const QString &text, const char *colour) {
    auto *i = new QListWidgetItem(where + ": " + text);
    i->setData(Qt::UserRole, QString(colour)); // the name, for another theme
    i->setForeground(Theme::current()[colour]);
    messages_->addItem(i);
    tools_->setTabText(1, "Messages (" + QString::number(messages_->count()) + ")");
}

void MainWindow::show_messages(const std::vector<Warning> &list) {
    messages_->clear();
    tools_->setTabText(1, "Messages");
    shown_warnings_ = list.size();
    for (const std::vector<Warning> *from : {&std::as_const(wiring_), &list})
        for (const Warning &w : *from) {
            QString text = QString::fromStdString(w.message);
            if (w.measured || w.required)
                text += "; worst " + time_text(w.measured) + (w.required ? ", needs " + time_text(w.required) : "");
            if (w.count > 1 || w.first)
                text += " (first at " + time_text(w.first) + ")";
            add_message(QString::fromStdString(w.source), text, "warning");
        }
}

void MainWindow::check() {
    messages_->clear();
    tools_->setTabText(1, "Messages");
    const std::vector<Problem> found = check_design(doc_.project(), doc_.root(), doc_.store);
    for (const Problem &p : found)
        add_message(QString::fromStdString(p.where), QString::fromStdString(p.text), "warning");
    if (found.empty())
        add_message("Design", "no problems found");
    tools_->setCurrentIndex(1);
    space_->right->open();
}
