// SPDX-License-Identifier: AGPL-3.0-or-later
#include "protocols.h"

#include <QRegularExpression>
#include <algorithm>
#include <cmath>

using theseus::RecorderSample;

namespace {

QString hex(unsigned v, int digits = 2) { return QString("%1").arg(v, digits, 16, QChar('0')).toUpper(); }

QString character(unsigned v) {
    switch (v) {
    case 0x08: return "BS";
    case 0x09: return "TAB";
    case 0x0a: return "LF";
    case 0x0d: return "CR";
    case 0x1b: return "ESC";
    }
    return v >= 0x20 && v < 0x7f ? QString("'%1'").arg(QChar(v)) : QString();
}

Decoded byte(std::int64_t from, std::int64_t to, unsigned v) {
    const QString c = character(v);
    return {from, to, c.isEmpty() ? hex(v) : hex(v) + ' ' + c, hex(v)};
}

struct Change {
    std::int64_t time;
    bool high;
};

// The level of a channel over time. Where it is unknown it stays what it was.
std::vector<Change> changes(const std::vector<RecorderSample> &samples, int channel) {
    std::vector<Change> out;
    for (const RecorderSample &s : samples) {
        const bool high = s.val >> channel & 1;
        if (!((s.x | s.z) >> channel & 1) && (out.empty() || out.back().high != high))
            out.push_back({s.time, high});
    }
    return out;
}

// The shortest pulse is one bit; most lines run at one of the usual rates.
double automatic_baud(const std::vector<Change> &line) {
    std::int64_t shortest = 0;
    for (std::size_t i = 2; i < line.size(); i++) // the first one is no edge
        if (const auto pulse = line[i].time - line[i - 1].time; !shortest || pulse < shortest)
            shortest = pulse;
    if (!shortest)
        return 0;
    const double baud = 1e12 / static_cast<double>(shortest);
    for (double usual : {300., 600., 1200., 2400., 4800., 9600., 19200., 31250., 38400., 57600., 115200., 230400., 460800., 921600.})
        if (std::abs(baud / usual - 1) < 0.06)
            return usual;
    return baud;
}

void serial(const Decoder &d, const std::vector<RecorderSample> &samples, std::int64_t end, std::vector<Decoded> &out) {
    const std::vector<Change> line = changes(samples, d.channel("RX"));
    const double baud = d.option("baud") == "auto" ? automatic_baud(line) : d.option("baud").toDouble();
    if (!(baud > 0))
        return;
    const double bit = 1e12 / baud;
    const int bits = std::clamp(d.option("bits").toInt(), 5, 9);
    const QString parity = d.option("parity");
    const int before_stop = 1 + bits + (parity != "none");
    const bool idle = d.option("level") != "inverted";
    auto level = [&](double time) { // true: a one
        const auto after = std::upper_bound(line.begin(), line.end(), static_cast<std::int64_t>(time),
                                            [](std::int64_t t, const Change &c) { return t < c.time; });
        return (after == line.begin() || (after - 1)->high) == idle;
    };
    double busy = 0;
    for (std::size_t i = 1; i < line.size(); i++) {
        const auto start = static_cast<double>(line[i].time);
        if (line[i].high == idle || start < busy)
            continue;
        if (start + (before_stop + 0.5) * bit > static_cast<double>(end))
            break;
        if (level(start + bit / 2)) // too short for a start bit
            continue;
        unsigned v = 0;
        int ones = 0;
        for (int b = 0; b < bits; b++)
            if (level(start + (b + 1.5) * bit)) {
                v |= 1u << b;
                ones++;
            }
        Decoded x = byte(line[i].time, static_cast<std::int64_t>(start + (before_stop + 0.9) * bit), v);
        if (parity != "none" && (ones + level(start + (bits + 1.5) * bit)) % 2 != (parity == "odd")) {
            x.wrong = true;
            x.text += " parity";
        }
        if (!level(start + (before_stop + 0.5) * bit)) {
            x.wrong = true;
            x.text += " no stop bit";
        }
        out.push_back(std::move(x));
        busy = start + (before_stop + 0.5) * bit;
    }
}

void spi(const Decoder &d, const std::vector<RecorderSample> &samples, std::vector<DecodedLine> &lines) {
    const int clock = d.channel("CLK"), select = d.channel("CS"), mode = d.option("mode").toInt();
    const bool rising = mode == 0 || mode == 3, low_first = d.option("order") == "lsb";
    std::uint32_t was = 0;
    std::int64_t first = 0, last = 0, period = 0;
    int bits = 0;
    unsigned value[2] = {};
    bool begun = false;
    for (const RecorderSample &s : samples) {
        const std::uint32_t unknown = s.x | s.z, now = (was & unknown) | (s.val & ~unknown);
        const std::uint32_t before = begun ? was : now, edges = before ^ now;
        was = now;
        begun = true;
        if (select >= 0 && ((now | before) >> select & 1)) { // the word ends with the select
            bits = 0;
            continue;
        }
        if (!(edges >> clock & 1) || bool(now >> clock & 1) != rising)
            continue;
        if (bits && period && s.time - last > 8 * period) // a pause: what came before was no whole word
            bits = 0;
        if (bits)
            period = period ? std::min(period, s.time - last) : s.time - last;
        else {
            first = s.time;
            value[0] = value[1] = 0;
        }
        last = s.time;
        for (std::size_t k = 0; k < lines.size(); k++) { // the data that stood there when the edge came
            const unsigned one = before >> lines[k].channel & 1;
            value[k] = low_first ? value[k] | one << bits : value[k] << 1 | one;
        }
        if (++bits == 8) {
            for (std::size_t k = 0; k < lines.size(); k++)
                lines[k].pieces.push_back(byte(first, last + (last - first) / 14, value[k]));
            bits = 0;
        }
    }
}

void i2c(const Decoder &d, const std::vector<RecorderSample> &samples, std::int64_t end, std::vector<Decoded> &out) {
    const int scl = d.channel("SCL"), sda = d.channel("SDA");
    std::uint32_t was = 0;
    std::int64_t first = 0, last_rise = 0;
    bool begun = false, busy = false, address = false, starting = false;
    int bits = 0;
    unsigned value = 0;
    for (const RecorderSample &s : samples) {
        const std::uint32_t unknown = s.x | s.z, now = (was & unknown) | (s.val & ~unknown);
        const std::uint32_t before = begun ? was : now;
        was = now;
        begun = true;
        const bool clock = now >> scl & 1, clock_was = before >> scl & 1, data = now >> sda & 1, data_was = before >> sda & 1;
        if (clock && clock_was && data != data_was) { // only a start or a stop changes the data now
            if (!data) {
                out.push_back({s.time, end, busy ? "Repeated start" : "Start", busy ? "Sr" : "S"});
                busy = address = starting = true;
            } else if (busy) {
                out.push_back({last_rise, s.time, "Stop", "P"});
                busy = false;
            }
            bits = 0;
        } else if (clock && !clock_was) {
            last_rise = s.time;
            if (!busy)
                continue;
            if (std::exchange(starting, false))
                out.back().to = s.time;
            if (!bits) {
                first = s.time;
                value = 0;
            }
            if (++bits < 9) {
                value = value << 1 | data;
                continue;
            }
            const QString answer = data ? " NAK" : " ACK";
            if (std::exchange(address, false)) {
                const QString way = value & 1 ? " read" : " write";
                out.push_back({first, s.time, hex(value >> 1) + way + answer, hex(value >> 1) + (value & 1 ? " R" : " W"), data});
            } else {
                Decoded x{first, s.time, hex(value) + answer, hex(value)};
                out.push_back(std::move(x));
            }
            bits = 0;
        }
    }
}

} // namespace

const QStringList &Decoder::kinds() {
    static const QStringList all{"serial", "spi", "i2c"};
    return all;
}

QString Decoder::title(const QString &kind) { return kind == "serial" ? "Serial (UART)" : kind == "spi" ? "SPI" : "I2C"; }

const std::vector<DecoderField> &Decoder::fields(const QString &kind) {
    static const std::map<QString, std::vector<DecoderField>> all{
        {"serial",
         {{"RX", "Data", true, false, {}, false, "rx|tx|serial|uart"},
          {"baud", "Baud rate", false, false, {"auto", "300", "1200", "2400", "4800", "9600", "19200", "38400", "57600", "115200", "230400"}, true, {}},
          {"bits", "Data bits", false, false, {"8", "7", "5", "6", "9"}, false, {}},
          {"parity", "Parity", false, false, {"none", "even", "odd"}, false, {}},
          {"level", "Level", false, false, {"normal", "inverted"}, false, {}}}},
        {"spi",
         {{"CLK", "Clock", true, false, {}, false, "sck|sclk|scl|clk|clock"},
          {"MOSI", "MOSI", true, true, {}, false, "mosi|sdi|din|copi"},
          {"MISO", "MISO", true, true, {}, false, "miso|sdo|dout|cipo"},
          {"CS", "Select, active low", true, true, {}, false, "cs|ss|ce|sel"},
          {"mode", "Mode", false, false, {"0", "1", "2", "3"}, false, {}},
          {"order", "First bit", false, false, {"msb", "lsb"}, false, {}}}},
        {"i2c", {{"SCL", "SCL", true, false, {}, false, "scl|sck"}, {"SDA", "SDA", true, false, {}, false, "sda"}}}};
    static const std::vector<DecoderField> none;
    const auto it = all.find(kind);
    return it == all.end() ? none : it->second;
}

QString Decoder::option(const QString &key) const {
    if (const auto it = options.find(key); it != options.end())
        return it->second;
    for (const DecoderField &f : fields(kind))
        if (f.key == key && !f.values.isEmpty())
            return f.values.first();
    return {};
}

int Decoder::channel(const QString &key) const {
    bool ok;
    const int c = option(key).toInt(&ok);
    return ok && c >= 0 && c < 32 ? c : -1;
}

bool Decoder::complete() const {
    if (kind == "spi" && channel("MOSI") < 0 && channel("MISO") < 0)
        return false;
    const auto &all = fields(kind);
    return !all.empty() && std::all_of(all.begin(), all.end(), [&](const DecoderField &f) {
        return !f.channel || f.optional || channel(f.key) >= 0;
    });
}

std::vector<Decoder> Decoder::parse(const QString &text) {
    std::vector<Decoder> out;
    for (const QString &one : text.split(';', Qt::SkipEmptyParts)) {
        const QStringList words = one.split(QRegularExpression("\\s+"), Qt::SkipEmptyParts);
        if (words.isEmpty())
            continue;
        Decoder d{words.first().toLower(), {}};
        for (const QString &w : words.mid(1))
            d.options[w.section('=', 0, 0)] = w.section('=', 1);
        if (d.complete())
            out.push_back(std::move(d));
    }
    return out;
}

QString Decoder::text(const std::vector<Decoder> &all) {
    QStringList out;
    for (const Decoder &d : all) {
        QString one = d.kind;
        for (const auto &[key, value] : d.options)
            if (!value.isEmpty())
                one += ' ' + key + '=' + value;
        out << one;
    }
    return out.join("; ");
}

std::vector<DecodedLine> decode(const Decoder &d, const std::vector<RecorderSample> &samples, std::int64_t end) {
    std::vector<DecodedLine> lines;
    if (!d.complete())
        return lines;
    if (d.kind == "serial") {
        lines.push_back({{}, d.channel("RX"), {}});
        serial(d, samples, end, lines[0].pieces);
    } else if (d.kind == "i2c") {
        lines.push_back({{}, d.channel("SDA"), {}});
        i2c(d, samples, end, lines[0].pieces);
    } else {
        for (const char *k : {"MOSI", "MISO"})
            if (d.channel(k) >= 0)
                lines.push_back({k, d.channel(k), {}});
        spi(d, samples, lines);
    }
    return lines;
}
