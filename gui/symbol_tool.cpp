// theseus-symbols: looks at and edits the symbol of a module, its KiCad text beside the drawing.
// SPDX-License-Identifier: AGPL-3.0-or-later
#include <QApplication>
#include <QCloseEvent>
#include <QComboBox>
#include <QCommandLineParser>
#include <QFileSystemWatcher>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QMainWindow>
#include <QMenuBar>
#include <QMessageBox>
#include <QMouseEvent>
#include <QPainter>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QSettings>
#include <QSplitter>
#include <QStatusBar>
#include <QStyleFactory>
#include <QSyntaxHighlighter>
#include <QTimer>
#include <QToolBar>
#include <QTreeWidget>
#include <QTreeWidgetItemIterator>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>

#include "about.h"
#include "render.h"
#include "symbol.h"
#include "theme.h"

using namespace theseus;
namespace fs = std::filesystem;

namespace {

constexpr int kGrid = 127; // 1.27 mm, where KiCad puts pins

// A plain symbol made from the pins of module.json: inputs on the left, the rest on the right, supplies at the
// top and bottom. A start for a module that has no drawing of its own.
std::string box_symbol(const ModuleInfo &m) {
    std::vector<const PinInfo *> left, right, top, bottom;
    for (const PinInfo &p : m.pins)
        (p.type == "power" ? top : p.type == "ground" ? bottom : p.type == "in" ? left : right).push_back(&p);
    const std::size_t rows = std::max<std::size_t>({left.size(), right.size(), 1});
    const int half_h = static_cast<int>(rows + 1) * 127, half_w = 762 + 127 * static_cast<int>(std::max(top.size(), bottom.size()));
    auto mm = [](int v) {
        char s[24];
        std::snprintf(s, sizeof s, "%.2f", v / 100.0);
        return std::string(s);
    };
    std::string out = "(kicad_symbol_lib (version 20220914) (generator \"theseus_symbols\")\n  (symbol \"" + m.name +
                      "\" (in_bom yes) (on_board yes)\n"
                      "    (property \"Reference\" \"" + (m.prefix.empty() ? "U" : m.prefix) + "\" (at 0 " + mm(half_h + 127) +
                      " 0) (effects (font (size 1.27 1.27))))\n"
                      "    (property \"Value\" \"" + m.name + "\" (at 0 " + mm(-half_h - 127) +
                      " 0) (effects (font (size 1.27 1.27))))\n"
                      "    (symbol \"" + m.name + "_0_1\"\n      (rectangle (start " + mm(-half_w) + " " + mm(half_h) +
                      ") (end " + mm(half_w) + " " + mm(-half_h) +
                      ") (stroke (width 0.254) (type default)) (fill (type background)))\n    )\n"
                      "    (symbol \"" + m.name + "_1_1\"\n";
    auto pins = [&](const std::vector<const PinInfo *> &list, int x0, int y0, int dx, int dy, int angle) {
        for (std::size_t i = 0; i < list.size(); i++) {
            const PinInfo &p = *list[i];
            const std::string type = p.type == "in" ? "input" : p.type == "out" ? "output" : p.type == "power" || p.type == "ground" ? "power_in"
                                   : p.type == "tristate" ? "tri_state" : p.type == "open_collector" ? "open_collector"
                                   : p.type == "passive" ? "passive" : "bidirectional";
            const int k = static_cast<int>(i);
            out += "      (pin " + type + " line (at " + mm(x0 + dx * k) + " " + mm(y0 + dy * k) + " " + std::to_string(angle) +
                   ") (length 2.54)\n        (name \"" + p.name + "\" (effects (font (size 1.27 1.27))))\n        (number \"" +
                   p.number + "\" (effects (font (size 1.27 1.27))))\n      )\n";
        }
    };
    // KiCad's y goes up in the file.
    pins(left, -half_w - 254, half_h - 254, 0, -254, 0);
    pins(right, half_w + 254, half_h - 254, 0, -254, 180);
    pins(top, -127 * (static_cast<int>(top.size()) - 1), half_h + 254, 254, 0, 270);
    pins(bottom, -127 * (static_cast<int>(bottom.size()) - 1), -half_h - 254, 254, 0, 90);
    return out + "    )\n  )\n)\n";
}

// tools/symbol_files.py writes over a file only when it names the script as its generator; this name keeps
// symbols made or edited by hand from being written over.
const QString kHand = "theseus_symbols";

QString generator_of(const QString &text) {
    static const QRegularExpression g(R"re(\(generator\s+"?([^")\s]+)"?\))re");
    const auto m = g.match(text);
    return m.hasMatch() ? m.captured(1) : QString();
}

QString with_hand_mark(QString text) {
    static const QRegularExpression g(R"re(\(generator\s+[^)]*\))re"), lib(R"re(\(kicad_symbol_lib(\s*\(version\s+[^)]*\))?)re");
    const QString mark = "(generator \"" + kHand + "\")";
    if (g.match(text).hasMatch())
        return text.replace(g, mark);
    const auto m = lib.match(text);
    return m.hasMatch() ? text.insert(static_cast<int>(m.capturedEnd()), " " + mark) : text;
}

QString origin_of(const QString &g) {
    return g == "theseus_import_symbols" ? "copied from KiCad by import_symbols.py"
           : g == "theseus_draw_symbols" ? "drawn by draw_symbols.py"
                                         : "made or edited by hand";
}


// What is wrong between the drawing and module.json, which the simulator follows. Pins match by number; their
// names may differ, since the drawing writes them as the datasheet does.
// Pins whose name in the drawing differs from module.json, bars over names aside. Not wrong: the drawing may write
// names as the datasheet does.
QStringList names(const Symbol &s, const ModuleInfo &m) {
    auto plain = [](std::string n) {
        for (const char *bar : {"~{", "}"})
            for (std::size_t i; (i = n.find(bar)) != std::string::npos;)
                n.erase(i, std::strlen(bar));
        return n;
    };
    QStringList out;
    for (const SymbolPin &p : s.pins)
        if (const int i = m.find_pin_number(p.number); i >= 0 && !p.name.empty() && p.name != "~")
            if (const std::string &n = m.pins[static_cast<std::size_t>(i)].name; plain(n) != plain(p.name))
                out << QString("Pin %1 is %2 here and %3 in module.json")
                           .arg(QString::fromStdString(p.number), QString::fromStdString(p.name), QString::fromStdString(n));
    return out;
}

QStringList check(const Symbol &s, const ModuleInfo &m) {
    QStringList out;
    std::map<std::pair<int, std::string>, int> seen;
    std::set<std::string> numbers;
    for (const SymbolPin &p : s.pins) {
        numbers.insert(p.number);
        if (++seen[{p.unit, p.number}] == 2)
            out << QString("Pin %1 is drawn twice in unit %2").arg(QString::fromStdString(p.number)).arg(p.unit);
        const int i = m.find_pin_number(p.number);
        if (i < 0)
            out << QString("Pin %1 (%2) is not in module.json").arg(QString::fromStdString(p.number), QString::fromStdString(p.name));
        if (p.at.x % kGrid || p.at.y % kGrid)
            out << QString("Pin %1 is off the 1.27 mm grid at %2, %3 mm")
                       .arg(QString::fromStdString(p.number))
                       .arg(p.at.x / 100.0)
                       .arg(-p.at.y / 100.0);
    }
    for (const PinInfo &p : m.pins)
        if (!numbers.contains(p.number) && p.type != "nc")
            out << QString("Pin %1 (%2) of module.json is not drawn").arg(QString::fromStdString(p.number), QString::fromStdString(p.name));
    return out;
}

class Highlighter : public QSyntaxHighlighter {
  public:
    explicit Highlighter(QTextDocument *d) : QSyntaxHighlighter(d) {}

  protected:
    void highlightBlock(const QString &text) override {
        const Theme &t = Theme::current();
        static const QRegularExpression word(R"(\(\s*([a-z_]+))"), number(R"((?<![\w.])-?\d+(\.\d+)?)"),
            quoted(R"("(\\.|[^"\\])*")");
        QTextCharFormat key, num, str;
        key.setForeground(t["pin_name"]);
        num.setForeground(t["value"]);
        str.setForeground(t["wire"]);
        for (auto i = number.globalMatch(text); i.hasNext();) {
            const auto m = i.next();
            setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), num);
        }
        for (auto i = word.globalMatch(text); i.hasNext();) {
            const auto m = i.next();
            setFormat(static_cast<int>(m.capturedStart(1)), static_cast<int>(m.capturedLength(1)), key);
        }
        for (auto i = quoted.globalMatch(text); i.hasNext();) {
            const auto m = i.next();
            setFormat(static_cast<int>(m.capturedStart()), static_cast<int>(m.capturedLength()), str);
        }
    }
};

// The drawing, as the schematic shows the part.
class Preview : public QWidget {
  public:
    std::function<void(const SymbolPin &)> pin_clicked;
    std::function<void(const QString &)> hover;

    explicit Preview(const SymbolStore &store) : store_(store) {
        setMouseTracking(true);
        setFocusPolicy(Qt::StrongFocus);
        setMinimumSize(300, 300);
    }

    // One unit, or all of them in a row.
    void show_parts(std::vector<Part> parts, const Symbol *symbol) {
        const bool first = parts_.empty() || parts.empty() || parts_[0].module != parts[0].module || parts_.size() != parts.size();
        parts_ = std::move(parts);
        symbol_ = symbol;
        if (first)
            fit();
        update();
    }
    void fit() {
        if (!symbol_ || parts_.empty())
            return;
        QRectF r;
        for (const Part &x : parts_)
            r |= render::part_area(x, store_);
        r.adjust(-400, -400, 400, 400);
        scale_ = std::min(width() / r.width(), height() / r.height());
        offset_ = QPointF(width() / 2.0, height() / 2.0) - r.center() * scale_;
        update();
    }

  protected:
    void paintEvent(QPaintEvent *) override {
        const Theme &t = Theme::current();
        QPainter p(this);
        p.fillRect(rect(), t["background"]);
        p.setRenderHint(QPainter::Antialiasing);
        if (scale_ * kGrid >= 4) {
            const double step = scale_ * kGrid * (scale_ * kGrid < 9 ? 2 : 1);
            std::vector<QPointF> dots;
            for (double x = std::fmod(offset_.x(), step); x < width(); x += step)
                for (double y = std::fmod(offset_.y(), step); y < height(); y += step)
                    dots.emplace_back(x, y);
            p.setPen(QPen(t["grid"], scale_ * kGrid > 20 ? 2 : 1.4));
            p.drawPoints(dots.data(), static_cast<int>(dots.size()));
        }
        // The origin of the symbol, where the part is placed.
        p.setPen(QPen(t["cursor"], 1));
        const QPointF o = offset_;
        p.drawLine(o + QPointF(-8, 0), o + QPointF(8, 0));
        p.drawLine(o + QPointF(0, -8), o + QPointF(0, 8));
        if (!symbol_)
            return;
        p.translate(offset_);
        p.scale(scale_, scale_);
        try {
            for (const Part &x : parts_)
                render::part(p, x, store_, {});
        } catch (const std::exception &) {
        }
        if (const auto hit = pin_at(mouse_)) {
            p.setPen(QPen(t["selection"], 20));
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(render::to_qt(hit->second->place.apply(hit->first->at)), 40, 40);
        }
    }
    void wheelEvent(QWheelEvent *e) override {
        const double f = std::pow(1.0015, e->angleDelta().y());
        const QPointF at = e->position();
        offset_ = at - (at - offset_) * f;
        scale_ *= f;
        update();
    }
    void mousePressEvent(QMouseEvent *e) override {
        if (e->button() == Qt::LeftButton) {
            if (const auto hit = pin_at(e->position()); hit && pin_clicked)
                pin_clicked(*hit->first);
            return;
        }
        panning_ = true;
        last_ = e->position();
        setCursor(Qt::ClosedHandCursor);
    }
    void mouseReleaseEvent(QMouseEvent *) override {
        panning_ = false;
        unsetCursor();
    }
    void mouseMoveEvent(QMouseEvent *e) override {
        mouse_ = e->position();
        if (panning_) {
            offset_ += e->position() - last_;
            last_ = e->position();
        }
        if (hover) {
            const QPointF at = (mouse_ - offset_) / scale_;
            // As KiCad writes it in the file: millimetres, y up.
            QString s = QString("%1, %2 mm").arg(at.x() / 100.0, 0, 'f', 2).arg(-at.y() / 100.0, 0, 'f', 2);
            if (const auto hit = pin_at(mouse_); hit)
                if (const SymbolPin *x = hit->first; x)
                    s += QString("   pin %1 %2 at %3, %4, %5°, length %6   click: find it in the text")
                         .arg(QString::fromStdString(x->number), QString::fromStdString(x->name))
                         .arg(x->at.x / 100.0)
                         .arg(-x->at.y / 100.0)
                         .arg(x->angle)
                         .arg(x->length / 100.0);
            hover(s);
        }
        update();
    }
    void resizeEvent(QResizeEvent *) override { fit(); }
    void keyPressEvent(QKeyEvent *e) override {
        if (e->key() == Qt::Key_Home || e->key() == Qt::Key_F)
            fit();
        else
            QWidget::keyPressEvent(e);
    }

  private:
    std::optional<std::pair<const SymbolPin *, const Part *>> pin_at(QPointF at) const {
        if (!symbol_)
            return std::nullopt;
        const QPointF q = (at - offset_) / scale_;
        for (const Part &part : parts_)
            for (const SymbolPin &x : symbol_->pins) {
                if (x.unit && x.unit != part.unit)
                    continue;
                const QPointF a = render::to_qt(part.place.apply(x.at));
                if (std::hypot(a.x() - q.x(), a.y() - q.y()) < std::max(60.0, 6 / scale_))
                    return std::pair{&x, &part};
            }
        return std::nullopt;
    }

    const SymbolStore &store_;
    std::vector<Part> parts_;
    const Symbol *symbol_ = nullptr;
    double scale_ = 0.2;
    QPointF offset_, last_, mouse_;
    bool panning_ = false;
};

class Window : public QMainWindow {
  public:
    Window(Library &lib, fs::path source, fs::path build) : lib_(lib), store_(lib), source_(std::move(source)), build_(std::move(build)) {
        setWindowTitle("Theseus symbols");
        menuBar()->addMenu("&Help")->addAction("&About the symbol editor", this, [this] {
            show_about(this, "Theseus symbol editor",
                       "<p>Shows and edits the symbols of the modules of Theseus, in KiCad's format.</p>"
                       "<p>GNU AGPL, version 3 or later.</p>");
        });
        auto *split = new QSplitter;
        setCentralWidget(split);

        auto *left = new QWidget;
        auto *lv = new QVBoxLayout(left);
        lv->setContentsMargins(4, 4, 4, 4);
        filter_ = new QLineEdit;
        filter_->setPlaceholderText("Find a module or symbol");
        filter_->setClearButtonEnabled(true);
        tree_ = new QTreeWidget;
        tree_->setHeaderHidden(true);
        lv->addWidget(filter_);
        lv->addWidget(tree_);
        fill_tree();
        connect(filter_, &QLineEdit::textChanged, this, [this](const QString &s) { filter(s); });
        connect(tree_, &QTreeWidget::currentItemChanged, this, [this](QTreeWidgetItem *item) {
            if (!item)
                return;
            std::string name = item->data(0, Qt::UserRole).toString().toStdString();
            if (name.empty() && item->childCount()) // a shared symbol: shown with its first module
                name = item->child(0)->data(0, Qt::UserRole).toString().toStdString();
            if (!name.empty() && name != module_)
                choose(name);
        });

        text_ = new QPlainTextEdit;
        QFont mono = QFontDatabase::systemFont(QFontDatabase::FixedFont);
        text_->setFont(mono);
        text_->setLineWrapMode(QPlainTextEdit::NoWrap);
        text_->setTabStopDistance(QFontMetricsF(mono).horizontalAdvance(' ') * 2);
        new Highlighter(text_->document());
        connect(text_, &QPlainTextEdit::textChanged, this, [this] {
            if (!loading_)
                timer_.start();
            update_title();
        });
        timer_.setSingleShot(true);
        timer_.setInterval(250);
        connect(&timer_, &QTimer::timeout, this, &Window::reparse);

        auto *right = new QSplitter(Qt::Vertical);
        preview_ = new Preview(store_);
        messages_ = new QListWidget;
        messages_->setWordWrap(true);
        right->addWidget(preview_);
        right->addWidget(messages_);
        right->setStretchFactor(0, 4);
        right->setStretchFactor(1, 1);
        preview_->hover = [this](const QString &s) { statusBar()->showMessage(s); };
        preview_->pin_clicked = [this](const SymbolPin &x) { find_pin(x); };

        split->addWidget(left);
        split->addWidget(text_);
        split->addWidget(right);
        split->setStretchFactor(0, 0);
        split->setStretchFactor(1, 3);
        split->setStretchFactor(2, 4);
        split->setSizes({220, 600, 700});

        auto *bar = addToolBar("Symbol");
        bar->setMovable(false);
        unit_ = new QComboBox;
        bar->addWidget(new QLabel(" Unit "));
        bar->addWidget(unit_);
        connect(unit_, &QComboBox::activated, this, [this](int i) {
            all_ = i >= unit_->count() - 1 && unit_->count() > 1;
            part_.unit = all_ ? part_.unit : i + 1;
            redraw();
            preview_->fit();
        });
        auto action = [&](const QString &name, const QKeySequence &key, auto f) {
            QAction *a = bar->addAction(name, this, f);
            a->setShortcut(key);
            a->setToolTip(name + "  (" + key.toString(QKeySequence::NativeText) + ")");
            return a;
        };
        action("Turn", QKeySequence("Ctrl+R"), [this] {
            part_.place.rotation = (part_.place.rotation + 1) & 3;
            redraw();
        });
        action("Mirror", QKeySequence("Ctrl+M"), [this] {
            part_.place.mirror = !part_.place.mirror;
            redraw();
        });
        action("Fit", QKeySequence("Ctrl+0"), [this] { preview_->fit(); });
        bar->addSeparator();
        action("Save", QKeySequence::Save, [this] { save(); });
        action("Reload", QKeySequence("Ctrl+Shift+R"), [this] {
            if (keep_changes())
                choose(module_, true);
        });
        action("Box from module.json", QKeySequence("Ctrl+B"), [this] {
            if (const ModuleInfo *m = store_.module(module_))
                text_->setPlainText(QString::fromStdString(box_symbol(*m)));
        });
        bar->addSeparator();
        made_by_ = new QLabel;
        bar->addWidget(made_by_);

        connect(&watcher_, &QFileSystemWatcher::fileChanged, this, [this](const QString &) {
            // Changed by another editor, or by git.
            if (!text_->document()->isModified())
                choose(module_, true);
            else
                statusBar()->showMessage("The file changed on disk; Reload takes that version", 8000);
            if (const ModuleInfo *m = store_.module(module_); m && fs::exists(file_of(*m)))
                watcher_.addPath(QString::fromStdString(file_of(*m).string()));
        });
        resize(1500, 850);
    }

    void choose(const std::string &module, bool again = false) {
        if (module == module_ && !again)
            return;
        if (module != module_ && !keep_changes()) {
            select_in_tree(module_);
            return;
        }
        const ModuleInfo *m = store_.module(module);
        if (!m) {
            statusBar()->showMessage(QString::fromStdString("There is no module " + module), 8000);
            return;
        }
        if (!watcher_.files().isEmpty())
            watcher_.removePaths(watcher_.files());
        module_ = module;
        const fs::path file = file_of(*m);
        QString text;
        if (std::ifstream f(file); f) {
            text = QString::fromStdString({std::istreambuf_iterator<char>(f), {}});
            watcher_.addPath(QString::fromStdString(file.string()));
        } else {
            text = QString::fromStdString(box_symbol(*m));
        }
        loading_ = true;
        text_->setPlainText(text);
        text_->document()->setModified(false); // a box made for a module without a file is offered, not a change
        loading_ = false;
        part_ = Part{m->prefix.empty() ? "U1" : m->prefix + "1", module, 1, {}, {}};
        select_in_tree(module);
        reparse();
        preview_->fit();
        update_title();
        // Others, such as a helper editing the file beside the user, can see what is open.
        QSettings().setValue("symbols/last", QString::fromStdString(module_));
        QSettings().sync();
    }

    void set_unit(const QString &u) { // a number from 1, or "all"
        const int i = u == "all" ? unit_->count() - 1 : u.toInt() - 1;
        if (i < 0 || i >= unit_->count())
            return;
        unit_->setCurrentIndex(i);
        unit_->activated(i);
    }

  protected:
    void closeEvent(QCloseEvent *e) override {
        if (keep_changes())
            e->accept();
        else
            e->ignore();
    }

  private:
    // The symbol lives next to module.json in the source tree, or in modules/symbols when modules share it; the
    // build has a copy that Theseus reads.
    fs::path file_of(const ModuleInfo &m) const { return m.symbol; }

    // The other modules that draw themselves with this symbol file.
    QStringList sharing(const ModuleInfo &m) const {
        QStringList out;
        for (const auto &[name, other] : lib_.modules())
            if ((other.symbol == m.symbol || (!other.power_symbol.empty() && other.power_symbol == m.symbol)) &&
                name != m.name)
                out << QString::fromStdString(name);
        return out;
    }

    // Shared symbols first, each with the modules that use it, then the modules in the folders of the tree.
    void fill_tree() {
        const QSignalBlocker b(tree_);
        tree_->clear();
        loose_.clear();
        const Theme &th = Theme::current();
        std::map<fs::path, std::vector<const ModuleInfo *>> users;
        for (const auto &[name, m] : lib_.modules())
            users[m.symbol].push_back(&m);
        for (const auto &[name, m] : lib_.modules())
            if (!m.symbol_units.empty() && !m.symbol_power.empty())
                users[m.power_symbol].push_back(&m);
        // Shared symbols, then primitives; a file without users opens as a module without pins.
        auto add_files = [&](const QString &title, const fs::path &dir, bool primitives) {
            auto *top = new QTreeWidgetItem(tree_, {title});
            std::vector<fs::path> files;
            if (fs::is_directory(dir))
                for (const auto &e : fs::directory_iterator(dir))
                    if (e.path().extension() == ".kicad_sym")
                        files.push_back(e.path());
            std::sort(files.begin(), files.end());
            for (const fs::path &f : files) {
                const auto &list = users[f];
                const bool power = primitives && f.stem() == "power";
                auto *item = new QTreeWidgetItem(top, {QString::fromStdString(f.stem().string()) +
                                                       (list.empty() ? "   used by none" : QString("   %1 module%2").arg(list.size()).arg(list.size() == 1 ? "" : "s"))});
                if (list.empty() || power) { // opened by itself: the power unit is not what its chips show first
                    ModuleInfo o;
                    o.name = fs::relative(f, source_).replace_extension().string();
                    o.title = list.empty() ? "A symbol that no module uses" : "The supply unit of chips drawn from primitives";
                    o.symbol = f;
                    item->setData(0, Qt::UserRole, QString::fromStdString(o.name));
                    if (list.empty())
                        item->setForeground(0, primitives ? th["cursor"] : th["missing"]);
                    loose_[o.name] = std::move(o);
                }
                for (const ModuleInfo *m : list) {
                    auto *child = new QTreeWidgetItem(item, {QString::fromStdString(m->name)});
                    child->setData(0, Qt::UserRole, QString::fromStdString(m->name));
                    child->setToolTip(0, QString::fromStdString(m->title));
                }
            }
            return top;
        };
        QTreeWidgetItem *shared = add_files("shared symbols", source_ / "symbols", false);
        QTreeWidgetItem *primitives = add_files("primitives", source_ / "symbols" / "primitives", true);
        std::map<std::string, QTreeWidgetItem *> folders;
        for (const auto &[name, m] : lib_.modules()) {
            const fs::path rel = fs::relative(fs::canonical(m.dir), source_);
            const std::string folder = rel.begin() == rel.end() ? std::string("other") : rel.begin()->string();
            QTreeWidgetItem *&f = folders[folder];
            if (!f)
                f = new QTreeWidgetItem(tree_, {QString::fromStdString(folder)});
            const bool own = m.symbol.parent_path() == m.dir;
            auto *item = new QTreeWidgetItem(f, {QString::fromStdString(name) +
                                                 (own ? QString() : "   → " + QString::fromStdString(m.symbol.stem().string()))});
            item->setData(0, Qt::UserRole, QString::fromStdString(name));
            item->setToolTip(0, QString::fromStdString(m.title));
            if (!fs::exists(m.symbol))
                item->setForeground(0, th["cursor"]); // a box made by Theseus
        }
        tree_->takeTopLevelItem(tree_->indexOfTopLevelItem(shared));
        tree_->takeTopLevelItem(tree_->indexOfTopLevelItem(primitives));
        tree_->sortItems(0, Qt::AscendingOrder);
        tree_->insertTopLevelItem(0, primitives);
        tree_->insertTopLevelItem(0, shared);
        shared->setExpanded(true);
        primitives->setExpanded(true);
        store_.define(loose_, {});
        filter(filter_->text());
    }

    void filter(const QString &s) {
        for (int i = 0; i < tree_->topLevelItemCount(); i++) {
            QTreeWidgetItem *top = tree_->topLevelItem(i);
            bool any = false;
            for (int j = 0; j < top->childCount(); j++) {
                QTreeWidgetItem *item = top->child(j);
                bool shown = s.isEmpty() || item->text(0).contains(s, Qt::CaseInsensitive) ||
                             item->toolTip(0).contains(s, Qt::CaseInsensitive);
                for (int k = 0; k < item->childCount(); k++) {
                    QTreeWidgetItem *user = item->child(k);
                    const bool match = s.isEmpty() || user->text(0).contains(s, Qt::CaseInsensitive);
                    user->setHidden(!match && !shown);
                    shown = shown || match;
                }
                item->setHidden(!shown);
                if (!s.isEmpty() && item->childCount())
                    item->setExpanded(shown);
                any = any || shown;
            }
            top->setHidden(!any);
            if (!s.isEmpty())
                top->setExpanded(any);
        }
    }

    // Marks the module in its folder, not under a shared symbol.
    void select_in_tree(const std::string &name) {
        const QSignalBlocker b(tree_);
        const QString n = QString::fromStdString(name);
        QTreeWidgetItem *best = nullptr;
        for (QTreeWidgetItemIterator it(tree_); *it; ++it)
            if ((*it)->data(0, Qt::UserRole).toString() == n &&
                (!best || ((*it)->parent() && !(*it)->parent()->parent())))
                best = *it;
        if (best) {
            tree_->setCurrentItem(best);
            tree_->scrollToItem(best);
        }
    }

    void reparse() {
        messages_->clear();
        try {
            Symbol s = parse_symbol(text_->toPlainText().toStdString());
            const ModuleInfo *m = store_.module(module_);
            if (m && !m->symbol_units.empty()) { // a primitive: drawn as this chip
                std::optional<Symbol> power;
                if (std::ifstream g(m->power_symbol); g && !m->symbol_power.empty())
                    power = parse_symbol({std::istreambuf_iterator<char>(g), {}});
                s = compose_symbol(s, power ? &*power : nullptr, *m);
            }
            store_.define(loose_, {{module_, std::move(s)}});
            good_ = true;
        } catch (const std::exception &e) {
            good_ = false;
            messages_->addItem(QString("Not drawn: %1. The drawing shows the last text that made sense.").arg(QString::fromUtf8(e.what())));
            messages_->item(0)->setForeground(Theme::current()["missing"]);
        }
        const Symbol &s = store_.symbol(module_);
        const int units = std::max(1, s.units);
        {
            const QSignalBlocker b(unit_);
            unit_->clear();
            for (int i = 1; i <= units; i++)
                unit_->addItem(QString(QChar('A' + (i - 1) % 26)) + (s.is_power_unit(i, *store_.module(module_)) ? " (power)" : ""));
            if (units > 1)
                unit_->addItem("All");
            part_.unit = std::min(part_.unit, units);
            all_ = all_ && units > 1;
            unit_->setCurrentIndex(all_ ? units : part_.unit - 1);
        }
        const bool orphan = loose_.contains(module_);
        if (orphan)
            messages_->addItem(QString::fromStdString(store_.module(module_)->title));
        for (const QString &x : orphan ? QStringList() : check(s, *store_.module(module_)))
            messages_->addItem(x);
        const bool fine = messages_->count() == 0;
        for (const QString &x : orphan ? QStringList() : names(s, *store_.module(module_))) {
            messages_->addItem(x);
            messages_->item(messages_->count() - 1)->setForeground(Theme::current()["cursor"]);
        }
        if (const ModuleInfo *m = store_.module(module_); m && !sharing(*m).isEmpty()) {
            messages_->addItem(QString("Shared with %1: changes here change them too").arg(sharing(*m).join(", ")));
            messages_->item(messages_->count() - 1)->setForeground(Theme::current()["selection"]);
        }
        if (good_ && fine)
            messages_->insertItem(0, QString("%1 pins, %2 unit%3, every pin of module.json is drawn")
                                   .arg(s.pins.size())
                                   .arg(units)
                                   .arg(units == 1 ? "" : "s"));
        redraw();
    }

    void redraw() {
        const Symbol &s = store_.symbol(module_);
        std::vector<Part> parts;
        if (!all_) {
            parts.push_back(part_);
        } else { // side by side, with room between them
            int x = 0;
            for (int u = 1; u <= std::max(1, s.units); u++) {
                Part one = part_;
                one.unit = u;
                const QRectF r = render::part_area(one, store_);
                one.place.at.x = x - static_cast<int>(r.left()) + 0;
                one.place.at.x -= one.place.at.x % kGrid;
                x = one.place.at.x + static_cast<int>(r.right()) + 762;
                parts.push_back(one);
            }
        }
        preview_->show_parts(std::move(parts), &s);
    }

    // Puts the cursor on the pin in the text.
    void find_pin(const SymbolPin &x) {
        const QString doc = text_->toPlainText();
        static const QRegularExpression pin(R"re(\(number\s+"([^"]*)")re");
        for (auto i = pin.globalMatch(doc); i.hasNext();) {
            const auto m = i.next();
            if (m.captured(1).toStdString() != x.number)
                continue;
            // Back to the start of its (pin ...
            const qsizetype start = doc.lastIndexOf("(pin ", m.capturedStart());
            QTextCursor c(text_->document());
            c.setPosition(static_cast<int>(start < 0 ? m.capturedStart() : start));
            c.setPosition(static_cast<int>(m.capturedEnd()), QTextCursor::KeepAnchor);
            text_->setTextCursor(c);
            text_->centerCursor();
            text_->setFocus();
            return;
        }
    }

    bool save() {
        const ModuleInfo *m = store_.module(module_);
        if (!m)
            return false;
        if (!good_ && QMessageBox::question(this, "Save", "The text does not parse. Save it anyway?") != QMessageBox::Yes)
            return false;
        // What is on disk now, which saving replaces.
        if (std::ifstream f(file_of(*m)); f) {
            const QString before = generator_of(QString::fromStdString({std::istreambuf_iterator<char>(f), {}}));
            if (before != kHand &&
                QMessageBox::question(this, "Save",
                                      QString("The file on disk was made by %1 (%2). Saving replaces it and marks it as "
                                              "%3, made or edited by hand, so the symbol scripts leave it alone from "
                                              "now on. Save?")
                                          .arg(before.isEmpty() ? "nobody named" : before, origin_of(before), kHand)) !=
                    QMessageBox::Yes)
                return false;
        }
        // From now on the symbol scripts leave it alone.
        if (const QString marked = with_hand_mark(text_->toPlainText()); marked != text_->toPlainText()) {
            QTextCursor c = text_->textCursor();
            const int at = c.position();
            c.select(QTextCursor::Document);
            c.insertText(marked); // undoable, unlike setPlainText
            c.setPosition(std::min(at, static_cast<int>(marked.size())));
            text_->setTextCursor(c);
        }
        const std::string text = text_->toPlainText().toStdString();
        try {
            watcher_.removePaths(watcher_.files());
            write(file_of(*m), text);
            // Theseus reads the copy in the build, which cmake makes only when it runs.
            const fs::path copy = build_ / fs::relative(fs::canonical(m->symbol.parent_path()), source_) / m->symbol.filename();
            if (!build_.empty() && fs::is_directory(copy.parent_path()))
                write(copy, text);
            watcher_.addPath(QString::fromStdString(file_of(*m).string()));
        } catch (const std::exception &e) {
            QMessageBox::critical(this, "Save", QString::fromUtf8(e.what()));
            return false;
        }
        text_->document()->setModified(false);
        fill_tree(); // a new file, or one that changed its generator
        select_in_tree(module_);
        reparse();
        statusBar()->showMessage("Saved " + QString::fromStdString(file_of(*m).string()) + ". In Theseus, View > Reload symbols (Ctrl+Shift+L) shows it.", 8000);
        update_title();
        return true;
    }

    static void write(const fs::path &file, const std::string &text) {
        const fs::path temp = file.string() + ".new";
        {
            std::ofstream f(temp, std::ios::binary);
            f << text;
            if (!f)
                throw std::runtime_error("cannot write '" + temp.string() + "'");
        }
        fs::rename(temp, file);
    }

    bool keep_changes() {
        if (module_.empty() || !text_->document()->isModified())
            return true;
        const auto r = QMessageBox::question(this, "Theseus symbols", QString::fromStdString("Save the symbol of " + module_ + "?"),
                                             QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel);
        return r == QMessageBox::Discard || (r == QMessageBox::Save && save());
    }

    void update_title() {
        const QString g = generator_of(text_->toPlainText());
        setWindowTitle(QString::fromStdString(module_) + (text_->document()->isModified() ? " *" : "") + ", " +
                       origin_of(g) + " — Theseus symbols");
        if (made_by_) {
            const ModuleInfo *m = store_.module(module_);
            const QString file = m ? QString::fromStdString(fs::relative(m->symbol, source_.parent_path()).string()) : QString();
            made_by_->setText(" " + file + "   Generator: " + (g.isEmpty() ? QString("none") : g) + "  (" + origin_of(g) + ") ");
        }
    }

    Library &lib_;
    SymbolStore store_;
    fs::path source_, build_;
    std::string module_;
    Part part_;
    bool loading_ = false, good_ = false, all_ = false;
    QLineEdit *filter_;
    QListWidget *messages_;
    QTreeWidget *tree_;
    std::map<std::string, ModuleInfo> loose_; // symbol files opened by themselves, as modules without pins
    QPlainTextEdit *text_;
    QComboBox *unit_;
    QLabel *made_by_ = nullptr;
    Preview *preview_;
    QTimer timer_;
    QFileSystemWatcher watcher_;
};

} // namespace

int main(int argc, char **argv) {
    QApplication app(argc, argv);
    QApplication::setOrganizationName("Theseus");
    QApplication::setApplicationName("theseus"); // the theme of Theseus
    QApplication::setApplicationVersion(THESEUS_VERSION);
    app.setProperty("logo", "theseus-boat");
    QApplication::setStyle(QStyleFactory::create("Fusion"));
    QCommandLineParser args;
    args.setApplicationDescription("Looks at and edits the symbols of Theseus modules");
    args.addHelpOption();
    args.addVersionOption();
    args.addPositionalArgument("module", "Module to open, such as 74ls00", "[module]");
    const QCommandLineOption modules("modules", "Module folder of the sources (default: the one Theseus was built from, or else the one next to this program)", "dir");
    const QCommandLineOption image("image", "Write a picture of the symbol to FILE and quit", "file");
    const QCommandLineOption unit("unit", "Unit to show: a number from 1, or all", "unit");
    const QCommandLineOption checks("check", "Print what is wrong with the symbol, or with all of them, and quit");
    args.addOptions({modules, image, unit, checks});
    args.process(app);
    try {
        Theme::load("dark").apply();
        try {
            Theme::load(QSettings().value("view/theme", "dark").toString()).apply();
        } catch (const std::exception &) {
        }
        fs::path build = fs::path(QCoreApplication::applicationDirPath().toStdString()) / "modules";
        fs::path source = args.isSet(modules) ? fs::path(args.value(modules).toStdString()) : fs::path(THESEUS_SOURCE_DIR) / "modules";
        if (!args.isSet(modules) && !fs::is_directory(source)) // copied elsewhere, without its sources: it edits its own
            source = build, build.clear();
        Library lib;
        lib.scan(source);
        if (args.isSet(checks)) {
            SymbolStore store(lib);
            int bad = 0;
            for (const auto &[name, m] : lib.modules()) {
                if (!args.positionalArguments().isEmpty() && !args.positionalArguments().contains(QString::fromStdString(name)))
                    continue;
                QStringList problems;
                try {
                    problems = check(store.symbol(name), m);
                } catch (const std::exception &e) {
                    problems << QString::fromUtf8(e.what());
                }
                for (const QString &x : problems)
                    std::printf("%s: %s\n", name.c_str(), x.toUtf8().constData());
                bad += !problems.isEmpty();
            }
            std::set<fs::path> used;
            for (const auto &[name, m] : lib.modules())
                used.insert(fs::weakly_canonical(m.symbol));
            if (args.positionalArguments().isEmpty() && fs::is_directory(source / "symbols"))
                for (const auto &e : fs::directory_iterator(source / "symbols"))
                    if (e.path().extension() == ".kicad_sym" && !used.contains(fs::weakly_canonical(e.path()))) {
                        std::printf("symbols/%s: no module uses it\n", e.path().filename().string().c_str());
                        bad++;
                    }
            std::printf("%d of %zu symbols have problems\n", bad, lib.modules().size());
            return bad != 0;
        }
        Window w(lib, fs::canonical(source), fs::exists(build) ? fs::canonical(build) : fs::path());
        w.show();
        const QString first = args.positionalArguments().isEmpty() ? QSettings().value("symbols/last", "74ls00").toString()
                                                                   : args.positionalArguments().first();
        // A module, or an unused shared symbol as symbols/NAME.
        w.choose(lib.modules().contains(first.toStdString()) || first.startsWith("modules/symbols/") || first.startsWith("symbols/") ? first.toStdString()
                                                                                             : lib.modules().begin()->first);
        if (args.isSet(unit))
            w.set_unit(args.value(unit));
        if (args.isSet(image)) {
            QTimer::singleShot(100, &w, [&] {
                QApplication::exit(w.grab().save(args.value(image)) ? 0 : 1);
            });
        }
        return app.exec();
    } catch (const std::exception &e) {
        QMessageBox::critical(nullptr, "Theseus symbols", QString::fromUtf8(e.what()));
        return 1;
    }
}
