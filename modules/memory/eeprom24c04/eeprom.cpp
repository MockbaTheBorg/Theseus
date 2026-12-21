// AT24C04 serial EEPROM. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../i2c_eeprom.h"

namespace {

const char *const kPins[] = {"A0", "A1", "A2", "SCL", "SDA", "WP", "VCC", "GND"};

class Chip : public theseus::SerialEeprom {
  public:
    explicit Chip(const theseus::Params &p)
        : SerialEeprom(p, {.address_bits = 9, .page = 16, .address_bytes = 1, .wired = 6, .refuses_data = false,
                           .valid = {100, 400, 900}, .write = {1.5e6, 3e6, 5e6},
                           .high = 600, .low = 1200, .setup = 100, .free = 1200}) {}
};

} // namespace

THESEUS_MODULE("24c04", Chip, kPins)
