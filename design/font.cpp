// SPDX-License-Identifier: AGPL-3.0-or-later
#include "font.h"

#include <cctype>
#include <cmath>
#include <map>

namespace theseus {

namespace {

// Each letter on a grid 4 wide and 6 tall, from the top: lines through points "xy", | lifts the pen.
const std::map<char, const char *> kGlyphs = {
    {'A', "06 20 46|14 34"},
    {'B', "06 00 30 41 42 33 03|33 44 45 36 06"},
    {'C', "41 30 10 01 05 16 36 45"},
    {'D', "00 30 41 45 36 06 00"},
    {'E', "40 00 06 46|03 33"},
    {'F', "40 00 06|03 33"},
    {'G', "41 30 10 01 05 16 36 45 43 23"},
    {'H', "00 06|40 46|03 43"},
    {'I', "10 30|20 26|16 36"},
    {'J', "30 35 26 16 05"},
    {'K', "00 06|40 04|13 46"},
    {'L', "00 06 46"},
    {'M', "06 00 23 40 46"},
    {'N', "06 00 46 40"},
    {'O', "10 30 41 45 36 16 05 01 10"},
    {'P', "06 00 30 41 42 33 03"},
    {'Q', "10 30 41 45 36 16 05 01 10|24 46"},
    {'R', "06 00 30 41 42 33 03|23 46"},
    {'S', "41 30 10 01 02 13 33 44 45 36 16 05"},
    {'T', "00 40|20 26"},
    {'U', "00 05 16 36 45 40"},
    {'V', "00 26 40"},
    {'W', "00 16 23 36 40"},
    {'X', "00 46|40 06"},
    {'Y', "00 23 40|23 26"},
    {'Z', "00 40 06 46"},
    {'0', "10 30 41 45 36 16 05 01 10|41 05"},
    {'1', "11 20 26|16 36"},
    {'2', "01 10 30 41 42 06 46"},
    {'3', "01 10 30 41 42 33 13|33 44 45 36 16 05"},
    {'4', "36 30 04 44"},
    {'5', "40 00 03 33 44 45 36 06"},
    {'6', "30 10 01 05 16 36 45 44 33 03"},
    {'7', "00 40 41 16"},
    {'8', "10 30 41 42 33 13 02 01 10|13 04 05 16 36 45 44 33"},
    {'9', "43 13 02 01 10 30 41 45 36 16"},
    {'.', "26 26"},
    {',', "25 16"},
    {':', "22 22|25 25"},
    {';', "22 22|25 16"},
    {'-', "13 33"},
    {'+', "13 33|22 24"},
    {'=', "02 42|04 44"},
    {'_', "06 46"},
    {'/', "06 40"},
    {'\\', "00 46"},
    {'(', "30 21 25 36"},
    {')', "10 21 25 16"},
    {'[', "30 10 16 36"},
    {']', "10 30 36 16"},
    {'<', "30 03 36"},
    {'>', "10 43 16"},
    {'!', "20 24|26 26"},
    {'?', "01 10 30 41 42 23 24|26 26"},
    {'\'', "20 22"},
    {'"', "10 12|30 32"},
    {'#', "10 16|30 36|02 42|04 44"},
    {'*', "13 33|22 24|12 34|14 32"},
    {'%', "06 40|01 01|45 45"},
    {'~', "03 12 23 34 43"},
};
constexpr int kAdvance = 6, kTall = 6;

} // namespace

int text_width(const std::string &text, int height) {
    return text.empty() ? 0 : static_cast<int>(std::lround((static_cast<int>(text.size()) * kAdvance - 2) * height / double(kTall)));
}

std::vector<std::pair<Point, Point>> text_strokes(const std::string &text, const Placement &place, int height) {
    std::vector<std::pair<Point, Point>> out;
    const double scale = height / double(kTall), left = -(static_cast<int>(text.size()) * kAdvance - 2) / 2.0;
    for (std::size_t i = 0; i < text.size(); i++) {
        const char c = static_cast<char>(std::toupper(static_cast<unsigned char>(text[i])));
        if (c == ' ')
            continue;
        const auto it = kGlyphs.find(c);
        const char *g = it == kGlyphs.end() ? kGlyphs.at('?') : it->second;
        const double x0 = left + static_cast<double>(i) * kAdvance;
        std::vector<Point> line; // the points of one stroke of the pen
        auto finish = [&] {
            for (std::size_t k = 1; k < line.size(); k++)
                out.push_back({line[k - 1], line[k]});
            line.clear();
        };
        for (const char *p = g; *p; p++) {
            if (*p == '|')
                finish();
            if (*p == '|' || *p == ' ')
                continue;
            line.push_back(place.apply({static_cast<int>(std::lround((x0 + (p[0] - '0')) * scale)),
                                        static_cast<int>(std::lround((p[1] - '0' - kTall / 2.0) * scale))}));
            p++;
        }
        finish();
    }
    return out;
}

} // namespace theseus
