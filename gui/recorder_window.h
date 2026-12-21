// Windows of the oscilloscope and the logic analyzer. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QLineEdit>
#include <QMenu>
#include <QWidget>
#include <map>
#include <optional>
#include <set>
#include <vector>

#include "panel.h"
#include "phosphor.h"
#include "protocols.h"
#include "theseus/recorder.h"

QString seconds_text(double seconds); // "12.5 µs"
QString hertz_text(double hertz);     // "7.3728 MHz"
QString volts_text(double volts, const char *unit = "V"); // "3.30 V", "12.5 mV"

// One line of the display: a channel, or several that form a bus, lowest bit first.
struct TraceRow {
    QString name;
    std::vector<int> bits{};
    int group = -1; // buses by their first channel, for opening and closing; groups made by hand from kByHand on
    QColor colour{};
    QString mark{};              // what the trigger wants of it: "↑", "1", "="
    int decoder = -1, line = 0;  // a line that a decoder writes; it has no bits
    static constexpr int kByHand = 100;
};

// Channels that were put together by hand, lowest bit first.
struct TraceGroup {
    QString name;
    std::vector<int> bits;
    static std::vector<TraceGroup> parse(const QString &); // "D=0,1,2,3; STATE=9,8"
    static QString text(const std::vector<TraceGroup> &);
};

// Names like A0, A1, A2 on neighbouring channels become a bus, unless it is in `open`. So do groups.
std::vector<TraceRow> make_rows(const std::vector<QString> &names, bool buses, const std::set<int> &open,
                                const std::vector<TraceGroup> &groups = {});

// A channel of an oscilloscope made from two others: "CH1-CH2", "CH1+CH2" or "CH1*CH2". Empty when off.
struct ScopeMath {
    int a = -1, b = -1; // channels from 0
    char op = 0;        // '+', '-' or '*'; 0: off
    static ScopeMath parse(const QString &);
    QString text() const; // "CH1 − CH2"
    static constexpr int kChannel = 4; // its number among the channels
};

// Reads "M1=0 MREQ=fall A=0038" into settings. Returns what is wrong, or an empty text.
QString parse_trigger(const QString &, const std::vector<QString> &names, theseus::RecorderSettings &,
                      const std::vector<TraceGroup> &groups = {});

class TraceView : public QWidget {
    Q_OBJECT
  public:
    explicit TraceView(bool scope);

    struct Value {
        enum Kind { Known, Floating, Unknown } kind;
        std::uint32_t bits;
        friend bool operator==(const Value &, const Value &) = default;
    };
    void set_rows(std::vector<TraceRow>);
    const std::vector<TraceRow> &rows() const { return rows_; }
    void show_record(const theseus::RecorderHeader &, std::vector<theseus::RecorderSample>);
    void show_waves(const theseus::RecorderHeader &, std::vector<theseus::ScopeSample>);
    void clear();
    bool empty() const { return samples_.empty() && waves_.empty(); }
    std::int64_t trigger() const { return header_.trigger; }
    void set_live(bool on) { live_ = on; } // the wheel then turns the time knob instead of zooming
    void set_math(ScopeMath m) { math_ = m, update(); }
    void set_decoders(std::vector<Decoder>);
    const std::vector<DecodedLine> &decoded(int decoder) const { return decoded_[static_cast<std::size_t>(decoder)]; }
    const std::set<int> &selected() const { return selected_; } // channels, by a click on their names
    void select(std::set<int> channels) { selected_ = std::move(channels), update(); }
    void set_cursor(int which, double time);

    // How an oscilloscope shows a channel: volts per division, and where 0 V is, in divisions above the
    // middle of the screen. Automatic ones are worked out from each record, each channel in a band of
    // its own.
    struct Vertical {
        bool shown = true, automatic = true, ac = false; // ac: without its mean
        double volts_div = 1, position = 0;
    };
    void set_vertical(int channel, Vertical);
    const Vertical &vertical(int channel) const { return vertical_[channel]; }
    static const std::vector<double> &volt_steps(); // 1 mV to 50 V per division, 1-2-5

    // Voltages over time; channel 2 over channel 1; or how strong each frequency is.
    enum Display { Time, Xy, Spectrum };
    void set_display(Display);
    Display display() const { return display_; }
    void set_persistence(const QString &); // how earlier records fade away: see Phosphor
    double removed(int channel) const { return channel < 4 && vertical_[channel].ac ? mean_[channel] : 0; } // by AC coupling
    struct Peak {
        double hertz, decibels; // over 1 V effective
    };
    std::vector<Peak> peaks(int channel) const; // of the spectrum, the strongest first

    // What the screen tells below the picture.
    struct Readout {
        QString time, trigger, state; // "10 µs", "CH1 ↑ 1.40 V", "Triggered"
        int trigger_channel = -1;
        double level = NAN; // volts, for the mark at the side; not a number: none
    };
    void set_readout(Readout r) { readout_ = std::move(r), update(); }

    Value value_at(const TraceRow &, std::int64_t time) const;
    QString text(const TraceRow &, Value) const;
    struct Measured {
        double hertz = 0, duty = 0;
        double low = NAN, high = NAN, mean = NAN, rms = NAN; // volts, of a scope
    };
    Measured measure(const TraceRow &) const;
    QString cursor_text() const;

  Q_SIGNALS:
    void turned(int steps); // the wheel, while live
    void group_clicked(int group);
    void menu_wanted(int row, QPoint global, double time); // time: not a number over the names
    void cursors_moved();
    void verticals_changed(); // the automatic ones, after a record

  protected:
    void paintEvent(QPaintEvent *) override;
    void wheelEvent(QWheelEvent *) override;
    void mousePressEvent(QMouseEvent *) override;
    void mouseMoveEvent(QMouseEvent *) override;
    void mouseReleaseEvent(QMouseEvent *) override;
    void mouseDoubleClickEvent(QMouseEvent *) override;

  private:
    Value value(const TraceRow &, const theseus::RecorderSample &) const;
    QRectF plot() const;
    bool in_names(double x) const; // of the logic analyzer, at the left
    int row_at(double y) const;    // -1: none
    double row_height() const;
    void decode_record();
    const Decoded *piece_at(const TraceRow &, std::int64_t time) const;
    void draw_decoded(QPainter &, const TraceRow &, QRectF) const;
    double y_of(int channel, double volts) const;
    void fit_automatic();
    void draw_graticule(QPainter &, QRectF) const;
    void draw_traces(QPainter &, QRectF) const; // of a scope, in any display
    void draw_xy(QPainter &) const;
    void draw_spectrum(QPainter &, int channel, QRectF) const;
    void draw_frequencies(QPainter &, QRectF) const;
    void make_spectra();
    double x_of_hertz(double) const;
    void draw_readout(QPainter &) const;
    void draw_measures(QPainter &, QRectF) const;
    double x_of(double time) const;
    double time_of(double x) const;
    void draw_row(QPainter &, const TraceRow &, QRectF, QColor) const;
    void draw_wave(QPainter &, int channel, QRectF, QColor) const;
    Measured measure_wave(int channel) const;
    double volts_at(int channel, double time) const; // after the trigger
    double sample(const theseus::ScopeSample &, int channel) const; // with the math channel
    const char *unit(int channel) const { return channel == ScopeMath::kChannel && math_.op == '*' ? "V²" : "V"; }

    bool scope_, live_ = false;
    std::vector<TraceRow> rows_;
    theseus::RecorderHeader header_{};
    std::vector<theseus::RecorderSample> samples_;
    std::vector<theseus::ScopeSample> waves_;
    std::vector<Decoder> decoders_;
    std::vector<std::vector<DecodedLine>> decoded_; // for each decoder
    std::set<int> selected_;
    int last_selected_ = -1; // row, for Shift
    double from_ = 0, to_ = 1;                    // shown, in picoseconds after the trigger
    std::optional<double> cursor_[2];             // the same unit
    ScopeMath math_;
    Vertical vertical_[5];
    double mean_[4] = {};
    Display display_ = Time;
    Phosphor phosphor_{this};
    bool painted_ = true; // the last record was
    std::vector<float> spectra_[5]; // decibels, by multiples of 1 / the length of the record
    double top_decibels_ = 0;       // at the upper edge
    Readout readout_;
    QPointF press_, last_;
    bool panning_ = false;
};

class RecorderWindow : public panel::Face {
    Q_OBJECT
  public:
    RecorderWindow(bool scope, const std::map<std::string, std::string> &params);

    void begin(std::vector<QString> names); // the simulation starts; nets by channel, empty if open
    void end();
    void set_paused(bool);
    void frame(const std::string &bytes);

    TraceView &view() { return *view_; }
    int frames() const { return frames_; }
    void set_trigger(const QString &);
    void set_time_div(double seconds);
    void set_math(const QString &); // "CH1-CH2", or "off"
    void set_display(const QString &); // "yt", "xy" or "fft"
    void single();

    // Of the logic analyzer.
    QMenu *trace_menu(int row, double time = NAN); // for a trace; the caller deletes it
    void trigger_on(const TraceRow &, const QString &want); // "rise", "1", "3F"; empty: no longer
    void set_colour(const TraceRow &, QColor); // invalid: the usual one
    void group(std::vector<int> channels, const QString &name);
    void ungroup(int group);
    void set_decoders(std::vector<Decoder>);
    const std::vector<Decoder> &decoders() const { return decoders_; }

  Q_SIGNALS:
    void send(const QByteArray &settings);
    void changed(const QString &param, const QString &value);

  protected:
    void showEvent(QShowEvent *) override { arm(); }
    void keyPressEvent(QKeyEvent *) override;

  private:
    QWidget *scope_controls(const std::map<std::string, std::string> &params);
    QWidget *analyzer_controls(const std::map<std::string, std::string> &params);
    void arm();
    void set_running(bool);
    void update_texts();
    void update_rows();
    void update_verticals(); // from the view to the knobs
    double level() const; // of the trigger; not a number: automatic
    void ask_group();
    void ask_decoder(const QString &kind, int channel, int existing = -1);
    QMenu *decode_menu(int channel); // new ones, and those there are

    bool scope_;
    TraceView *view_;
    panel::Key *run_, *single_;
    panel::Knob *time_;
    panel::Choice *mode_, *before_, *source_ = nullptr, *edge_ = nullptr, *math_ = nullptr, *display_ = nullptr;
    panel::Lamp *triggered_;
    QLineEdit *condition_ = nullptr;
    panel::Knob *level_ = nullptr;
    bool level_auto_ = true;
    struct Channel {
        panel::Key *key;
        panel::Knob *volts, *position;
        panel::Key *coupling;
    };
    std::vector<Channel> channels_;
    QString state_;
    std::vector<QString> names_;
    std::set<int> open_; // buses shown as single channels
    std::vector<TraceGroup> groups_;
    std::vector<Decoder> decoders_;
    std::map<QString, QColor> colours_; // of traces, by "3" for a channel and "g3" for a bus by its lowest bit
    bool powered_ = false, paused_ = false, running_ = true, once_ = false;
    int frames_ = 0;
    std::uint32_t request_ = 0;
};
