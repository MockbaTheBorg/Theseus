// The protoboard. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <optional>

#include "board_render.h"
#include "edit_view.h"

class BoardView : public EditView {
    Q_OBJECT
  public:
    enum Tool { Select, DrawWire, AddNote, Place };

    explicit BoardView(Document &, QWidget *parent = nullptr);

    Tool tool() const { return tool_; }
    void set_tool(Tool);
    void place_module(const std::string &module) override;
    bool place_next();     // a part of the schematic that is not on the board; false if there is none
    void place_board(const std::string &preset = "830");
    void choose_colour(const std::string &); // of the selected wires, or of the next ones
    // The rail that was clicked with the right button: its board, and 0 or 1.
    std::optional<std::pair<int, int>> rail_clicked() const;
    void place_rest();     // Theseus finds places for the remaining parts
    void wire_rest();      // and adds the missing wires
    void draw_wire() override { begin_wire(false); }
    void begin_wire(bool flat);
    void add_note() override { set_tool(AddNote); }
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
    void show_missing(bool on);
    const theseus::Comparison &comparison() const { return comparison_; }

    theseus::Box content() const override { return doc_.board().bounds(doc_.store); }
    void draw(QPainter &, QSize, double scale, QPointF offset, bool grid) const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void stop_tools() override { set_tool(Select); }
    void hang_clipboard(std::optional<QPointF> grab) override;
    void drop() override;
    void show_hover() override;
    const theseus::Part *part_at(QPointF) const override;

  private:
    struct End { // of a wire or of a part with two leads
        ItemId item;
        bool last;
    };
    const theseus::Protoboard &shown() const { return preview_ ? *preview_ : doc_.board(); }
    void rebuild(); // what is derived from the board
    std::optional<ItemId> item_at(QPointF) const;
    std::optional<End> end_at(QPointF) const;
    theseus::Point plug(QPointF) const; // the hole or post nearest to a position
    std::string free_reference(const theseus::Protoboard &, const std::string &prefix) const;
    bool two_leads(const theseus::BoardPart &) const;
    void hang(theseus::Protoboard ghost, bool many);
    theseus::Protoboard with_ghost(Selection *placed = nullptr) const; // the board if it were dropped now
    std::string ghost_problem(const theseus::Protoboard &, const Selection &) const;
    void click_wire(theseus::Point);
    theseus::BoardWire drawn_wire(theseus::Point to) const;
    void move_to(QPointF);
    void finish_move();
    void update_cursor();
    std::string net_at(theseus::Point) const;

    Tool tool_ = Select;
    QPointF press_;
    bool panning_ = false, dragging_ = false, banding_ = false, following_ = false;
    Qt::MouseButton pan_button_ = Qt::NoButton;
    QPointF drag_from_;
    std::optional<End> pulling_;
    std::optional<std::size_t> pushing_; // the segment of the selected flat wire that is moved to the side
    render::Lanes lanes_;
    QPointF clicked_; // with the right button
    std::string colour_; // chosen for new wires, or nothing: they take turns
    theseus::BoardPart oriented(theseus::BoardPart, theseus::Point at) const; // as it fits the board there
    std::optional<std::size_t> segment_at(const theseus::BoardWire &, QPointF) const;
    std::optional<theseus::Protoboard> preview_; // during a move
    std::string refusal_;                        // why it cannot stay like that

    std::vector<theseus::Point> wire_; // clicked so far
    bool flat_ = false, vertical_first_ = false;
    std::size_t next_colour_ = 2;
    theseus::Protoboard ghost_; // hanging on the mouse, relative to it
    bool ghost_is_many_ = false, ghost_from_sheet_ = false;
    std::string ghost_board_; // the kind of board that hangs there
    std::optional<theseus::Point> first_lead_; // plugged in already, the other one follows the mouse

    bool show_missing_ = true;
    theseus::Comparison comparison_;
    theseus::Netlist netlist_;
    std::map<theseus::Point, std::string> strips_;
    std::set<theseus::Point> posts_;
    QString netlist_error_;
    std::string marked_; // the net under the mouse
};
