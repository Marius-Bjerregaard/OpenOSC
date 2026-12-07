#include "openosc/ui/editors/text_keyboard.hpp"
#include "openosc/platform/input.hpp"
#include <cstring>

namespace openosc::ui {
const char *TextKeyboard::characters(Layer layer, unsigned row) {
    // The digits and "-_." keep their places in every layer; the symbols layer holds the other 26 marks.
    static constexpr const char *rows[3][CharacterRows] = {
        {"abcdefghijklm", "nopqrstuvwxyz", "1234567890-_."},
        {"ABCDEFGHIJKLM", "NOPQRSTUVWXYZ", "1234567890-_."},
        {"!\"#$%&'()*+,/", ":;<=>?@[\\]^`{", "1234567890|}~"},
    };
    return rows[unsigned(layer) % 3][row % CharacterRows];
}
void TextKeyboard::begin(unsigned capacity) {
    capacity_ = uint8_t(capacity < Capacity ? capacity : Capacity);
    clear();
    row_ = column_ = 0;
    layer_ = Layer::Lower;
}
void TextKeyboard::clear() {
    std::memset(text_, 0, sizeof text_);
    length_ = 0;
}
void TextKeyboard::type(char c) {
    if (length_ >= capacity_) return;
    text_[length_++] = c;
    text_[length_] = 0;
}
// Between a character row and the actions the frame keeps its place across the screen.
void TextKeyboard::moveRow(int step) {
    const unsigned next = (row_ + Rows + step) % Rows;
    if (next == CharacterRows) column_ = uint8_t(column_ * ActionCount / Columns);
    else if (row_ == CharacterRows) column_ = uint8_t((column_ * Columns + Columns / 2) / ActionCount);
    row_ = uint8_t(next);
}
TextKeyboard::Outcome TextKeyboard::keys(uint32_t keys) {
    const unsigned width = row_ == CharacterRows ? unsigned(ActionCount) : Columns;
    if (keys & Keypad::F4) return Outcome::Back;
    if (keys & Keypad::F1) { layer_ = layer_ == Layer::Upper ? Layer::Lower : Layer::Upper; return Outcome::Changed; }
    if (keys & Keypad::F2) { layer_ = layer_ == Layer::Symbols ? Layer::Lower : Layer::Symbols; return Outcome::Changed; }
    if (keys & Keypad::F3) { if (length_) text_[--length_] = 0; return Outcome::Changed; }
    if (keys & Keypad::Menu) {
        if (row_ < CharacterRows) { type(characters(layer_, row_)[column_]); return Outcome::Changed; }
        switch (Action(column_)) {
        case Shift: return this->keys(Keypad::F1);
        case Symbols: return this->keys(Keypad::F2);
        case Space: type(' '); return Outcome::Changed;
        case Delete: return this->keys(Keypad::F3);
        default: return Outcome::Done;
        }
    }
    if (keys & Keypad::Up) moveRow(-1);
    else if (keys & Keypad::Down) moveRow(1);
    else if (keys & Keypad::Left) column_ = uint8_t((column_ + width - 1) % width);
    else if (keys & Keypad::Right) column_ = uint8_t((column_ + 1) % width);
    else return Outcome::None;
    return Outcome::Changed;
}
} // namespace openosc::ui
