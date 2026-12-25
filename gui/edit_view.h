// What the sheet and the protoboard have in common. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QWidget>
#include <optional>

#include "document.h"

class EditView : public QWidget {
    Q_OBJECT
  public:
    explicit EditView(Document &, QWidget *parent);

    virtual void place_module(const std::string &module) = 0; // hangs a new part on the mouse
    virtual void draw_wire() = 0;
    virtual void add_note() = 0;
    void paste() { hang_clipboard({}); }
    void duplicate();
    virtual void start_move() = 0; // the selection follows the mouse until the next click
    virtual void transform(bool mirror) = 0; // turns or mirrors what is being placed, moved or selected
    virtual void flip_corner() = 0;          // of the wire being drawn
    // A wire or track being drawn: it ends at the mouse, or loses its last segment.
    virtual bool drawing() const = 0;
    virtual void finish_here() = 0;
    virtual void take_back() = 0;
    virtual void cancel() = 0;
    virtual Selection everything() const = 0;
    // Wires, tracks and labels of the net of what is selected, or of what is under the mouse.
    virtual void select_net() = 0;

    void stop() { stop_tools(); } // what is being placed or drawn
    void fit();
    void fit_selection();
    void set_grid(bool on) { grid_ = on, update(); }
    void zoom(double factor, QPointF about);
    void zoom(double factor) { zoom(factor, rect().center()); }

    // While a simulation runs nothing can be edited, but buttons can be pressed.
    void set_running(bool);
    // Levels by net name, to colour the wires. Empty: normal colours.
    void set_levels(std::map<std::string, theseus::Level>);
    // What the probes show, by reference.
    void set_readings(std::map<std::string, QString>);
    void set_lights(std::map<std::string, int>); // brightness of the LEDs, 0 to 255
    void set_displays(std::map<std::string, std::string>); // what digits and dot matrices show
    // What the nets of each sheet are called in the simulation, if there are subcircuits.
    void set_inner(std::map<std::string, std::map<std::string, std::string>> inner) { inner_ = std::move(inner); }

    QPointF to_sheet(QPointF) const;
    virtual theseus::Box content() const = 0;
    virtual theseus::Box selection_box() const = 0; // around what is selected
    virtual void draw(QPainter &, QSize, double scale, QPointF offset, bool grid) const = 0; // also for export

  Q_SIGNALS:
    void hover(const QString &);               // text for the status line
    void refused(const QString &why);          // something cannot be done
    void button(const QString &ref, bool down);
    void knob(const QString &ref, const QString &param, const QString &value); // turned or switched while it runs
    void edit_requested();                     // double click on an item
    void open_requested(const QString &ref);   // double click on a part while the simulation runs
    void menu_requested(QPoint global);        // right click, after selecting what is there

  protected:
    void wheelEvent(QWheelEvent *) override;
    void leaveEvent(QEvent *) override;
    void resizeEvent(QResizeEvent *) override;
    void dragEnterEvent(QDragEnterEvent *) override;
    void dragMoveEvent(QDragMoveEvent *) override;
    void dragLeaveEvent(QDragLeaveEvent *) override;
    void dropEvent(QDropEvent *) override;

    void fit_box(const theseus::Box &);
    virtual void stop_tools() = 0;
    // The clipboard hangs on the mouse, held at the point given (in sheet units) or by its middle.
    virtual void hang_clipboard(std::optional<QPointF> grab) = 0;
    // Alt+drag: a copy of the selection hangs where it was grabbed, and drops where the button is let go.
    void copy_drag(QPointF grab);
    void end_copy_drag(bool hanging, bool moved); // the button was let go; hanging: not cancelled meanwhile
    virtual void drop() = 0; // what hangs on the mouse
    virtual void show_hover() = 0;
    virtual const theseus::Part *part_at(QPointF) const = 0;
    void press_part(const theseus::Part &, int pin = -1); // while the simulation runs; the pin nearest the mouse
    void release_part();
    std::optional<QColor> level_colour(const std::string &net) const; // nothing: levels are not shown
    void draw_band(QPainter &) const; // the selection rectangle, if one is being drawn; in pixels

    Document &doc_;
    double scale_ = 0.1; // pixels per unit
    QPointF offset_;     // of the origin, in pixels
    bool fitted_ = false;
    QPointF mouse_;      // last position, in pixels
    QPointF press_;      // where the button went down, in pixels
    bool panning_ = false, dragging_ = false, following_ = false;
    bool banding_ = false; // a rectangle from press_ to mouse_ selects what it touches
    bool grid_ = true;
    bool inside_ = false;

    bool running_ = false;
    std::string pressed_; // button held down
    bool copying_ = false; // an Alt+drag copy hangs on the mouse
    std::map<std::string, theseus::Level> levels_;
    std::map<std::string, QString> readings_;
    std::map<std::string, int> lights_;
    std::map<std::string, std::string> displays_;
    std::map<std::string, std::map<std::string, std::string>> inner_;

  private:
    bool turn_knob(QPointF at, double steps);
    double clicks_ = 0; // of an encoder, not yet whole
};
