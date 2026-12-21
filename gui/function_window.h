// Front panel of the function generator: a colour screen that shows both channels and what they send, soft
// keys below it, a keypad and a knob. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "function.h"
#include "panel.h"

// The screen. It draws the waves from the same mathematics that make the voltages.
class FunctionScreen : public QWidget {
    Q_OBJECT
  public:
    explicit FunctionScreen(QWidget *parent = nullptr);
    struct Line {
        QString name, value;
        int cursor = -1; // a character of the value to underline
        bool chosen = false;
    };
    struct View {
        bool active = false;
        QString title, state;
        std::vector<Line> lines;
        theseus::FunctionSettings settings;
    };
    void show_channel(int channel, View);
    void show_keys(std::vector<QString> names) { keys_ = std::move(names), update(); }
    void show_status(QString s) { status_ = std::move(s), update(); }
    const View &view(int channel) const { return views_[channel]; }
    const QString &status() const { return status_; }
    const std::vector<QString> &keys() const { return keys_; }
    QSize sizeHint() const override { return {600, 372}; }
    QSize minimumSizeHint() const override { return sizeHint(); }

  Q_SIGNALS:
    void picked(int channel, int line); // clicked; line -1: only the channel
    void typed(int channel, int line);  // double clicked

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;

  private:
    QRectF area(int channel) const;
    int line_at(int channel, QPointF) const;
    void draw_wave(QPainter &, const QRectF &, const theseus::FunctionSettings &, QColor) const;
    View views_[2];
    std::vector<QString> keys_;
    QString status_;
};

// Draws a wave with the mouse.
class WaveEditor : public QWidget {
    Q_OBJECT
  public:
    explicit WaveEditor(std::vector<double> points, QWidget *parent = nullptr);
    const std::vector<double> &points() const { return points_; }
    void set_points(std::vector<double>);
    void smooth();
    QSize sizeHint() const override { return {620, 260}; }

  protected:
    void paintEvent(QPaintEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;

  private:
    void draw_to(QPointF);
    std::vector<double> points_; // -1 to 1
    QPointF last_;
};

class FunctionWindow : public panel::Face {
    Q_OBJECT
  public:
    FunctionWindow();
    void load(const std::map<std::string, std::string> &params);

    enum Page { Wave, Modulate, Sweep, Burst, Setup };
    void choose_channel(int);
    void choose_page(Page); // Modulate, Sweep and Burst switch their mode on
    void choose_item(const QString &name); // of the page; a choice goes to its next value
    void press_soft(int key);
    void type(QChar); // a digit, a point, a sign
    void turn(int clicks);
    void move_digit(int by); // to the left with a positive number
    FunctionScreen &screen() const { return *screen_; }
    panel::Key &output_key(int channel) const { return *outputs_[channel]; }
    const theseus::FunctionSettings &settings(int channel) const { return channels_[channel]; }

  Q_SIGNALS:
    void changed(const QString &param, const QString &value); // to be stored
    void action(const QString &param, const QString &value);  // fire and align

  protected:
    void keyPressEvent(QKeyEvent *) override;

  private:
    struct Unit {
        const char *name;
        double factor;
    };
    struct Item { // of a page: a number, a choice or an action
        QString name;
        double theseus::FunctionSettings::*number = nullptr;
        double min = 0, max = 0;
        std::vector<Unit> units; // the first that fits is shown, from big to small
        double finest = 1e-3;    // step of the last digit
        std::function<QString()> text; // of a choice
        std::function<void()> press;   // of a choice or an action
    };
    theseus::FunctionSettings &now() { return channels_[channel_]; }
    const theseus::FunctionSettings &now() const { return channels_[channel_]; }
    std::vector<Item> items() const; // of the page
    std::vector<Item> items(int channel, Page) const;
    Page page_of(int channel) const; // that its half of the screen shows
    static std::pair<double, QString> scaled(const Item &, double value); // the factor and name of its unit
    static QString value_text(const Item &, double value, int digit, int *cursor);
    static int decimals(const Item &, double value);
    void set_number(double);
    void enter(double factor); // what has been typed, in this unit
    void set_shape(const char *);
    void set_mode(theseus::FunctionSettings::Mode);
    void send(const char *name); // a parameter of this channel, from its settings
    void send_modulation() { send("modulation"); }
    void send_item(const Item &);
    void ask_wave();
    void show_all();
    int default_digit(const Item &) const;

    theseus::FunctionSettings channels_[2];
    std::string sync_ = "ch1";
    int channel_ = 0;
    Page page_ = Wave;
    QString item_ = "FREQ"; // the number that the knob and the keypad change
    std::map<QString, int> digits_; // the power of ten that the knob steps by, for each item
    QString typed_;
    double clicks_ = 0;
    bool loaded_ = false;

    FunctionScreen *screen_;
    panel::Knob *knob_;
    std::map<theseus::FunctionSettings::Shape, panel::Key *> shapes_;
    std::map<Page, panel::Key *> pages_;
    panel::Key *channel_keys_[2], *outputs_[2], *trigger_;
};
