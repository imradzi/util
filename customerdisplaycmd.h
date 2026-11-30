#pragma once

#include <string>

/// Customer-display command sequences shared by ppClient and ppSetup.
///
/// The serial pole display is a 2 x 20 character VFD driven by raw bytes over a
/// COM port. ppClient owns the long-lived device (CustomerDisplayQueue), while
/// ppSetup has to be able to send a one-off sample so a technician can confirm
/// the wiring, the model and the baud rate before the configuration is written.
/// Both therefore build their bytes here instead of in two places that can
/// drift apart - a "Test display" button is only useful if it sends exactly what
/// a sale sends.
///
/// Supported command sets, matching CustomerDisplayQueue::Entry():
///
///   Vfd      AEDEX / VFD-450/550 (the default for any unrecognised model)
///   Cd5220   CD5220
///   EscPos   Epson ESC/POS
///
/// Everything is plain C++ with no wxWidgets, boost, printer or port access, so
/// the exact bytes can be unit-tested without hardware.
namespace CustomerDisplayCmd {

enum class Model { Vfd, Cd5220, EscPos };

/// Rows and columns the client hardcodes when it constructs the device
/// (CustomerDisplayQueue::Entry passes 2 and 20). The screen buffer is
/// kRows * kCols bytes.
constexpr int kRows = 2;
constexpr int kCols = 20;

/// True for the model strings CustomerDisplayQueue treats specially -
/// "cd5220" and "esc/pos", case-insensitive. Anything else is a VFD.
/// Keep this in step with the client: an unknown string must not guess a
/// command set the device does not speak.
Model ParseModel(const std::string& model);

/// The value to write into config.xml's model="" attribute.
const char* ConfigModelName(Model model);

/// Init: selects the command mode (VFD only) and clears the screen.
std::string BuildInit(Model model);

/// Clears the whole display.
std::string BuildClearAll(Model model);

/// Clears one row (0-based).
std::string BuildClearRow(Model model, int row);

/// Moves the cursor to row/col (both 0-based).
std::string BuildCursor(Model model, int row, int col);

/// The 2 x kCols screen buffer: line1 on row 0, line2 on row 1, space padded
/// and truncated to kCols each. line2 is right-trimmed first, matching
/// CustomerDisplay::Show(line1, line2).
std::string BuildScreen(const std::string& line1, const std::string& line2);

/// What ppSetup's "Test display" button sends: init, clear, home the cursor and
/// paint the two lines. A superset of what a sale sends (a sale relies on the
/// init already done at startup), so a readable result proves the whole path.
std::string BuildTestSequence(Model model, const std::string& line1,
                              const std::string& line2);

}  // namespace CustomerDisplayCmd
