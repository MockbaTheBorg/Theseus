// The commands of the main window, in one table. SPDX-License-Identifier: AGPL-3.0-or-later
//
// Each command has a stable name, its text and keys, the views it belongs to and what it needs. The menus, the menus
// of the mouse and the list of keys are made from the same commands, so they cannot differ.
#pragma once

#include <QAction>
#include <QKeySequence>
#include <QList>
#include <QMenu>
#include <functional>
#include <initializer_list>
#include <map>
#include <string>
#include <vector>

#include "project.h"

// The views that a command belongs to. In the others it is hidden.
enum Where : unsigned { kOnSheet = 1, kOnBoard = 2, kOnPcb = 4, kNotOnPcb = kOnSheet | kOnBoard, kEverywhere = 7 };

// What a command needs to be enabled.
enum Needs : unsigned {
    kStill = 1,         // no simulation running: it changes the design
    kSelection = 2,     // something selected
    kSheetAndBoard = 4, // a protoboard of a project that also has a schematic
};

struct Command {
    std::string name; // stable, such as "edit.undo": other code and the tests find the command by it
    QString text;     // in the menu, with & before the letter that picks it
    QList<QKeySequence> keys = {};
    unsigned where = kEverywhere;
    unsigned needs = 0; // a command limited to some views also needs kStill
    bool in_view = false; // its keys work only where one draws, so that text fields keep Enter and Backspace
};

class Commands {
  public:
    explicit Commands(QObject *owner) : owner_(owner) {}

    QAction *add(const Command &, std::function<void()> run);
    QAction *add_toggle(const Command &, std::function<void(bool)> run); // a command that is on or off
    // A menu entry that is no command, such as a submenu or a separator, shown only in some views.
    void limit(QAction *, unsigned where);
    QList<QAction *> view_actions() const; // those to add to the views, for their keys

    QAction *operator[](const std::string &name) const; // throws std::out_of_range for an unknown name
    // Puts the commands in a menu, in this order; "-" is a separator.
    void fill(QMenu *, std::initializer_list<const char *> names) const;

    struct State {
        theseus::View view;
        bool running, selection, sheet_and_board;
    };
    void update(const State &) const; // shows and enables each command for the view and the state

    // The commands that have keys, for the list of keys: the menu they are in, their keys, what they do, and where.
    struct Keyed {
        QString menu, keys, text, where;
    };
    std::vector<Keyed> keyed() const;
    QString keys_html() const;     // a table of them, by menu
    QString keys_markdown() const; // the same for the manual

  private:
    struct Entry {
        Command command;
        QAction *action;
    };
    QObject *owner_;
    std::vector<Entry> entries_;
    std::map<std::string, QAction *> by_name_;
    std::vector<std::pair<QAction *, unsigned>> limited_;
    QAction *make(const Command &);
};
