// Front panel of the bench power supply. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <map>
#include <string>
#include <vector>

#include "panel.h"
#include "theseus/recorder.h"

class SupplyWindow : public panel::Face {
    Q_OBJECT
  public:
    SupplyWindow();
    void load(const std::map<std::string, std::string> &params);
    void set_running(bool);
    void show_reading(const theseus::SupplyReading &); // what the outputs with a limit give

    // For the tests and the tool tips: the switch, the knobs, and what an output with a limit measures
    // ("0.004 A CV"), or an empty text.
    panel::Key &output_key(int output) const { return *outputs_[std::size_t(output)].key; }
    panel::Knob *volts_knob(int output) const { return outputs_[std::size_t(output)].knob; }
    QString meter(int output) const;

  Q_SIGNALS:
    void changed(const QString &param, const QString &value);

  private:
    struct Output {
        QString volts, power, limit; // parameters; no `volts` nor `limit` for the fixed output
        panel::Glass *volts_display = nullptr, *amperes_display = nullptr;
        panel::Knob *knob = nullptr, *limit_knob = nullptr;
        panel::Key *key = nullptr;
        panel::Lamp *cv = nullptr, *cc = nullptr;
        bool measured = false; // the displays show what the circuit gets
        double got_volts = 0, amperes = 0;
        bool limited = false; // in constant current
    };
    void update_displays();
    std::vector<Output> outputs_;
    bool running_ = false;
};
