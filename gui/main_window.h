// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QLabel>
#include <QListWidget>
#include <QMainWindow>
#include <QStackedWidget>
#include <QTabBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <map>

#include "actions.h"
#include "board_view.h"
#include "canvas.h"
#include "control_panel.h"
#include "document.h"
#include "drawers.h"
#include "edge_panel.h"
#include "pcb_view.h"
#include "properties.h"
#include "recorder_window.h"
#include "runner.h"
#include "sound.h"
#include "function_window.h"
#include "generator_window.h"
#include "supply_window.h"
#include "debugger_window.h"
#include "terminal.h"

class MainWindow : public QMainWindow {
    Q_OBJECT
  public:
    explicit MainWindow(const theseus::Library &);

    bool open(const QString &file);
    // Asks for a project to open or create, since the window always works on a project in its own folder.
    // False when the user would rather quit.
    bool start();
    bool run(); // or continue
    void make_programs(bool all); // throws with what the tool said
    void stop();
    Document &document() { return doc_; }
    Canvas &canvas() { return *canvas_; }
    BoardView &board() { return *board_; }
    PcbView &pcb() { return *pcb_; }
    Workspace &workspace() { return *space_; }
    Runner &runner() { return runner_; }
    Terminal *terminal(const std::string &ref);
    RecorderWindow *recorder(const std::string &ref); // a scope or logic analyzer
    SupplyWindow *supply(const std::string &ref);
    GeneratorWindow *generator(const std::string &ref);
    FunctionWindow *function_generator(const std::string &ref);
    DebuggerWindow *debugger(const std::string &ref);
    void debug_with(const std::string &ref);
    void show_debuggers(); // as the chips are now
    bool save_image(const QString &file); // of the sheet, with lights and displays while it runs
    bool save_build_sheet(const QString &file); // .html or .pdf, of the protoboard
    QString reading(const std::string &probe) const { return readings_.contains(probe) ? readings_.at(probe) : QString(); }
    void open_window(const std::string &ref); // of an instrument
    ControlPanel *control_panel(); // of the circuit
    QMenu *sheet_menu();                      // for what is selected
    void press(const QString &button, bool down);
    void check();

  protected:
    void closeEvent(QCloseEvent *) override;
    void changeEvent(QEvent *) override; // a new theme recolours the messages

  private:
    void build_menus();
  public:
    const Commands &commands() const { return commands_; }

  private:
    void show_keys();
    void build_strip();
    void apply_theme(const QString &name);
    bool keep_changes(); // asks; false: the user wants to stay
    bool save();
    bool save_as(const QString &title, const QString &button);
    bool new_project(); // false when given up
    void load_memory(const QString &ref, const QString &param);
    void restore_memory(const QString &ref, const QString &param);
    void export_image();
    void export_build_sheet();
    void export_fabrication(); // Gerber and drill files of the printed circuit board
    void export_copper();
    void export_kicad();
    void export_dsn();
    void import_ses();
    void close_windows();
    std::string instrument(const std::string &ref) const; // its module if it has a window, or nothing
    void begin_instruments(const theseus::Netlist &);
    void find_place(const std::string &ref, QWidget &);
    QString project_key() const; // for settings that belong to this project; empty until it is saved
    void operate(const QString &ref, const QString &param, const QString &value); // a switch or a knob, by full reference
    void change_media(const QString &ref, const QString &file); // a disk into a drive; empty: out of it
    void save_place(QWidget &);
    void remember(const QString &file);
    void fill_recent();
    static QStringList recent_projects();
    void update_state();
    void show_view();
    void new_subcircuit();
    void board_menu(QMenu *);
    void edit_pins(const std::string &key);
    void poll();
    void show_messages(const std::vector<theseus::Warning> &);
    void add_message(const QString &where, const QString &text, const char *colour = "text");
    void complain(const QString &);

    Document doc_;
    Runner runner_;
    Sound sound_;
    bool told_silent_ = false;
    Canvas *canvas_;
    BoardView *board_;
    PcbView *pcb_;
    EditView *view_; // the one that is shown
    QTabBar *tabs_;
    QStackedWidget *views_;
    Drawers *drawers_;
    Properties *properties_;
    QTabWidget *tools_;
    QListWidget *messages_;
    Workspace *space_;
    QLabel *hint_, *place_;

    QToolButton *run_button_, *stop_button_;
    QLabel *speed_label_;
    QTimer poll_;
    std::vector<theseus::Warning> wiring_; // problems found when the run began
    std::size_t shown_warnings_ = 0;
    std::map<std::string, Terminal *> terminals_;
    std::map<std::string, RecorderWindow *> recorders_;
    std::map<std::string, SupplyWindow *> supplies_;
    std::map<std::string, GeneratorWindow *> generators_;
    std::map<std::string, FunctionWindow *> functions_;
    std::map<std::string, DebuggerWindow *> debuggers_;
    ControlPanel *control_panel_ = nullptr;
    bool debuggers_still_ = false; // what they last showed
    std::vector<std::string> probes_;
    std::map<std::string, int> drives_; // the lights of the drives on the control panel
    std::map<std::string, QString> readings_;
    std::map<std::string, int> lights_;
    std::map<std::string, std::string> displays_; // what they show, by part
    int polls_ = 0;

    QMenu *recent_, *instrument_menu_;
    QAction *save_, *undo_, *redo_, *run_, *stop_, *restart_, *levels_, *missing_, *show_sheet_, *show_board_, *show_pcb_, *boards_;
    Commands commands_{this};
};
