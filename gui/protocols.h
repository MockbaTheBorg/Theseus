// Serial, SPI and I2C read from the record of a logic analyzer. SPDX-License-Identifier: AGPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>
#include <map>
#include <vector>

#include "theseus/recorder.h"

// What a decoder must know: a channel (its number, empty for none) or one of some values.
struct DecoderField {
    QString key, label;
    bool channel = false, optional = false;
    QStringList values; // the first is the default
    bool free = false;  // other values can be typed
    QString names;      // a pattern for nets that are likely meant
};

struct Decoder {
    QString kind; // "serial", "spi" or "i2c"
    std::map<QString, QString> options;

    static const QStringList &kinds();
    static QString title(const QString &kind); // "Serial (UART)"
    static const std::vector<DecoderField> &fields(const QString &kind);
    QString option(const QString &key) const; // or its default
    int channel(const QString &key) const;    // -1: none
    bool complete() const;                    // has the channels it cannot do without

    // "serial RX=1 baud=9600; i2c SCL=2 SDA=3"
    static std::vector<Decoder> parse(const QString &);
    static QString text(const std::vector<Decoder> &);
};

// A piece of what was sent: a byte, a start or a stop.
struct Decoded {
    std::int64_t from, to;
    QString text, brief; // "48 'H'", and "48" where that has no room
    bool wrong = false;  // framing, parity, or an address that nobody answered
};

struct DecodedLine {
    QString name;    // "MOSI", empty if there is only one
    int channel = -1; // where the data is
    std::vector<Decoded> pieces;
};

// The lines are the same, but empty, without samples.
std::vector<DecodedLine> decode(const Decoder &, const std::vector<theseus::RecorderSample> &, std::int64_t end);
