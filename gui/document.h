// The open project, with undo. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QObject>
#include <set>

#include "project.h"

struct ItemId {
    enum Kind { Part, Wire, Label, Note, NoConnect, Board, Via, Plot, Hole }; // tracks of a PCB are wires
    Kind kind;
    int index;
    friend auto operator<=>(const ItemId &, const ItemId &) = default;
};
using Selection = std::set<ItemId>;

class Document : public QObject {
    Q_OBJECT
  public:
    explicit Document(const theseus::Library &lib) : store(lib) {}

    theseus::SymbolStore store;

    const theseus::Project &project() const { return project_; }
    // The sheet that is being worked on: the main one, or the contents of a subcircuit.
    const theseus::Schematic &sheet() const { return key_.empty() ? project_.schematic : project_.insides.at(key_).sheet; }
    const theseus::Protoboard &board() const { return project_.board; }
    const theseus::Pcb &pcb() const { return project_.pcb; }
    // The view that is being worked on. The selection, the clipboard and the simulation belong to it.
    // Contents of subcircuits are sheets, also when the chip is on the board.
    theseus::View view() const { return path_.empty() ? root_ : theseus::View::Sheet; }
    theseus::View root() const { return root_; } // where the simulation starts
    void set_view(theseus::View);                // of the whole project
    // Contents of a subcircuit, by the full reference of it, such as "U5/U2". Nothing: none is shown.
    const std::string &path() const { return path_; }
    std::string prefix() const { return path_.empty() ? "" : path_ + "/"; } // of references and nets here
    const std::string &key() const { return key_; }
    const std::vector<std::string> &tabs() const { return tabs_; } // subcircuits that are open
    bool open(const std::string &path); // false if there is no such subcircuit
    void close(const std::string &path);
    void add_board(); // gives a project with a schematic its protoboard
    void add_pcb();   // and its printed circuit board, with the parts beside each other
    std::vector<const theseus::Part *> parts() const; // of this view
    const theseus::Part *part(const std::string &ref) const;
    // Parts of the whole project, also in subcircuits, with their full references.
    std::vector<theseus::Instance> everything() const { return project_.everything(root_); }
    const theseus::Part *find(const std::string &full) const;
    theseus::Netlist netlist() const { return project_.netlist(root_, store); }
    theseus::Items selected_items() const; // of the board

    const Selection &selection() const { return selection_; }
    bool modified() const { return modified_; }
    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }

    void reset(theseus::Project); // a new or loaded project
    void reload_symbols();        // after they were edited, for instance in theseus-symbols
    void saved(const std::filesystem::path &file, const std::string &name);
    void set_options(const std::string &corner, bool strict);
    void set_speed(double limit); // also while it runs
    void set_builds(std::vector<theseus::Build>);
    void set_panel(std::vector<theseus::PanelItem>); // also while it runs; no step to undo
    void set_presets(std::vector<theseus::Preset>);  // the same
    void set_debugging(const std::string &chip, theseus::Debugging); // the same

    // Replaces the sheet or the board as one step that can be undone.
    void commit(theseus::Schematic, Selection = {});
    void commit(theseus::Protoboard, Selection = {});
    void commit(theseus::Pcb, Selection = {});
    void undo();
    void redo();
    void select(Selection);

    void remove_selected();
    void transform_selected(bool mirror); // or a quarter turn
    void copy_selected() const;
    static const theseus::Schematic &clipboard() { return clipboard_; }
    static const theseus::Protoboard &board_clipboard() { return board_clipboard_; }
    // The clipboard with its subcircuits. Copies share the contents of the original. If that is in another
    // project, the contents are brought here.
    theseus::Schematic sheet_to_paste();
    theseus::Protoboard board_to_paste();

    // Contents that no part has yet. They are saved as soon as one has.
    std::string add_inside(theseus::Inside);
    bool would_contain_itself(const std::vector<theseus::Part> &) const; // if they were put on this sheet
    int uses(const std::string &key) const; // how many parts in the whole project share these contents
    void make_independent(const std::string &ref); // with its own copy of the contents
    void set_pins(const std::string &key, const theseus::Inside &wanted); // throws; see change_pins()

    // Changes every unit of a component.
    void set_reference(const std::string &from, const std::string &to); // throws if taken
    void set_param(const std::string &ref, const std::string &name, const std::string &value);
    // Another size of a part, such as a longer pin header, in every view. Wires stay on the pins that remain.
    void set_size(const std::string &ref, const std::string &size);
    // Computes the plots of the sheet that is worked on, or only the selected ones. Returns how many could not be
    // computed.
    int compute_plots(bool selected_only);
    // For supply symbols, which have no reference of their own: changes the selected ones.
    void set_selected_param(const std::string &name, const std::string &value);
    // The same without a step to undo, for the knobs of instruments. Works while a simulation runs.
    // Takes the full reference.
    void set_knob(const std::string &full, const std::string &name, const std::string &value);

  Q_SIGNALS:
    void changed();           // the sheet or the board
    void view_changed();
    void selection_changed();
    void state_changed();     // name, modified, undo...

  private:
    struct Source { // of a clipboard: its subcircuits, and the project they are from
        theseus::Insides insides;
        const Document *document = nullptr;
        int project = 0;
    };
    struct Design {
        theseus::Schematic sheet;
        theseus::Protoboard board;
        theseus::Pcb pcb;
        theseus::Insides insides;
        std::string path; // where the change was made
    };
    theseus::Schematic &current() { return key_.empty() ? project_.schematic : project_.insides.at(key_).sheet; }
    std::string key_of(const std::string &path) const; // nothing if there is no such subcircuit
    void settle(); // after a change: symbols and open tabs
    std::map<std::string, std::string> bring(const Source &);
    void step(std::vector<Design> &from, std::vector<Design> &to);
    void remember(); // for undo
    void announce();
    void set_everywhere(const std::string &ref, const std::string &name, const std::string &value);
    bool is_set(const theseus::Part &, const std::string &name, const std::string &value) const;
    void set(theseus::Part &, const std::string &name, const std::string &value) const;

    theseus::Project project_;
    Selection selection_;
    std::vector<Design> undo_, redo_;
    theseus::View root_ = theseus::View::Sheet;
    std::string path_, key_;
    std::vector<std::string> tabs_;
    int project_number_ = 0; // of those opened in this window
    bool modified_ = false;
    static theseus::Schematic clipboard_;
    static theseus::Protoboard board_clipboard_;
    Source source(const std::vector<theseus::Part> &) const;
    static Source clipboard_source_, board_clipboard_source_;
};

// Moves items. Wires attached to a moved pin or to the end of a moved wire follow it, with a corner where
// needed. The end of a moved wire that sits on a pin that stays, or inside a wire that stays, gets a new wire
// back to where it was.
theseus::Schematic moved(const theseus::Schematic &, const Selection &, theseus::Point by, const theseus::SymbolStore &);
// Quarter turn or mirror around `centre`.
theseus::Schematic transformed(const theseus::Schematic &, const Selection &, theseus::Point centre, bool mirror,
                               const theseus::SymbolStore &);
theseus::Point snap(double x, double y);
// Do new protoboards stand? What was chosen last.
bool vertical_boards();
void set_vertical_boards(bool);
