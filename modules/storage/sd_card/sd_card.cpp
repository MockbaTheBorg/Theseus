// SD card in SPI mode. SPDX-License-Identifier: AGPL-3.0-or-later
//
// The pins are numbered as on the card: 1 CS (DAT3), 2 DI (CMD), 4 VDD, 5 CLK, 7 DO (DAT0); see ../sd_spi.h.
#include "../sd_spi.h"

using namespace theseus;

namespace {

enum { CS, DI, VSS1, VDD, CLK, VSS2, DO, DAT1, DAT2 };
const char *const kPins[] = {"CS", "DI", "VSS1", "VDD", "CLK", "VSS2", "DO", "DAT1", "DAT2"};

class SdCard : public SdSlot {
  public:
    explicit SdCard(const Params &p) {
        if (p.str("card", "sdhc") == "none")
            throw std::runtime_error("sd-card: card must be sdhc or sdsc");
        make_card(p);
    }
    void start() override { start_card({CS, CLK, DI, DO, VDD}, true); }
    void on_change() override { card_change(); }
    std::vector<MemoryView> memories() override { return card_memories(); }
};

} // namespace

THESEUS_MODULE("sd-card", SdCard, kPins)
