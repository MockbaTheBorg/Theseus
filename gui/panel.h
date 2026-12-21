// Parts of the front panels of the instruments: knobs, keys, lamps, displays and sockets on a dark grey
// face with beige sections. They keep their colours whatever the theme is, as real instruments do.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QAbstractButton>
#include <QWidget>
#include <functional>
#include <vector>

namespace panel {

struct Colours {
    QColor face, face_dark, section, section_edge, print, print_on_face;
    QColor knob, knob_edge, key, key_pressed, screen, graticule;
    QColor channel[5]; // CH1 to CH4, and the math trace
    QColor red, green, amber;
};
const Colours &colours();

// The window behind everything: the dark grey face, with the name of the instrument at the top.
class Face : public QWidget {
    Q_OBJECT
  public:
    explicit Face(QString name, QWidget *parent = nullptr);
    void set_name(QString name) { name_ = std::move(name), update(); }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QString name_;
};

// A beige area of the face with its title printed at the top. Its children go into a layout of their own.
class Section : public QWidget {
    Q_OBJECT
  public:
    explicit Section(QString title, QWidget *parent = nullptr);

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QString title_;
};

// A text printed on the face or on a section.
class Print : public QWidget {
    Q_OBJECT
  public:
    explicit Print(QString text, bool on_section = true, int pixels = 10, QWidget *parent = nullptr);
    void set_text(QString t) { text_ = std::move(t), update(); }
    QString text() const { return text_; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QString text_;
    bool on_section_;
    int pixels_;
};

// A knob that is turned with the wheel or by dragging up and down; a double click asks for a value.
// With steps it clicks from one to the next, like a switch; with a range it turns smoothly, and Ctrl
// makes the steps finer.
class Knob : public QWidget {
    Q_OBJECT
  public:
    explicit Knob(QString caption, int diameter = 44, QWidget *parent = nullptr);
    void set_steps(std::vector<double>);
    void set_range(double min, double max, double step, double fine);
    void set_endless(); // turns round and round; its value counts the clicks, and a double click asks nothing
    void set_text(std::function<QString(double)> text) { text_ = std::move(text), update_tip(); }
    enum Look { Round, Trimmer, Slider }; // a trimmer is turned with a screwdriver, a slider goes up and down
    void set_look(Look l) { look_ = l, updateGeometry(), update(); }
    void set_colour(QColor c) { colour_ = c, update(); }
    void set_push(bool on) { push_ = on, update_tip(); } // its cap is a button too, as in some encoders
    void set_mark(QColor c) { mark_ = c, update(); } // a ring of colour, for the channel it belongs to
    double value() const { return value_; }
    void set_value(double); // to the nearest step; tells if it changes
    void turn(int clicks, bool fine = false);
    QString caption() const { return caption_; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

  Q_SIGNALS:
    void value_changed(double);
    void pressed();
    void released();

  protected:
    void paintEvent(QPaintEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;

  private:
    double angle() const; // of the pointer, in degrees from the top, clockwise
    void update_tip();
    void paint_trimmer(QPainter &) const;
    void paint_slider(QPainter &) const;
    void slide_to(double y);
    int tall() const; // without the caption

    QString caption_;
    int diameter_;
    Look look_ = Round;
    QColor colour_;
    bool push_ = false, down_ = false;
    std::vector<double> steps_; // empty: a range
    double min_ = 0, max_ = 1, step_ = 0.01, fine_ = 0.001, value_ = 0;
    std::function<QString(double)> text_;
    bool endless_ = false;
    QColor mark_;
    double drag_y_ = 0, wheel_ = 0;
};

// A square key with its name on it and a lamp in it. A key that can be checked lights while it is down.
class Key : public QAbstractButton {
    Q_OBJECT
  public:
    explicit Key(QString text, QColor lamp = {}, QWidget *parent = nullptr);
    void set_lamp(QColor colour, bool lit); // a lamp that does not follow the key
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QColor lamp_;
    bool own_lamp_ = false, lit_ = false;
};

// A push button for a circuit's own panel. One that can be checked stays in until it is pushed again.
class Push : public QAbstractButton {
    Q_OBJECT
  public:
    enum Look { Round, Large, Square, Small };
    explicit Push(Look, QColor cap = {}, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    Look look_;
    QColor cap_;
};

// A switch that stays where it is put: a lever, a slide or a rocker. On is up.
class Toggle : public QAbstractButton {
    Q_OBJECT
  public:
    enum Look { Lever, Slide, Rocker };
    explicit Toggle(Look, QColor = {}, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    Look look_;
    QColor colour_;
};

// A key that steps through choices, one per click; it shows its caption and the current choice.
class Choice : public Key {
    Q_OBJECT
  public:
    struct Option {
        QString label, value;
    };
    Choice(QString caption, std::vector<Option>, QColor lamp = {}, QWidget *parent = nullptr);
    QString value() const { return options_[std::size_t(index_)].value; }
    void set_value(const QString &); // tells if it changes
    void set_options(std::vector<Option>); // keeps the value if it is still there

  Q_SIGNALS:
    void chosen(const QString &value);

  private:
    void show_choice();
    QString caption_;
    std::vector<Option> options_;
    int index_ = 0;
};

// A round light with its name beside it.
class Lamp : public QWidget {
    Q_OBJECT
  public:
    explicit Lamp(QString caption, QColor colour, QWidget *parent = nullptr);
    void set_on(bool);
    bool on() const { return on_; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    QString caption_;
    QColor colour_;
    bool on_ = false;
};

// A display made of segments: glowing red or green digits behind dark glass, or a liquid crystal one
// whose dark segments sit on a light grey green glass. It is laid out in units of its own: fields of
// digits, and marks (words and pictures) that light or not. The segments that are off show faintly.
class Glass : public QWidget {
    Q_OBJECT
  public:
    enum Style { Red, Green, Lcd };
    Glass(Style, QSizeF units, QWidget *parent = nullptr);
    // Digits, right aligned; a point lights the point of the digit before it. Returns the field.
    int add_digits(int count, QRectF where);
    // A word, or a picture: "~sine", "~triangle", "~square". Returns the mark.
    int add_mark(QString text, QRectF where);
    void set_digits(int field, QString);
    void set_cursor(int field, int digit); // a bar under a digit, counted from the right; -1: none
    QString digits(int field) const { return fields_[std::size_t(field)].text; }
    void set_mark(int mark, bool on);
    bool mark(int m) const { return marks_[std::size_t(m)].on; }
    void set_pixels_per_unit(double p) { scale_ = p, updateGeometry(); }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    struct Field {
        int count;
        QRectF where;
        QString text;
        int cursor = -1;
    };
    struct Mark {
        QString text;
        QRectF where;
        bool on = false;
    };
    Style style_;
    QSizeF units_;
    double scale_ = 4;
    std::vector<Field> fields_;
    std::vector<Mark> marks_;
};

// A socket on the face: a binding post in a colour, or a BNC socket. Only for the eye: what it
// connects to is drawn on the schematic.
class Jack : public QWidget {
    Q_OBJECT
  public:
    enum Kind { Post, Bnc };
    Jack(Kind, QColor, QString caption, QWidget *parent = nullptr);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

  protected:
    void paintEvent(QPaintEvent *) override;

  private:
    Kind kind_;
    QColor colour_;
    QString caption_;
};

// Which segments, a to g, light for a character; 0 for one that seven segments cannot show.
unsigned segments_of(QChar);

} // namespace panel
