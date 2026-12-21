// Front panel of the signal generator, with a liquid crystal display of its own design.
// SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <map>
#include <string>
#include <vector>

#include "panel.h"

class GeneratorWindow : public panel::Face {
    Q_OBJECT
  public:
    GeneratorWindow();
    void load(const std::map<std::string, std::string> &params);

    // For the tests: what the display shows, and the controls.
    panel::Glass &display() const { return *glass_; }
    panel::Knob &knob() const { return *knob_; }
    void choose(const QString &param); // "hertz", "amplitude" or "offset": what the knob changes
    void move_digit(int by);           // to the left, to bigger steps, with a positive number
    void set_shape(const QString &);

  Q_SIGNALS:
    void changed(const QString &param, const QString &value);

  protected:
    bool eventFilter(QObject *, QEvent *) override;
    void keyPressEvent(QKeyEvent *) override;

  private:
    struct Setting {
        QString param, name;
        double min, max;
        int lowest, highest; // powers of ten that the knob can step by
        int field;
        panel::Key *key;
        double value;
        int digit; // the power of ten that the knob steps by now
    };
    void turn(int clicks);
    void show_values();
    void ask_value(); // typed in, for the setting that is chosen
    Setting &chosen() { return settings_[std::size_t(chosen_)]; }

    panel::Glass *glass_;
    panel::Knob *knob_;
    std::vector<Setting> settings_;
    int chosen_ = 0;
    std::map<QString, panel::Key *> shapes_;
    std::map<QString, int> shape_marks_, setting_marks_, unit_marks_;
    QString shape_ = "sine";
    panel::Jack *output_;
    double clicks_ = 0; // of the knob, so far
};
