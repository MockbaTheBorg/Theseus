// SPDX-License-Identifier: AGPL-3.0-or-later
#include "specctra.h"

#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>

#include "copper.h"

namespace theseus {

namespace {

// Sizes go out in micrometres, y upwards as Specctra has it; the sheet counts tens of micrometres, y downwards.
std::string um(int v) { return std::to_string(static_cast<long long>(v) * 10); }
std::string xy(Point p) { return um(p.x) + " " + um(-p.y); }

std::string quote(const std::string &s) {
    std::string out = "\"";
    for (const char c : s)
        out += c == '"' ? '\'' : c == '\n' ? ' ' : c;
    return out + '"';
}

// A word as it is, unless it needs quotes; some routers do not take quotes in the pins of a net.
std::string token(const std::string &s) {
    for (const char c : s)
        if (std::isspace(static_cast<unsigned char>(c)) || c == '(' || c == ')' || c == '"')
            return quote(s);
    return s.empty() ? quote(s) : s;
}

const char *layer(bool front) { return front ? "F.Cu" : "B.Cu"; }

// A padstack for every kind of pad on the board, named after its shape and sizes.
std::string padstack_name(const PlacedPad &p) {
    const char *shape = p.pad->shape == Pad::Round ? "Round" : p.pad->shape == Pad::Rect ? "Rect" : "Oval";
    std::string name = std::string(shape) + "_" + um(p.width) + "x" + um(p.height);
    if (p.pad->drill)
        name += "_drill" + um(p.pad->drill) + (p.front ? "" : "_back");
    else
        name += p.front ? "_front" : "_back";
    return name;
}

std::string padstack(const PlacedPad &p) {
    std::string o = "    (padstack " + quote(padstack_name(p)) + "\n";
    const int w = p.width, h = p.height;
    for (const bool front : {true, false}) {
        if (!(front ? p.front : p.back))
            continue;
        const std::string l = layer(front);
        if (p.pad->shape == Pad::Round || (p.pad->shape == Pad::Oval && w == h))
            o += "      (shape (circle " + l + " " + um(std::max(w, h)) + "))\n";
        else if (p.pad->shape == Pad::Rect)
            o += "      (shape (rect " + l + " " + xy({-w / 2, h / 2}) + " " + xy({w / 2, -h / 2}) + "))\n";
        else if (w > h)
            o += "      (shape (path " + l + " " + um(h) + " " + xy({-(w - h) / 2, 0}) + " " + xy({(w - h) / 2, 0}) + "))\n";
        else
            o += "      (shape (path " + l + " " + um(w) + " " + xy({0, -(h - w) / 2}) + " " + xy({0, (h - w) / 2}) + "))\n";
    }
    return o + "      (attach off)\n    )\n";
}

// ---------------------------------------------------------------- a small reader of s-expressions

struct Node {
    std::string atom; // a word, or empty for a list
    std::vector<std::unique_ptr<Node>> list;

    const Node *find(const std::string &head) const {
        for (const auto &n : list)
            if (!n->list.empty() && n->list[0]->atom == head)
                return n.get();
        return nullptr;
    }
    const std::string &head() const {
        static const std::string none;
        return list.empty() ? none : list[0]->atom;
    }
};

class Reader {
  public:
    explicit Reader(const std::string &text) : s_(text) {}
    std::unique_ptr<Node> read() {
        skip();
        if (i_ >= s_.size())
            throw std::runtime_error("the session ends too soon");
        auto n = std::make_unique<Node>();
        if (s_[i_] == '(') {
            i_++;
            for (skip(); i_ < s_.size() && s_[i_] != ')'; skip())
                n->list.push_back(read());
            if (i_ >= s_.size())
                throw std::runtime_error("a list of the session is not closed");
            i_++;
        } else if (s_[i_] == '"') {
            const std::size_t end = s_.find('"', i_ + 1);
            if (end == std::string::npos)
                throw std::runtime_error("a quote of the session is not closed");
            n->atom = s_.substr(i_ + 1, end - i_ - 1);
            i_ = end + 1;
        } else {
            const std::size_t start = i_;
            while (i_ < s_.size() && !std::isspace(static_cast<unsigned char>(s_[i_])) && s_[i_] != '(' && s_[i_] != ')')
                i_++;
            n->atom = s_.substr(start, i_ - start);
        }
        return n;
    }

  private:
    void skip() {
        while (i_ < s_.size() && std::isspace(static_cast<unsigned char>(s_[i_])))
            i_++;
    }
    const std::string &s_;
    std::size_t i_ = 0;
};

double number(const Node &n) {
    try {
        return std::stod(n.atom);
    } catch (const std::exception &) {
        throw std::runtime_error("the session has \"" + n.atom + "\" where a number should be");
    }
}

} // namespace

std::string dsn_text(const Pcb &b, const SymbolStore &store, const Netlist &sheet) {
    const std::vector<PlacedPad> pads = placed_pads(b, store);
    const CopperNets nets = intended_nets(b, store, sheet);
    const Rules &r = b.rules;
    std::ostringstream o;
    o << "(pcb " << quote("theseus") << "\n"
      << "  (parser (string_quote \") (space_in_quoted_tokens on) (host_cad \"Theseus\") (host_version \"1\"))\n"
      << "  (resolution um 1)\n  (unit um)\n  (structure\n"
      << "    (layer F.Cu (type " << (!b.single() ? "signal" : b.jumpers ? "jumper" : "power") << ") (property (index 0)))\n"
      << "    (layer B.Cu (type signal) (property (index 1)))\n";
    const Box &e = b.outline;
    o << "    (boundary (path pcb 0 " << xy({e.left, e.top}) << " " << xy({e.right, e.top}) << " "
      << xy({e.right, e.bottom}) << " " << xy({e.left, e.bottom}) << " " << xy({e.left, e.top}) << "))\n";
    for (const Hole &h : b.holes) // the heads of the screws, on every layer
        o << "    (keepout \"\" (circle signal " << um(h.clear) << " " << xy(h.at) << "))\n";
    const std::string via = "Via[0-1]_" + um(r.via) + ":" + um(r.via_drill) + "_um";
    o << "    (via " << quote(via) << ")\n"
      << "    (rule (width " << um(r.track) << ") (clearance " << um(r.clearance) << "))\n  )\n";

    // Every part is its own image, its pins where its pads are on the board, so turned and mirrored parts need
    // nothing more.
    std::map<int, std::vector<std::size_t>> of_part;
    for (std::size_t i = 0; i < pads.size(); i++)
        of_part[pads[i].part].push_back(i);
    std::map<std::string, std::string> stacks;
    std::vector<std::string> pin_name(pads.size());
    o << "  (placement\n";
    for (const auto &[part, list] : of_part) {
        const std::string &ref = b.parts[static_cast<std::size_t>(part)].ref;
        o << "    (component " << quote("image_" + ref) << " (place " << quote(ref) << " 0 0 front 0))\n";
    }
    o << "  )\n  (library\n";
    for (const auto &[part, list] : of_part) {
        const std::string &ref = b.parts[static_cast<std::size_t>(part)].ref;
        o << "    (image " << quote("image_" + ref) << "\n";
        std::set<std::string> used;
        for (std::size_t i : list) {
            std::string name = pads[i].pad->number.empty() ? "@" : pads[i].pad->number;
            for (int k = 2; !used.insert(name).second; k++)
                name = pads[i].pad->number + "@" + std::to_string(k);
            pin_name[i] = ref + "-" + name;
            const std::string stack = padstack_name(pads[i]);
            stacks.try_emplace(stack, padstack(pads[i]));
            o << "      (pin " << quote(stack) << " " << quote(name) << " " << xy(pads[i].at) << ")\n";
        }
        o << "    )\n";
    }
    for (const auto &[name, text] : stacks)
        o << text;
    o << "    (padstack " << quote(via) << "\n      (shape (circle F.Cu " << um(r.via) << "))\n      (shape (circle B.Cu "
      << um(r.via) << "))\n      (attach off)\n    )\n  )\n";

    // The nets, and their classes.
    std::map<std::string, std::vector<std::string>> pins;
    for (std::size_t i = 0; i < pads.size(); i++)
        if (i < nets.pads.size() && !nets.pads[i].empty())
            pins[nets.pads[i]].push_back(pin_name[i]);
    o << "  (network\n";
    for (const auto &[net, list] : pins) {
        o << "    (net " << quote(net) << "\n      (pins";
        for (const std::string &p : list)
            o << " " << token(p);
        o << ")\n    )\n";
    }
    auto net_class = [&](const std::string &name, int track, int clearance, const std::vector<std::string> &members) {
        o << "    (class " << quote(name);
        for (const std::string &n : members)
            if (pins.contains(n))
                o << " " << quote(n);
        o << "\n      (circuit (use_via " << quote(via) << "))\n      (rule (width " << um(track) << ") (clearance "
          << um(clearance) << "))\n    )\n";
    };
    std::vector<std::string> plain;
    for (const auto &[net, list] : pins)
        if (!r.class_of(net))
            plain.push_back(net);
    net_class("default", r.track, r.clearance, plain);
    for (const NetClass &c : r.classes)
        net_class(c.name, c.track, c.clearance, c.nets);
    o << "  )\n  (wiring\n";
    for (std::size_t i = 0; i < b.tracks.size(); i++) {
        const Track &t = b.tracks[i];
        o << "    (wire (path " << layer(t.layer == Front) << " " << um(t.width) << " " << xy(t.a) << " " << xy(t.b) << ")";
        if (i < nets.tracks.size() && !nets.tracks[i].empty())
            o << " (net " << quote(nets.tracks[i]) << ")";
        o << ")\n";
    }
    for (std::size_t i = 0; i < b.vias.size(); i++) {
        o << "    (via " << quote(via) << " " << xy(b.vias[i].at);
        if (i < nets.vias.size() && !nets.vias[i].empty())
            o << " (net " << quote(nets.vias[i]) << ")";
        o << ")\n";
    }
    o << "  )\n)\n";
    return o.str();
}

void write_dsn(const Pcb &b, const SymbolStore &store, const Netlist &sheet, const std::filesystem::path &file) {
    std::ofstream f(file);
    if (!(f << dsn_text(b, store, sheet)))
        throw std::runtime_error("cannot write " + file.string());
}

int read_ses_text(Pcb &b, const std::string &text) {
    Reader reader(text);
    const std::unique_ptr<Node> root = reader.read();
    if (root->head() != "session")
        throw std::runtime_error("this is not a Specctra session");
    const Node *routes = root->find("routes");
    if (!routes)
        throw std::runtime_error("the session has no routes");
    // Coordinates count steps of the resolution: (resolution um 10) is a tenth of a micrometre.
    double per_unit = 0.1; // of the sheet, for each step
    if (const Node *res = routes->find("resolution"); res && res->list.size() >= 3) {
        const std::string &u = res->list[1]->atom;
        const double unit = u == "mm" ? 100 : u == "mil" ? 2.54 : u == "inch" ? 2540 : u == "cm" ? 1000 : 0.1;
        per_unit = unit / number(*res->list[2]);
    }
    auto at = [&](const Node &x, const Node &y) {
        return Point{static_cast<int>(std::lround(number(x) * per_unit)), static_cast<int>(std::lround(-number(y) * per_unit))};
    };
    const Node *out = routes->find("network_out");
    std::vector<Track> tracks;
    std::vector<Via> vias;
    int count = 0;
    static const Node none;
    for (const auto &net : (out ? *out : none).list) {
        if (net->head() != "net")
            continue;
        count++;
        for (const auto &item : net->list) {
            if (item->head() == "wire") {
                const Node *path = item->find("path");
                if (!path || path->list.size() < 7)
                    continue;
                const Layer side = path->list[1]->atom == "B.Cu" ? Back : Front;
                const int width = static_cast<int>(std::lround(number(*path->list[2]) * per_unit));
                for (std::size_t k = 3; k + 3 < path->list.size(); k += 2)
                    tracks.push_back({at(*path->list[k], *path->list[k + 1]), at(*path->list[k + 2], *path->list[k + 3]),
                                      width, side});
            } else if (item->head() == "via" && item->list.size() >= 4) {
                Via v;
                v.at = at(*item->list[2], *item->list[3]);
                v.size = b.rules.via;
                v.drill = b.rules.via_drill;
                vias.push_back(v);
            }
        }
    }
    b.tracks = std::move(tracks);
    b.vias = std::move(vias);
    return count;
}

int read_ses(Pcb &b, const std::filesystem::path &file) {
    std::ifstream f(file);
    if (!f)
        throw std::runtime_error("cannot read " + file.string());
    std::ostringstream s;
    s << f.rdbuf();
    return read_ses_text(b, s.str());
}

} // namespace theseus
