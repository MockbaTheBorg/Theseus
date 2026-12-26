// Drives the real window with mouse and keys. SPDX-License-Identifier: AGPL-3.0-or-later
//
// usage: test_gui MODULES FOLDER_OF_THE_PIO_BOARD [FOLDER_FOR_SCREENSHOTS] [searle=FOLDER_OF_THE_SEARLE_Z80]
//
// With searle=, a folder in extras/, the Searle computers are drawn and run too.
#include <QApplication>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QPainter>
#include <QInputMethodEvent>
#include <QMenu>
#include <QMenuBar>
#include <QSettings>
#include <QStyleFactory>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QComboBox>
#include <QLineEdit>
#include <QtTest/QTest>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <set>
#include <QTimer>

#include "copper_pdf.h"
#include "main_window.h"
#include "supply_window.h"
#include "wire_list.h"
#include "theseus/image.h"
#include "theme.h"

using namespace theseus;

namespace {

int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(failures++, std::printf("line %d: %s\n", __LINE__, #x), std::fflush(stdout)))

QString shots;
void shoot(QWidget &w, const char *name) {
    if (!shots.isEmpty())
        w.grab().save(shots + "/" + name + ".png");
}

std::string text_of(const Vt100 &vt) {
    std::string all;
    for (int r = 0; r < Vt100::kRows; r++) {
        std::string s;
        for (const Vt100::Cell &c : vt.row(r))
            s += static_cast<char>(c.ch);
        s.erase(s.find_last_not_of(' ') + 1);
        all += s + "\n";
    }
    return all;
}

void terminal_screen() {
    Vt100 vt;
    vt.write("\x1b[2J\x1b[5;10Hhello\x1b[1;31mred\x1b[0m\r\n\x1b[6n");
    CHECK(vt.row(4)[9].ch == 'h' && vt.row(4)[14].ch == 'r' && vt.row(4)[14].fg == 1 && vt.row(4)[14].bold);
    CHECK(vt.take_answers() == "\x1b[6;1R");
    vt.write("\x1b[5;10H\x1b[2P\x1b[1@");
    CHECK(vt.row(4)[9].ch == ' ' && vt.row(4)[10].ch == 'l');
    vt.write("\x1b[24;1H\n\nlast");
    CHECK(vt.history().size() == 2 && vt.row(23)[0].ch == 'l' && vt.row(2)[10].ch == 'l');
    vt.write("\x1b[99999999999;1H\x1b[;;;;;;;;;;;;;;m\x1b[-5X"); // nonsense must not hurt
}

// New line mode: a line feed alone also goes to the start of the line, from the parameter or from ESC [20h, and
// the parameter's choice outlives a clear of the screen.
void terminal_new_line() {
    Vt100 vt;
    vt.write("ab\ncd");
    CHECK(vt.row(1)[2].ch == 'c');
    vt.write("\x1b[20h\nef\x1b[20l\ngh");
    CHECK(vt.row(2)[0].ch == 'e' && vt.row(3)[2].ch == 'g');
    Terminal t;
    t.set_new_line(true);
    t.reset();
    t.write("ab\ncd");
    CHECK(t.screen().row(1)[0].ch == 'c');
}

// A slow clock writes 0x5A to address 0. The byte must be there after the power was off.
void eeprom(const Library &lib) {
    QTemporaryDir folder;
    const std::filesystem::path path = folder.path().toStdString(), file = path / "memory/U1.bin";
    theseus::Json c = theseus::Json::parse(R"({"theseus": 1, "components": {
        "X1": {"module": "clock", "params": {"frequency": "50"}}, "U1": {"module": "28c256"},
        "P1": {"module": "vcc"}, "P2": {"module": "gnd"}},
        "nets": {"WE": ["X1.OUT", "U1.WE"],
        "VCC": ["P1.1", "U1.VCC", "U1.OE", "U1.D1", "U1.D3", "U1.D4", "U1.D6"],
        "GND": ["P2.1", "U1.GND", "U1.CE", "U1.D0", "U1.D2", "U1.D5", "U1.D7"]}})");
    for (int i = 0; i < 15; i++)
        c["nets"]["GND"].push_back("U1.A" + std::to_string(i));
    Runner r;
    auto first_byte = [&] {
        std::vector<std::uint8_t> m(32768);
        load_image(file.string(), m);
        return m[0];
    };
    auto run = [&] {
        Runner::Options o;
        o.speed = 0;
        r.start(c, path, lib, o);
        CHECK(QTest::qWaitFor([&] { return r.take_news(false).now > 60 * kMs; }, 10000));
        r.stop();
        const auto n = r.take_news(false);
        CHECK(!n.error);
    };
    run();
    CHECK(std::filesystem::file_size(file) == 32768 && first_byte() == 0x5a);
    std::vector<std::uint8_t> m(32768, 0x11); // an Intel HEX file stays one
    save_image(file.string(), m, true);
    run();
    std::fill(m.begin(), m.end(), 0);
    load_image(file.string(), m);
    CHECK(m[0] == 0x5a && m[1] == 0x11 && m[32767] == 0x11 && std::filesystem::file_size(file) > 32768);
}

// Dead keys deliver text through the input method.
void composed_text() {
    Terminal t;
    QByteArray got;
    QObject::connect(&t, &Terminal::typed, [&](const QByteArray &b) { got += b; });
    for (const char16_t *s : {u"\"", u"'", u"\u00c4", u"\u00e9", u"\u00df"}) {
        QInputMethodEvent e;
        e.setCommitString(QString::fromUtf16(s));
        QApplication::sendEvent(&t, &e);
    }
    CHECK(got == "\"'\"A'e\xdf");
    CHECK(static_cast<QWidget &>(t).inputMethodQuery(Qt::ImEnabled).toBool());
}

struct Hand { // works on the sheet in its own coordinates
    MainWindow &w;
    EditView &view() const {
        return w.document().view() == View::Board ? static_cast<EditView &>(w.board())
               : w.document().view() == View::Pcb ? static_cast<EditView &>(w.pcb())
                                                  : w.canvas();
    }
    QPoint at(Point p) const {
        EditView &c = view();
        const QPointF o = c.to_sheet({0, 0}), x = c.to_sheet({1000, 0});
        const double scale = 1000 / (x.x() - o.x());
        return QPoint(int(std::lround((p.x - o.x()) * scale)), int(std::lround((p.y - o.y()) * scale)));
    }
    void move(Point p) { QTest::mouseMove(&view(), at(p)); }
    // A move with no button held, which QTest::mouseMove does not always deliver.
    void hover(Point p) {
        const QPointF local = at(p);
        QMouseEvent e(QEvent::MouseMove, local, view().mapToGlobal(local), Qt::NoButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(&view(), &e);
    }
    void click(Point p) {
        move(p);
        QTest::mouseClick(&view(), Qt::LeftButton, {}, at(p));
    }
    void drag(Point a, Point b, Qt::KeyboardModifiers m = {}) {
        move(a);
        QTest::mousePress(&view(), Qt::LeftButton, m, at(a));
        move({(a.x + b.x) / 2, (a.y + b.y) / 2});
        move(b);
        QTest::mouseRelease(&view(), Qt::LeftButton, m, at(b));
    }
    void key(Qt::Key k, Qt::KeyboardModifiers m = {}) { QTest::keyClick(&w, k, m); }
    // As the keyboard does: to the widget that has the focus, here the view.
    void type(Qt::Key k) { QTest::keyClick(QApplication::focusWidget(), k); }
};

void drawing(MainWindow &w, const Library &lib) {
    const SymbolStore store(lib);
    Hand h{w};
    auto sheet = [&]() -> const Schematic & { return w.document().sheet(); };
    auto nets = [&] { return extract_netlist(sheet(), store).pin_nets; };

    // A pull-up, a button to ground and a gate, as a person would draw them.
    w.canvas().place_module("resistor");
    h.click({0, 0});
    CHECK(sheet().parts.size() == 1 && sheet().parts[0].ref == "R1" && w.canvas().tool() == Canvas::Select);
    h.key(Qt::Key_P);
    h.click({0, -381});
    h.key(Qt::Key_Escape);
    w.canvas().place_module("button");
    h.key(Qt::Key_R);
    h.click({0, 1270});
    h.key(Qt::Key_P, Qt::ShiftModifier);
    h.click({0, 1778});
    h.key(Qt::Key_Escape);
    CHECK(sheet().parts.size() == 4);
    h.click({0, 381}); // an open pin starts a wire
    CHECK(w.canvas().tool() == Canvas::DrawWire);
    h.click({0, 762}); // and another ends it
    h.key(Qt::Key_Escape);
    CHECK(sheet().wires.size() == 1);

    w.canvas().place_module("74hct04");
    h.click({2540, 1270});
    CHECK(sheet().parts.back().unit == 1 && w.canvas().tool() == Canvas::Place); // the next gate follows
    h.key(Qt::Key_Escape);
    h.key(Qt::Key_W);
    h.click({1778, 1270});
    h.key(Qt::Key_Slash);
    h.click({0, 508}); // up, around the corner, ending on the first wire
    h.key(Qt::Key_Escape);
    // Backspace takes back a corner, Enter ends the wire where the mouse is.
    {
        const Schematic kept = sheet();
        h.key(Qt::Key_W);
        h.click({10160, 10160});
        h.click({11176, 10160});
        h.type(Qt::Key_Backspace);
        CHECK(w.canvas().drawing());
        h.hover({10160, 11176});
        h.type(Qt::Key_Return);
        CHECK(!w.canvas().drawing() && sheet().wires.size() == kept.wires.size() + 1);
        CHECK(std::any_of(sheet().wires.begin(), sheet().wires.end(), [](const Wire &x) {
            return std::minmax(x.a, x.b) == std::minmax(Point{10160, 10160}, Point{10160, 11176});
        }));
        h.key(Qt::Key_Escape);
        w.document().commit(Schematic(kept));
    }
    auto n = nets();
    CHECK((!n[{"U1", "1A"}].empty() && n[{"U1", "1A"}] == n[{"R1", "2"}]));
    CHECK((n[{"SW1", "2"}] == n[{"R1", "2"}]) || (n[{"SW1", "1"}] == n[{"R1", "2"}]));
    CHECK(sheet().junctions(store).size() == 1);
    shoot(w, "drawing");
    // U selects every wire of the net of the one selected; G hides the grid and shows it again.
    {
        const Netlist list = extract_netlist(sheet(), store);
        w.document().select({{ItemId::Wire, 0}});
        h.key(Qt::Key_U);
        const Selection &sel = w.document().selection();
        CHECK(sel.contains({ItemId::Wire, 0}) &&
              std::size_t(std::count(list.wire_nets.begin(), list.wire_nets.end(), list.wire_nets[0])) ==
                  std::size_t(std::count_if(sel.begin(), sel.end(), [](const ItemId &i) { return i.kind == ItemId::Wire; })));
        h.key(Qt::Key_Home, Qt::ShiftModifier); // zoom to the selection
        const QAction *grid = w.findChild<QAction *>("view.grid");
        const bool on = grid->isChecked();
        h.key(Qt::Key_G);
        CHECK(grid->isChecked() != on);
        h.key(Qt::Key_G);
        CHECK(grid->isChecked() == on);
        w.document().select({});
    }

    // Dragging keeps the connections, undo brings back the place.
    const Schematic before = sheet();
    h.drag({2540, 1270}, {3048, 2032});
    CHECK(sheet().parts.back().place.at == (Point{3048, 2032}));
    n = nets();
    CHECK((n[{"U1", "1A"}] == n[{"R1", "2"}] && !n[{"U1", "1A"}].empty()));
    h.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(sheet().parts.back().place.at == before.parts.back().place.at && sheet().wires.size() == before.wires.size());
    h.key(Qt::Key_Z, Qt::ControlModifier | Qt::ShiftModifier);
    CHECK(sheet().parts.back().place.at == (Point{3048, 2032}));

    // A dragged wire takes along the wires and labels on its ends, and stays on the pins that stay.
    {
        Schematic s;
        s.parts.push_back({"R9", "resistor", 1, {.at = {0, 0}}, {}}); // pins at y -381 and 381
        s.wires = {{{0, 381}, {0, 1016}}, {{0, 1016}, {1270, 1016}}, {{1270, 1016}, {1270, 1778}},
                   {{0, -381}, {1270, -381}}};
        s.labels.push_back({"END", {1270, 1778}});
        auto has = [](const Schematic &x, Wire w) {
            return std::any_of(x.wires.begin(), x.wires.end(), [&](const Wire &v) {
                return (v.a == w.a && v.b == w.b) || (v.a == w.b && v.b == w.a);
            });
        };
        Schematic m = moved(s, {{ItemId::Wire, 1}}, {0, 254}, store);
        CHECK(has(m, {{0, 381}, {0, 1270}}) && has(m, {{0, 1270}, {1270, 1270}}) &&
              has(m, {{1270, 1270}, {1270, 1778}}) && m.wires.size() == 4);
        m = moved(s, {{ItemId::Wire, 3}}, {254, -254}, store); // its end leaves the pin
        CHECK(has(m, {{254, -635}, {1524, -635}}) && has(m, {{0, -381}, {0, -635}}) &&
              has(m, {{0, -635}, {254, -635}}));
        m = moved(s, {{ItemId::Wire, 2}}, {508, 0}, store); // the label goes along
        CHECK(m.labels[0].at == (Point{1778, 1778}) && has(m, {{0, 1016}, {1778, 1016}}));
    }

    // By hand: the wire from R1 to SW1 has both ends on pins and a wire ending in its middle.
    {
        auto n0 = nets();
        const std::size_t wires = sheet().wires.size();
        h.click({0, 635});
        h.drag({0, 635}, {1016, 635});
        auto n1 = nets();
        CHECK(sheet().wires.size() > wires);
        CHECK((n1[{"U1", "1A"}] == n1[{"R1", "2"}] && !n1[{"R1", "2"}].empty()));
        CHECK((n1[{"SW1", "1"}] == n1[{"R1", "2"}]) || (n1[{"SW1", "2"}] == n1[{"R1", "2"}]));
        CHECK(n1.size() == n0.size());
        h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(sheet().wires.size() == wires);
    }

    // Copy and paste gives new references.
    h.key(Qt::Key_A, Qt::ControlModifier);
    h.key(Qt::Key_C, Qt::ControlModifier);
    h.key(Qt::Key_V, Qt::ControlModifier);
    h.click({2540, 6350});
    CHECK(sheet().parts.size() == 10 && sheet().free_reference("R") == "R3" && sheet().free_reference("U") == "U3");
    h.key(Qt::Key_Delete);
    CHECK(sheet().parts.size() == 5);

    // Alt+drag leaves the part where it is and drops a copy where the button is let go.
    const auto r = std::find_if(sheet().parts.begin(), sheet().parts.end(), [](const Part &p) { return p.ref.starts_with("R"); });
    CHECK(r != sheet().parts.end());
    const Part original = *r;
    const Point there = original.place.at + Point{0, 7620};
    h.drag(original.place.at, there, Qt::AltModifier);
    CHECK(sheet().parts.size() == 6 && w.canvas().tool() == Canvas::Select);
    CHECK(sheet().parts.back().place.at == there && sheet().parts.back().ref != original.ref);
    const auto same = [&](const Part &p) { return p.ref == original.ref && p.place.at == original.place.at; };
    CHECK(std::count_if(sheet().parts.begin(), sheet().parts.end(), same) == 1);
    h.drag(original.place.at, original.place.at, Qt::AltModifier); // no move, no copy
    CHECK(sheet().parts.size() == 6 && w.canvas().tool() == Canvas::Select);
    h.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(sheet().parts.size() == 5);
}

// An LED with a resistor, built on a board by hand, and then from its schematic.
void protoboard(MainWindow &w) {
    Document &d = w.document();
    Hand h{w};
    auto board = [&]() -> const Protoboard & { return d.board(); };
    auto hole = [](char row, int column) {
        return Point{column * kPitch, (row >= 'f' ? Board::kTop + 'j' - row : Board::kBottom + 'e' - row) * kPitch};
    };
    set_vertical_boards(false);
    Project p;
    p.name = "Board only";
    p.has_sheet = false;
    p.has_board = true;
    p.board.boards = {Board{}};
    d.reset(std::move(p));
    w.board().fit();
    QTest::qWait(20);
    CHECK(w.board().isVisible() && !w.canvas().isVisible());
    w.board().zoom(0.6); // room for the supply

    QObject::connect(&w.board(), &EditView::refused, &w, [](const QString &why) { std::printf("[%s] ", qPrintable(why)), std::fflush(stdout); });
    w.board().place_module("bench-supply");
    h.click({20 * kPitch, -12 * kPitch});
    CHECK(board().parts.size() == 1);
    w.board().place_module("resistor");
    h.click(hole('c', 10));
    CHECK(board().parts.size() == 1); // the other lead is still in the hand
    h.click(hole('c', 15));
    CHECK(board().parts.size() == 2 && board().parts[1].second == hole('c', 15));
    w.board().place_module("led");
    h.click(hole('c', 10)); // taken
    h.click(hole('b', 16)); // the cathode
    h.click(hole('b', 15));
    CHECK(board().parts.size() == 3 && board().parts[2].place.at == hole('b', 16));
    Point plus, minus;
    for (const PlugPoint &q : plug_points(board().parts[0], d.store)) {
        const std::string &pin = d.store.module("bench-supply")->pins[q.pin].name;
        (pin == "OUT1+" ? plus : pin == "OUT1-" ? minus : plus) = pin.starts_with("OUT1") ? q.at : plus;
    }
    h.click(hole('a', 10)); // a free hole starts a wire
    CHECK(w.board().tool() == BoardView::DrawWire);
    h.click(plus);
    h.key(Qt::Key_Escape);
    h.key(Qt::Key_W, Qt::ShiftModifier);
    h.click(hole('e', 16));
    h.click(hole('a', 40));
    h.key(Qt::Key_Escape);
    CHECK(board().wires.size() == 2 && board().wires[1].flat && board().wires[1].points.size() == 3);
    h.drag(hole('a', 40), minus); // the end of the wire goes to the other connector
    CHECK(board().wires[1].points.back() == minus);
    h.click(hole('d', 12));
    h.click(hole('d', 12)); // both ends in one hole: nothing happens
    h.key(Qt::Key_Escape);
    h.key(Qt::Key_Escape);
    CHECK(board().wires.size() == 2);
    // Backspace drops the start of a wire, Enter ends it at the hole under the mouse.
    h.key(Qt::Key_W);
    h.click(hole('d', 12));
    h.type(Qt::Key_Backspace);
    CHECK(!w.board().drawing());
    h.click(hole('d', 12));
    h.hover(hole('d', 20));
    h.type(Qt::Key_Return);
    CHECK(board().wires.size() == 3 && board().wires[2].points.back() == hole('d', 20));
    h.key(Qt::Key_Z, Qt::ControlModifier);
    h.key(Qt::Key_Escape);
    CHECK(board().wires.size() == 2);
    // A wire may end on the pin of a header, as a Dupont wire does.
    w.board().place_module("pin-header-1x03");
    h.click(hole('c', 45));
    CHECK(board().parts.size() == 4 && board().parts[3].module == "pin-header-1x03");
    h.click(hole('c', 46));
    CHECK(w.board().drawing());
    h.click(hole('a', 50));
    CHECK(board().wires.size() == 3 && board().wires[2].points.front() == hole('c', 46));
    h.key(Qt::Key_Escape);
    h.key(Qt::Key_Z, Qt::ControlModifier);
    h.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(board().wires.size() == 2 && board().parts.size() == 3);
    shoot(w, "board");

    // It lights, and a part cannot be put on another one.
    CHECK(w.run());
    QTest::qWait(300);
    CHECK(d.netlist().circuit["nets"].size() == 3);
    shoot(w, "board-running");
    w.stop();
    w.supply("PSU1")->close();
    w.activateWindow(); // shortcuts need it
    CHECK(QTest::qWaitForWindowActive(&w));
    h.drag({(10 + 15) * kPitch / 2, hole('c', 10).y}, {(10 + 15) * kPitch / 2, hole('b', 10).y - 0});
    CHECK(board().parts[1].place.at == hole('c', 10)); // b15 is taken by the LED
    h.drag({(10 + 15) * kPitch / 2, hole('c', 10).y}, {(10 + 15) * kPitch / 2, hole('d', 10).y});
    CHECK(board().parts[1].place.at == hole('d', 10) && board().parts[1].second == hole('d', 15));
    h.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(board().parts[1].place.at == hole('c', 10));
    // Alt+drag plugs in a copy.
    h.drag(hole('c', 12), hole('c', 27), Qt::AltModifier); // grabbed on the body
    CHECK(board().parts.size() == 4 && board().parts[1].place.at == hole('c', 10));
    CHECK(board().parts[3].place.at == hole('c', 25) && board().parts[3].second == hole('c', 30));
    CHECK(board().parts[3].ref != board().parts[1].ref && w.board().tool() == BoardView::Select);
    h.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(board().parts.size() == 3);

    // The same from a schematic: parts one by one, then by Theseus.
    Project q;
    q.name = "Both";
    Schematic &s = q.schematic;
    s.parts = {{"#PWR", "vcc", 1, {{0, 0}, 0, false}, {}},        {"#PWR", "gnd", 1, {{2540, 0}, 0, false}, {}},
               {"R1", "resistor", 1, {{5080, 0}, 0, false}, {}},  {"D1", "led", 1, {{7620, 0}, 0, false}, {}},
               {"U1", "74hct04", 1, {{10160, 0}, 0, false}, {}},  {"U1", "74hct04", 7, {{12700, 0}, 0, false}, {}}};
    const char *const nets[] = {"VCC", "GND", "VCC|MID", "GND|MID", "GND|OUT"};
    for (const PlacedPin &x : placed_pins(s, d.store)) {
        const std::string name = x.part == 5 ? (x.pin->number == "14" ? "VCC" : "GND") : "";
        const QStringList two = QString(x.part < 5 ? nets[x.part] : "").split('|');
        s.labels.push_back({name.empty() ? two[two.size() > 1 && x.pin->number == "2"].toStdString() : name, x.at, 0});
    }
    d.reset(std::move(q));
    h.key(Qt::Key_2, Qt::ControlModifier);
    CHECK(d.view() == View::Board && board().boards.size() == 1 && w.board().comparison().parts.size() == 5);
    w.board().fit();
    QTest::qWait(20);
    h.key(Qt::Key_N);
    h.click(hole('e', 5)); // the chip comes first
    CHECK(board().parts.size() == 1 && board().parts[0].module == "74hct04" && w.board().tool() == BoardView::Place);
    h.key(Qt::Key_Escape);
    w.board().place_rest();
    CHECK(board().parts.size() == 5 && w.board().comparison().parts.empty() && !w.board().comparison().missing.empty());
    w.board().wire_rest();
    CHECK(w.board().comparison().problems.empty());
    shoot(w, "board-from-sheet");
    const QPointF near = QPointF(h.at(hole('e', 8)));
    w.board().zoom(2.6, near);
    h.move(hole('a', 5)); // shows what is connected there
    QTest::qWait(20);
    shoot(w, "board-close");
    w.board().fit();
    d.set_param("R1", "ohms", "330"); // one part, two pictures
    {
        // Values that no part has are refused where they are typed.
        for (int i = 0; i < int(board().parts.size()); i++)
            if (board().parts[i].ref == "R1")
                d.select({{ItemId::Part, i}});
        QTest::qWait(20);
        auto type = [&](const QString &text) {
            for (QComboBox *c : w.findChildren<QComboBox *>())
                if (c->isEditable() && c->itemText(0) != "" && c->currentText().startsWith("330")) {
                    c->lineEdit()->setText(text);
                    Q_EMIT c->lineEdit()->editingFinished();
                    return true;
                }
            return false;
        };
        CHECK(type("99999G") && d.part("R1")->params.at("ohms") == "330");
        CHECK(type("-5") && d.part("R1")->params.at("ohms") == "330");
        CHECK(type("3k3") && d.part("R1")->params.at("ohms") == "3k3");
        d.set_param("R1", "ohms", "330");
    }
    h.key(Qt::Key_1, Qt::ControlModifier);
    CHECK(d.view() == View::Sheet && d.part("R1")->params.at("ohms") == "330");
    h.key(Qt::Key_2, Qt::ControlModifier);
    h.key(Qt::Key_A, Qt::ControlModifier);
    h.key(Qt::Key_Delete);
    CHECK(board().empty() && d.sheet().parts.size() == 6);
    w.check();
}

QAction *action(QMenu &m, const QString &begin) {
    for (QAction *a : m.actions()) {
        if (a->text().remove('&').startsWith(begin))
            return a;
        if (a->menu())
            if (QAction *found = action(*a->menu(), begin))
                return found;
    }
    return nullptr;
}

// A part of several sizes takes another one in its properties; the drawers show it once.
void sizes(MainWindow &w) {
    Document &d = w.document();
    Schematic s;
    s.parts.push_back({"J1", "pin-header-1x02", 1, {{0, 0}, 0, false}, {}, {}, false});
    d.commit(s);
    d.set_size("J1", "2x03");
    CHECK(d.sheet().parts[0].module == "pin-header-2x03");
    d.set_size("J1", "9x99"); // no such size
    CHECK(d.sheet().parts[0].module == "pin-header-2x03");
    d.undo();
    CHECK(d.sheet().parts[0].module == "pin-header-1x02");

    // The menu of a jumper moves its shunts; in two rows each pair has its own.
    s.parts = {{"JP1", "jumper-1x03", 1, {{0, 0}, 0, false}, {}, {}, false}, {"JP2", "jumper-2x03", 1, {{5080, 0}, 0, false}, {}, {}, false}};
    d.commit(s);
    auto shunt = [&](int part, const QString &text) {
        d.select({{ItemId::Part, part}});
        std::unique_ptr<QMenu> m(w.sheet_menu());
        QAction *a = action(*m, text);
        CHECK(a != nullptr);
        if (a)
            a->trigger();
    };
    shunt(0, "On 2-3");
    CHECK(d.sheet().parts[0].params.at("shunts") == "2-3");
    shunt(0, "Off");
    CHECK(d.sheet().parts[0].params.at("shunts").empty());
    shunt(1, "On 5-6");
    CHECK(d.sheet().parts[1].params.at("shunts") == "1-2,5-6");
    shunt(1, "On 1-2");
    CHECK(d.sheet().parts[1].params.at("shunts") == "5-6");
    shunt(0, "On 1-2");
    d.select({});
    w.findChild<QAction *>("view.fit")->trigger();
    shoot(w, "jumpers");
    d.reset({});
}

// Plots on the sheet: computed when asked, out of date when the circuit changes, also on inner sheets.
void plots(MainWindow &w, const QString &folder) {
    Document &d = w.document();
    Hand h{w};
    auto key = [&] { return circuit_key(plot_netlist(d.sheet(), d.project().insides, d.store)); };
    CHECK(w.open(folder + "/../opamp-filter/opamp-filter.theseus"));
    w.canvas().fit();
    QTest::qWait(20);
    CHECK(d.sheet().plots.size() == 2 && d.sheet().plots[0].result.made_from == key()); // the example is up to date
    shoot(w, "plots");
    d.select({{ItemId::Plot, 0}});
    w.findChild<QAction *>("edit.properties")->trigger();
    QTest::qWait(50);
    shoot(w, "plot-properties");
    d.select({});
    d.set_param("R1", "ohms", "20k");
    CHECK(d.sheet().plots[0].result.made_from != key());
    w.findChild<QAction *>("simulate.plots")->trigger();
    const PlotResult &r = d.sheet().plots[0].result;
    CHECK(r.made_from == key() && r.error.empty() && r.traces.size() == 2);
    CHECK(std::any_of(r.marks.begin(), r.marks.end(), [](const std::string &m) { return m.starts_with("OUT: −3 dB at 6"); }));
    d.undo();
    CHECK(d.sheet().plots[0].result.made_from != key()); // undone: the old result is out of date again
    d.undo();
    CHECK(d.sheet().plots[0].result.made_from == key());

    // A new plot guesses its source and its net, and is computed alone when it is selected.
    w.findChild<QAction *>("place.plot")->trigger();
    CHECK(w.canvas().tool() == Canvas::Place);
    h.click({2540, 22860});
    CHECK(d.sheet().plots.size() == 3 && w.canvas().tool() == Canvas::Select);
    const Plot &added = d.sheet().plots[2];
    CHECK(added.setting("source") == "SG1" && added.setting("output") == "OUT" && added.result.made_from.empty());
    CHECK((d.selection() == Selection{{ItemId::Plot, 2}}));
    w.findChild<QAction *>("simulate.plots")->trigger();
    CHECK(d.sheet().plots[2].result.error.empty() && !d.sheet().plots[2].result.traces.empty());
    {
        std::unique_ptr<QMenu> m(w.sheet_menu());
        CHECK(action(*m, "Compute the plots") != nullptr);
    }
    h.key(Qt::Key_Delete);
    CHECK(d.sheet().plots.size() == 2);

    // On an inner sheet a plot sees that sheet alone: its pins lead nowhere.
    Project empty;
    d.reset(std::move(empty));
    Schematic s;
    s.parts.push_back({"U1", "sub:" + d.add_inside(new_inside(*d.store.module("74hct04"))), 1, {{0, 0}, 0, false}, {}, {}, false});
    d.commit(s);
    CHECK(d.open("U1"));
    s = d.sheet();
    const int x = 30000;
    s.parts.push_back({"SG1", "signal-generator", 1, {{x, 0}, 0, false}, {}, {}, false});
    s.parts.push_back({"#PWR", "gnd", 1, {{x, 508}, 0, false}, {}, {}, false});
    s.parts.push_back({"R1", "resistor", 1, {{x + 2540, 0}, 0, false}, {}, {}, false});
    s.parts.push_back({"C1", "capacitor", 1, {{x + 5080, 0}, 0, false}, {}, {}, false});
    s.parts.push_back({"#PWR", "gnd", 1, {{x + 5080, 381}, 0, false}, {}, {}, false});
    for (const auto &[net, at] : {std::pair{"IN", Point{x, -508}}, {"IN", {x + 2540, -381}}, {"OUT", {x + 2540, 381}}, {"OUT", {x + 5080, -381}}})
        s.labels.push_back({net, at, 0});
    Plot p;
    p.at = {x, 2540};
    p.settings = {{"source", "SG1"}, {"output", "OUT"}};
    s.plots.push_back(p);
    d.commit(s);
    CHECK(d.compute_plots(false) == 0);
    CHECK(d.sheet().plots[0].result.marks.size() == 2 && d.sheet().plots[0].result.marks[1] == "−3 dB at 159 Hz");
    d.reset({});
}

// On Linux Help puts Theseus into the menu of the desktop, with the place of this program, and takes it away again.
void desktop_entry(MainWindow &w) {
#ifdef Q_OS_LINUX
    QTemporaryDir home; // not the user's own
    qputenv("XDG_DATA_HOME", home.path().toUtf8());
    QAction *a = w.findChild<QAction *>("help.desktop_menu");
    CHECK(a);
    Q_EMIT w.menuBar()->actions().back()->menu()->aboutToShow(); // Help, now looking at the folder above
    CHECK(!a->isChecked());
    a->trigger();
    QFile entry(home.filePath("applications/theseus.desktop"));
    CHECK(a->isChecked() && entry.open(QIODevice::ReadOnly));
    const QString text = QString::fromUtf8(entry.readAll());
    CHECK(text.contains("Exec=\"" + QCoreApplication::applicationDirPath() + "/theseus-gui\" %f") &&
          text.contains("MimeType=application/x-theseus;"));
    CHECK(QFile::exists(home.filePath("icons/hicolor/scalable/apps/theseus.svg")) &&
          QFile::exists(home.filePath("mime/packages/theseus.xml")));
    a->trigger();
    CHECK(!a->isChecked() && !QFile::exists(entry.fileName()) && !QFile::exists(home.filePath("mime/packages/theseus.xml")));
    qunsetenv("XDG_DATA_HOME");
#else
    CHECK(!w.findChild<QAction *>("help.desktop_menu"));
#endif
}

// The colour and size of an LCD come from its right-click menu.
void display_menu(MainWindow &w) {
    Hand h{w};
    Document &d = w.document();
    d.reset({});
    w.canvas().place_module("lcd-character");
    h.click({0, 0});
    h.key(Qt::Key_Escape);
    CHECK(d.sheet().parts.size() == 1);
    d.select({{ItemId::Part, 0}});
    auto choose = [&](const QString &text) {
        std::unique_ptr<QMenu> m(w.sheet_menu());
        QAction *a = action(*m, text);
        CHECK(a && a->isEnabled() && !a->isChecked());
        if (a)
            a->trigger();
    };
    choose("Blue with white dots");
    choose("20x4");
    const auto &params = d.sheet().parts[0].params;
    CHECK(params.at("colour") == "blue" && params.at("size") == "20x4");
    {
        std::unique_ptr<QMenu> m(w.sheet_menu());
        QAction *a = action(*m, "Blue with white dots");
        CHECK(a && a->isChecked());
    }
    d.reset({});
}

// Boards that stand, snap together and come apart; wires with corners, colours and lengths.
void boards(MainWindow &w) {
    Document &d = w.document();
    Hand h{w};
    auto board = [&]() -> const Protoboard & { return d.board(); };
    set_vertical_boards(true);
    Project p;
    p.name = "Standing";
    p.has_sheet = false;
    p.has_board = true;
    d.reset(std::move(p));
    w.board().fit();
    w.board().zoom(0.35);
    QTest::qWait(20);
    w.board().place_board();
    h.click({0, 0});
    CHECK(board().boards.size() == 1 && board().boards[0].vertical && w.board().tool() == BoardView::Select);
    w.board().place_board("strip");
    h.click({20 * kPitch, 2 * kPitch}); // close to the right side of the first
    CHECK(board().boards.size() == 2);
    if (board().boards.size() != 2)
        return;
    CHECK(board().boards[1].at.x == board().boards[0].area().right && board().boards[1].at.y == board().boards[0].at.y);
    CHECK(board().boards[1].group && board().boards[1].group == board().boards[0].group);
    w.board().place_board("rail");
    h.key(Qt::Key_R); // lies down, and that is remembered
    CHECK(!vertical_boards());
    h.key(Qt::Key_R);
    CHECK(vertical_boards());
    h.click({29 * kPitch, 0});
    CHECK(board().boards.size() == 3 && board().boards[2].vertical && board().boards[2].holes().size() == 100);

    // A chip stands on them, along the strip.
    const auto hole = [&](int on, int column, int row) { return board().boards[on].hole(column, row); };
    w.board().place_module("74hct04");
    h.click(hole(0, 10, Board::kBottom));
    CHECK(board().parts.size() == 1 && board().parts[0].place.rotation == 3);
    h.key(Qt::Key_Escape);
    w.board().place_module("resistor");
    h.click(hole(1, 10, 6));
    h.click(hole(1, 14, 6));
    CHECK(board().parts.size() == 2);
    h.key(Qt::Key_Escape);

    // A flat wire with two corners on its way.
    h.key(Qt::Key_W, Qt::ShiftModifier);
    QTest::keyClick(&w.board(), Qt::Key_5); // green
    const Point from = hole(0, 30, 16), to = hole(1, 40, 7);
    h.click(from);
    const Point corner{from.x + 3 * kPitch, from.y - 4 * kPitch};
    h.move(corner);
    QTest::mouseClick(&w.board(), Qt::LeftButton, Qt::ShiftModifier, h.at(corner));
    h.click(to);
    h.key(Qt::Key_Escape);
    h.key(Qt::Key_Escape);
    CHECK(board().wires.size() == 1 && board().wires[0].flat && board().wires[0].points.size() >= 4 && board().wires[0].colour == "green");
    if (board().wires.empty())
        return;
    for (std::size_t k = 1; k < board().wires[0].points.size(); k++) {
        const Point a = board().wires[0].points[k - 1], b = board().wires[0].points[k];
        CHECK((a.x == b.x) != (a.y == b.y));
    }
    // Its longest piece is pushed aside, the ends stay.
    std::size_t longest = 0;
    auto size = [&](std::size_t k) {
        const Point v = board().wires[0].points[k + 1] - board().wires[0].points[k];
        return std::abs(v.x) + std::abs(v.y);
    };
    for (std::size_t k = 0; k + 1 < board().wires[0].points.size(); k++)
        if (size(k) > size(longest))
            longest = k;
    const Point a = board().wires[0].points[longest], b = board().wires[0].points[longest + 1];
    const Point middle{(a.x + b.x) / 2, (a.y + b.y) / 2};
    const double before = length_mm(board().wires[0]);
    h.drag(middle, middle + (a.x == b.x ? Point{2 * kPitch, 0} : Point{0, 2 * kPitch}));
    CHECK(board().wires[0].points.front() == from && board().wires[0].points.back() == to);
    CHECK(std::abs(length_mm(board().wires[0]) - before) > 1 || board().wires[0].points[longest] != a);

    // The menu of a wire has its length and colours.
    d.select({{ItemId::Wire, 0}});
    {
        std::unique_ptr<QMenu> m(w.sheet_menu());
        CHECK(m->actions()[0]->text().contains("bare, cut") && !m->actions()[0]->isEnabled());
        QAction *blue = action(*m, "6  blue");
        CHECK(blue);
        if (blue)
            blue->trigger();
        CHECK(board().wires[0].colour == "blue");
    }
    w.board().setFocus();
    QTest::keyClick(&w.board(), Qt::Key_4);
    CHECK(board().wires[0].colour == "yellow");
    WireList list(board(), &w);
    const QStringList lines = list.text(',').split('\n');
    CHECK(lines.size() == 3 && lines[1].startsWith("1,yellow,") && lines[1].contains("board 1 ") && lines[1].contains("board 2 "));
    shoot(list, "wire-list");

    // The boards go together with everything on them. One rail is interrupted.
    d.select({});
    const Point grip = board().boards[0].hole(50, 10) + Point{0, kPitch / 2}; // in the groove
    const Point was = board().boards[2].at, part = board().parts[1].place.at;
    const Point end = board().wires[0].points.back();
    h.click(grip);
    CHECK(d.selection().size() == 1);
    h.drag(grip, grip + Point{0, 6 * kPitch});
    CHECK((board().boards[2].at == was + Point{0, 6 * kPitch} && board().parts[1].place.at == part + Point{0, 6 * kPitch}));
    CHECK((board().wires[0].points.back() == end + Point{0, 6 * kPitch}));
    QTest::mouseClick(&w.board(), Qt::RightButton, {}, h.at(board().boards[0].hole(20, 19) + Point{60, kPitch / 2}));
    QTest::qWait(20);
    if (QWidget *open = QApplication::activePopupWidget())
        open->close();
    {
        std::unique_ptr<QMenu> m(w.sheet_menu());
        QAction *cut = action(*m, "Rail interrupted");
        CHECK(cut && !cut->isChecked());
        if (cut)
            cut->trigger();
        CHECK(board().boards[0].split_second && !board().boards[0].split);
    }
    {
        d.select({{ItemId::Board, 1}});
        std::unique_ptr<QMenu> m(w.sheet_menu());
        QAction *off = action(*m, "Separate");
        CHECK(off);
        if (off)
            off->trigger();
        CHECK(board().boards[1].group == 0);
        d.select({{ItemId::Board, 0}});
        std::unique_ptr<QMenu> n(w.sheet_menu());
        QAction *apart = action(*n, "Take apart");
        CHECK(apart);
        if (apart)
            apart->trigger();
        CHECK(board().boards.size() == 5);
    }
    w.board().fit();
    QTest::qWait(20);
    shoot(w, "boards-standing");

    // The large plate with its posts.
    Project q;
    q.name = "Plate";
    q.has_sheet = false;
    q.has_board = true;
    d.reset(std::move(q));
    w.board().fit();
    w.board().zoom(0.3);
    w.board().place_board("bb-105");
    h.click({0, 0});
    CHECK(board().boards.size() == 7 && board().parts.size() == 4);
    w.board().fit();
    QTest::qWait(20);
    if (board().parts.empty())
        return;
    h.click(board().parts[0].place.at); // a post starts a wire
    h.click(board().boards[0].hole(3, 1));
    h.key(Qt::Key_Escape);
    h.key(Qt::Key_Escape);
    CHECK(board().wires.size() == 1);
    shoot(w, "bb-105");
    // The posts are fixed to the plate.
    d.select({{ItemId::Board, 3}});
    const Point post = board().parts[3].place.at, plate = board().boards[0].at;
    const Point grab = board().boards[3].hole(50, 10) + Point{0, kPitch / 2};
    h.drag(grab, grab + Point{0, 4 * kPitch});
    CHECK((board().boards[0].at == plate + Point{0, 4 * kPitch} && board().parts[3].place.at == post + Point{0, 4 * kPitch}));
    CHECK(w.document().netlist().circuit["components"].empty());
    w.check();
}

// The drawers open at the edge, close when the mouse leaves, and stay when pinned.
void panels(MainWindow &w) {
    EdgePanel &left = *w.workspace().left;
    QWidget &canvas = w.canvas();
    const QPoint far(canvas.width() / 2, 300);
    QTest::mouseMove(&canvas, far);
    QCursor::setPos(canvas.mapToGlobal(far));
    QTest::qWait(700);
    CHECK(left.shown() == 0);
    QCursor::setPos(canvas.mapToGlobal(QPoint(2, 300)));
    QTest::mouseMove(&canvas, QPoint(2, 300));
    QTest::qWait(500);
    CHECK(left.shown() == 1);
    shoot(w, "drawers");
    QCursor::setPos(canvas.mapToGlobal(far));
    QTest::mouseMove(&canvas, far);
    QTest::qWait(700);
    CHECK(left.shown() == 0);
    const int wide = canvas.width();
    left.set_pinned(true);
    CHECK(left.shown() == 1 && canvas.width() < wide);
    left.set_pinned(false);
    QTest::qWait(700);
    CHECK(left.shown() == 0 && canvas.width() == wide);
}

// Two terminals wired to each other, each with its own window.
void terminals(MainWindow &w) {
    Project p;
    p.name = "Two terminals";
    Schematic &s = p.schematic;
    s.parts = {{"TERM1", "serial-terminal", 1, {{0, 0}, 0, false}, {{"handshake", "false"}}},
               {"TERM2", "serial-terminal", 1, {{0, 2540}, 0, false}, {{"handshake", "false"}}}};
    const SymbolStore &store = w.document().store;
    for (const PlacedPin &p : placed_pins(s, store))
        if (p.pin->number == "1" || p.pin->number == "2") // RX, TX
            s.labels.push_back({(p.pin->number == "1") == (p.part == 0) ? "B" : "A", p.at, 0});
    w.document().reset(std::move(p));
    w.canvas().fit();
    CHECK(w.run());
    Terminal *one = w.terminal("TERM1"), *two = w.terminal("TERM2");
    CHECK(one != two && one->isVisible() && two->isVisible());
    QTest::keyClicks(one, "to two");
    QTest::keyClicks(two, "to one");
    CHECK(QTest::qWaitFor([&] {
        return text_of(one->screen()).starts_with("to one") && text_of(two->screen()).starts_with("to two");
    }, 5000));

    // A closed window comes back with a double click or from the menu, with its text.
    Hand h{w};
    two->close();
    CHECK(!two->isVisible());
    QTest::mouseDClick(&w.canvas(), Qt::LeftButton, {}, h.at({0, 2540}));
    CHECK(two->isVisible() && text_of(two->screen()).starts_with("to two"));
    two->close();
    QTest::mouseClick(&w.canvas(), Qt::RightButton, {}, h.at({0, 2540}));
    auto *menu = qobject_cast<QMenu *>(QApplication::activePopupWidget());
    CHECK(menu && menu->actions()[0]->text() == "Open terminal");
    if (menu) {
        shoot(*menu, "menu");
        menu->actions()[0]->trigger();
        menu->close();
    }
    CHECK(two->isVisible());
    w.stop();
}

void triggers() {
    std::vector<QString> names(32);
    for (int i = 0; i < 16; i++)
        names[i] = "A" + QString::number(i);
    for (int i = 0; i < 8; i++)
        names[16 + i] = "D" + QString::number(7 - i); // the other way round
    names[24] = "~{M1}";
    names[25] = "X1";
    auto rows = make_rows(names, true, {});
    CHECK(rows.size() == 4 && rows[0].name == "A[15..0]" && rows[1].name == "D[7..0]" && rows[1].bits[0] == 23 &&
          rows[2].name == "M1" && rows[3].bits == std::vector<int>{25});
    CHECK(make_rows(names, true, {16}).size() == 11);
    RecorderSettings s;
    CHECK(parse_trigger("m1=fall A=003x D=81", names, s).isEmpty());
    CHECK(s.channel == 24 && s.edges == 2 && s.mask == 0x00fffff0 && s.value == (0x0030 | 0x81u << 16));
    CHECK(parse_trigger("", names, s).isEmpty() && s.channel == -1 && s.mask == 0);
    for (const char *bad : {"A", "Q=1", "M1=5", "A=g", "A=10000", "M1=rise X1=fall"})
        CHECK(!parse_trigger(bad, names, s).isEmpty());
    CHECK(hertz_text(7372800) == "7.3728 MHz" && seconds_text(1.25e-5) == QString::fromUtf8("12.5 µs"));
}

// Serial, SPI and I2C from signals made here.
void protocols() {
    std::vector<RecorderSample> record{{0, 0xffffffff, 0, 0}};
    std::int64_t now = 0;
    const auto put = [&](int channel, bool high) {
        RecorderSample s = record.back();
        s.time = now;
        s.val = high ? s.val | 1u << channel : s.val & ~(1u << channel);
        record.push_back(s);
    };
    const auto read = [&](const QString &settings, std::size_t line = 0) {
        QStringList out;
        const auto all = Decoder::parse(settings);
        if (all.size() != 1)
            return QString();
        const auto lines = decode(all[0], record, now + 1);
        for (const Decoded &d : lines.at(line).pieces)
            out << d.text + (d.wrong ? "!" : "");
        return out.join(", ");
    };
    const auto bit = ns(104167); // 9600 baud, 8 bits, even parity
    for (unsigned v : {0x48u, 0x0du}) {
        now += 5 * bit;
        put(0, false);
        for (int i = 0; i < 8; i++)
            now += bit, put(0, v >> i & 1);
        now += bit, put(0, __builtin_popcount(v) & 1);
        now += bit, put(0, true);
        now += bit;
    }
    CHECK(read("serial RX=0 parity=even") == "48 'H', 0D CR"); // the baud rate is found
    CHECK(read("serial RX=0 parity=even baud=9600") == "48 'H', 0D CR");
    CHECK(read("serial RX=0 parity=odd baud=9600") == "48 'H' parity!, 0D CR parity!");
    // SPI in mode 0: clock 1, MOSI 2, MISO 3, select 4. Three stray bits come before the last select.
    const auto spi = [&](unsigned out, unsigned in, int bits) {
        for (int i = 7; i > 7 - bits; i--) {
            put(2, out >> i & 1), put(3, in >> i & 1);
            now += ns(500), put(1, true);
            now += ns(500), put(1, false);
        }
    };
    now += ns(10000), put(1, false), put(4, false);
    spi(0x9f, 0xff, 8), spi(0x00, 0xc2, 8), spi(0xaa, 0xaa, 3);
    now += ns(1000), put(4, true);
    now += ns(1000), put(4, false);
    spi(0x31, 0x80, 8);
    now += ns(1000), put(4, true);
    CHECK(read("spi CLK=1 MOSI=2 MISO=3 CS=4") == "9F, 00, 31 '1'" && read("spi CLK=1 MOSI=2 MISO=3 CS=4", 1) == "FF, C2, 80");
    CHECK(read("spi CLK=1 MOSI=2 CS=4 order=lsb") == "F9, 00, 8C");
    // I2C: a byte is written to 3C, then 27 is read, which nobody answers.
    const auto scl = [&](bool on) { now += ns(2000), put(5, on), now += ns(2000); };
    const auto i2c = [&](unsigned v, bool ack) {
        for (int i = 8; i >= 0; i--)
            put(6, i ? v >> (i - 1) & 1 : !ack), scl(true), scl(false);
    };
    now += ns(10000), put(6, false), scl(false);
    i2c(0x78, true), i2c(0x41, true);
    put(6, true), scl(true), put(6, false), scl(false);
    i2c(0x4f, false);
    put(6, false), scl(true), put(6, true);
    CHECK(read("i2c SCL=5 SDA=6") == "Start, 3C write ACK, 41 ACK, Repeated start, 27 read NAK!, Stop");
    // What is not complete is no decoder, and the text comes back the same.
    CHECK(Decoder::parse("spi CLK=1; nonsense A=1; i2c SCL=5").empty());
    CHECK(Decoder::text(Decoder::parse("i2c SCL=5 SDA=6; serial RX=0 baud=9600")) == "i2c SCL=5 SDA=6; serial RX=0 baud=9600");
}

// A character that is erased fades away, unless the terminal has no afterglow.
void afterglow() {
    Terminal t;
    t.show();
    CHECK(QTest::qWaitForWindowExposed(&t));
    const auto light = [&] { // of the first characters
        const QImage i = t.viewport()->grab().toImage();
        int most = 0;
        for (int y = 0; y < 24; y++)
            for (int x = 0; x < 60; x++)
                most = std::max(most, qGreen(i.pixel(x, y)));
        return most;
    };
    t.set_persistence("off");
    t.write("\x1b[?25l"); // no cursor
    const int dark = light();
    for (const char *persistence : {"off", "short", "long"}) {
        t.set_persistence(persistence);
        t.write("\x1b[HMMMM");
        const int lit = light();
        CHECK(lit > 150);
        QTest::qWait(60);
        t.write("\x1b[H    ");
        const int after = light();
        CHECK(persistence == std::string("off") ? after == dark : after > lit / 3 && after < lit);
        if (persistence == std::string("short"))
            CHECK(QTest::qWaitFor([&] { return light() == dark; }, 2000));
    }
}

// The project with every instrument: groups, colours, trigger and decoder of the analyzer; displays of the scope.
void every_instrument(MainWindow &w, const QString &circuits) {
    Project p;
    p.load((circuits + "/../instruments/instruments.theseus").toStdString());
    w.document().reset(std::move(p));
    CHECK(w.run());
    const auto param = [&](const char *ref, const char *key) {
        const Part *part = w.document().find(ref);
        return part->params.contains(key) ? part->params.at(key) : std::string();
    };
    RecorderWindow *la = w.recorder("LA1"), *osc = w.recorder("SCOPE1");
    CHECK(QTest::qWaitFor([&] { return la->frames() > 1 && osc->frames() > 1; }, 5000));
    const auto act = [](QMenu *menu, const QString &path) {
        QMenu *at = menu;
        for (const QString &part : path.split('/'))
            for (QAction *a : at->actions())
                if (a->text() == part) {
                    if (a->menu())
                        at = a->menu();
                    else
                        a->trigger();
                    break;
                }
        delete menu;
    };
    TraceView &v = la->view();
    CHECK(v.rows().size() == 5 && v.rows()[4].decoder == 0 && v.rows()[0].colour != v.rows()[1].colour);
    act(la->trace_menu(0), "Colour/Red");
    CHECK(v.rows()[0].colour == QColor("#ff6257") && param("LA1", "colours") == "0=#ff6257");
    act(la->trace_menu(1), "Trigger/Falling edge");
    CHECK(param("LA1", "trigger") == "SERIAL=fall" && v.rows()[1].mark == QString::fromUtf8("↓"));
    act(la->trace_menu(0), "Trigger/While high");
    CHECK(param("LA1", "trigger") == "SERIAL=fall CLOCK=1");
    act(la->trace_menu(0), "Trigger/Not this one");
    la->set_time_div(500e-6);
    la->single();
    QTest::qWait(100);
    CHECK(la->frames() > 0);
    const int before = la->frames();
    QTest::keyClicks(w.terminal("TERM1"), "Hi");
    CHECK(QTest::qWaitFor([&] { return la->frames() > before; }, 5000));
    const auto &pieces = v.decoded(0)[0].pieces;
    CHECK(pieces.size() == 2 && pieces[0].text == "48 'H'" && pieces[1].text == "69 'i'");
    shoot(*la, "analyzer-serial");
    // Two names chosen with Ctrl become one value.
    const auto click = [&](int row, Qt::KeyboardModifiers m) {
        QTest::mouseClick(&v, Qt::LeftButton, m, QPoint(40, 22 + 34 * row + 17));
    };
    click(1, {}), click(2, Qt::ControlModifier);
    CHECK(v.selected() == (std::set<int>{1, 2}));
    la->group({1, 2}, "LINE");
    CHECK(v.rows().size() == 4 && v.rows()[1].name == "LINE[1..0]" && param("LA1", "groups") == "LINE=1,2");
    la->trigger_on(v.rows()[1], "3");
    CHECK(param("LA1", "trigger") == "SERIAL=fall LINE=3");
    click(1, {}); // opens it
    CHECK(v.rows().size() == 5 && v.rows()[1].name == "SERIAL");
    click(1, {});
    act(la->trace_menu(1), "Ungroup");
    CHECK(v.rows().size() == 5 && param("LA1", "groups").empty());
    act(la->trace_menu(4), "Trigger on its start");
    CHECK(param("LA1", "trigger") == "SERIAL=fall");
    act(la->trace_menu(4), "Remove decoder");
    CHECK(v.rows().size() == 4 && param("LA1", "decoders").empty());

    TraceView &s = osc->view();
    const auto key = [&](const char *name) -> panel::Key * {
        for (panel::Key *k : osc->findChildren<panel::Key *>())
            if (k->text() == name)
                return k;
        return nullptr;
    };
    CHECK(osc->size() == QSize(1118, 660)); // the controls fit into the usual size
    shoot(*osc, "scope-yt");
    const auto mean = [&](int c) { return s.measure(s.rows()[std::size_t(c)]).mean; };
    CHECK(std::abs(mean(2) - 5) < 0.01);
    const auto coupled = [&](bool ac) { // channel 3 carries 5 V
        TraceView::Vertical x = s.vertical(2);
        x.ac = ac;
        s.set_vertical(2, x);
    };
    coupled(true);
    CHECK(std::abs(mean(2)) < 0.01);
    coupled(false);
    osc->set_display("xy");
    CHECK(s.display() == TraceView::Xy && param("SCOPE1", "display") == "xy");
    QTest::mouseClick(key("PERSIST\nSHORT"), Qt::LeftButton);
    CHECK(param("SCOPE1", "persist") == "medium");
    QTest::qWait(300);
    shoot(*osc, "scope-xy");
    osc->set_display("fft");
    osc->set_time_div(1e-3);
    const int frames = osc->frames();
    CHECK(QTest::qWaitFor([&] { return osc->frames() > frames + 1; }, 5000));
    // A sine of 2 V peak has 3 dBV; a square has its third harmonic 9.5 dB below.
    const auto sine = s.peaks(0), square = s.peaks(1);
    CHECK(!sine.empty() && std::abs(sine[0].hertz - 1000) < 10 && std::abs(sine[0].decibels - 3.01) < 0.3);
    CHECK(square.size() > 1 && std::abs(square[0].hertz - 2000) < 20 && std::abs(square[1].hertz - 6000) < 60 &&
          std::abs(square[0].decibels - square[1].decibels - 9.54) < 0.5);
    shoot(*osc, "scope-fft");
    w.stop();
    w.document().reset({});
}

// Changeover and rotary switches, on the panel and on the sheet.
void selectors(MainWindow &w, const QString &circuits) {
    Project p;
    p.load((circuits + "/../sound-lab/sound-lab.theseus").toStdString());
    w.document().reset(std::move(p));
    CHECK(w.run());
    ControlPanel &c = *w.control_panel();
    const auto position = [&](const char *ref) { return param_of(*w.document().find(ref), w.document().store, "position"); };
    CHECK(position("SW21") == "1" && position("SW9") == "3");
    QTest::mouseClick(c.control("SW21"), Qt::LeftButton);
    CHECK(position("SW21") == "2");
    QTest::mouseClick(c.control("SW21"), Qt::LeftButton);
    CHECK(position("SW21") == "1");
    auto *volume = static_cast<panel::Knob *>(c.control("SW9"));
    CHECK(volume->value() == 3);
    volume->turn(1);
    CHECK(position("SW9") == "4");
    volume->turn(5); // up to its stop, which is before its last contact
    CHECK(position("SW9") == "5");
    Canvas &sheet = w.canvas();
    const auto place = [&](const char *ref) {
        const Point at = w.document().find(ref)->place.at;
        const QPointF o = sheet.to_sheet({0, 0});
        return (QPointF(at.x, at.y) - o) * 1000 / (sheet.to_sheet({1000, 0}).x() - o.x());
    };
    const auto wheel = [&](const char *ref, int steps) {
        const QPointF p = place(ref);
        QWheelEvent e(p, sheet.mapToGlobal(p), {}, {0, 120 * steps}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&sheet, &e);
    };
    wheel("SW9", -2);
    CHECK(position("SW9") == "3");
    wheel("SW9", 9);
    CHECK(position("SW9") == "5");
    QTest::mouseClick(&sheet, Qt::LeftButton, {}, place("SW9").toPoint()); // round again
    CHECK(position("SW9") == "1" && volume->value() == 1);
    QTest::mouseClick(&sheet, Qt::LeftButton, {}, place("SW21").toPoint());
    CHECK(position("SW21") == "2" && static_cast<QAbstractButton *>(c.control("SW21"))->isChecked());
    QTest::mouseClick(&sheet, Qt::LeftButton, {}, place("SW21").toPoint());
    CHECK(position("SW21") == "1");
    CHECK(c.recall("Siren") && position("SW9") == "3" && c.preset() == "Siren");
    CHECK(c.recall("Explosion") && position("SW22") == "2" && c.preset() == "Explosion");
    CHECK(static_cast<QAbstractButton *>(c.control("SW17"))->isChecked());
    CHECK(c.recall("Siren") && position("SW22") == "1" && !static_cast<QAbstractButton *>(c.control("SW17"))->isChecked());
    volume->turn(1);
    CHECK(c.preset() == "Siren (changed)");
    volume->turn(-1);
    QTest::qWait(300);
    shoot(c, "panel-sound-lab");
    w.stop();
    w.document().reset({});
}

// Instruments on the running board.
void operating(MainWindow &w, const QString &circuits) {
    Project p;
    p.load((circuits + "/../pic-voltmeter/pic-voltmeter.theseus").toStdString());
    const auto put = [&](const char *ref, const char *module, int x) {
        Part &q = p.schematic.parts.emplace_back();
        q.ref = ref, q.module = module, q.place.at = {x, -10000};
    };
    put("SW1", "switch", 0);
    put("SW2", "button", 2540);
    put("SW3", "rotary-encoder-button", 7620);
    w.document().reset(std::move(p));
    CHECK(ControlPanel::useful(w.document()));
    CHECK(w.run());
    ControlPanel &c = *w.control_panel();
    CHECK(c.isVisible());
    const auto of = [&](const char *module) {
        for (const Instance &x : w.document().everything())
            if (x.part->module == module)
                return x.ref;
        return std::string();
    };
    const auto value = [&](const std::string &ref, const char *key) {
        const Part *part = w.document().find(ref);
        return part->params.contains(key) ? part->params.at(key) : std::string();
    };
    const std::string pot = of("potentiometer");
    CHECK(c.control(pot) && c.control("SW1") && c.control("SW2"));
    QTest::mouseClick(c.control("SW1"), Qt::LeftButton);
    CHECK(value("SW1", "closed") == "true");
    QTest::mouseClick(c.control("SW1"), Qt::LeftButton);
    CHECK(value("SW1", "closed") != "true");
    static_cast<panel::Knob *>(c.control(pot))->set_value(80);
    CHECK(value(pot, "position") == "80");
    w.document().set_knob(pot, "position", "30"); // on the sheet
    CHECK(static_cast<panel::Knob *>(c.control(pot))->value() == 30);
    QTest::mouseClick(c.control("SW2"), Qt::LeftButton);
    QTest::qWait(1500);
    shoot(c, "control-panel");

    c.set_editing(true);
    const QPoint from = c.place("SW1").center(), by(100, 60);
    const QPoint was = c.place("SW1").topLeft();
    QTest::mousePress(c.surface(), Qt::LeftButton, {}, from);
    QTest::mouseMove(c.surface(), from + by / 2);
    QTest::mouseMove(c.surface(), from + by);
    shoot(c, "control-panel-edit");
    QTest::mouseRelease(c.surface(), Qt::LeftButton, {}, from + by);
    const QPoint now = c.place("SW1").topLeft();
    CHECK((now - was).manhattanLength() > 40);
    CHECK(value("SW1", "closed") != "true"); // it moved, and did not switch
    int row = 0;
    for (const char *look : {"slide", "rocker", "latch"}) {
        c.set_look("SW1", look);
        c.set_colour("SW1", row++ == 1 ? "#c8372a" : "");
        shoot(*c.control("SW1"), look);
        QTest::mouseClick(c.control("SW1"), Qt::LeftButton);
        CHECK(value("SW1", "closed") == "true");
        QTest::mouseClick(c.control("SW1"), Qt::LeftButton);
    }
    for (const char *look : {"trimmer", "small", "large", "slider"}) {
        c.set_look(pot, look);
        static_cast<panel::Knob *>(c.control(pot))->set_value(row += 10);
        CHECK(value(pot, "position") == std::to_string(row));
        shoot(*c.control(pot), qPrintable(QString("pot-") + look));
    }
    for (const char *look : {"large", "square", "small"}) {
        c.set_look("SW2", look);
        shoot(*c.control("SW2"), qPrintable(QString("button-") + look));
    }
    auto *encoder = static_cast<panel::Knob *>(c.control("SW3"));
    QSignalSpy turned(&c, &ControlPanel::knob), pushed(&c, &ControlPanel::button);
    encoder->turn(-2);
    CHECK(turned.size() == 1 && turned[0][1] == "turn" && turned[0][2] == "-2");
    QTest::mouseClick(encoder, Qt::LeftButton, {}, {encoder->width() / 2, 31});
    CHECK(pushed.size() == 2 && turned.size() == 1);
    // Presets: a switch, a potentiometer and an encoder, but no button.
    const auto preset = [&](const char *name) {
        for (const Preset &x : w.document().project().presets)
            if (x.name == name)
                return x.positions;
        return std::map<std::string, std::string>();
    };
    const std::string pot_was = value(pot, "position");
    c.record("A & B");
    CHECK(preset("A & B") == (std::map<std::string, std::string>{{"SW1", "false"}, {"SW3", "-2"}, {pot, pot_was}}));
    CHECK(c.preset() == "A & B");
    QTest::mouseClick(c.control("SW1"), Qt::LeftButton);
    static_cast<panel::Knob *>(c.control(pot))->set_value(77);
    Q_EMIT w.canvas().knob("SW3", "turn", "5"); // as the sheet does
    CHECK(c.preset() == "A & B (changed)");
    c.record("Other");
    CHECK(preset("Other").at("SW3") == "3" && preset("Other").at("SW1") == "true");
    turned.clear();
    CHECK(c.recall("A & B") && value("SW1", "closed") != "true" && value(pot, "position") == pot_was);
    CHECK(turned.size() == 3 && c.preset() == "A & B");
    CHECK(std::any_of(turned.begin(), turned.end(), [](const auto &x) { return x[1] == "turn" && x[2] == "-5"; }));
    turned.clear();
    CHECK(c.recall("A & B") && turned.empty() && !c.recall("none")); // nothing to change
    c.rename_preset("Other", "A & B"); // taken
    CHECK(!preset("Other").empty());
    c.rename_preset("Other", "Third");
    c.record("Fourth");
    c.remove_preset("Fourth");
    CHECK(preset("Other").empty() && !preset("Third").empty() && preset("Fourth").empty());
    c.set_look("SW1", "rocker");
    c.arrange();
    shoot(c, "control-panel-looks");
    const QPoint kept = c.place("SW1").topLeft() + QPoint(0, 0);
    c.rename("SW1", "Power");
    c.hide_element("SW2");
    CHECK(!c.control("SW2"));
    QTemporaryDir dir;
    Project q = w.document().project();
    q.file = (dir.path() + "/panel.theseus").toStdString();
    q.save();
    Project r;
    r.load(q.file);
    w.stop();
    w.document().reset(std::move(r));
    CHECK(c.place("SW1").topLeft() == kept && !c.control("SW2") && qobject_cast<panel::Toggle *>(c.control("SW1")));
    c.hide_element("SW2", false);
    CHECK(c.control("SW2") && !c.place("SW2").intersects(c.place("SW1")));
    w.document().set_reference("SW1", "SW9");
    CHECK(c.place("SW9").topLeft() == kept);
    CHECK(preset("Third").contains("SW9") && !preset("Third").contains("SW1"));
    CHECK(c.recall("Third") && value("SW9", "closed") == "true" && value(pot, "position") == "77"); // stopped: without the encoder
    CHECK(c.preset() == "Third" || c.editing());
    c.record("Stopped");
    CHECK(preset("Stopped").size() == 2 && !preset("Stopped").contains("SW3"));
    std::vector<Preset> odd{{"Odd", {{"SW9", "3"}, {pot, "400"}, {"gone", "1"}}}}; // as after changes of the circuit
    w.document().set_presets(odd);
    CHECK(c.recall("Odd") && value("SW9", "closed") == "true" && value(pot, "position") == "77");
    c.set_editing(false);
    w.document().reset({});
    CHECK(c.elements().empty() && !ControlPanel::useful(w.document()));
    c.close();
}

// A floppy drive on the control panel: its eject button, and disks that go in while the circuit runs.
void floppy_panel(MainWindow &w) {
    QTemporaryDir dir;
    const QString disk = dir.path() + "/disk.img";
    {
        std::ofstream f(disk.toStdString(), std::ios::binary);
        f << std::string(737280, char(0xe5));
    }
    Project p;
    p.file = (dir.path() + "/floppy.theseus").toStdString();
    Part &d = p.schematic.parts.emplace_back();
    d.ref = "FD1", d.module = "floppy-drive", d.place.at = {0, 0};
    d.params["image"] = "disk.img";
    w.document().reset(std::move(p));
    CHECK(ControlPanel::useful(w.document()));
    ControlPanel &c = *w.control_panel();
    c.show();
    QWidget *drive = c.control("FD1");
    CHECK(drive);
    shoot(*drive, "floppy-in");
    const auto value = [&](const char *key) {
        const Part *part = w.document().find("FD1");
        return part->params.contains(key) ? part->params.at(key) : std::string();
    };
    QTest::mouseClick(drive, Qt::LeftButton, {}, {drive->width() - 33, drive->height() - 13}); // the eject button
    CHECK(value("inserted") == "false" && value("image") == "disk.img");
    shoot(*drive, "floppy-empty");
    CHECK(w.run());
    Q_EMIT c.media("FD1", disk);
    CHECK(value("inserted") != "false"); // the usual value is not written
    Q_EMIT c.knob("FD1", "protect", "true");
    QTest::qWait(300);
    shoot(*drive, "floppy-protected");
    Q_EMIT c.media("FD1", {});
    QTest::qWait(300);
    CHECK(value("inserted") == "false");
    w.stop();
    w.document().reset({});
}

// The window of the function generator: its keys and its keypad change the circuit while it runs.
void function_generator(MainWindow &w, const QString &circuits) {
    CHECK(w.open(circuits + "/../function-generator/function-generator.theseus"));
    CHECK(w.run());
    w.open_window("FG1");
    FunctionWindow &f = *w.function_generator("FG1");
    const auto param = [&](const char *key) {
        const Part *part = w.document().find("FG1");
        return part->params.contains(key) ? part->params.at(key) : std::string();
    };
    const auto line = [&](int channel, const char *name) {
        for (const auto &l : f.screen().view(channel).lines)
            if (l.name == name)
                return l.value;
        return QString("none");
    };
    QTest::qWait(1500);
    CHECK(f.isVisible() && line(1, "CYCLES") == "5 ");
    shoot(f, "function-generator");
    shoot(*w.recorder("SCOPE1"), "function-scope");
    shoot(w, "function-sheet");
    CHECK(line(0, "FROM") == "100.000 Hz" && line(0, "TO") == "10.000000 kHz");
    f.choose_item("OFF");
    CHECK(param("modulation_1").empty() && line(0, "FREQ") == "1.0000000 kHz");
    // 4.7 kHz by the keypad: the soft keys are units while a number is typed.
    for (const char c : std::string("4.7"))
        f.type(c);
    CHECK(f.screen().keys()[0] == "MHz" && f.screen().keys()[1] == "kHz" && f.screen().keys()[5] == "CANCEL");
    f.press_soft(1);
    CHECK(param("hertz_1") == "4700" && line(0, "FREQ") == "4.7000000 kHz");
    f.turn(1); // the second digit
    CHECK(param("hertz_1") == "4800");
    f.move_digit(-1);
    f.turn(-3);
    CHECK(param("hertz_1") == "4770");
    // The keyboard does the same.
    f.choose_item("AMPL");
    QTest::keyClicks(&f, "2.5");
    QTest::keyClick(&f, Qt::Key_Return);
    CHECK(param("amplitude_1") == "2.5" && f.settings(0).amplitude == 2.5);
    f.choose_page(FunctionWindow::Modulate);
    f.choose_item("TYPE");
    CHECK(param("modulation_1") == "fm shape=sine rate=100 deviation=100");
    QTest::qWait(50);
    shoot(f, "function-fm");
    f.choose_channel(1);
    CHECK(line(1, "TRIGGER") == "INTERNAL");
    QTest::mouseClick(&f.output_key(1), Qt::LeftButton);
    CHECK(param("output_2") == "false");
    QTest::mouseClick(&f.output_key(1), Qt::LeftButton);
    f.choose_page(FunctionWindow::Setup);
    f.choose_item("SYNC");
    f.choose_item("SYNC");
    CHECK(param("sync") == "off" && value_problem(*w.document().store.module("function-generator")->find_param("sync"), "off").empty());
    f.choose_item("LOAD");
    CHECK(param("load_2") == "50");
    f.choose_item("COPY TO 1");
    CHECK(param("load_1") == "50" && param("modulation_1") == param("modulation_2") && f.settings(0).mode == FunctionSettings::Burst);
    w.stop();
    WaveEditor e({0, 1, 0, -1});
    e.resize(600, 260);
    e.show();
    QTest::mousePress(&e, Qt::LeftButton, {}, {10, 20});
    QTest::mouseMove(&e, {300, 130});
    QTest::mouseRelease(&e, Qt::LeftButton, {}, {300, 130});
    CHECK(e.points().size() == 128 && e.points()[2] > 0.85 && std::abs(e.points()[63]) < 0.05);
    shoot(e, "wave-editor");
    w.document().reset({});
}

void instruments(MainWindow &w, const QString &folder) {
    if (!QFile::exists(folder + "/memory/U6.hex"))
        return;
    Project p;
    p.load((folder + "/searle-z80.theseus").toStdString());
    Schematic &s = p.schematic;
    const int from = static_cast<int>(s.parts.size());
    s.parts.push_back({"SCOPE1", "oscilloscope", 1, {{33020, 0}, 0, false}, {{"time_div", "100n"}}});
    s.parts.push_back({"LA1", "logic-analyzer", 1, {{33020, 6350}, 0, false}, {{"time_div", "500n"}}});
    s.parts.push_back({"PROBE1", "logic-probe", 1, {{33020, 12700}, 0, false}, {}});
    s.parts.push_back({"PROBE2", "logic-probe", 1, {{33020, 13970}, 1, false}, {}});
    std::vector<std::string> nets;
    for (int i = 0; i < 16; i++)
        nets.push_back("A" + std::to_string(i));
    for (int i = 0; i < 8; i++)
        nets.push_back("D" + std::to_string(i));
    for (const char *n : {"M1_N", "MREQ_N", "RD_N", "WR_N", "IORQ_N", "INT_N", "CLK", "TX_TTL"})
        nets.push_back(n);
    const std::vector<std::string> scope{"CLK", "M1_N", "RD_N"};
    for (const PlacedPin &q : placed_pins(s, w.document().store)) {
        const std::size_t n = std::stoul(q.part >= from ? q.pin->number : "1") - 1;
        std::string net;
        if (q.part == from && n < scope.size())
            net = scope[n];
        else if (q.part == from + 1 && n < nets.size())
            net = nets[n];
        else if (q.part == from + 2)
            net = "CLK";
        else if (q.part == from + 3)
            net = "RESET_N";
        if (!net.empty())
            s.labels.push_back({net, q.at, 2});
    }
    w.document().reset(std::move(p));
    w.canvas().fit();
    CHECK(w.run());
    RecorderWindow *osc = w.recorder("SCOPE1"), *la = w.recorder("LA1");
    CHECK(osc->isVisible() && la->isVisible() && osc->view().rows().size() == 3);
    la->set_trigger("M1_N=0 MREQ_N=fall A=0000");
    la->single();
    QTest::qWait(100);
    w.press("SW1", true);
    QTest::qWait(30);
    w.press("SW1", false);
    CHECK(QTest::qWaitFor([&] { return la->frames() >= 1 && osc->frames() > 5; }, 10000));
    TraceView &v = la->view();
    const auto &rows = v.rows();
    CHECK(v.text(rows[0], v.value_at(rows[0], v.trigger())) == "0000" && v.text(rows[2], v.value_at(rows[2], v.trigger())) == "L");
    // The first byte of the ROM, DI, is on the bus before the read ends.
    CHECK(v.text(rows[1], v.value_at(rows[1], v.trigger() + ns(200))) == "F3");
    CHECK(rows.size() == 10 && rows[0].name == "A[15..0]" && rows[1].name == "D[7..0]");
    CHECK(QTest::qWaitFor([&] { return w.terminal("TERM1")->screen().row(0)[0].ch != 0; }, 5000));
    const double hertz = osc->view().measure(osc->view().rows()[0]).hertz;
    CHECK(hertz > 7.36e6 && hertz < 7.39e6);
    // The math trace: CLK − M1_N swings between about −5 V and 5 V.
    osc->set_math("CH1-CH2");
    CHECK(osc->view().rows().size() == 4 && osc->view().rows()[3].bits[0] == ScopeMath::kChannel);
    CHECK(QTest::qWaitFor([&] {
        const auto m = osc->view().measure(osc->view().rows()[3]);
        return m.low < -4 && m.high > 4;
    }, 3000));
    shoot(*osc, "scope-math");
    bool math = false;
    for (const Part &x : w.document().sheet().parts)
        math |= x.ref == "SCOPE1" && x.params.contains("math") && x.params.at("math") == "CH1-CH2";
    CHECK(math);
    // A turned knob makes the scale of its channel fixed, and stored; AUTOSET fixes all from what they show.
    auto param = [&](const char *key) {
        for (const Part &x : w.document().sheet().parts)
            if (x.ref == "SCOPE1" && x.params.contains(key))
                return x.params.at(key);
        return std::string();
    };
    panel::Knob *volts = nullptr;
    for (panel::Knob *k : osc->findChildren<panel::Knob *>())
        if (!volts && k->caption() == "VOLTS/DIV")
            volts = k;
    CHECK(volts && osc->view().vertical(0).automatic);
    const double was = osc->view().vertical(0).volts_div;
    volts->turn(1);
    CHECK(!osc->view().vertical(0).automatic && osc->view().vertical(0).volts_div > was && !param("volts_div_1").empty());
    for (panel::Key *k : osc->findChildren<panel::Key *>())
        if (k->text() == "AUTOSET")
            QTest::mouseClick(k, Qt::LeftButton);
    CHECK(osc->view().vertical(0).volts_div == was && param("volts_div_2") != "" && param("volts_div_2") != "auto");
    QTest::qWait(700);
    const double speed = w.runner().take_news(false).speed;
    std::printf("speed with scope, analyzer and two probes: %.2fx\n", speed);
    shoot(*osc, "scope");
    shoot(*la, "analyzer");
    shoot(w, "probes");
    const int before = osc->frames();
    osc->close(); // a closed window records nothing
    QTest::qWait(100);
    const int closed = osc->frames();
    QTest::qWait(150);
    CHECK(osc->frames() == closed && closed >= before);
    w.open_window("SCOPE1");
    CHECK(QTest::qWaitFor([&] { return osc->frames() > closed; }, 3000));
    QTest::keyClick(osc, Qt::Key_Space);
    const int held = osc->frames();
    QTest::qWait(150);
    CHECK(osc->frames() == held);
    osc->set_time_div(1e-6);
    CHECK(w.document().modified() && !w.document().can_undo());
    bool stored = false;
    for (const Part &x : w.document().sheet().parts)
        stored |= x.ref == "SCOPE1" && x.params.at("time_div") == "1u";
    CHECK(stored);
    w.stop();
    CHECK(!osc->view().empty()); // the picture stays
}

// A clock crosses an optocoupler to a chip on a bench supply, whose output is switched in its window.
void supplies(MainWindow &w) {
    Project p;
    p.name = "Isolated";
    Schematic &s = p.schematic;
    auto add = [&](const char *ref, const char *module, Point at, int unit = 1, std::map<std::string, std::string> params = {}) {
        s.parts.push_back({ref, module, unit, {at, 0, false}, std::move(params)});
    };
    add("X1", "clock", {0, 0}, 1, {{"frequency", "1k"}});
    add("R1", "resistor", {2540, 0}, 1, {{"ohms", "330"}});
    add("U1", "pc817", {5080, 0});
    add("R2", "resistor", {7620, 0});
    add("U2", "74hct04", {10160, 0}, 1);
    add("U2", "74hct04", {12700, 0}, 7);
    add("PSU1", "bench-supply", {5080, 5080}, 1, {{"volts_1", "5"}, {"limit_1", "0.5"}});
    add("PROBE1", "logic-probe", {12700, 5080});
    add("#PWR", "gnd", {0, 5080});
    add("D1", "led", {15240, 2540}, 1, {{"colour", "green"}});
    add("R3", "resistor", {15240, 5080}, 1, {{"ohms", "680"}});
    const std::map<std::pair<std::string, std::string>, std::string> nets{
        {{"X1", "1"}, "IN"},     {{"R1", "1"}, "IN"},     {{"R1", "2"}, "LED"},    {{"U1", "1"}, "LED"},
        {{"U1", "2"}, "GND"},    {{"U1", "3"}, "ISO-"},   {{"U1", "4"}, "COL"},    {{"R2", "1"}, "ISO+"},
        {{"R2", "2"}, "COL"},    {{"U2", "1"}, "COL"},    {{"U2", "2"}, "OUT"},    {{"U2", "14"}, "ISO+"},
        {{"D1", "1"}, "OUT"},    {{"D1", "2"}, "ANODE"},  {{"R3", "1"}, "ANODE"},  {{"R3", "2"}, "ISO+"},
        {{"U2", "7"}, "ISO-"},   {{"PSU1", "1"}, "ISO+"}, {{"PSU1", "2"}, "ISO-"}, {{"PROBE1", "1"}, "OUT"}};
    for (const PlacedPin &q : placed_pins(s, w.document().store))
        if (const auto it = nets.find({s.parts[q.part].ref, q.pin->number}); it != nets.end())
            s.labels.push_back({it->second, q.at, 0});
    w.document().reset(std::move(p));
    w.canvas().fit();
    CHECK(w.run());
    SupplyWindow *psu = w.supply("PSU1");
    CHECK(psu->isVisible());
    auto reads = [&](const char *text) { return QTest::qWaitFor([&] { return w.reading("PROBE1") == text; }, 3000); };
    CHECK(reads("1 kHz"));
    // The output with a limit tells its current: the LED and the inverter take a few milliamperes.
    auto meter = [&] { return psu->meter(0); };
    CHECK(QTest::qWaitFor([&] { return meter().endsWith("CV"); }, 3000));
    const double amperes = meter().section(' ', 0, 0).toDouble();
    CHECK(amperes > 0.001 && amperes < 0.02);
    shoot(*psu, "psu");
    shoot(w, "isolated");
    panel::Key *button = &psu->output_key(0);
    QTest::mouseClick(button, Qt::LeftButton);
    // A limited output has a capacitor, which the supply empties: what is left are microvolts.
    // Switched off, the isolated side floats: the probe sees a steady voltage, below a volt, and no clock.
    auto still = [&] {
        const QString r = w.reading("PROBE1");
        const double scale = r.endsWith(" µV") ? 1e-6 : r.endsWith(" mV") ? 1e-3 : r.endsWith(" V") ? 1 : NAN;
        return std::abs(r.section(' ', 0, 0).toDouble() * scale) < 1;
    };
    if (!QTest::qWaitFor(still, 5000))
        CHECK(!"the output switched off is still"), std::printf("it reads %s\n", w.reading("PROBE1").toUtf8().constData());
    CHECK(!button->isChecked() && psu->findChildren<panel::Glass *>()[0]->digits(0) == "OFF");
    QTest::mouseClick(button, Qt::LeftButton);
    CHECK(reads("1 kHz"));
    w.stop();
    psu->volts_knob(0)->set_value(3.5);
    bool stored = false;
    for (const Part &x : w.document().sheet().parts)
        stored |= x.ref == "PSU1" && x.params.at("volts_1") == "3.5" && !x.params.contains("output_1");
    CHECK(stored);
}

// A divider on a printed circuit board: its middle track is drawn by hand, from the front to the back.
// In each view no two commands answer to the same key, and every command has a name of its own.
void keys(MainWindow &w, const QString &folder) {
    Document &d = w.document();
    w.open(folder + "/../../../tests/pcb/divider.theseus");
    if (!d.project().has_board)
        d.add_board();
    std::set<QString> names;
    for (const QAction *a : w.findChildren<QAction *>())
        if (a->objectName().contains('.'))
            CHECK(names.insert(a->objectName()).second);
    CHECK(names.size() > 70);
    // The manual lists the same keys as the window.
    {
        QFile f(folder + "/../../../docs/manual.md");
        CHECK(f.open(QIODevice::ReadOnly));
        const QString manual = QString::fromUtf8(f.readAll()), keys = w.commands().keys_markdown();
        if (!manual.contains(keys)) {
            std::printf("docs/manual.md should have these keys:\n%s\n", qPrintable(keys));
            failures++;
        }
    }
    for (View v : {View::Sheet, View::Board, View::Pcb}) {
        d.set_view(v);
        std::map<QString, QString> taken;
        for (const QAction *a : w.findChildren<QAction *>())
            if (a->objectName().contains('.') && a->isVisible())
                for (const QKeySequence &k : a->shortcuts())
                    if (const auto [at, fresh] = taken.emplace(k.toString(), a->objectName()); !fresh) {
                        std::printf("%s and %s share %s\n", qPrintable(at->second), qPrintable(a->objectName()),
                                    qPrintable(k.toString()));
                        failures++;
                    }
    }
    d.reset({});
}

void pcb(MainWindow &w, const QString &folder) {
    Document &d = w.document();
    Hand h{w};
    w.open(folder + "/../../../tests/pcb/divider.theseus");
    CHECK(d.project().has_pcb);
    d.set_view(View::Pcb);
    CHECK(d.view() == View::Pcb && w.pcb().isVisible());
    Pcb b = d.pcb();
    b.tracks.erase(b.tracks.begin() + 2, b.tracks.begin() + 5); // those of MID
    b.vias.clear();
    d.commit(std::move(b));
    CHECK(compare(d.project().schematic, d.pcb(), d.store).missing.size() == 1);
    w.pcb().fit();
    w.activateWindow();
    CHECK(QTest::qWaitForWindowActive(&w));
    w.pcb().setFocus();
    h.key(Qt::Key_W);
    CHECK(w.pcb().tool() == PcbView::Route);
    h.click({1616, 600}); // pad 2 of R1
    h.click({1616, 850});
    h.key(Qt::Key_V); // a via, and on to the back
    CHECK(d.pcb().vias.size() == 1 && w.pcb().layer() == Back);
    h.click({600, 1100}); // pad 1 of R2 ends the track
    h.key(Qt::Key_Escape);
    const Comparison c = compare(d.project().schematic, d.pcb(), d.store);
    CHECK(c.problems.empty() && c.missing.empty());
    CHECK(d.pcb().tracks.size() == 8 && d.pcb().tracks.back().layer == Back); // free points snap to the grid
    CHECK(check_rules(d.pcb(), d.store).empty());
    // Dragged aside, the track between the pad and the via stays joined to both; U selects its whole net.
    {
        const Track first = d.pcb().tracks[4];
        CHECK((first.a == Point{1616, 600} && first.b == Point{1616, 854}));
        h.drag({1616, 727}, {1870, 727});
        CHECK(d.pcb().tracks.size() == 10 && d.pcb().tracks[4].a == Point({1870, 600}));
        const Comparison m = compare(d.project().schematic, d.pcb(), d.store);
        CHECK(m.problems.empty() && m.missing.empty());
        CHECK(d.selection() == Selection({{ItemId::Wire, 4}}));
        h.key(Qt::Key_U);
        CHECK(d.selection().size() == 7); // six tracks and the via
        h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(d.pcb().tracks.size() == 8);
    }
    d.select({{ItemId::Wire, 0}, {ItemId::Wire, 1}}); // the properties show their width
    QApplication::processEvents();
    shoot(w, "pcb");

    // The router lays what is missing again, and undo takes it away.
    {
        Pcb x = d.pcb();
        x.tracks.clear();
        x.vias.clear();
        d.commit(std::move(x));
        w.pcb().autoroute();
        const Comparison r = compare(d.project().schematic, d.pcb(), d.store);
        CHECK(r.problems.empty() && r.missing.empty() && !d.pcb().tracks.empty());
        CHECK(check_rules(d.pcb(), d.store).empty());
        h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(d.pcb().tracks.empty());
        h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(d.pcb().tracks.size() == 8);
        w.pcb().unroute(); // all of it goes, and comes back with undo
        CHECK(d.pcb().tracks.empty() && d.pcb().vias.empty());
        h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(d.pcb().tracks.size() == 8 && d.pcb().vias.size() == 1);
    }

    // F finishes a track that has just started to the pad of its net, around what is in the way.
    {
        Pcb x = d.pcb();
        x.tracks.erase(x.tracks.begin() + 2, x.tracks.end()); // MID and GND
        x.vias.clear();
        d.commit(std::move(x));
        h.key(Qt::Key_W);
        h.click({1616, 600}); // pad 2 of R1
        h.key(Qt::Key_End);
        const Comparison f = compare(d.project().schematic, d.pcb(), d.store);
        CHECK(f.missing.size() == 1 && f.missing[0].net != "MID" && check_rules(d.pcb(), d.store).empty());
        h.key(Qt::Key_Escape);
        h.key(Qt::Key_Z, Qt::ControlModifier);
        h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(d.pcb().tracks.size() == 8);
    }

    // While a track is drawn, . makes it wider, Backspace takes back the via and then the leg, and Enter ends it
    // where the mouse is.
    {
        const Pcb before = d.pcb();
        Pcb x = d.pcb();
        x.tracks.erase(x.tracks.begin() + 2, x.tracks.end());
        x.vias.clear();
        d.commit(std::move(x));
        const std::size_t tracks = d.pcb().tracks.size();
        h.type(Qt::Key_PageUp); // the front
        CHECK(w.pcb().layer() == Front);
        h.key(Qt::Key_W);
        h.click({1616, 600}); // pad 2 of R1
        h.type(Qt::Key_Period);
        h.click({1616, 850});
        CHECK(d.pcb().tracks.size() > tracks && d.pcb().tracks.back().width > d.pcb().rules.track_of("MID"));
        h.key(Qt::Key_V);
        CHECK(d.pcb().vias.size() == 1 && w.pcb().layer() == Back);
        h.type(Qt::Key_Backspace);
        CHECK(d.pcb().vias.empty() && w.pcb().layer() == Front);
        h.type(Qt::Key_Backspace);
        CHECK(d.pcb().tracks.size() == tracks && w.pcb().drawing());
        h.hover({1616, 850});
        h.type(Qt::Key_Return);
        CHECK(d.pcb().tracks.size() > tracks && !w.pcb().drawing());
        h.key(Qt::Key_Escape);
        d.commit(before);
    }

    // D puts a via alone where the mouse is.
    {
        const std::size_t vias = d.pcb().vias.size();
        h.hover({2540, 2540});
        h.key(Qt::Key_D);
        CHECK(d.pcb().vias.size() == vias + 1);
        h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(d.pcb().vias.size() == vias);
    }

    // H puts a mounting hole where the mouse is, selected, of the size of the last one; its properties choose the screw.
    {
        const Box o = d.pcb().outline;
        h.hover({o.right - 250, o.top + 250});
        h.key(Qt::Key_H);
        CHECK(d.pcb().holes.size() == 1 && d.pcb().holes[0].drill == 320 && d.pcb().holes[0].clear == 600);
        CHECK((d.selection() == Selection{{ItemId::Hole, 0}}));
        QTest::qWait(20);
        bool chose = false;
        for (QComboBox *c : w.findChildren<QComboBox *>())
            if (c->count() == 5 && c->itemText(0) == "M2" && c->currentText() == "M3") {
                c->setCurrentIndex(3);
                Q_EMIT c->activated(3);
                chose = true;
            }
        CHECK(chose && d.pcb().holes[0].drill == 430 && d.pcb().holes[0].clear == 800);
        h.hover({o.right - 250, o.bottom - 250});
        h.key(Qt::Key_H);
        CHECK(d.pcb().holes.size() == 2 && d.pcb().holes[1].drill == 430 && d.pcb().holes[1].at != d.pcb().holes[0].at);
        shoot(w, "pcb-holes");
        for (int i = 0; i < 3; i++)
            h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(d.pcb().holes.empty());
    }

    // Ctrl+L locks a part and unlocks it again.
    h.click({1100, 1100}); // the body of R2
    h.key(Qt::Key_L, Qt::ControlModifier);
    CHECK(d.pcb().parts[1].locked);
    h.key(Qt::Key_L, Qt::ControlModifier);
    CHECK(!d.pcb().parts[1].locked);
    h.key(Qt::Key_L, Qt::ControlModifier); // locked, it does not turn or go to the back
    const Placement kept = d.pcb().parts[1].place;
    h.key(Qt::Key_R);
    h.key(Qt::Key_X);
    CHECK(d.pcb().parts[1].place.rotation == kept.rotation && d.pcb().parts[1].place.mirror == kept.mirror);
    h.key(Qt::Key_L, Qt::ControlModifier);
    h.key(Qt::Key_Escape);

    // A track, from pad to pad, is selected, routed again and removed; its connection is missing then.
    {
        d.select({{ItemId::Wire, 0}});
        w.pcb().select_tracks();
        CHECK(!d.selection().empty() && d.selection().contains({ItemId::Wire, 0}));
        const std::unique_ptr<QMenu> menu(w.sheet_menu());
        QStringList offered;
        for (const QAction *a : menu->actions())
            offered << a->text().remove('&');
        CHECK(offered.contains("Route the track again") && offered.contains("Select the net") && !offered.contains("Rotate"));
        d.select({{ItemId::Wire, 0}});
        w.pcb().reroute(PcbView::Tracks);
        CHECK(compare(d.project().schematic, d.pcb(), d.store).missing.empty() && check_rules(d.pcb(), d.store).empty());
        d.select({{ItemId::Wire, 0}});
        w.pcb().reroute(PcbView::Nets);
        CHECK(compare(d.project().schematic, d.pcb(), d.store).missing.empty());
        d.select({{ItemId::Wire, 0}});
        w.pcb().remove_tracks(PcbView::Nets);
        CHECK(!compare(d.project().schematic, d.pcb(), d.store).missing.empty());
        for (int i = 0; i < 3; i++)
            h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(d.pcb().tracks.size() == 8);
    }

    // One layer: work starts on the back. V puts a hole, and a click lays a wire jumper to another one.
    {
        Pcb x = d.pcb();
        set_layers(x, d.store, 1, false);
        x.rounded = x.teardrops = true;
        d.commit(std::move(x));
        CHECK(w.pcb().layer() == Back && d.pcb().tracks.empty());
        w.pcb().autoroute();
        CHECK(compare(d.project().schematic, d.pcb(), d.store).missing.empty() && d.pcb().vias.empty());
        shoot(w, "one-layer");
        for (const char *title : {"Round corners", "Teardrops"}) { // off in the menu, and on again
            QAction *box = nullptr;
            for (QAction *a : w.findChildren<QAction *>())
                if (a->text().remove('&') == title)
                    box = a;
            CHECK(box && box->isEnabled());
            if (!box)
                continue;
            const bool before = QString(title) == "Teardrops" ? d.pcb().teardrops : d.pcb().rounded;
            box->trigger();
            CHECK((QString(title) == "Teardrops" ? d.pcb().teardrops : d.pcb().rounded) != before);
            box->trigger();
        }
        for (QAction *a : w.findChildren<QAction *>())
            if (a->text().remove('&') == "Board settings...")
                a->trigger();
        QTest::qWait(400);
        shoot(w, "board-settings");
        Pcb quick = d.pcb();
        quick.route_seconds = 2;
        d.commit(std::move(quick));
        w.pcb().route_and_move();
        w.activateWindow(); // after the window that told how far it got
        CHECK(QTest::qWaitForWindowActive(&w));
        CHECK(compare(d.project().schematic, d.pcb(), d.store).missing.empty());
        const Netlist sheet = extract_netlist(d.project().schematic, d.store);
        const QString pdf = QDir::current().filePath("copper.pdf");
        write_copper_pdf(pdf, d.pcb(), d.store, sheet, true);
        CHECK(QFileInfo(pdf).size() > 1000);
        QFile::remove(pdf);
        // The picture and its mirror image.
        const Box &o = d.pcb().outline;
        QImage a(QSize(o.right - o.left, o.bottom - o.top) / 10, QImage::Format_RGB32), c = a;
        for (auto [image, mirrored] : {std::pair{&a, false}, {&c, true}}) {
            image->fill(Qt::white);
            QPainter p(image);
            p.scale(0.1, 0.1);
            p.translate(-o.left, -o.top);
            paint_copper(p, d.pcb(), d.store, sheet, Back, mirrored);
        }
        int black = 0, differ = 0;
        for (int y = 2; y < a.height() - 2; y++)
            for (int i = 2; i < a.width() - 2; i++) {
                black += qGray(a.pixel(i, y)) < 128;
                differ += std::abs(qGray(a.pixel(i, y)) - qGray(c.pixel(a.width() - 1 - i, y))) > 200;
            }
        CHECK(black > 500 && differ < black / 10);

        Pcb bare = d.pcb();
        bare.tracks.clear();
        for (PcbPart &q : bare.parts) // out of the way
            q.place.at.y += 5080;
        bare.outline.bottom += 5080;
        d.commit(std::move(bare));
        h.key(Qt::Key_W);
        h.click({508, 508});
        h.key(Qt::Key_V);
        h.click({508 + 6 * 127, 508});
        CHECK(d.pcb().vias.size() == 2 && d.pcb().tracks.size() == 1 && d.pcb().tracks[0].layer == Front && w.pcb().layer() == Back);
        h.key(Qt::Key_Escape);
        h.key(Qt::Key_Escape);
        for (int i = 0; i < 20 && (d.pcb().single() || d.pcb().tracks.size() != 8); i++)
            h.key(Qt::Key_Z, Qt::ControlModifier);
        CHECK(w.pcb().layer() == Front);
    }

    // A part turns, goes to the back and comes back with undo.
    h.click({1100, 1100}); // the body of R2
    CHECK(d.selection().size() == 1 && d.selection().begin()->kind == ItemId::Part);
    h.key(Qt::Key_R);
    h.key(Qt::Key_X);
    CHECK(d.pcb().parts[1].place.rotation == 1 && d.pcb().parts[1].place.mirror);
    h.key(Qt::Key_Z, Qt::ControlModifier);
    h.key(Qt::Key_Z, Qt::ControlModifier);
    CHECK(d.pcb().parts[1].place.rotation == 0 && !d.pcb().parts[1].place.mirror);
    // A side of the board follows the mouse across itself only; a corner follows it both ways.
    {
        const Box o = d.pcb().outline;
        const int mx = (o.left + o.right) / 2 + 127, my = (o.top + o.bottom) / 2 + 127;
        auto dragged = [&](Point a, Point b) {
            h.drag(a, b);
            const Box n = d.pcb().outline;
            if (!(n == o))
                h.key(Qt::Key_Z, Qt::ControlModifier);
            return n;
        };
        CHECK(dragged({o.right, my}, {o.right + 254, my + 381}) == Box({o.left, o.top, o.right + 254, o.bottom}));
        CHECK(dragged({o.right, my}, {o.right, my + 381}) == o); // along the side: nothing
        CHECK(dragged({o.left, my}, {o.left - 254, my - 381}) == Box({o.left - 254, o.top, o.right, o.bottom}));
        CHECK(dragged({mx, o.bottom}, {mx + 381, o.bottom + 254}) == Box({o.left, o.top, o.right, o.bottom + 254}));
        CHECK(dragged({mx, o.top}, {mx - 381, o.top + 254}) == Box({o.left, o.top + 254, o.right, o.bottom}));
        CHECK(dragged({o.right, o.bottom}, {o.right - 254, o.bottom - 127}) == Box({o.left, o.top, o.right - 254, o.bottom - 127}));
        CHECK(dragged({o.left, o.top}, {o.left + 127, o.top + 254}) == Box({o.left + 127, o.top + 254, o.right, o.bottom}));
        CHECK(d.pcb().outline == o);
    }
    // It runs from its copper.
    CHECK(w.run());
    CHECK(d.root() == View::Pcb);
    w.stop();
}

// The examples with analog parts: what the scope draws, meters, knobs and switches.
void analog(MainWindow &w, const QString &folder) {
    const QString examples = folder + "/../";
    auto wheel = [&](const char *ref, int steps) {
        QPointF at;
        for (const Part &x : w.document().sheet().parts)
            if (x.ref == ref)
                at = {double(x.place.at.x), double(x.place.at.y)};
        Canvas &c = w.canvas();
        const QPointF o = c.to_sheet({0, 0}), one = c.to_sheet({1000, 0});
        const double scale = 1000 / (one.x() - o.x());
        const QPointF p = (at - o) * scale;
        QWheelEvent e(p, c.mapToGlobal(p), {}, {0, 120 * steps}, Qt::NoButton, Qt::NoModifier, Qt::NoScrollPhase, false);
        QApplication::sendEvent(&c, &e);
        return p.toPoint();
    };
    auto param = [&](const char *ref, const char *name) {
        for (const Part &x : w.document().sheet().parts)
            if (x.ref == ref && x.params.contains(name))
                return QString::fromStdString(x.params.at(name));
        return QString();
    };
    w.open(examples + "opamp-inverting/opamp-inverting.theseus");
    w.canvas().fit();
    CHECK(w.run());
    RecorderWindow *osc = w.recorder("SCOPE1");
    osc->set_time_div(500e-6);
    CHECK(QTest::qWaitFor([&] { return osc->frames() > 5; }, 5000));
    const auto m = osc->view().measure(osc->view().rows()[0]);
    CHECK(std::abs(m.hertz - 1000) < 5 && std::abs(m.high - 5) < 0.1 && std::abs(m.low + 5) < 0.1 && std::abs(m.mean) < 0.3);
    shoot(*osc, "scope-opamp");
    wheel("SG1", 12);
    CHECK(param("SG1", "hertz") == "2000");
    const int before = osc->frames();
    CHECK(QTest::qWaitFor([&] { return osc->frames() > before + 5; }, 5000));
    CHECK(std::abs(osc->view().measure(osc->view().rows()[0]).hertz - 2000) < 10);
    // Its front panel shows the same, and its knob steps by the digit under the bar.
    w.open_window("SG1");
    GeneratorWindow *sg = w.generator("SG1");
    CHECK(sg->isVisible() && sg->display().digits(0) == "2.000000");
    sg->choose("hertz");
    sg->move_digit(1); // from 100 Hz steps to 1 kHz
    sg->knob().turn(1);
    CHECK(param("SG1", "hertz") == "3000" && sg->display().digits(0) == "3.000000");
    sg->set_shape("square");
    for (panel::Key *k : sg->findChildren<panel::Key *>())
        if (k->text() == "SQUARE")
            QTest::mouseClick(k, Qt::LeftButton);
    CHECK(param("SG1", "shape") == "square");
    const int third = osc->frames();
    CHECK(QTest::qWaitFor([&] { return osc->frames() > third + 5; }, 5000));
    CHECK(std::abs(osc->view().measure(osc->view().rows()[0]).hertz - 3000) < 15);
    shoot(*sg, "generator");
    shoot(*osc, "scope-square");
    w.stop();

    w.open(examples + "voltage-dividers/voltage-dividers.theseus");
    w.canvas().fit();
    CHECK(w.run());
    CHECK(QTest::qWaitFor([&] { return w.reading("VM1") == "2.50 V" && w.reading("VM2") == "1.67 V"; }, 3000));
    wheel("RV1", -20);
    CHECK(param("RV1", "position") == "40");
    CHECK(QTest::qWaitFor([&] { return w.reading("VM3").startsWith("1.9"); }, 3000));
    shoot(w, "dividers");
    w.stop();
    w.document().reset({});
}

// The CP/M computer from its project folder. The card must keep what CP/M writes.
void cpm(MainWindow &w, const QString &folder) {
    for (const char *name : {"searle-cpm", "searle-cpm-sio0"}) {
        w.open(folder + "/../" + name + "/" + name + ".theseus");
        w.canvas().fit();
        shoot(w, name);
    }
    if (!QFile::exists(folder + "/../searle-cpm/memory/U4.hex") || !QFile::exists(folder + "/../searle-cpm/memory/CF1.bin"))
        return;
    QTemporaryDir copy;
    std::filesystem::copy((folder + "/../searle-cpm").toStdString(), copy.path().toStdString(),
                          std::filesystem::copy_options::recursive);
    const QString name = copy.path() + "/searle-cpm.theseus";
    Terminal *t = nullptr;
    auto shows = [&](const char *text) { return QTest::qWaitFor([&] { return text_of(t->screen()).find(text) != std::string::npos; }, 15000); };
    auto boot = [&] {
        w.open(name);
        CHECK(w.run());
        t = w.terminal("TERM1");
        w.press("SW1", true);
        QTest::qWait(30);
        w.press("SW1", false);
        CHECK(shows("activate console"));
        QTest::keyClicks(t, " ");
        CHECK(shows("options"));
        QTest::keyClicks(t, "XY");
        CHECK(shows("A>"));
    };
    boot();
    QTest::keyClicks(t, "SAVE 1 KEPT.COM");
    QTest::keyClick(t, Qt::Key_Return);
    QTest::keyClicks(t, "DIR");
    QTest::keyClick(t, Qt::Key_Return);
    CHECK(shows("KEPT     COM"));
    QTest::qWait(700);
    std::printf("CP/M speed in the window: %.2fx\n", w.runner().take_news(false).speed);
    shoot(*t, "cpm-terminal");
    shoot(w, "cpm-running");
    w.stop();
    boot();
    QTest::keyClicks(t, "DIR *.COM");
    QTest::keyClick(t, Qt::Key_Return);
    CHECK(shows("KEPT     COM"));
    w.stop();
}

void searle(MainWindow &w, const QString &folder) {
    w.open(folder + "/searle-z80.theseus");
    w.canvas().fit();
    QTest::qWait(50);
    shoot(w, "searle");
    w.check();
    QTest::qWait(300);
    shoot(w, "check");
    w.workspace().right->close_now();
    if (!QFile::exists(folder + "/memory/U6.hex")) {
        std::printf("no ROM, boot test skipped\n");
        return;
    }
    if (!w.run()) {
        CHECK(!"run");
        return;
    }
    Terminal &t = *w.terminal("TERM1");
    auto wait_for = [&](const char *text) {
        return QTest::qWaitFor([&] { return text_of(t.screen()).find(text) != std::string::npos; }, 20000);
    };
    QTest::qWait(60);
    for (const Part &p : w.document().sheet().parts) // press the button on the sheet
        if (p.ref == "SW1") {
            Hand h{w};
            QTest::mousePress(&w.canvas(), Qt::LeftButton, {}, h.at(p.place.at));
            QTest::qWait(80);
            QTest::mouseRelease(&w.canvas(), Qt::LeftButton, {}, h.at(p.place.at));
        }
    CHECK(wait_for("Memory top?"));
    QTest::keyClick(&t, Qt::Key_Return);
    CHECK(wait_for("Ok"));
    QTest::keyClicks(&t, "PRINT 6*7");
    QTest::keyClick(&t, Qt::Key_Return);
    CHECK(wait_for("\n 42"));
    shoot(t, "terminal");

    // Pausing stops the time, and the sheet cannot be changed while the power is on.
    w.runner().set_paused(true);
    QTest::qWait(100);
    const Time stopped = w.runner().take_news(false).now;
    QTest::qWait(100);
    CHECK(w.runner().take_news(false).now == stopped);
    const std::size_t parts = w.document().sheet().parts.size();
    QTest::keyClick(&w, Qt::Key_A, Qt::ControlModifier);
    QTest::keyClick(&w, Qt::Key_Delete);
    CHECK(w.document().sheet().parts.size() == parts);
    w.runner().set_paused(false);
    QTest::qWait(1200);
    const double speed = w.runner().take_news(false).speed;
    std::printf("speed in the window: %.2fx\n", speed);
    CHECK(speed > 0);
    shoot(w, "running");
    w.stop();
    CHECK(!w.runner().active() && !w.document().modified());
}

std::string written(const Project &project, const QTemporaryDir &folder) {
    Project p = project;
    p.file = folder.filePath("x.theseus").toStdString();
    p.save();
    std::ifstream f(p.file);
    return {std::istreambuf_iterator<char>(f), {}};
}

// A chip with an inverter inside, as a person would make it: placed from the drawer, opened, drawn, run.
void subcircuits(MainWindow &w) {
    Document &d = w.document();
    Hand h{w};
    Project empty;
    empty.name = "Chips";
    d.reset(std::move(empty));
    w.activateWindow(); // that of an instrument may have been
    w.canvas().setFocus();
    CHECK(QTest::qWaitForWindowActive(&w));
    QTest::qWait(20);
    auto pin_at = [&](const std::string &ref, const std::string &number) {
        for (const PlacedPin &p : placed_pins(d.sheet(), d.store))
            if (d.sheet().parts[p.part].ref == ref && p.pin->number == number)
                return p.at;
        CHECK(!"no such pin");
        return Point{};
    };
    auto label = [&](const std::string &ref, const std::string &number, const char *net) {
        Schematic s = d.sheet();
        s.labels.push_back({net, pin_at(ref, number), 0});
        d.commit(std::move(s));
    };
    auto put = [&](const char *module, Point at) {
        w.canvas().place_module(module);
        h.click(at);
        h.key(Qt::Key_Escape);
        h.key(Qt::Key_Escape);
    };
    put("epm7064s", {0, 0});
    CHECK(d.sheet().parts.size() == 1 && d.sheet().parts[0].ref == "U1" && d.sheet().parts[0].module == "sub:epm7064s-1");
    CHECK(d.project().insides.size() == 1 && w.canvas().tool() == Canvas::Select);
    w.canvas().fit();
    QTest::qWait(20);
    shoot(w, "chip");

    // Double click opens it. The pins are there and cannot be deleted.
    const QPointF middle = w.canvas().to_sheet({0, 0});
    const double scale = (w.canvas().to_sheet({1, 0}) - middle).x();
    QTest::mouseDClick(&w.canvas(), Qt::LeftButton, {}, ((QPointF(0, 0) - middle) / scale).toPoint());
    CHECK(d.path() == "U1" && d.sheet().parts.size() == 36);
    QTest::qWait(20);
    h.key(Qt::Key_A, Qt::ControlModifier);
    h.key(Qt::Key_Delete);
    CHECK(d.sheet().parts.size() == 36);
    h.key(Qt::Key_Escape);

    Point below = pin_at("#PINS", "4");
    below = {14000, below.y + 1270};
    put("74hct04", below);
    CHECK(d.sheet().parts.size() == 37 && d.sheet().parts.back().ref == "U1");
    const ModuleInfo &hct = *d.store.module("74hct04");
    {
        Schematic s = d.sheet(); // the supply unit
        const Symbol &symbol = d.store.symbol("74hct04");
        for (int u = 1; u <= symbol.units; u++)
            if (symbol.is_power_unit(u, hct))
                s.parts.push_back({"U1", "74hct04", u, {{14000 / kGrid * kGrid, 8890}, 0, false}, {}});
        s.parts.push_back({"#PWR", "vcc", 1, {{11430, 7620}, 0, false}, {}});
        s.parts.push_back({"#PWR", "gnd", 1, {{11430, 10160}, 0, false}, {}});
        s.labels.push_back({"VCC", {11430, 7620}, 0});
        s.labels.push_back({"GND", {11430, 10160}, 0});
        d.commit(std::move(s));
    }
    label("U1", "14", "VCC");
    label("U1", "7", "GND");
    label("U1", "1", "A");
    label("U1", "2", "Y");
    label("#PINS", "4", "A");
    label("#PINS", "5", "Y");

    // A name for pin 5, typed into its properties.
    Selection one;
    for (std::size_t i = 0; i < d.sheet().parts.size(); i++)
        if (const Part &p = d.sheet().parts[i]; is_pins(p.module) && d.store.module(p.module)->pins[std::size_t(p.unit - 1)].number == "5")
            one.insert({ItemId::Part, int(i)});
    d.select(one);
    QTest::qWait(20);
    auto field = [&](const QString &text) -> QLineEdit * {
        for (QLineEdit *e : w.findChildren<QLineEdit *>())
            if (e->text() == text)
                return e;
        return nullptr;
    };
    if (QLineEdit *e = field("IO5")) {
        e->setFocus(); // as a click in it does: then Enter is the field's, not the drawing's
        e->selectAll();
        QTest::keyClicks(e, "ROM_CS");
        QTest::keyClick(e, Qt::Key_Return);
    } else {
        CHECK(!"the name of the pin can be changed");
    }
    CHECK(d.store.module("sub:epm7064s-1")->pins[std::size_t(d.store.module("sub:epm7064s-1")->find_pin_number("5"))].name == "ROM_CS");
    CHECK((extract_netlist(d.sheet(), d.store).pin_nets[{"#PINS", "ROM_CS"}] == "Y"));
    d.select({});
    w.canvas().fit();
    QTest::qWait(20);
    shoot(w, "inside");

    // Back outside: a copy shares the contents.
    h.key(Qt::Key_1, Qt::ControlModifier);
    CHECK(d.path().empty() && d.tabs().size() == 1);
    h.key(Qt::Key_A, Qt::ControlModifier);
    h.key(Qt::Key_C, Qt::ControlModifier);
    h.key(Qt::Key_V, Qt::ControlModifier);
    h.click({12700, 0});
    CHECK(d.sheet().parts.size() == 2 && d.sheet().parts[1].ref == "U2" && d.sheet().parts[1].module == "sub:epm7064s-1");
    CHECK(d.uses("epm7064s-1") == 2);
    for (const char *ref : {"U1", "U2"}) {
        for (const char *n : {"3", "15", "23", "35"})
            label(ref, n, "VCC");
        for (const char *n : {"10", "22", "30", "42"})
            label(ref, n, "GND");
    }
    put("resistor", {-7620, 0});
    put("button", {-7620, 2540});
    put("logic-probe", {7620, -7620});
    {
        Schematic s = d.sheet();
        s.parts.push_back({"#PWR", "vcc", 1, {{-5080, 7620}, 0, false}, {}});
        s.parts.push_back({"#PWR", "gnd", 1, {{-5080, 10160}, 0, false}, {}});
        s.labels.push_back({"VCC", {-5080, 7620}, 0});
        s.labels.push_back({"GND", {-5080, 10160}, 0});
        d.commit(std::move(s));
    }
    label("R1", "1", "VCC");
    label("R1", "2", "IN");
    label("SW1", "1", "IN");
    label("SW1", "2", "GND");
    label("U1", "4", "IN");
    label("U1", "5", "MIDDLE");
    label("U2", "4", "MIDDLE");
    label("U2", "5", "OUT");
    for (const PlacedPin &p : placed_pins(Schematic(d.sheet()), d.store))
        if (d.sheet().parts[p.part].module == "logic-probe") {
            Schematic s = d.sheet();
            s.labels.push_back({"OUT", p.at, 0});
            d.commit(std::move(s));
            break;
        }
    std::string probe;
    for (const Part &p : d.sheet().parts)
        if (p.module == "logic-probe")
            probe = p.ref;
    w.canvas().fit();
    CHECK(w.run());
    CHECK(QTest::qWaitFor([&] { return w.reading(probe) == "H"; }, 5000));
    w.press("SW1", true);
    CHECK(QTest::qWaitFor([&] { return w.reading(probe) == "L"; }, 5000));
    shoot(w, "chips-running");
    w.press("SW1", false);

    // Tabs can be changed while it runs. The sheet of the second chip has the levels of that one.
    CHECK(d.open("U2") && w.runner().active() && d.tabs().size() == 2);
    h.key(Qt::Key_Delete);
    CHECK(d.sheet().parts.size() == 40);
    QTest::qWait(50);
    shoot(w, "inside-running");
    w.stop();

    // With its own contents, a change in one leaves the other alone.
    d.set_view(View::Sheet);
    d.make_independent("U2");
    CHECK(d.part("U2")->module == "sub:epm7064s-2" && d.uses("epm7064s-1") == 1 && d.uses("epm7064s-2") == 1);
    const std::size_t parts = d.project().insides.at("epm7064s-1").sheet.parts.size();
    CHECK(d.open("U2"));
    put("resistor", {12700, 12700});
    CHECK(d.project().insides.at("epm7064s-2").sheet.parts.size() == parts + 1 && d.project().insides.at("epm7064s-1").sheet.parts.size() == parts);
    d.set_view(View::Sheet);
    d.undo(); // shows where it was
    CHECK(d.path() == "U2" && d.project().insides.at("epm7064s-2").sheet.parts.size() == parts);

    // It cannot be put into itself. Chips in chips are fine.
    d.set_view(View::Sheet);
    Selection chip;
    chip.insert({ItemId::Part, 0});
    d.select(chip);
    d.copy_selected();
    d.open("U1");
    w.canvas().paste();
    CHECK(w.canvas().tool() == Canvas::Select);
    d.open("U2");
    w.canvas().paste();
    h.click({12700, 15240});
    CHECK(d.find("U2/U2") && d.find("U2/U2")->module == "sub:epm7064s-1" && d.find("U2/U2/U1") && d.open("U2/U2"));
    d.set_view(View::Sheet);
    d.set_reference("U2", "U7");
    CHECK((d.tabs() == std::vector<std::string>{"U1", "U7", "U7/U2"}));
    w.check();

    // In another project the contents come along.
    QTemporaryDir folder;
    const std::string before = written(d.project(), folder);
    d.select(chip);
    d.copy_selected();
    Project other;
    other.name = "Other";
    d.reset(std::move(other));
    CHECK(d.tabs().empty() && d.project().insides.empty());
    put("epm7064s", {0, 12700});
    w.canvas().paste();
    h.click({0, 0});
    w.canvas().paste();
    h.click({12700, 0});
    CHECK(d.sheet().parts.size() == 3 && d.sheet().parts[1].module == "sub:epm7064s-2" && d.sheet().parts[2].module == "sub:epm7064s-2");
    CHECK(d.project().insides.at("epm7064s-2").sheet.parts.size() == parts);

    // Not for a protoboard.
    d.add_board();
    QString why;
    const auto c = QObject::connect(&w.board(), &EditView::refused, [&](const QString &s) { why = s; });
    w.board().place_module("epm7128s");
    CHECK(why.contains("no package"));
    CHECK(!w.board().place_next());
    QObject::disconnect(c);

    // One of one's own, with the dialog.
    d.set_view(View::Sheet);
    QTimer::singleShot(100, [&] {
        auto *q = qobject_cast<QDialog *>(QApplication::activeModalWidget());
        CHECK(q);
        if (!q)
            return;
        auto *package = q->findChild<QComboBox *>();
        package->setCurrentIndex(package->findText("DIP-14"));
        Q_EMIT package->activated(package->currentIndex());
        if (!shots.isEmpty())
            q->grab().save(shots + "/pins.png");
        q->accept();
    });
    for (QAction *a : w.findChildren<QAction *>())
        if (a->text() == "New &subcircuit...")
            a->trigger();
    CHECK(w.canvas().tool() == Canvas::Place);
    h.click({-12700, 0});
    CHECK(d.sheet().parts.back().module == "sub:subcircuit-1" && d.store.module("sub:subcircuit-1")->pins.size() == 14);
    d.set_view(View::Board);
    CHECK(w.board().place_next());
    w.board().cancel();
    d.reset({});
}

// Somebody who clicks and types anything anywhere. Undoing everything must give the start again, redoing the end.
void mischief(MainWindow &w, const QString &file, bool on_board, unsigned seed, int rounds) {
    Document &d = w.document();
    QTemporaryDir folder;
    w.open(file);
    d.set_view(on_board ? View::Board : View::Sheet);
    if (qEnvironmentVariableIsSet("MISCHIEF"))
        std::printf("seed %u on the %s\n", seed, on_board ? "board" : "sheet"), std::fflush(stdout);
    EditView &view = on_board ? static_cast<EditView &>(w.board()) : w.canvas();
    view.fit();
    QTest::qWait(20);
    if (qEnvironmentVariableIsSet("MISCHIEF"))
        for (double zoom : {1.0, 0.3, 3.0}) {
            view.zoom(zoom, view.rect().center());
            const auto t = std::chrono::steady_clock::now();
            view.grab();
            std::printf("painting at zoom %.1f: %.1f ms\n", zoom, std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count() * 1e3);
        }
    w.setUpdatesEnabled(false); // painting takes most of the time
    const std::string before = written(d.project(), folder);
    std::mt19937 chance(seed);
    auto below = [&](int n) { return int(chance() % unsigned(n)); };
    const std::vector<std::string> modules = {"resistor", "led", "74hct04", "z80", "bench-supply", "vcc", "gnd", "button", "capacitor", "logic-probe", "epm7064s"};
    const Qt::Key keys[] = {Qt::Key_R, Qt::Key_X, Qt::Key_M, Qt::Key_W, Qt::Key_N, Qt::Key_Escape, Qt::Key_Delete, Qt::Key_Slash, Qt::Key_Space, Qt::Key_Return, Qt::Key_5};
    QPoint at(50, 50);
    double slowest = 0;
    std::string slow;
    for (int i = 0; i < rounds; i++) {
        if (below(3))
            at = {below(view.width()), below(view.height())};
        const auto started = std::chrono::steady_clock::now();
        const int what = below(14);
        switch (what) {
        case 0: case 1: case 2:
            QTest::mouseMove(&view, at);
            QTest::mouseClick(&view, Qt::LeftButton, below(4) ? Qt::NoModifier : Qt::ShiftModifier, at);
            break;
        case 3: case 4: case 5: {
            const QPoint to = at + QPoint(below(200) - 100, below(200) - 100);
            QTest::mousePress(&view, Qt::LeftButton, {}, at);
            QTest::mouseMove(&view, (at + to) / 2);
            if (below(5) == 0) // in the middle of dragging
                QTest::keyClick(&view, keys[below(std::size(keys))]);
            if (below(8) == 0)
                d.undo();
            QTest::mouseMove(&view, to);
            QTest::mouseRelease(&view, Qt::LeftButton, {}, to);
            break;
        }
        case 6: case 7:
            QTest::keyClick(&view, keys[below(std::size(keys))]);
            break;
        case 8:
            view.place_module(modules[below(int(modules.size()))]);
            break;
        case 9:
            if (d.parts().size() > 300) {
                d.select({});
                break;
            }
            if (below(6) == 0)
                d.select(view.everything());
            below(2) ? d.copy_selected() : view.duplicate();
            break;
        case 10:
            below(2) && d.parts().size() < 300 ? view.paste() : view.start_move();
            break;
        case 11:
            below(3) ? d.undo() : d.redo();
            break;
        case 12:
            below(2) ? view.draw_wire() : view.transform(below(2));
            break;
        case 13:
            if (on_board && below(3) == 0) {
                const int boards = int(d.board().boards.size()), wires = int(d.board().wires.size());
                if (below(2) && boards < 12)
                    w.board().place_board(kBoardPresets[std::size_t(below(int(kBoardPresets.size())))].first);
                else if (below(2))
                    w.board().begin_wire(true);
                else if (boards && wires) {
                    below(2) ? d.select({{ItemId::Board, below(boards)}}) : d.select({{ItemId::Wire, below(wires)}});
                    std::unique_ptr<QMenu> m(w.sheet_menu());
                    static const char *const kWhich[] = {"Rail interrupted", "Separate", "Take apart", "3  orange", "Same colour"};
                    if (QAction *a = action(*m, kWhich[below(5)]))
                        a->trigger();
                }
            } else if (below(8) == 0 && on_board)
                below(2) ? w.board().place_rest() : w.board().wire_rest();
            else if (below(3) == 0 && !on_board) { // in and out of subcircuits
                std::vector<std::string> refs;
                for (const Part *p : d.parts())
                    if (is_subcircuit(p->module))
                        refs.push_back(p->ref);
                const std::string ref = refs.empty() ? "" : refs[std::size_t(below(int(refs.size())))];
                if (ref.empty() || below(4) == 0)
                    d.path().empty() ? void() : below(2) ? d.close(std::string(d.path())) : d.set_view(View::Sheet);
                else if (below(3) == 0)
                    d.make_independent(ref);
                else
                    d.open(d.prefix() + ref);
            } else if (below(4) == 0)
                w.check();
            else if (below(3) == 0)
                d.set_view(d.view() == View::Board ? View::Sheet : View::Board), d.set_view(on_board ? View::Board : View::Sheet);
            else
                view.zoom(below(2) ? 1.3 : 0.77, at);
            break;
        }
        if (const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count(); took > slowest)
            slowest = took, slow = std::to_string(what) + " with " + std::to_string(d.parts().size()) + " parts";
        if (i % 25 == 0) {
            w.setUpdatesEnabled(true);
            view.grab();
            w.setUpdatesEnabled(false);
        }
    }
    if (qEnvironmentVariableIsSet("MISCHIEF"))
        std::printf("slowest action: %.0f ms, %s\n", slowest * 1e3, slow.c_str());
    w.setUpdatesEnabled(true);
    view.cancel();
    view.stop();
    const std::string after = written(d.project(), folder);
    Project again;
    again.load(folder.filePath("x.theseus").toStdString()); // what was drawn can be read again
    again.file.clear();
    if (written(again, folder) != after)
        failures++, std::printf("seed %u: saved and read again it is different\n", seed);
    int steps = 0;
    for (; d.can_undo(); steps++)
        d.undo();
    if (written(d.project(), folder) != before)
        failures++, std::printf("seed %u: undoing %d steps does not give the start\n", seed, steps);
    for (int i = 0; i < steps; i++) // what was undone before the end can be redone as well
        d.redo();
    if (written(d.project(), folder) != after)
        failures++, std::printf("seed %u: redoing %d steps does not give the end\n", seed, steps);
}

// Damaged projects are refused, and the one that is open stays.
void damage(MainWindow &w, const QString &file) {
    QFile in(file);
    CHECK(in.open(QIODevice::ReadOnly));
    const QByteArray good = in.readAll();
    QTemporaryDir folder;
    const QString bad = folder.filePath("bad.theseus");
    std::mt19937 chance(5);
    for (int i = 0; i < 60; i++) {
        QByteArray x = good;
        if (i == 0)
            x.clear();
        else if (i % 3 == 0)
            x.truncate(int(chance() % unsigned(x.size())));
        else
            for (int k = 0; k < 5; k++)
                x[int(chance() % unsigned(x.size()))] = "0-9\"{}[],x"[chance() % 11];
        QFile out(bad);
        CHECK(out.open(QIODevice::WriteOnly) && out.write(x) == x.size());
        out.close();
        w.open(bad);
        w.grab();
        w.check();
    }
    w.open(folder.filePath("missing.theseus"));
    w.open(folder.path());
    w.open(file);
}

// Stop answers at once, however slowly the circuit runs.
void stopping(MainWindow &w) {
    const Library &lib = w.document().store.library();
    const auto c = theseus::Json::parse(R"({"theseus":1,"components":{"V":{"module":"vcc"},"G":{"module":"gnd"},"X":{"module":"74hct04"},
        "Y":{"module":"lp339"}},"nets":{"VCC":["V.1","X.VCC","Y.V+"],"GND":["G.1","X.GND","Y.V-"],"N":["X.4A","X.4Y","Y.3OUT"]}})");
    for (int wait : {0, 1, 50, 300}) {
        Runner r;
        r.start(c, "", lib, {});
        QTest::qWait(wait);
        const auto t = std::chrono::steady_clock::now();
        r.stop();
        const double took = std::chrono::duration<double>(std::chrono::steady_clock::now() - t).count();
        if (took > 0.2)
            failures++, std::printf("stopping took %.2f s\n", took);
    }
}

// Random bytes on the screen, also in the middle of control sequences, and any text as a trigger.
void nonsense_text() {
    std::mt19937 chance(9);
    Vt100 vt;
    for (int i = 0; i < 20000; i++) {
        std::string s;
        for (unsigned k = chance() % 12; k; k--)
            s += chance() % 3 ? "\x1b[;?0123456789HJKmrhlABCDLMP@X"[chance() % 31] : static_cast<char>(chance());
        vt.write(s);
        for (int r = 0; r < Vt100::kRows; r++)
            if (vt.row(r).size() == 0)
                failures++;
    }
    vt.take_answers();
}

} // namespace

int main(int argc, char **argv) {
    // On a real screen other windows take the focus away.
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "offscreen");
    if (argc < 3)
        return 2;
    QTemporaryDir settings; // not the user's own
    QSettings::setPath(QSettings::NativeFormat, QSettings::UserScope, settings.path());
    QApplication app(argc, argv);
    QApplication::setOrganizationName("Theseus");
    QApplication::setApplicationName("theseus-test");
    QApplication::setStyle(QStyleFactory::create("Fusion"));
    QString searle_folder;
    for (int i = 3; i < argc; i++)
        if (const QString a = argv[i]; a.startsWith("searle="))
            searle_folder = a.mid(7);
        else
            shots = a;
    Theme::load("dark").apply();

    Library lib;
    lib.scan(argv[1]);
    MainWindow w(lib);
    w.show();
    CHECK(QTest::qWaitForWindowExposed(&w));
    terminal_screen();
    terminal_new_line();
    eeprom(lib);
    composed_text();
    triggers();
    protocols();
    display_menu(w);
    panels(w);
    drawing(w, lib);
    protoboard(w);
    boards(w);
    terminals(w);
    supplies(w);
    subcircuits(w);
    pcb(w, argv[2]);
    keys(w, argv[2]);
    w.document().reset({});
    CHECK(QFile(":/logos/theseus-wordmark-light.svg").exists() && QFile(":/logos/theseus-boat.svg").exists());
    CHECK(!QApplication::windowIcon().pixmap(32).isNull()); // the SVG plugin is there
    sizes(w);
    desktop_entry(w);
    plots(w, argv[2]);
    if (!searle_folder.isEmpty())
        searle(w, searle_folder);
    afterglow();
    every_instrument(w, argv[2]);
    operating(w, argv[2]);
    selectors(w, argv[2]);
    floppy_panel(w);
    function_generator(w, argv[2]);
    if (!searle_folder.isEmpty())
        instruments(w, searle_folder);
    analog(w, argv[2]);
    if (!searle_folder.isEmpty())
        cpm(w, searle_folder);
    {
        // Nobody is there to answer questions.
        QTimer answer;
        QObject::connect(&answer, &QTimer::timeout, [] {
            if (QWidget *q = QApplication::activeModalWidget() ? QApplication::activeModalWidget() : QApplication::activePopupWidget())
                q->close();
        });
        answer.start(5);
        const int rounds = qEnvironmentVariableIntValue("MISCHIEF") ? qEnvironmentVariableIntValue("MISCHIEF") : 4;
        const QString folder = QString(argv[2]) + "/..";
        nonsense_text();
        stopping(w);
        for (int i = 1; i <= rounds; i++)
            for (bool on_board : {false, true})
                mischief(w, folder + (i % 2 ? "/z80-pio-leds/z80-pio-leds.theseus" : "/led-chaser/led-chaser.theseus"), on_board, unsigned(i), 400);
        damage(w, folder + "/z80-pio-leds/z80-pio-leds.theseus");
        w.document().reset({});
    }
    // The messages take the colours of the new theme: text dark on light.
    w.check();
    Theme::load("light").apply();
    QTest::qWait(50);
    shoot(w, "light");
    int messages = 0;
    for (const QListWidget *list : w.findChildren<QListWidget *>())
        for (int k = 0; k < list->count(); k++)
            if (const QString key = list->item(k)->data(Qt::UserRole).toString(); !key.isEmpty()) {
                messages++;
                CHECK(list->item(k)->foreground().color() == Theme::current()[key.toStdString().c_str()]);
            }
    CHECK(messages > 0);
    std::printf("%s\n", failures ? "FAILED" : "gui ok");
    return failures != 0;
}
