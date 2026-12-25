// The printed circuit board. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <memory>
#include <optional>

#include "edit_view.h"
#include "make_room.h"
#include "smooth.h"
#include "tidy.h"

class PcbView : public EditView {
    Q_OBJECT
  public:
    enum Tool { Select, Route };

    explicit PcbView(Document &, QWidget *parent = nullptr);

    Tool tool() const { return tool_; }
    void set_tool(Tool);
    void place_module(const std::string &module) override; // parts come from the schematic
    void draw_wire() override { set_tool(Route); }
    void add_note() override; // text on the silkscreen of the side that is worked on
    void start_move() override;
    void transform(bool mirror) override; // a quarter turn, or to the other side of the board
    void flip_corner() override;          // of the track being drawn
    bool drawing() const override;
    theseus::Box selection_box() const override;
    void place_via(); // alone, where the mouse is; while drawing, as V
    void place_hole(); // for a screw, of the size of the last one, where the mouse is
    void finish_here() override;
    void take_back() override; // the last segment, and the via, as with undo
    void cancel() override;
    Selection everything() const override;
    void show_missing(bool on);
    void switch_layer(); // and a via where the track being drawn has got to
    void set_side(theseus::Layer); // the same, to one side
    void step_width(int steps);    // of the track being drawn: wider, or narrower when negative
    void update_from_sheet();
    void autoroute(); // the connections that the board still misses
    void route_and_move(); // all of them again, with parts that make room
    void unroute();   // every track and via goes
    void add_zone();  // a copper plane, asking for its net and side
    void remove_zones();
    void fit_outline(); // the edge of the board around the parts and tracks
    void select_net() override; // the tracks and vias of the net of what is selected, or under the mouse
    // Of the tracks that the selected segments and vias belong to, each from one pad or fork to the next, or of their
    // whole nets.
    enum Extent { Tracks, Nets };
    void select_tracks();
    void remove_tracks(Extent); // they become missing connections again
    void reroute(Extent);       // removed, and laid again by the router
    void edit_classes(); // the net classes of the rules
    void edit_route_time(); // how long the router may take
    void lock_parts();      // the selected parts stay where they are when the parts are arranged, or no longer
    void arrange();         // the parts that are not locked go where their connections are short
    void finish_track();    // the track being drawn goes on to the nearest pad of its net that it does not reach yet
    void tidy();            // every run of track pulled tight
    theseus::Layer layer() const { return layer_; }

    theseus::Box content() const override { return doc_.pcb().bounds(doc_.store); }
    void draw(QPainter &, QSize, double scale, QPointF offset, bool grid) const override;

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;
    void keyPressEvent(QKeyEvent *) override;
    void stop_tools() override { set_tool(Select); }
    void hang_clipboard(std::optional<QPointF>) override {}
    void drop() override {}
    void show_hover() override;
    const theseus::Part *part_at(QPointF) const override;

  private:
    // The sides of the board under the mouse: one, or two at a corner.
    enum Edge { None = 0, Left = 1, Top = 2, Right = 4, Bottom = 8 };
    const theseus::Pcb &shown() const { return preview_ ? *preview_ : doc_.pcb(); }
    void rebuild(); // what is derived from the board
    std::optional<ItemId> item_at(QPointF) const;
    int edge_at(QPointF) const; // Edge flags
    static Qt::CursorShape edge_cursor(int edge);
    theseus::Point snapped(QPointF, bool free) const; // to a pad, the end of a track, or the grid
    std::vector<theseus::Track> leg(theseus::Point to) const; // from the last point of the route, at 45 degrees
    // What a click at `to` lays: the leg, or a way around the copper of other nets when the leg would meet it.
    std::vector<theseus::Track> legs_to(theseus::Point to) const;
    const theseus::Wayfinder *finder() const; // made when first needed after each change of the board
    void click_route(theseus::Point);
    void move_to(QPointF);
    void finish_move();
    std::string net_of_pad(std::size_t) const;
    Selection extended(Extent) const;
    std::vector<std::string> selected_nets() const; // of the segments and vias
    std::string net_at(theseus::Point) const; // of the copper on the side worked on at a point
    theseus::Routed route_with_progress(theseus::Pcb &, std::vector<std::string> only = {}, theseus::RoomMade *room = nullptr);
    bool all_locked() const; // the selection is locked parts, which it tells

    Tool tool_ = Select;
    theseus::Layer layer_ = theseus::Front;
    int layers_ = 2; // of the board when it was last looked at
    QPointF press_, drag_from_;
    bool panning_ = false, dragging_ = false, banding_ = false, following_ = false;
    Qt::MouseButton pan_button_ = Qt::NoButton;
    int resizing_ = None; // Edge flags
    std::optional<theseus::Pcb> preview_; // during a move
    std::optional<theseus::Point> route_; // the last point of the track being drawn
    std::string route_net_;               // the net it started on, for the width of its class
    std::optional<int> width_;            // chosen for the track being drawn, instead of that of its class
    struct Step {
        theseus::Point at;
        theseus::Layer layer;
    };
    std::vector<Step> back_; // where the track being drawn was before each step it made, to take them back
    int track_width() const;
    theseus::CopperNets intended_; // what each pad is meant for, by the sheet
    mutable std::unique_ptr<theseus::Wayfinder> finder_;
    mutable std::unique_ptr<theseus::Clearance> clearance_;
    mutable std::optional<std::pair<theseus::Point, std::vector<theseus::Track>>> walked_; // the last legs_to()
    std::optional<ItemId> stretched_;     // a single track or via being dragged, which keeps its joints
    int stretch_to_ = -1;                 // where the dragged track is in the list afterwards
    bool diagonal_first_ = false;

    bool show_missing_ = true;
    theseus::Comparison comparison_;
    theseus::CopperNets nets_;
    std::vector<theseus::ZoneFill> fills_; // of the board as committed
    theseus::Smooth smooth_;               // the same
    std::vector<theseus::PlacedPad> pads_;
    QString error_;
    std::string marked_; // the net under the mouse
};
