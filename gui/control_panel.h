// The front panel of the user's own circuit: its switches, buttons, potentiometers, displays, lights and
// meters in one window, to operate it without looking for them on the sheet. It follows the project by
// itself. In edit mode its elements can be moved, renamed, hidden and, if they are displays, resized.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <map>
#include <vector>

#include "document.h"
#include "panel.h"

class ControlPanel : public panel::Face {
    Q_OBJECT
  public:
    explicit ControlPanel(Document &);

    static bool useful(const Document &); // is there something to operate, or a display?
    void set_running(bool);
    // What lights, displays and meters show, by full reference.
    void show_news(const std::map<std::string, int> &lights, const std::map<std::string, std::string> &displays,
                   const std::map<std::string, QString> &readings);

    bool editing() const { return edit_->isChecked(); }
    void set_editing(bool on) { edit_->setChecked(on); }
    std::vector<std::string> elements() const; // that are shown
    QWidget *control(const std::string &ref) const; // the button, knob or display itself
    QRect place(const std::string &ref) const;      // on the panel, with its name
    QWidget *surface() const { return cover_; }     // takes the mouse in edit mode
    void rename(const std::string &ref, const QString &name); // empty: its reference
    void set_look(const std::string &ref, const QString &look); // such as "slide"; empty: the usual one
    void set_colour(const std::string &ref, const QString &colour);
    void set_key(const std::string &ref, const QString &key); // empty: none
    void hide_element(const std::string &ref, bool hidden = true);
    void arrange(); // forgets the places

    // Presets: snapshots of all switches, potentiometers and encoders, also of hidden ones. They belong to the project.
    void record(const QString &name);  // the positions of now; replaces a preset of that name
    bool recall(const QString &name);  // false: there is none
    void rename_preset(const QString &from, const QString &to);
    void remove_preset(const QString &name);
    void turned(const std::string &ref, int clicks); // an encoder, on the panel or on the sheet
    QString preset() const; // what is printed below: the name of the last one, and if it was changed since

  Q_SIGNALS:
    void button(const QString &ref, bool down);
    void knob(const QString &ref, const QString &param, const QString &value);
    void media(const QString &ref, const QString &file); // a disk goes into a drive; empty: it comes out
    void closed(); // by the user

  protected:
    bool eventFilter(QObject *, QEvent *) override;
    void closeEvent(QCloseEvent *) override;

  private:
    enum Kind { Display, Meter, Light, Media, Knob, Selector, Encoder, Switch, Button, None };
    struct Element {
        std::string ref;
        Kind kind;
        QWidget *box;     // with the name
        QWidget *control;
        QSizeF natural;   // of a display at scale 1
    };
    static Kind kind_of(const theseus::ModuleInfo &);
    static std::vector<std::pair<std::string, const theseus::Part *>> parts(const Document &); // one for each reference
    QString signature() const; // changes when the elements must be made anew
    void rebuild();
    void refresh(); // the positions of switches and knobs
    void fit();     // the panel is never smaller than what is on it
    theseus::PanelItem item(const std::string &ref) const;
    void store(const theseus::PanelItem &); // and the places of all others, which then stay too
    void ask_name(const std::string &ref);
    void ask_key(const std::string &ref);
    bool key(const QKeyEvent &, bool down); // works the push buttons of that key, if there are any
    void menu(int element, QPoint global);
    void media_menu(const std::string &ref, QPoint global);
    void new_media(const std::string &ref);
    std::map<std::string, std::string> positions() const; // of all that a preset keeps
    bool matches(const theseus::Preset &) const;
    void preset_menu();
    void print_foot();
    int at(QPoint) const; // the topmost element, or -1

    Document &doc_;
    panel::Section *board_;
    QWidget *cover_;
    panel::Key *edit_, *arrange_, *presets_;
    panel::Print *hint_;
    std::vector<Element> elements_;
    QString signature_;
    bool running_ = false;
    std::map<std::string, int> turns_; // clicks of the encoders since the circuit started
    std::string preset_;               // the last one that was recalled or recorded
    int chosen_ = -1;
    bool resizing_ = false, dragging_ = false;
    QPoint grab_; // from the corner of the element
};
