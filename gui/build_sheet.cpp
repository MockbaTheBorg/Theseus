// SPDX-License-Identifier: AGPL-3.0-or-later
#include "build_sheet.h"

#include <QBuffer>
#include <QFile>
#include <QPageLayout>
#include <QPageSize>
#include <QPdfWriter>
#include <QRegularExpression>
#include <QAbstractTextDocumentLayout>
#include <QTextDocument>
#include <algorithm>
#include <cmath>
#include <map>

#include "board_render.h"
#include "render.h"

using namespace theseus;

namespace {

QString esc(const std::string &s) { return QString::fromStdString(s).toHtmlEscaped(); }

// "830-point board", "terminal strip of 30 columns"...
QString board_text(const Board &b) {
    QString s;
    if (b.strips && b.first && b.second && (b.columns == Board::kColumns || b.columns == Board::kShort))
        s = b.columns == Board::kColumns ? "830-point board" : "400-point board";
    else if (b.strips && !b.first && !b.second && b.columns == Board::kMini)
        s = "170-point board";
    else if (b.strips)
        s = QString("terminal strip of %1 columns").arg(b.columns) +
            (b.first || b.second ? QString(" with %1 rail").arg(b.first && b.second ? "a" : "one") : "");
    else
        s = QString("supply rail of %1 columns").arg(b.columns);
    if ((b.first && b.split) || (b.second && b.split_second))
        s += ", rails interrupted in the middle";
    return s;
}

struct Lead {
    std::string name; // of the pin, empty for a plain lead
    Point at;
};

QString swatch(const std::string &colour) {
    return QString("<span class=\"swatch\" style=\"background:%1\">&nbsp;&nbsp;&nbsp;</span> %2")
        .arg(render::wire_colour(colour).name(), esc(colour));
}

const char *const kBox = "<td class=\"tick\">&#9744;</td>";

} // namespace

QString build_sheet(const Project &project, const SymbolStore &store, double bare_end, const QString &picture) {
    const Protoboard &b = project.board;
    const std::string title = project.name.empty() ? "Untitled" : project.name;

    // Where a wire ends: a hole, or a pin of something beside the boards.
    std::map<Point, std::string> beside;
    for (const BoardPart &x : b.parts) {
        const ModuleInfo *m = store.module(x.module);
        if (!m || (package_of(*m).kind != Package::Beside && !is_hardware(*m)))
            continue;
        for (const PlugPoint &q : plug_points(x, store))
            beside[q.at] = x.ref.starts_with('#') ? "supply " + supply_net(x, store) // its net tells what it is
                                                  : x.ref + (is_hardware(*m) || q.pin < 0 ? "" : " " + m->pins[q.pin].name);
    }
    auto place = [&](Point p) {
        if (std::string n = b.hole_name(p); !n.empty())
            return esc(n);
        const auto it = beside.find(p);
        return it == beside.end() ? QString("?") : esc(it->second);
    };

    // Parts, from the top left, row by row as they are on the bench.
    std::vector<const BoardPart *> parts;
    for (const BoardPart &x : b.parts)
        parts.push_back(&x);
    std::stable_sort(parts.begin(), parts.end(), [](const BoardPart *x, const BoardPart *y) {
        return std::pair(x->place.at.y, x->place.at.x) < std::pair(y->place.at.y, y->place.at.x);
    });
    auto leads = [&](const BoardPart &x) {
        std::vector<Lead> out;
        const ModuleInfo *m = store.module(x.module);
        for (const PlugPoint &q : plug_points(x, store)) {
            std::string name;
            if (m && q.pin >= 0 && m->pins[q.pin].name != m->pins[q.pin].number) // "1" and "2" of a resistor tell nothing
                name = m->pins[q.pin].name;
            out.push_back({name, q.at});
        }
        return out;
    };
    auto value = [&](const BoardPart &x) { return render::value_text(x, store).toHtmlEscaped(); };
    auto type = [&](const BoardPart &x) {
        const ModuleInfo *m = store.module(x.module);
        return m ? esc(m->title) : esc(x.module);
    };
    auto kind = [&](const BoardPart &x) {
        const ModuleInfo *m = store.module(x.module);
        return !m ? Package::Beside : is_hardware(*m) ? Package::Kind(-1) : package_of(*m).kind;
    };

    QString h;
    h += "<!DOCTYPE html>\n<html><head><meta charset=\"utf-8\"><title>" + esc(title) + " - build sheet</title>\n";
    h += "<style>body{font-family:sans-serif;font-size:10pt;margin:1.5em}h1{font-size:16pt}h2{font-size:12pt;"
         "margin-top:1.4em}table{border-collapse:collapse;margin:.4em 0}td,th{border:1px solid #999;padding:2px 6px;"
         "text-align:left;vertical-align:top}th{background:#eee}.tick{font-size:12pt;width:1.2em}"
         ".swatch{border:1px solid #555}img{max-width:100%;border:1px solid #999}.note{color:#444}"
         "@media print{h2{page-break-after:avoid}tr{page-break-inside:avoid}}</style></head><body>\n";
    h += "<h1>" + esc(title) + ": build sheet</h1>\n";
    if (b.empty()) {
        h += "<p>The project has no protoboard yet.</p></body></html>\n";
        return h;
    }
    if (!picture.isEmpty())
        h += "<p><img src=\"" + picture.toHtmlEscaped() + "\" alt=\"The protoboard\"></p>\n";

    // ---------------------------------------------------------------- what to have at hand
    h += "<h2>Parts</h2>\n<table><tr><th>Qty</th><th>Value</th><th>Type</th><th>References</th></tr>\n";
    std::map<QString, int> boards;
    for (const Board &x : b.boards)
        boards[board_text(x)]++;
    for (const auto &[text, n] : boards)
        h += QString("<tr><td>%1</td><td></td><td>%2</td><td></td></tr>\n").arg(n).arg(text.toHtmlEscaped());
    struct Line {
        int count = 0;
        QString value, type, refs;
    };
    std::map<std::pair<QString, QString>, Line> lines;
    for (const BoardPart *x : parts) {
        if (kind(*x) == Package::Kind(-1) || x->ref.starts_with('#'))
            continue; // posts belong to the plate; supplies are wires to the bench supply
        Line &l = lines[{type(*x), value(*x)}];
        l.count++;
        l.value = value(*x);
        l.type = type(*x);
        l.refs += (l.refs.isEmpty() ? "" : ", ") + esc(x->ref);
    }
    for (auto &[key, l] : lines) { // R2, R9, R10
        QStringList refs = l.refs.split(", ");
        std::sort(refs.begin(), refs.end(), [](const QString &a, const QString &b) {
            static const QRegularExpression number("\\d+$");
            const auto x = number.match(a), y = number.match(b);
            const QString p = a.left(x.capturedStart()), q = b.left(y.capturedStart());
            return p != q ? p < q : x.captured().toInt() < y.captured().toInt();
        });
        l.refs = refs.join(", ");
    }
    for (const auto &[key, l] : lines)
        h += QString("<tr><td>%1</td><td>%2</td><td>%3</td><td>%4</td></tr>\n").arg(l.count).arg(l.value, l.type, l.refs);
    std::map<std::string, double> flat; // millimetres to cut, by colour
    std::map<std::pair<std::string, int>, int> jumpers;
    for (const BoardWire &w : b.wires)
        if (w.flat)
            flat[w.colour] += std::round(length_mm(w) + 2 * bare_end);
        else
            jumpers[{w.colour, jumper_mm(w)}]++;
    for (const auto &[colour, mm] : flat)
        h += QString("<tr><td>%1 cm</td><td></td><td>22 AWG solid wire, %2</td><td></td></tr>\n")
                 .arg(std::ceil(mm / 10))
                 .arg(swatch(colour));
    for (const auto &[key, n] : jumpers)
        h += QString("<tr><td>%1</td><td>%2 cm</td><td>jumper wire, %3</td><td></td></tr>\n")
                 .arg(n)
                 .arg(key.second / 10)
                 .arg(swatch(key.first));
    h += "</table>\n";

    // ---------------------------------------------------------------- steps
    int step = 0;
    auto heading = [&](const QString &text, const QString &note = {}) {
        h += QString("<h2>%1. %2</h2>\n").arg(++step).arg(text);
        if (!note.isEmpty())
            h += "<p class=\"note\">" + note + "</p>\n";
    };

    if (b.boards.size() > 1) {
        heading("Put the boards together",
                "Holes are named by board, row letter and column number; rails by their side and sign.");
        h += "<table><tr><th></th><th>Board</th><th>Kind</th><th>Lies</th><th>Place</th></tr>\n";
        for (std::size_t i = 0; i < b.boards.size(); i++) {
            // Where it is, seen from the board before it.
            QString where = "first";
            if (i > 0) {
                const Box x = b.boards[i - 1].area(), y = b.boards[i].area();
                const int dx = (y.left + y.right - x.left - x.right) / 2, dy = (y.top + y.bottom - x.top - x.bottom) / 2;
                where = QString(std::abs(dx) >= std::abs(dy) ? (dx > 0 ? "right of" : "left of") : (dy > 0 ? "below" : "above")) +
                        QString(" board %1").arg(i);
                if (b.boards[i].group && b.boards[i].group == b.boards[i - 1].group)
                    where += ", snapped to it";
            }
            h += QString("<tr>%1<td>%2</td><td>%3</td><td>%4</td><td>%5</td></tr>\n")
                     .arg(kBox)
                     .arg(i + 1)
                     .arg(board_text(b.boards[i]).toHtmlEscaped(), b.boards[i].vertical ? "upright" : "across", where);
        }
        h += "</table>\n";
    }

    std::vector<const BoardWire *> flats;
    for (const BoardWire &w : b.wires)
        if (w.flat)
            flats.push_back(&w);
    std::stable_sort(flats.begin(), flats.end(), [](const BoardWire *x, const BoardWire *y) { return length_mm(*x) < length_mm(*y); });
    if (!flats.empty()) {
        heading("Cut and lay the flat wires",
                QString("They lie under the parts, so they go in first, shortest first. The length to cut has %1 mm bare "
                        "at each end.")
                    .arg(bare_end));
        h += "<table><tr><th></th><th>Colour</th><th>Cut</th><th>Seen</th><th>From</th><th>To</th></tr>\n";
        for (const BoardWire *w : flats)
            h += QString("<tr>%1<td>%2</td><td>%3 mm</td><td>%4 mm</td><td>%5</td><td>%6</td></tr>\n")
                     .arg(kBox, swatch(w->colour))
                     .arg(std::lround(length_mm(*w) + 2 * bare_end))
                     .arg(std::lround(length_mm(*w)))
                     .arg(place(w->points.front()), place(w->points.back()));
        h += "</table>\n";
    }

    // Parts by height: low ones first, so that nothing is in the way of the fingers.
    auto table = [&](const QString &title, const QString &note, auto wanted, bool pins) {
        std::vector<const BoardPart *> these;
        for (const BoardPart *x : parts)
            if (wanted(*x))
                these.push_back(x);
        if (these.empty())
            return;
        heading(title, note);
        h += QString("<table><tr><th></th><th>Ref</th><th>Value</th><th>%1</th></tr>\n").arg(pins ? "Pins" : "Holes");
        for (const BoardPart *x : these) {
            const std::vector<Lead> l = leads(*x);
            QString where;
            if (kind(*x) == Package::Dip || kind(*x) == Package::Header) {
                // Pin 1 and the last pin tell where it sits and which way round.
                where = QString("pin 1 at %1, pin %2 at %3").arg(place(l.front().at)).arg(l.size()).arg(place(l.back().at));
            } else {
                for (const Lead &e : l)
                    where += (where.isEmpty() ? "" : ", ") + (e.name.empty() ? "" : esc(e.name) + " ") + place(e.at);
                if (l.size() == 2 && l[0].name.empty() && l[1].name.empty())
                    where = place(l[0].at) + " &ndash; " + place(l[1].at);
            }
            h += QString("<tr>%1<td>%2</td><td>%3</td><td>%4</td></tr>\n").arg(kBox, esc(x->ref), value(*x), where);
        }
        h += "</table>\n";
    };
    auto polar = [&](const BoardPart &x) {
        for (const Lead &e : leads(x))
            if (!e.name.empty())
                return true;
        return false;
    };
    table("Resistors and other parts with two leads that lie flat", "Bend the leads to fit the holes.",
          [&](const BoardPart &x) { return kind(x) == Package::Leads && !polar(x); }, false);
    table("Chips", "Pin 1 is next to the notch or dot. Bend the rows of pins a little inward first.",
          [&](const BoardPart &x) { return kind(x) == Package::Dip; }, true);
    table("Diodes, LEDs and capacitors with a side",
          "Mind the side: K is the cathode (band, short lead, flat edge of an LED); + of an electrolytic is the long lead.",
          [&](const BoardPart &x) { return kind(x) == Package::Leads && polar(x); }, false);
    table("Transistors, trimmers and buttons", "The names are those of the pins on the datasheet.",
          [&](const BoardPart &x) {
              const auto k = kind(x);
              return k == Package::Inline || k == Package::Trimmer || k == Package::Tact;
          },
          true);
    table("Modules on pin headers", "", [&](const BoardPart &x) { return kind(x) == Package::Header; }, true);

    std::vector<const BoardWire *> loose;
    for (const BoardWire &w : b.wires)
        if (!w.flat)
            loose.push_back(&w);
    if (!loose.empty()) {
        heading("Plug in the jumper wires");
        h += "<table><tr><th></th><th>Colour</th><th>Size</th><th>From</th><th>To</th></tr>\n";
        for (const BoardWire *w : loose)
            h += QString("<tr>%1<td>%2</td><td>%3 cm</td><td>%4</td><td>%5</td></tr>\n")
                     .arg(kBox, swatch(w->colour))
                     .arg(jumper_mm(*w) / 10)
                     .arg(place(w->points.front()), place(w->points.back()));
        h += "</table>\n";
    }

    std::vector<const BoardPart *> outside;
    for (const BoardPart *x : parts)
        if (kind(*x) == Package::Beside)
            outside.push_back(x);
    if (!outside.empty()) {
        heading("Beside the boards", "Set these up before switching on. Their wires are in the steps above.");
        h += "<table><tr><th></th><th>Ref</th><th>Type</th><th>Settings</th></tr>\n";
        for (const BoardPart *x : outside) {
            if (x->ref.starts_with('#')) { // the bench supply, or whatever feeds the circuit
                QString what = esc(supply_net(*x, store));
                if (const auto v = x->params.find("volts"); v != x->params.end())
                    what += ", " + esc(v->second) + " V";
                h += QString("<tr>%1<td>supply</td><td>%2</td><td>%3</td></tr>\n").arg(kBox, type(*x), what);
                continue;
            }
            QString settings;
            for (const auto &[k, v] : x->params)
                settings += (settings.isEmpty() ? "" : ", ") + esc(k) + " " + esc(v);
            h += QString("<tr>%1<td>%2</td><td>%3</td><td>%4</td></tr>\n").arg(kBox, esc(x->ref), type(*x), settings);
        }
        h += "</table>\n";
    }

    // What the simulation knows that the bench does not.
    if (project.has_sheet && !project.schematic.parts.empty()) {
        const Comparison c = compare(project.schematic, b, store);
        heading("Before switching on");
        if (c.problems.empty() && c.missing.empty() && c.parts.empty()) {
            h += "<p>The board matches the schematic. Check the supply voltage and its polarity at the rails, then "
                 "switch on.</p>\n";
        } else {
            h += "<p><b>The board differs from the schematic:</b></p><ul>\n";
            for (const std::string &p : c.parts)
                h += "<li>" + esc(p) + " is not on the board</li>\n";
            for (const Missing &m : c.missing)
                h += "<li>" + place(m.a) + " and " + place(m.b) + " are not connected (" + esc(m.net) + ")</li>\n";
            for (const Problem &p : c.problems)
                h += "<li>" + esc(p.where) + ": " + esc(p.text) + "</li>\n";
            h += "</ul>\n";
        }
    }
    h += "</body></html>\n";
    return h;
}

bool save_build_sheet(const QString &file, const Project &project, const SymbolStore &store, double bare_end,
                      const QImage &picture) {
    if (file.endsWith(".pdf", Qt::CaseInsensitive)) {
        QPdfWriter pdf(file);
        pdf.setPageSize(QPageSize(QPageSize::A4));
        pdf.setPageMargins(QMarginsF(15, 15, 15, 15), QPageLayout::Millimeter);
        pdf.setTitle(QString::fromStdString(project.name) + " - build sheet");
        pdf.setResolution(96); // as on the screen, so that the sizes of fonts and pictures agree
        QTextDocument doc;
        doc.documentLayout()->setPaintDevice(&pdf);
        doc.setPageSize(QSizeF(pdf.width(), pdf.height()));
        QString html = build_sheet(project, store, bare_end, picture.isNull() ? QString() : "board.png");
        if (!picture.isNull()) { // as wide as the page, and leaving room for the start of the list
            doc.addResource(QTextDocument::ImageResource, QUrl("board.png"), picture);
            const double width = std::min(pdf.width() * 0.95, pdf.height() * 0.7 * picture.width() / picture.height());
            html.replace("<img src=", QString("<img width=\"%1\" src=").arg(int(width)));
        }
        doc.setHtml(html);
        doc.print(&pdf);
        return QFile::exists(file);
    }
    QString data;
    if (!picture.isNull()) {
        QByteArray bytes;
        QBuffer buffer(&bytes);
        buffer.open(QIODevice::WriteOnly);
        picture.save(&buffer, "PNG");
        data = "data:image/png;base64," + QString::fromLatin1(bytes.toBase64());
    }
    QFile f(file);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return false;
    return f.write(build_sheet(project, store, bare_end, data).toUtf8()) >= 0;
}
