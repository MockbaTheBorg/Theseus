// M24256 serial EEPROM. SPDX-License-Identifier: AGPL-3.0-or-later
#include "../i2c_eeprom.h"

namespace {

const char *const kPins[] = {"E0", "E1", "E2", "SCL", "SDA", "WC", "VCC", "VSS"};

class Chip : public theseus::SerialEeprom {
  public:
    explicit Chip(const theseus::Params &p)
        : SerialEeprom(p, {.address_bits = 15, .page = 64, .address_bytes = 2, .wired = 7, .refuses_data = true,
                           .valid = {100, 250, 450}, .write = {1.5e6, 3e6, 5e6},
                           .high = 260, .low = 500, .setup = 50, .free = 500}) {}
};

} // namespace

THESEUS_MODULE("m24256", Chip, kPins)
