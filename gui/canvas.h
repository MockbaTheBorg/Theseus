// The sheet. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <optional>

#include "edit_view.h"
#include "render.h"

class Canvas : public EditView {
    Q_OBJECT
  public:
    enum Tool { Select, DrawWire, AddLabel, AddNote, AddNoConnect, Place };

    Canvas(Document &, QWidget *parent = nullptr);

    Tool tool() const { return tool_; }
    void set_tool(Tool);
    void place_module(const std::string &module) override;
    void place_unit(const std::string &ref, int unit); // another unit of a chip on the sheet
    void draw_wire() override { set_tool(DrawWire); }
    void add_note() override { set_tool(AddNote); }
    void add_plot(); // hangs a new plot on the mouse
    void start_move() override;
    void transform(bool mirror) override;
    void flip_corner() override;
    bool drawing() const override;
    void select_net() override;
    theseus::Box selection_box() const override;
    void finish_here() override;
    void take_back() override;
    void cancel() override;
    Selection everything() const override;

    theseus::Box content() const override { return doc_.sheet().bounds(doc_.store); }
    void draw(QPainter &, QSize, double scale, QPointF offset, bool grid) const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void stop_tools() override { set_tool(Select); }
    void hang_clipboard(std::optional<QPointF> grab) override;
    void drop() override {
        if (tool_ == Place)
            drop_ghost();
    }
    void show_hover() override;
    const theseus::Part *part_at(QPointF) const override;

  private:
    const theseus::Schematic &shown() const { return preview_ ? *preview_ : doc_.sheet(); }
    void rebuild(); // what is derived from the sheet
    std::optional<ItemId> item_at(QPointF) const;
    bool connectable(theseus::Point) const; // a pin, wire or label is there
    std::vector<theseus::Wire> corner(theseus::Point from, theseus::Point to) const;
    void click_wire(theseus::Point);
    void finish_wire();
    void drop_ghost();
    void move_to(theseus::Point);
    void ask_label(theseus::Point);
    void ask_note(theseus::Point);
    void update_cursor();

    Tool tool_ = Select;
    QPointF press_;
    bool panning_ = false, dragging_ = false, banding_ = false, following_ = false;
    Qt::MouseButton pan_button_ = Qt::NoButton;
    theseus::Point drag_from_;
    std::optional<theseus::Schematic> preview_; // during a move

    std::vector<theseus::Point> wire_; // corners clicked so far
    bool vertical_first_ = false;
    theseus::Schematic ghost_; // hanging on the mouse, relative to it
    bool ghost_is_paste_ = false;

    std::vector<theseus::Point> junctions_, open_pins_;
    theseus::Netlist netlist_;
    std::string plot_key_; // of the circuit that the plots analyse: those of another are out of date
    QString netlist_error_;

    void show_path(); // another sheet is shown
    std::string path_;
    std::map<std::string, std::pair<double, QPointF>> looks_; // zoom and place of each sheet
};
