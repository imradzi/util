#include "labelfit.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <string>

namespace {

int ClampInt(int value, int low, int high) {
    return std::max(low, std::min(value, high));
}

int GapFor(int widthDots, int heightDots) {
    const int shortest = std::min(widthDots, heightDots);
    return ClampInt(shortest / 100, 1, 8);
}

int BarcodeBlockHeight(int heightDots, const LabelFit::Fonts& fonts) {
    return ClampInt(static_cast<int>(std::lround(heightDots * 0.20)), 20, 90) +
           fonts.tinyHeight + 2;
}

int QrBlockHeight(int& qrCell) {
    // Reserve enough for a version-2 QR (25 modules) plus the 4-module quiet
    // zone on each side. TSPL/ZPL choose the version from the data, so a
    // longer payload can still use a larger version; this is the common case
    // for a label id.
    qrCell = ClampInt(qrCell, 2, 6);
    return qrCell * 33;
}

}  // namespace

namespace LabelFit {

Result Compute(int widthDots, int heightDots, const Fonts& fonts, const Options& options) {
    Result result;
    if (widthDots <= 16 || heightDots <= 16) {
        result.refused = true;
        result.refusalReason = "the label is too small to print anything";
        return result;
    }

    result.gap = GapFor(widthDots, heightDots);
    result.bannerHeight = fonts.bannerHeight + 2;
    result.packHeight = fonts.bodyHeight;
    // The pack description shares the price line, so the block is as tall as
    // the taller of the two.
    result.priceHeight = std::max(fonts.priceHeight + 2, fonts.bodyHeight);
    result.idHeight = fonts.tinyHeight;
    const int lineHeight = fonts.bodyHeight + std::max(0, fonts.lineGap);

    result.showBanner = heightDots >= 15 * options.dotsPerMm;
    result.showPack = options.hasPack && heightDots >= 18 * options.dotsPerMm;
    result.showId = heightDots >= 20 * options.dotsPerMm;
    if (options.hasPack && !result.showPack) {
        result.dropped.emplace_back("pack description hidden - label is too short");
    }

    int barcodeHeight = BarcodeBlockHeight(heightDots, fonts);
    int qrCell = ClampInt(std::min(widthDots, heightDots) / 60, 2, 6);

    // The description is the only block that cannot be placed without knowing
    // how much room it needs, so the caller passes the wrapped line count. When
    // the caller does not know (the settings preview) two lines are assumed: a
    // single line is usually just the "[code] " prefix and the item name never
    // reaches the label.
    const int desiredNameLines = options.nameLinesNeeded > 0 ? options.nameLinesNeeded : 2;

    // Fixed blocks only: the price is pinned to the bottom edge (with the item
    // id line just above it) and the barcode/QR keeps the position the setting
    // asks for - at the top, or in the lower half directly above the price
    // when "barcode first" is off. The item name takes every line that is left
    // between them, so a long description never runs into another block.
    for (;;) {
        const int qrHeight = options.useQR ? QrBlockHeight(qrCell) : 0;
        const int barcodeBlock = options.useQR ? qrHeight : barcodeHeight;

        result.bannerTop = 0;
        int top = 0;
        if (result.showBanner) top = result.bannerHeight + result.gap;

        int bottom = heightDots;
        result.priceTop = bottom - result.priceHeight;
        bottom = result.priceTop;
        result.idTop = bottom;
        if (result.showId) {
            result.idTop = bottom - result.idHeight;
            bottom = result.idTop;
        }
        if (options.printBarcodeFirst) {
            result.barcodeTop = top;
            top += barcodeBlock + result.gap;
        } else {
            result.barcodeTop = bottom - barcodeBlock;
            bottom = result.barcodeTop;
        }

        result.nameTop = top;
        const int nameLines = (bottom - result.gap - top) / lineHeight;
        if (nameLines >= 1) {
            // A QR code is the one block that can give the description room
            // back without losing anything else: shrink its cells while the
            // name still needs more lines than are left, and stop at the
            // smallest cell that still scans (2 dots per module).
            if (options.useQR && qrCell > 2 && nameLines < desiredNameLines) {
                qrCell--;
                continue;
            }
            result.nameLines = nameLines;
            result.nameBlockHeight = nameLines * lineHeight;
            result.barcodeHeight = barcodeHeight;
            result.qrCell = options.useQR ? qrCell : 0;
            result.qrHeight = qrHeight;
            result.contentHeight = heightDots;
            return result;
        }

        if (result.showId) {
            result.showId = false;
            result.dropped.emplace_back("item id line hidden - label is too short");
            continue;
        }
        if (result.showPack) {
            result.showPack = false;
            result.dropped.emplace_back("pack description hidden - label is too short");
            continue;
        }
        if (result.showBanner) {
            result.showBanner = false;
            result.dropped.emplace_back("outlet banner hidden - label is too short");
            continue;
        }
        if (!options.useQR && barcodeHeight > 24) {
            barcodeHeight = std::max(24, barcodeHeight - 8);
            result.dropped.emplace_back("barcode height reduced to fit the label");
            continue;
        }
        if (options.useQR && qrCell > 2) {
            qrCell--;
            result.dropped.emplace_back("QR code cells reduced to fit the label");
            continue;
        }

        result.refused = true;
        result.refusalReason =
            "the label is too small for one line of the item name, the price and the barcode. "
            "Increase the label size in Label Printer Settings.";
        result.nameLines = 1;
        result.nameBlockHeight = lineHeight;
        result.barcodeHeight = barcodeHeight;
        result.qrCell = options.useQR ? qrCell : 0;
        result.qrHeight = options.useQR ? QrBlockHeight(qrCell) : 0;
        result.contentHeight = heightDots + 1;
        return result;
    }
}

namespace {

/// Every whitespace run - CRLF, tabs, repeated spaces - collapses to one
/// space: label text is drawn as single-line printer commands, so a line
/// break inside the text (a pasted receipt header, Enter in the dosage
/// warning) must flow as a space instead of reaching the printer.
std::string NormalizeSpaces(const std::string& str) {
    std::string text;
    text.reserve(str.size());
    for (char ch : str) {
        const unsigned char uc = static_cast<unsigned char>(ch);
        if (uc == ' ' || uc == '\t' || uc == '\r' || uc == '\n' || uc == '\v' || uc == '\f') {
            if (!text.empty() && text.back() != ' ') text.push_back(' ');
        } else {
            text.push_back(ch);
        }
    }
    while (!text.empty() && text.back() == ' ') text.pop_back();
    return text;
}

}  // namespace

std::vector<std::string> WrapString(const std::string& str, int nCharPerLine) {
    std::vector<std::string> res;
    if (str.empty()) return res;
    nCharPerLine = std::max(1, nCharPerLine);
    const std::string text = NormalizeSpaces(str);
    if (text.empty()) return res;
    int currLen = 0;
    std::string currStr, buf, prevDelim;
    const int nMax = nCharPerLine - 1;
    for (std::string::const_iterator it = text.begin(); it != text.end(); it++) {
        if (currLen > nMax) {
            if (currStr.empty()) {  // word too long
                res.emplace_back(buf);
                buf.clear();
            } else {
                res.emplace_back(currStr);
                currStr.clear();
            }
            prevDelim.clear();
            currLen = static_cast<int>(buf.length());
            it--;  // back track one space;
        } else if (std::isspace(static_cast<unsigned char>(*it))) {
            if (!buf.empty()) {
                currStr.append(prevDelim + buf);
                currLen = static_cast<int>(currStr.length());
                buf.clear();
                prevDelim = *it;
            }
        } else {
            buf.push_back(*it);
            currLen++;
        }
    }

    if (!buf.empty()) {
        currStr.append(prevDelim + buf);
    }

    if (!currStr.empty()) res.emplace_back(currStr);
    return res;
}

const GlyphMetrics& TriumvirateBoldCondensed() {
    // Advances in 1/1000 of the cell width (em), ASCII 32..126. Measured from
    // the ZPL emulator's scalable font "0" (`^A0N,20,20`): the advance of each
    // glyph was taken from the ink width of 1 vs 11 copies, so the table is the
    // printer's real output, not the nominal typeface metrics. Digits are 480,
    // space 295, capitals 500-810 ('W' is the widest letter). The punctuation
    // is noticeably wider than Liberation Sans Narrow's: the emulator draws '-'
    // as a long dash (~0.9 em; 905) and '=', '+', '<', '>' around a full em -
    // measuring those as narrow made a date like "EXP: 07-01-2027" 15 dots
    // shorter than it really prints, which broke the right-aligned expiry and
    // the two-column items band.
    static const GlyphMetrics metrics = [] {
        GlyphMetrics m;
        static const unsigned short kAscii[] = {
            295, 295, 480, 480, 480, 905, 610, 295,   // ! " # $ % & '
            295, 295, 480, 905, 295, 905, 295, 295,   // ( ) * + , - . /
            480, 480, 480, 480, 480, 480, 480, 480,   // 0..7
            480, 480, 295, 295, 995, 905, 995, 440,   // 8 9 : ; < = > ?
            905, 555, 555, 535, 590, 500, 500, 590,   // @ A B C D E F G
            610, 275, 440, 555, 480, 755, 610, 570,   // H I J K L M N O
            555, 570, 590, 535, 500, 610, 535, 810,   // P Q R S T U V W
            555, 555, 500, 295, 480, 295, 479, 500,   // X Y Z [ \ ] ^ _
            295, 460, 500, 440, 500, 480, 275, 500,   // ` a b c d e f g
            500, 260, 260, 440, 260, 755, 500, 480,   // h i j k l m n o
            500, 500, 330, 425, 275, 500, 440, 665,   // p q r s t u v w
            440, 440, 385, 500, 500, 500, 479          // x y z { | } ~
        };
        for (int i = 0; i < 95; ++i) m.advance[32 + i] = kAscii[i];
        // Control codes and DEL are never printed; give them the digit width
        // so they cannot under-measure. Non-ASCII bytes use `other`.
        for (int i = 0; i < 32; ++i) m.advance[i] = 480;
        m.advance[127] = 480;
        m.other = 500;
        return m;
    }();
    return metrics;
}

double GlyphAdvance(char ch, const ScaledFont& font) {
    const double cell = static_cast<double>(std::max(1, font.charWidth));
    if (!font.glyphs) return cell;
    const unsigned char uc = static_cast<unsigned char>(ch);
    const unsigned short permille = uc < 128 ? font.glyphs->advance[uc] : font.glyphs->other;
    return cell * std::max<unsigned short>(1, permille) / 1000.0;
}

double TextWidth(const std::string& text, const ScaledFont& font) {
    double width = 0.0;
    for (char ch : text) width += GlyphAdvance(ch, font);
    return width;
}

std::vector<std::string> WrapText(const std::string& str, int widthDots, const ScaledFont& font) {
    std::vector<std::string> lines;
    const std::string text = NormalizeSpaces(str);
    if (text.empty()) return lines;
    const double limit = std::max(1.0, static_cast<double>(widthDots));
    std::string line;
    auto flush = [&]() {
        if (!line.empty()) {
            lines.push_back(line);
            line.clear();
        }
    };
    size_t pos = 0;
    while (pos < text.size()) {
        size_t end = text.find(' ', pos);
        if (end == std::string::npos) end = text.size();
        std::string word = text.substr(pos, end - pos);
        pos = end + 1;
        // A word wider than a line on its own is broken between characters.
        while (TextWidth(word, font) > limit) {
            size_t take = 1;
            while (take < word.size() &&
                   TextWidth(word.substr(0, take + 1), font) <= limit) {
                ++take;
            }
            if (take >= word.size()) break;
            flush();
            lines.push_back(word.substr(0, take));
            word.erase(0, take);
        }
        if (word.empty()) continue;
        if (line.empty()) {
            line = word;
        } else if (TextWidth(line + " " + word, font) <= limit) {
            line += " " + word;
        } else {
            flush();
            line = word;
        }
    }
    flush();
    return lines;
}

namespace {

/// Lines `text` occupies when wrapped to `widthDots` at `font`.
int LineCount(const std::string& text, int widthDots, const LabelFit::ScaledFont& font) {
    if (text.empty()) return 0;
    return static_cast<int>(LabelFit::WrapText(text, widthDots, font).size());
}

int BlockHeight(int lines, const LabelFit::ScaledFont& f) {
    if (lines <= 0) return 0;
    return lines * std::max(1, f.lineHeight) + (lines - 1) * std::max(0, f.lineGap);
}

struct DispensingSpec {
    LabelFit::ScaledFont bannerFont;
    LabelFit::ScaledFont itemFont;
    LabelFit::ScaledFont bodyFont;
    LabelFit::ScaledFont tinyFont;
    LabelFit::ScaledFont addressFont;
    LabelFit::ScaledFont qtyFont;
};

/// Width in dots of the widest right-column text (Date / Ref / Qty / Expiry)
/// at `tiny` - measured from the glyph advances, not estimated from a
/// character count.
int RightColumnNeeded(const LabelFit::Options& options, const LabelFit::ScaledFont& tiny) {
    int need = 0;
    auto consider = [&](const std::string& text) {
        if (text.empty()) return;
        need = std::max(need, static_cast<int>(std::ceil(LabelFit::TextWidth(text, tiny))));
    };
    consider(options.dateText.empty() ? std::string("Date:") : options.dateText);
    consider(options.referenceText.empty() ? std::string("Ref:") : options.referenceText);
    consider(options.qtyText);
    if (options.hasExpiry && !options.expiryText.empty()) consider(options.expiryText);
    return need;
}

/// Right column width shared by the header band (date/ref) and the items band
/// (qty/expiry): a third of the label - 2:1 in favour of the address / item
/// name - widened up to 45% only when the measured right-column texts need
/// the room.
int DispensingRightColumnWidth(int widthDots, const LabelFit::Options& options,
                               const LabelFit::ScaledFont& tiny) {
    return ClampInt(std::max(widthDots / 3, RightColumnNeeded(options, tiny)),
                    (widthDots * 28) / 100, (widthDots * 45) / 100);
}

/// Keeps the header split at 2:1 when the tiny size chosen from the body ratio
/// would overflow the third-width right column: steps the tiny size down (never
/// below the legibility floor) so Date / Ref / Qty / Expiry still fit on one
/// line in their column. Returns `target` when no allowed size helps - the
/// column then widens instead (up to 45%).
LabelFit::ScaledFont FitTinyToRightColumn(const std::vector<LabelFit::ScaledFont>& tinyOptions,
                                          const LabelFit::ScaledFont& target, int widthDots,
                                          const LabelFit::Options& options, int minLine) {
    const int column = widthDots / 3;
    if (RightColumnNeeded(options, target) <= column) return target;
    const LabelFit::ScaledFont* best = nullptr;
    for (const auto& font : tinyOptions) {
        if (font.charWidth <= 0 || font.lineHeight <= 0) continue;
        if (font.lineHeight < minLine) continue;
        if (RightColumnNeeded(options, font) > column) continue;
        if (!best || font.lineHeight > best->lineHeight) best = &font;
    }
    return best ? *best : target;
}

/// The supplier address prints in at most two lines in the left column. Starts
/// from the tiny size chosen for the rest of the small text; when that wraps
/// the address onto more lines, picks the largest smaller tiny size that fits
/// two (never below the legibility floor). When no size can hold it in two
/// lines the smallest allowed size is used, so the address takes as few lines
/// as the label allows. Every character is still printed - nothing is cut.
LabelFit::ScaledFont PickAddressFont(const std::vector<LabelFit::ScaledFont>& tinyOptions,
                                     const LabelFit::ScaledFont& target, int widthDots,
                                     const std::string& address, int minLine) {
    if (address.empty()) return target;
    auto lineCount = [&](const LabelFit::ScaledFont& font) {
        return static_cast<int>(LabelFit::WrapText(address, widthDots, font).size());
    };
    if (lineCount(target) <= 2) return target;
    const LabelFit::ScaledFont* best = nullptr;
    const LabelFit::ScaledFont* smallest = nullptr;
    for (const auto& font : tinyOptions) {
        if (font.charWidth <= 0 || font.lineHeight <= 0) continue;
        if (font.lineHeight < minLine) continue;
        if (!smallest || font.lineHeight < smallest->lineHeight) smallest = &font;
        if (lineCount(font) <= 2 && (!best || font.lineHeight > best->lineHeight)) best = &font;
    }
    if (best) return *best;
    if (smallest) return *smallest;
    return target;
}

/// Lay out one fixed font combination. Every block is printed; an optional
/// block (expiry, warning, poison, external-use) is absent only when its
/// content is not set. `refused` is set when the required height exceeds the
/// printable height (positions stay unset then).
///
/// Layout, top to bottom:
///   1. outlet name banner (full width, reversed)
///   2. header band   - left (2/3): address wrapped, right (1/3): date / ref
///   3. patient line  (full width)
///   4. small separator rule between the patient and the item band
///   5. items band    - left (2/3): item name (bigger font), right (1/3):
///                      qty + packing / expiry
///   6. separator
///   7. instruction
///   8. warning box
///   9. footer        - controlled-drug line / external-use warning (reversed)
LabelFit::Result LayoutDispensing(int widthDots, int heightDots, const LabelFit::Fonts& fonts,
                                  const LabelFit::Options& options, const DispensingSpec& spec,
                                  int gap) {
    LabelFit::Result result;
    const int bodyW = std::max(1, spec.bodyFont.charWidth);

    result.gap = gap;
    result.bannerFont = spec.bannerFont;
    result.itemFont = spec.itemFont;
    result.bodyFont = spec.bodyFont;
    result.tinyFont = spec.tinyFont;
    result.addressFont = spec.addressFont;
    result.qtyFont = spec.qtyFont;
    result.showBanner = true;
    result.showDate = true;
    result.showExpiry = options.hasExpiry;
    result.bannerLineHeight = std::max(1, spec.bannerFont.lineHeight);
    result.bodyLineHeight = std::max(1, spec.bodyFont.lineHeight);
    result.tinyLineHeight = std::max(1, spec.tinyFont.lineHeight);
    result.idHeight = spec.tinyFont.lineHeight;
    result.priceHeight = spec.qtyFont.lineHeight;
    result.qtyWidth = std::max(60, static_cast<int>(std::lround(widthDots * 0.32)));
    result.scalePercent = fonts.bodyHeight > 0
                              ? static_cast<int>(std::lround(100.0 * spec.bodyFont.lineHeight / fonts.bodyHeight))
                              : 100;

    // ---- Column split shared by the header band and the items band --------
    // 2:1 in favour of the left column (address / item name): the right column
    // is a third of the width unless the measured Date/Ref/Qty/Expiry texts
    // need more room.
    const int colGap = std::max(2, gap);
    const int rightColumnWidth =
        DispensingRightColumnWidth(widthDots, options, spec.tinyFont);
    const int leftWidth = std::max(bodyW, widthDots - rightColumnWidth - colGap);
    const int tinyGap = std::max(1, spec.tinyFont.lineGap);
    result.columnGap = colGap;
    result.rightColumnWidth = rightColumnWidth;

    // Every block wraps at the width of the column it is printed in, measured
    // with the font's glyph advances (see WrapText).
    const int boxWidth = std::max(1, widthDots - 4);

    // ---- Banner: outlet name, bigger font, centred and reversed ------------
    const int bannerLines =
        options.supplierName.empty()
            ? 1
            : std::max(1, LineCount(options.supplierName, widthDots, spec.bannerFont));
    const int bannerHeight = BlockHeight(bannerLines, spec.bannerFont) + 2;

    // ---- Header band: address (left) | date / ref (right) ------------------
    const int supplierAddressLines =
        options.supplierAddress.empty()
            ? 0
            : std::max(1, LineCount(options.supplierAddress, leftWidth, spec.addressFont));
    const int supplierAddressHeight = BlockHeight(supplierAddressLines, spec.addressFont);
    const int dateLines =
        (options.dateBlank || options.dateText.empty())
            ? 1
            : std::max(1, LineCount(options.dateText, rightColumnWidth, spec.tinyFont));
    const int dateHeight = BlockHeight(dateLines, spec.tinyFont);
    const int refLines =
        (options.referenceBlank || options.referenceText.empty())
            ? 1
            : std::max(1, LineCount(options.referenceText, rightColumnWidth, spec.tinyFont));
    const int refHeight = BlockHeight(refLines, spec.tinyFont);
    const int rightHeaderHeight = dateHeight + tinyGap + refHeight;
    const int headerHeight = std::max(supplierAddressHeight, rightHeaderHeight);

    // ---- Patient line. Empty on a pre-printed label still reserves a full
    // body line to write on by hand (a little taller for a name). -----------
    int patientLines = 0;
    int patientHeight = 0;
    if (options.hasPatient) {
        patientLines =
            (options.patientBlank || options.patientName.empty())
                ? 1
                : std::max(1, LineCount(options.patientName, widthDots, spec.bodyFont));
        patientHeight = BlockHeight(patientLines, spec.bodyFont);
        if (options.patientBlank) patientHeight += std::max(2, spec.bodyFont.lineHeight / 2);
    }

    // ---- Items band: item name (left, bigger font) | qty + packing / expiry
    // (right, tiny) ----------------------------------------------------------
    const int itemLines =
        options.itemName.empty()
            ? 1
            : std::max(1, LineCount(options.itemName, leftWidth, spec.itemFont));
    const int itemHeight = BlockHeight(itemLines, spec.itemFont);
    const int qtyLines =
        options.qtyText.empty()
            ? 1
            : std::max(1, LineCount(options.qtyText, rightColumnWidth, spec.tinyFont));
    const int qtyHeight = BlockHeight(qtyLines, spec.tinyFont);
    const int expiryLines =
        options.hasExpiry
            ? (options.expiryText.empty()
                   ? 1
                   : std::max(1, LineCount(options.expiryText, rightColumnWidth, spec.tinyFont)))
            : 0;
    const int expiryHeight = BlockHeight(expiryLines, spec.tinyFont);
    const int rightItemHeight = qtyHeight + (expiryLines > 0 ? tinyGap + expiryHeight : 0);
    const int itemBandHeight = std::max(itemHeight, rightItemHeight);

    // ---- Instruction, warning box and footer -------------------------------
    int instructionLines = 0;
    if (!options.instruction.empty()) {
        instructionLines = std::max(1, LineCount(options.instruction, widthDots, spec.bodyFont));
    }
    const int instructionHeight = BlockHeight(instructionLines, spec.bodyFont);
    int warningLines = 0;
    int warningHeight = 0;
    if (options.hasWarning) {
        warningLines = options.warningText.empty()
                           ? 1
                           : std::max(1, LineCount(options.warningText, boxWidth, spec.bodyFont));
        warningHeight = BlockHeight(warningLines, spec.bodyFont) + 4;  // 2-dot border inset top/bottom
    }
    const int poisonLines =
        options.isPoison
            ? (options.poisonText.empty()
                   ? 1
                   : std::max(1, LineCount(options.poisonText, widthDots, spec.bodyFont)))
            : 0;
    const int externalEnLines =
        options.externalText.empty()
            ? 0
            : std::max(1, LineCount(options.externalText, widthDots, spec.bodyFont));
    const int externalMsLines =
        options.externalTextMs.empty()
            ? 0
            : std::max(1, LineCount(options.externalTextMs, widthDots, spec.bodyFont));
    const int externalLines = externalEnLines + externalMsLines;
    const int poisonHeight = BlockHeight(poisonLines, spec.bodyFont);
    const int externalHeight = BlockHeight(externalLines, spec.bodyFont);
    constexpr int kSeparatorHeight = 2;

    result.bannerLines = bannerLines;
    result.bannerHeight = bannerHeight;
    result.supplierAddressLines = supplierAddressLines;
    result.supplierAddressHeight = supplierAddressHeight;
    result.headerHeight = headerHeight;
    result.patientLines = patientLines;
    result.patientHeight = patientHeight;
    result.dateLines = dateLines;
    result.dateHeight = dateHeight;
    result.refLines = refLines;
    result.refHeight = refHeight;
    result.itemBandHeight = itemBandHeight;
    result.itemLines = itemLines;
    result.itemHeight = itemHeight;
    result.qtyLines = qtyLines;
    result.qtyHeight = qtyHeight;
    result.instructionLines = instructionLines;
    result.instructionHeight = instructionHeight;
    result.expiryLines = expiryLines;
    result.expiryHeight = expiryHeight;
    result.warningLines = warningLines;
    result.warningHeight = warningHeight;
    result.poisonLines = poisonLines;
    result.poisonHeight = poisonHeight;
    result.externalLines = externalLines;
    result.externalEnLines = externalEnLines;
    result.externalMsLines = externalMsLines;
    result.externalHeight = externalHeight;
    result.separatorHeight = kSeparatorHeight;
    result.nameBlockHeight = patientHeight;  // patient block (legacy field)

    // ---- Everything stacks from the top; the label has no barcode footer ----
    int y = 0;
    result.bannerTop = y;
    y += bannerHeight + gap;
    result.headerTop = y;
    result.supplierAddressTop = y;
    result.dateTop = y;
    result.refTop = y + dateHeight + tinyGap;
    y += headerHeight + gap;
    if (options.hasPatient) {
        result.patientTop = y;
        y += patientHeight + gap;
    }
    result.patientSeparatorTop = y;
    y += kSeparatorHeight + gap;
    result.itemBandTop = y;
    result.itemTop = y;
    result.qtyTop = y;
    result.expiryTop = expiryLines > 0 ? y + itemBandHeight - expiryHeight : y;
    y += itemBandHeight + gap;
    result.separatorTop = y;
    y += kSeparatorHeight + gap;
    if (instructionLines > 0) {
        result.instructionTop = y;
        y += instructionHeight + gap;
    }
    if (options.hasWarning) {
        result.warningTop = y;
        y += warningHeight + gap;
    }
    if (options.isPoison) {
        result.poisonTop = y;
        y += poisonHeight + gap;
    }
    if (externalLines > 0) {
        result.externalTop = y;
        y += externalHeight + gap;
    }

    result.contentHeight = y;
    if (y > heightDots) {
        result.refused = true;
        return result;
    }
    return result;
}

}  // namespace

Result ComputeDispensing(int widthDots, int heightDots, const Fonts& fonts, const Options& options) {
    FontChoices none;
    return ComputeDispensing(widthDots, heightDots, fonts, options, none);
}

Result ComputeDispensing(int widthDots, int heightDots, const Fonts& fonts, const Options& options,
                         const FontChoices& choices) {
    Result result;
    if (widthDots <= 16 || heightDots <= 16) {
        result.refused = true;
        result.refusalReason = "the label is too small to print anything";
        return result;
    }

    const int dpm = std::max(1, options.dotsPerMm);
    // Legibility floor: no text line may be shorter than 1.5 mm (12 dots at
    // 203 dpi, 18 at 300 dpi). Below that a 203 dpi head only has 7-9 dot
    // glyphs left - their counters close up and the text reads as blobs, so
    // body and small text share the same floor.
    const int minBodyLine = std::max(10, static_cast<int>(std::lround(1.5 * dpm)));
    const int minTinyLine = minBodyLine;
    constexpr double kMaxGrowth = 2.0;

    auto maxLineFor = [&](int baseH, int minLine) {
        return std::max(static_cast<int>(std::lround(std::max(1, baseH) * kMaxGrowth)), minLine * 2);
    };

    auto fallbackFor = [](int baseW, int baseH, int baseGap, double ratio) {
        ScaledFont f;
        f.fontIndex = -1;
        f.scaleX = 1;
        f.scaleY = 1;
        f.charWidth = std::max(1, static_cast<int>(std::lround(std::max(1, baseW) * ratio)));
        f.lineHeight = std::max(1, static_cast<int>(std::lround(std::max(1, baseH) * ratio)));
        f.lineGap = std::max(0, static_cast<int>(std::lround(std::max(0, baseGap) * ratio)));
        return f;
    };

    // Body size ladder, largest first. Filtered by the physical floor and the
    // growth cap; falls back to the base metrics when the protocol supplied no
    // usable options.
    std::vector<ScaledFont> bodyOptions;
    const int bodyMax = maxLineFor(fonts.bodyHeight, minBodyLine);
    for (const auto& f : choices.body) {
        if (f.charWidth <= 0 || f.lineHeight <= 0) continue;
        if (f.lineHeight < minBodyLine || f.lineHeight > bodyMax) continue;
        bodyOptions.push_back(f);
    }
    std::sort(bodyOptions.begin(), bodyOptions.end(), [](const ScaledFont& a, const ScaledFont& b) {
        if (a.lineHeight != b.lineHeight) return a.lineHeight > b.lineHeight;
        if (a.charWidth != b.charWidth) return a.charWidth > b.charWidth;
        if (a.fontIndex != b.fontIndex) return a.fontIndex < b.fontIndex;
        if (a.scaleX != b.scaleX) return a.scaleX > b.scaleX;
        return a.scaleY > b.scaleY;
    });
    bodyOptions.erase(std::unique(bodyOptions.begin(), bodyOptions.end(),
                                 [](const ScaledFont& a, const ScaledFont& b) {
                                     return a.lineHeight == b.lineHeight && a.charWidth == b.charWidth &&
                                            a.fontIndex == b.fontIndex && a.scaleX == b.scaleX &&
                                            a.scaleY == b.scaleY;
                                 }),
                      bodyOptions.end());
    if (bodyOptions.empty()) {
        bodyOptions.push_back(fallbackFor(fonts.bodyCharWidth, fonts.bodyHeight, fonts.lineGap, 1.0));
    }

    auto pickNearest = [&](const std::vector<ScaledFont>& list, int baseW, int baseH, int baseGap,
                           double ratio, int minLine, double maxLineScale = 1.0) -> ScaledFont {
        const int maxLine =
            static_cast<int>(std::lround(maxLineFor(baseH, minLine) * maxLineScale));
        const double target = std::max(1, baseH) * ratio;
        const ScaledFont* best = nullptr;
        double bestDiff = 0;
        for (const auto& f : list) {
            if (f.charWidth <= 0 || f.lineHeight <= 0) continue;
            if (f.lineHeight < minLine || f.lineHeight > maxLine) continue;
            const double diff = std::fabs(f.lineHeight - target);
            if (!best || diff < bestDiff) {
                best = &f;
                bestDiff = diff;
            }
        }
        if (best) return *best;
        return fallbackFor(baseW, baseH, baseGap, ratio);
    };

    // Every block is required; only the font sizes are reduced before the
    // label is refused. (There is no barcode on the dispensing label.)
    const int gap = GapFor(widthDots, heightDots);
    Result chosen;
    bool haveChosen = false;
    Result lastAttempt;
    bool haveLast = false;

    for (const auto& body : bodyOptions) {
        const double ratio = fonts.bodyHeight > 0
                                 ? static_cast<double>(body.lineHeight) / fonts.bodyHeight
                                 : 1.0;
        DispensingSpec spec;
        spec.bodyFont = body;
        // The outlet name header is the biggest text on the label: aim for
        // 1.75x the chosen body height (the banner ladder caps at 2x body);
        // the item name is the second biggest, at ~1.25x the body height.
        constexpr double kBannerScale = 1.75;
        constexpr double kItemScale = 1.25;
        spec.bannerFont = pickNearest(choices.banner, fonts.bannerCharWidth, fonts.bodyHeight, 0,
                                      ratio * kBannerScale, minTinyLine);
        // The item name is the second biggest text on the label (after the
        // outlet banner); its cap is raised by the same factor so it stays
        // bigger than the body text even when the body is already enlarged.
        spec.itemFont = pickNearest(choices.body, fonts.bodyCharWidth, fonts.bodyHeight,
                                    fonts.lineGap, ratio * kItemScale, minBodyLine, kItemScale);
        spec.tinyFont = pickNearest(choices.tiny, fonts.tinyCharWidth, fonts.tinyHeight, 0,
                                    ratio, minTinyLine);
        spec.tinyFont =
            FitTinyToRightColumn(choices.tiny, spec.tinyFont, widthDots, options, minTinyLine);
        // The address gets the 2:1 left column; step its font down when that
        // is what keeps the supplier address on two lines (see PickAddressFont).
        const int addressColumnWidth =
            std::max(std::max(1, spec.bodyFont.charWidth),
                     widthDots -
                         DispensingRightColumnWidth(widthDots, options, spec.tinyFont) -
                         std::max(2, gap));
        spec.addressFont = PickAddressFont(choices.tiny, spec.tinyFont, addressColumnWidth,
                                           options.supplierAddress, minTinyLine);
        spec.qtyFont = pickNearest(choices.qty, fonts.bodyCharWidth, fonts.bodyHeight,
                                   fonts.lineGap, ratio, minBodyLine);
        Result attempt = LayoutDispensing(widthDots, heightDots, fonts, options, spec, gap);
        lastAttempt = attempt;
        haveLast = true;
        if (!attempt.refused) {
            chosen = attempt;
            haveChosen = true;
            break;
        }
    }

    if (!haveChosen) {
        Result out = haveLast ? lastAttempt : Result{};
        out.refused = true;
        const int neededDots = haveLast ? lastAttempt.contentHeight : 0;
        const int neededMm =
            neededDots > 0 ? static_cast<int>(std::ceil(static_cast<double>(neededDots) / dpm)) : 0;
        out.refusalReason =
            std::string("the label is too small for the mandatory dispensing text") +
            (options.hasWarning ? " including the dosage warning" : "") +
            (options.isPoison ? " and the controlled-drug line" : "") +
            (!options.externalText.empty() ? " and the external-use warning" : "") +
            (neededMm > 0 ? ". The text needs about " + std::to_string(neededMm) +
                                " mm of height - increase the label size in Label Printer Settings."
                          : ". Increase the label size in Label Printer Settings.");
        return out;
    }

    std::vector<std::string> messages;
    if (chosen.scalePercent < 100)
        messages.emplace_back("font reduced to " + std::to_string(chosen.scalePercent) +
                              "% to fit the label");
    else if (chosen.scalePercent > 100)
        messages.emplace_back("font enlarged to " + std::to_string(chosen.scalePercent) +
                              "% to fill the label");
    messages.insert(messages.end(), chosen.dropped.begin(), chosen.dropped.end());
    chosen.dropped = messages;
    return chosen;
}

FontChoices MakeScaledChoices(const Fonts& fonts) {
    FontChoices choices;
    auto build = [](std::vector<ScaledFont>& out, int baseW, int baseH, int baseGap,
                    int maxMultiple) {
        if (baseH <= 0) return;
        if (baseW <= 0) baseW = std::max(1, baseH / 2);
        const int lo = std::max(4, baseH / 4);
        const int hi = std::max(lo, baseH * maxMultiple + 2);
        for (int h = lo; h <= hi; h += 2) {
            const double ratio = static_cast<double>(h) / baseH;
            ScaledFont f;
            f.fontIndex = -1;
            f.scaleX = 1;
            f.scaleY = 1;
            f.charWidth = std::max(1, static_cast<int>(std::lround(baseW * ratio)));
            f.lineHeight = h;
            f.lineGap = std::max(0, static_cast<int>(std::lround(baseGap * ratio)));
            out.push_back(f);
        }
    };
    // The banner can grow to 4x its base height: the header is the biggest
    // text on the dispensing label.
    build(choices.banner, fonts.bannerCharWidth, fonts.bannerHeight, 0, 4);
    build(choices.body, fonts.bodyCharWidth, fonts.bodyHeight, fonts.lineGap, 2);
    build(choices.tiny, fonts.tinyCharWidth, fonts.tinyHeight, 0, 2);
    build(choices.qty, fonts.bodyCharWidth, fonts.bodyHeight, fonts.lineGap, 2);
    return choices;
}

}  // namespace LabelFit
