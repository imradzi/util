#include "customerdisplaycmd.h"

#include <algorithm>
#include <cctype>

namespace CustomerDisplayCmd {
namespace {

bool EqualsIgnoreCase(const std::string& left, const char* right) {
    const std::string other(right);
    if (left.size() != other.size()) return false;
    for (size_t i = 0; i < left.size(); ++i) {
        const unsigned char a = static_cast<unsigned char>(left[i]);
        const unsigned char b = static_cast<unsigned char>(other[i]);
        if (std::tolower(a) != std::tolower(b)) return false;
    }
    return true;
}

int Clamp(int value, int low, int high) {
    return value < low ? low : (value > high ? high : value);
}

// AEDEX / VFD-450E frames: EOT SOH <cmd> [arg]... ETB. Positions are sent as
// 0x31-based offsets, 40 cells for a 2 x 20 display.
std::string VfdFrame(char command, const std::string& args = std::string()) {
    std::string bytes;
    bytes.push_back(0x04);  // EOT
    bytes.push_back(0x01);  // SOH
    bytes.push_back(command);
    bytes += args;
    bytes.push_back(0x17);  // ETB
    return bytes;
}

// CD5220 / ESC/POS share the clear and clear-row bytes and differ only in the
// cursor command.
std::string CursorPrefix(Model model) {
    if (model == Model::Cd5220) return std::string("\x1B\x6C", 2);  // ESC l
    return std::string("\x1F\x24", 2);                              // US $
}

}  // namespace

Model ParseModel(const std::string& model) {
    // Exactly the check CustomerDisplayQueue::Entry() makes: an unrecognised
    // string falls through to the AEDEX/VFD implementation.
    if (EqualsIgnoreCase(model, "cd5220")) return Model::Cd5220;
    if (EqualsIgnoreCase(model, "esc/pos")) return Model::EscPos;
    return Model::Vfd;
}

const char* ConfigModelName(Model model) {
    switch (model) {
        case Model::Cd5220: return "cd5220";
        case Model::EscPos: return "esc/pos";
        default: return "VFD450";
    }
}

std::string BuildInit(Model model) {
    if (model == Model::Vfd) {
        // VFD-450/550 mode (0x30); 0x31.. would select the other vendor modes.
        return VfdFrame('M', std::string(1, static_cast<char>(0x30)));
    }
    std::string bytes("\x1B\x40", 2);  // ESC @ - reset
    if (model == Model::Cd5220)
        bytes += std::string("\x1B\x11", 2);  // ESC DC1 - overwrite mode
    else
        bytes += std::string("\x1F\x01", 2);  // US SOH - overwrite mode
    return bytes;
}

std::string BuildClearAll(Model model) {
    if (model == Model::Vfd) {
        std::string args;
        args.push_back(static_cast<char>(0x31 + 0));
        args.push_back(static_cast<char>(0x31 + (kRows * kCols - 1)));
        return VfdFrame('C', args);
    }
    return std::string(1, static_cast<char>(0x0C));  // form feed
}

std::string BuildClearRow(Model model, int row) {
    row = Clamp(row, 0, kRows - 1);
    if (model == Model::Vfd) {
        const int start = row * kCols;
        std::string args;
        args.push_back(static_cast<char>(0x31 + start));
        args.push_back(static_cast<char>(0x31 + start + kCols - 1));
        return VfdFrame('C', args);
    }
    std::string bytes = BuildCursor(model, row, 0);
    bytes.push_back(0x18);  // CAN - clear to end of line
    return bytes;
}

std::string BuildCursor(Model model, int row, int col) {
    row = Clamp(row, 0, kRows - 1);
    col = Clamp(col, 0, kCols - 1);
    if (model == Model::Vfd) {
        const int position = row * kCols + col;
        return VfdFrame('P', std::string(1, static_cast<char>(0x31 + position)));
    }
    std::string bytes = CursorPrefix(model);
    bytes.push_back(static_cast<char>(col));
    bytes.push_back(static_cast<char>(row + 1));
    return bytes;
}

std::string BuildScreen(const std::string& line1, const std::string& line2) {
    // Same layout CustomerDisplay::Show(line1, line2) writes: a full
    // kRows*kCols buffer of spaces, line1 from the left of row 0, the trimmed
    // line2 from the left of row 1.
    std::string trimmed = line2;
    while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back())))
        trimmed.pop_back();

    std::string screen(static_cast<size_t>(kRows * kCols), ' ');
    const size_t firstLength = std::min(line1.size(), static_cast<size_t>(kCols));
    screen.replace(0, firstLength, line1, 0, firstLength);
    const size_t secondLength = std::min(trimmed.size(), static_cast<size_t>(kCols));
    screen.replace(static_cast<size_t>(kCols), secondLength, trimmed, 0, secondLength);
    return screen;
}

std::string BuildTestSequence(Model model, const std::string& line1,
                              const std::string& line2) {
    std::string bytes = BuildInit(model);
    bytes += BuildClearAll(model);
    bytes += BuildCursor(model, 0, 0);
    bytes += BuildScreen(line1, line2);
    return bytes;
}

}  // namespace CustomerDisplayCmd
