// A cross-point matrix of 8 point pairs by 4 instruments with an ATmega328P: 32 relays with two poles each join
// the high and low wires of a point to the high and low lines of an instrument. Four 74HC595 hold the relays and
// five ULN2003 drive their coils. The setup, typed at 38400 baud, tells which circuit net each probe wire is on,
// which nets the circuit drives and what each instrument is; the matrix then refuses every relay that would short
// a source or set two sources against each other. The fuses take the 16 MHz crystal, as on an Arduino.
#define F_CPU 16000000UL
#include <avr/interrupt.h>
#include <avr/io.h>
#include <ctype.h>
#include <stdint.h>
#include <string.h>
#include <util/delay.h>

FUSES = {.low = 0xff, .high = 0xd9, .extended = 0xfd}; // no boot loader

enum { kPoints = 8, kInstruments = 4, kNames = 16, kRails = 8 };
enum Kind { None, Supply, Generator, Volt, Amp, Scope }; // supplies and generators are sources; an ammeter is a wire
static const char *const kKinds[] = {"NONE", "SUPPLY", "GEN", "VOLT", "AMP", "SCOPE"};

// The nodes: the 16 probe wires (point p, high or low), the 8 lines of the instruments, earth, and the nets of the
// circuit by name. Wires on one net are joined in the circuit already.
enum { kWire = 0, kLine = kWire + 2 * kPoints, kEarth = kLine + 2 * kInstruments, kName = kEarth + 1, kNodes = kName + kNames };

static char names[kNames][9];
static uint8_t name_count;
static int8_t wire_net[2 * kPoints]; // index in names, -1: not set up
static uint8_t kind[kInstruments], earthed[kInstruments];
static uint8_t rail[kRails][2], rail_count; // the circuit drives the first net against the second
static uint8_t earth_net[kNames];
static uint32_t closed; // relay (p, i) is bit p * 4 + i

// ---------------------------------------------------------------- serial port

static void put(char c) {
    while (!(UCSR0A & 1 << UDRE0)) {
    }
    UDR0 = c;
}
static void say(const char *s) {
    while (*s)
        put(*s++);
}
static void line_end(void) { say("\r\n"); }

// What arrives while a reply goes out or a relay settles waits here, as the port itself holds only two characters.
static volatile char received[64];
static volatile uint8_t head, tail;
ISR(USART_RX_vect) {
    const char c = (char)UDR0;
    if ((uint8_t)(head + 1) % sizeof received != tail)
        received[head] = c, head = (uint8_t)(head + 1) % sizeof received;
}
static char get(void) {
    while (head == tail) {
    }
    const char c = received[tail];
    tail = (uint8_t)(tail + 1) % sizeof received;
    return c;
}

// ---------------------------------------------------------------- relays

// The four bytes go out last register first; the first 74HC595 gets relays 0 to 7, QA being relay 0.
static void write_relays(uint32_t bits) {
    for (int8_t b = 3; b >= 0; b--) {
        SPDR = (uint8_t)(bits >> (8 * b));
        while (!(SPSR & 1 << SPIF)) {
        }
    }
    PORTB |= 1 << PB2; // RCLK: to the outputs
    PORTB &= (uint8_t)~(1 << PB2);
    _delay_ms(5); // a TQ2 takes up to 3 ms to pick up or drop out, and then bounces
}

// ---------------------------------------------------------------- the rules

static uint8_t parent[kNodes];
static uint8_t find(uint8_t a) {
    while (parent[a] != a)
        a = parent[a] = parent[parent[a]];
    return a;
}
static void join(uint8_t a, uint8_t b) { parent[find(a)] = find(b); }

// Whether the relays `bits` are safe; otherwise why not, in `why`. First the nodes that become one: the wires of a
// net, each closed relay's two poles, each ammeter, and every earthed thing. Then the sources, as edges between
// those nets: none may have both ends on one net, a short, and they may make no loop, which sets sources against
// each other, such as a supply on a rail that the circuit already drives.
static uint8_t safe(uint32_t bits, char *why) {
    for (uint8_t n = 0; n < kNodes; n++)
        parent[n] = n;
    for (uint8_t w = 0; w < 2 * kPoints; w++)
        if (wire_net[w] >= 0)
            join(kWire + w, (uint8_t)(kName + wire_net[w]));
    for (uint8_t n = 0; n < name_count; n++)
        if (earth_net[n])
            join((uint8_t)(kName + n), kEarth);
    for (uint8_t i = 0; i < kInstruments; i++) {
        if (kind[i] == Amp)
            join((uint8_t)(kLine + 2 * i), (uint8_t)(kLine + 2 * i + 1));
        if (earthed[i])
            join((uint8_t)(kLine + 2 * i + 1), kEarth);
    }
    for (uint8_t r = 0; r < kPoints * kInstruments; r++)
        if (bits >> r & 1) {
            const uint8_t p = r / kInstruments, i = r % kInstruments;
            join((uint8_t)(kWire + 2 * p), (uint8_t)(kLine + 2 * i));
            join((uint8_t)(kWire + 2 * p + 1), (uint8_t)(kLine + 2 * i + 1));
        }
    uint8_t net[kNodes], group[kNodes];
    for (uint8_t n = 0; n < kNodes; n++)
        net[n] = find(n), group[n] = n;
    for (uint8_t e = 0; e < rail_count + kInstruments; e++) {
        uint8_t a, b;
        if (e < rail_count) {
            a = net[kName + rail[e][0]], b = net[kName + rail[e][1]];
        } else {
            const uint8_t i = e - rail_count;
            if (kind[i] != Supply && kind[i] != Generator)
                continue;
            a = net[kLine + 2 * i], b = net[kLine + 2 * i + 1];
        }
        const uint8_t shorted = a == b;
        while (group[a] != a)
            a = group[a];
        while (group[b] != b)
            b = group[b];
        if (a == b) {
            if (e < rail_count) {
                strcpy(why, "rail ");
                strcat(why, names[rail[e][0]]);
            } else {
                strcpy(why, "instrument ");
                const char n[2] = {(char)('1' + e - rail_count), 0};
                strcat(why, n);
            }
            strcat(why, shorted ? " would be shorted" : " would fight another source");
            return 0;
        }
        group[a] = b;
    }
    return 1;
}

// ---------------------------------------------------------------- commands

static char *words[4];
static uint8_t word_count;

static int8_t number(uint8_t w, uint8_t top) {
    if (w >= word_count || strlen(words[w]) != 1 || words[w][0] < '1' || words[w][0] > (char)('0' + top))
        return -1;
    return (int8_t)(words[w][0] - '1');
}
static int8_t name_of(const char *s) {
    for (uint8_t n = 0; n < name_count; n++)
        if (!strcmp(names[n], s))
            return (int8_t)n;
    if (name_count == kNames || strlen(s) > 8)
        return -1;
    strcpy(names[name_count], s);
    return (int8_t)name_count++;
}

static void refuse(const char *why) {
    say("REFUSED, ");
    say(why);
}

static void show(void) {
    for (uint8_t i = 0; i < kInstruments; i++) {
        say("I");
        put((char)('1' + i));
        put(' ');
        say(kKinds[kind[i]]);
        if (earthed[i])
            say(" EARTH");
        say(":");
        for (uint8_t p = 0; p < kPoints; p++)
            if (closed >> (p * kInstruments + i) & 1) {
                say(" P");
                put((char)('1' + p));
            }
        line_end();
    }
}

static void command(char *text) {
    word_count = 0;
    for (char *t = strtok(text, " "); t && word_count < 4; t = strtok(NULL, " "))
        words[word_count++] = t;
    if (!word_count)
        return;
    char why[40];
    const char *w = words[0];
    const uint8_t setup = !strcmp(w, "WIRE") || !strcmp(w, "RAIL") || !strcmp(w, "EARTH") || !strcmp(w, "INST") ||
                          !strcmp(w, "RESET");
    if (setup && closed) {
        refuse("open every relay before the setup changes");
        return;
    }
    if (!strcmp(w, "WIRE")) { // WIRE 3H VOUT: the high wire of point 3 is on net VOUT
        const char *s = word_count == 3 ? words[1] : "";
        const int8_t n = word_count == 3 ? name_of(words[2]) : -1;
        if (strlen(s) != 2 || s[0] < '1' || s[0] > '8' || (s[1] != 'H' && s[1] != 'L') || n < 0) {
            say("ERROR, WIRE 1H NET");
            return;
        }
        wire_net[2 * (s[0] - '1') + (s[1] == 'L')] = n;
    } else if (!strcmp(w, "RAIL")) { // RAIL VOUT GND: the circuit drives VOUT against GND
        const int8_t a = word_count == 3 ? name_of(words[1]) : -1, b = word_count == 3 ? name_of(words[2]) : -1;
        if (a < 0 || b < 0 || a == b || rail_count == kRails) {
            say("ERROR, RAIL NET REFERENCE");
            return;
        }
        rail[rail_count][0] = (uint8_t)a, rail[rail_count][1] = (uint8_t)b;
        rail_count++;
        if (!safe(0, why)) {
            rail_count--;
            refuse(why);
            return;
        }
    } else if (!strcmp(w, "EARTH")) { // EARTH GND: the circuit's net GND is tied to earth
        const int8_t n = word_count == 2 ? name_of(words[1]) : -1;
        if (n < 0) {
            say("ERROR, EARTH NET");
            return;
        }
        earth_net[n] = 1;
        if (!safe(0, why)) {
            earth_net[n] = 0;
            refuse(why);
            return;
        }
    } else if (!strcmp(w, "INST")) { // INST 2 SCOPE EARTH: instrument 2 is a scope whose low line is earthed
        const int8_t i = number(1, kInstruments);
        int8_t k = -1;
        for (uint8_t j = 0; word_count >= 3 && j < sizeof kKinds / sizeof *kKinds; j++)
            if (!strcmp(words[2], kKinds[j]))
                k = (int8_t)j;
        if (i < 0 || k < 0 || (word_count == 4 && strcmp(words[3], "EARTH"))) {
            say("ERROR, INST 1 NONE|SUPPLY|GEN|VOLT|AMP|SCOPE [EARTH]");
            return;
        }
        kind[i] = (uint8_t)k, earthed[i] = word_count == 4;
        if (!safe(0, why)) {
            kind[i] = None, earthed[i] = 0;
            refuse(why);
            return;
        }
    } else if (!strcmp(w, "RESET")) {
        name_count = rail_count = 0;
        memset(wire_net, -1, sizeof wire_net);
        memset(kind, None, sizeof kind);
        memset(earthed, 0, sizeof earthed);
        memset(earth_net, 0, sizeof earth_net);
    } else if (!strcmp(w, "CLOSE") || !strcmp(w, "TEST") || !strcmp(w, "OPEN")) { // CLOSE 3 1: point 3 to instrument 1
        const int8_t p = number(1, kPoints), i = number(2, kInstruments);
        if (p < 0 || i < 0 || word_count != 3) {
            say("ERROR, ");
            say(w);
            say(" POINT INSTRUMENT");
            return;
        }
        const uint32_t bit = 1UL << (p * kInstruments + i);
        if (w[0] == 'O') {
            closed &= ~bit;
            write_relays(closed);
        } else {
            if (wire_net[2 * p] < 0 || wire_net[2 * p + 1] < 0) {
                refuse("the point is not set up");
                return;
            }
            if (kind[i] == None) {
                refuse("the instrument is not set up");
                return;
            }
            if (!safe(closed | bit, why)) {
                refuse(why);
                return;
            }
            if (w[0] == 'C') {
                closed |= bit;
                write_relays(closed);
            }
        }
    } else if (!strcmp(w, "CLEAR")) {
        closed = 0;
        write_relays(0);
    } else if (!strcmp(w, "SHOW")) {
        show();
    } else {
        say("ERROR, unknown command");
        return;
    }
    say("OK");
}

int main(void) {
    // The outputs of the 74HC595 stay off, with OE pulled up, until every relay is known to be open.
    DDRB = 1 << PB2 | 1 << PB3 | 1 << PB5; // RCLK, MOSI, SCK
    SPCR = 1 << SPE | 1 << MSTR | 1 << SPR0;
    write_relays(0);
    DDRB |= 1 << PB1; // OE low: the outputs drive the coils
    UBRR0L = 25;      // 38400 baud at 16 MHz
    UCSR0B = 1 << RXCIE0 | 1 << RXEN0 | 1 << TXEN0;
    sei();
    memset(wire_net, -1, sizeof wire_net);
    say("Relay matrix 8x4");
    line_end();
    char text[41];
    uint8_t length = 0;
    for (;;) {
        const char c = get();
        if (c == '\r') {
            text[length] = 0;
            put('>');
            say(text);
            say(": ");
            command(text);
            line_end();
            length = 0;
        } else if (c != '\n' && length < sizeof text - 1) {
            text[length++] = (char)toupper((unsigned char)c);
        }
    }
}
