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

std::vector<std::string> WrapString(const std::string& str, int nCharPerLine) {
    std::vector<std::string> res;
    if (str.empty()) return res;
    nCharPerLine = std::max(1, nCharPerLine);
    int currLen = 0;
    std::string currStr, buf, prevDelim;
    const int nMax = nCharPerLine - 1;
    for (std::string::const_iterator it = str.begin(); it != str.end(); it++) {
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

namespace {

int WrapCount(const std::string& text, int charPerLine) {
    if (text.empty()) return 0;
    return static_cast<int>(LabelFit::WrapString(text, charPerLine).size());
}

int BlockHeight(int lines, const LabelFit::ScaledFont& f) {
    if (lines <= 0) return 0;
    return lines * std::max(1, f.lineHeight) + (lines - 1) * std::max(0, f.lineGap);
}

struct DispensingSpec {
    LabelFit::ScaledFont bannerFont;
    LabelFit::ScaledFont bodyFont;
    LabelFit::ScaledFont tinyFont;
    LabelFit::ScaledFont qtyFont;
    int barcodeHeight {20};
};

/// Lay out one fixed font/barcode combination. Every block is printed; an
/// optional block (expiry, warning, poison, external-use) is absent only when
/// its content is not set. `refused` is set when the required height exceeds
/// the printable height (positions stay unset then).
///
/// Layout, top to bottom:
///   1. outlet name banner (full width, reversed)
///   2. header band   - left: address wrapped, right top: date, right bottom: ref
///   3. patient line  (full width)
///   4. items band    - left: item name, right top: qty + packing, right bottom: expiry
///   5. separator
///   6. instruction
///   7. warning box
///   8. footer        - controlled-drug line / external-use warning (reversed)
///   9. quantity barcode pinned to the bottom edge
LabelFit::Result LayoutDispensing(int widthDots, int heightDots, const LabelFit::Fonts& fonts,
                                  const LabelFit::Options& options, const DispensingSpec& spec,
                                  int gap) {
    LabelFit::Result result;
    const int bodyW = std::max(1, spec.bodyFont.charWidth);
    const int tinyW = std::max(1, spec.tinyFont.charWidth);
    const int bannerW = std::max(1, spec.bannerFont.charWidth);
    const int bannerCharsPerLine = std::max(1, widthDots / bannerW);
    const int boxCharsPerLine = std::max(1, (widthDots - 4) / bodyW);

    result.gap = gap;
    result.bannerFont = spec.bannerFont;
    result.bodyFont = spec.bodyFont;
    result.tinyFont = spec.tinyFont;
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
    // The right column holds Date / Ref in the header band and Qty / Expiry in
    // the items band, so it is sized for the longest of those lines.
    int rightChars = 0;
    auto needChars = [&](const std::string& text) {
        rightChars = std::max(rightChars, static_cast<int>(text.size()));
    };
    needChars(options.dateText.empty() ? std::string("Date:") : options.dateText);
    needChars(options.referenceText.empty() ? std::string("Ref:") : options.referenceText);
    needChars(options.qtyText);
    if (options.hasExpiry && !options.expiryText.empty()) needChars(options.expiryText);
    const int colGap = std::max(2, gap);
    const int rightColumnWidth =
        ClampInt(rightChars * tinyW, (widthDots * 28) / 100, (widthDots * 45) / 100);
    const int leftWidth = std::max(bodyW, widthDots - rightColumnWidth - colGap);
    // Full-width blocks (patient, instruction, footer) wrap at the label
    // width; only the item name wraps inside the items band's left column.
    const int fullCharsPerLine = std::max(1, widthDots / bodyW);
    const int itemCharsPerLine = std::max(1, leftWidth / bodyW);
    const int leftTinyChars = std::max(1, leftWidth / tinyW);
    const int rightTinyChars = std::max(1, rightColumnWidth / tinyW);
    const int tinyGap = std::max(1, spec.tinyFont.lineGap);
    result.columnGap = colGap;
    result.rightColumnWidth = rightColumnWidth;

    // ---- Banner: outlet name, bigger font, centred and reversed ------------
    const int bannerLines = options.supplierName.empty()
                                ? 1
                                : std::max(1, WrapCount(options.supplierName, bannerCharsPerLine));
    const int bannerHeight = BlockHeight(bannerLines, spec.bannerFont) + 2;

    // ---- Header band: address (left) | date / ref (right) ------------------
    const int supplierAddressLines = options.supplierAddress.empty()
                                         ? 0
                                         : std::max(1, WrapCount(options.supplierAddress, leftTinyChars));
    const int supplierAddressHeight = BlockHeight(supplierAddressLines, spec.tinyFont);
    const int dateLines = (options.dateBlank || options.dateText.empty())
                              ? 1
                              : std::max(1, WrapCount(options.dateText, rightTinyChars));
    const int dateHeight = BlockHeight(dateLines, spec.tinyFont);
    const int refLines = (options.referenceBlank || options.referenceText.empty())
                             ? 1
                             : std::max(1, WrapCount(options.referenceText, rightTinyChars));
    const int refHeight = BlockHeight(refLines, spec.tinyFont);
    const int rightHeaderHeight = dateHeight + tinyGap + refHeight;
    const int headerHeight = std::max(supplierAddressHeight, rightHeaderHeight);

    // ---- Patient line. Empty on a pre-printed label still reserves a full
    // body line to write on by hand (a little taller for a name). -----------
    int patientLines = 0;
    int patientHeight = 0;
    if (options.hasPatient) {
        patientLines = (options.patientBlank || options.patientName.empty())
                           ? 1
                           : std::max(1, WrapCount(options.patientName, fullCharsPerLine));
        patientHeight = BlockHeight(patientLines, spec.bodyFont);
        if (options.patientBlank) patientHeight += std::max(2, spec.bodyFont.lineHeight / 2);
    }

    // ---- Items band: item name (left) | qty + packing / expiry (right) -----
    const int itemLines = options.itemName.empty()
                              ? 1
                              : std::max(1, WrapCount(options.itemName, itemCharsPerLine));
    const int itemHeight = BlockHeight(itemLines, spec.bodyFont);
    const int qtyLines = options.qtyText.empty()
                             ? 1
                             : std::max(1, WrapCount(options.qtyText, rightTinyChars));
    const int qtyHeight = BlockHeight(qtyLines, spec.tinyFont);
    const int expiryLines = options.hasExpiry
                                ? (options.expiryText.empty()
                                       ? 1
                                       : std::max(1, WrapCount(options.expiryText, rightTinyChars)))
                                : 0;
    const int expiryHeight = BlockHeight(expiryLines, spec.tinyFont);
    const int rightItemHeight = qtyHeight + (expiryLines > 0 ? tinyGap + expiryHeight : 0);
    const int itemBandHeight = std::max(itemHeight, rightItemHeight);

    // ---- Instruction, warning box and footer -------------------------------
    int instructionLines = 0;
    if (!options.instruction.empty()) {
        instructionLines = std::max(1, WrapCount(options.instruction, fullCharsPerLine));
    }
    const int instructionHeight = BlockHeight(instructionLines, spec.bodyFont);
    int warningLines = 0;
    int warningHeight = 0;
    if (options.hasWarning) {
        warningLines = options.warningText.empty()
                           ? 1
                           : std::max(1, WrapCount(options.warningText, boxCharsPerLine));
        warningHeight = BlockHeight(warningLines, spec.bodyFont) + 4;  // 2-dot border inset top/bottom
    }
    const int poisonLines = options.isPoison
                                ? (options.poisonText.empty()
                                       ? 1
                                       : std::max(1, WrapCount(options.poisonText, fullCharsPerLine)))
                                : 0;
    const int externalEnLines = options.externalText.empty()
                                    ? 0
                                    : std::max(1, WrapCount(options.externalText, fullCharsPerLine));
    const int externalMsLines = options.externalTextMs.empty()
                                    ? 0
                                    : std::max(1, WrapCount(options.externalTextMs, fullCharsPerLine));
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
    result.barcodeHeight = spec.barcodeHeight;

    // ---- Top stack, top-down ------------------------------------------------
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
    const int topEnd = y;

    // ---- Bottom stack (bottom-anchored, top-down: warning box, footer, bar) -
    int bottomNeed = spec.barcodeHeight;
    if (options.hasWarning) bottomNeed += gap + warningHeight;
    if (options.isPoison) bottomNeed += gap + poisonHeight;
    if (externalLines > 0) bottomNeed += gap + externalHeight;

    const int totalRequired = topEnd + bottomNeed;
    result.contentHeight = totalRequired;
    if (totalRequired > heightDots) {
        result.refused = true;
        return result;
    }

    int stackTop = heightDots - bottomNeed;
    if (options.hasWarning) {
        result.warningTop = stackTop;
        stackTop += warningHeight + gap;
    }
    if (options.isPoison) {
        result.poisonTop = stackTop;
        stackTop += poisonHeight + gap;
    }
    if (externalLines > 0) {
        result.externalTop = stackTop;
        stackTop += externalHeight + gap;
    }
    result.barcodeTop = heightDots - spec.barcodeHeight;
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
    // Physical legibility floor: a body line must stay at least 1.5 mm tall and
    // the tiny header lines at least 1.0 mm, converted to dots for this head.
    const int minBodyLine = std::max(8, static_cast<int>(std::lround(1.5 * dpm)));
    const int minTinyLine = std::max(6, static_cast<int>(std::lround(1.0 * dpm)));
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
                           double ratio, int minLine) -> ScaledFont {
        const int maxLine = maxLineFor(baseH, minLine);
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

    // Every block is required; only the font size and the barcode height are
    // reduced before the label is refused.
    const int fullBarcode = ClampInt(static_cast<int>(std::lround(heightDots * 0.12)), 20, 48);
    std::vector<int> barcodes;
    for (int b = fullBarcode; b > 20; b -= 4) barcodes.push_back(b);
    barcodes.push_back(20);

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
        // 1.75x the chosen body height (the banner ladder caps at 2x body).
        constexpr double kBannerScale = 1.75;
        spec.bannerFont = pickNearest(choices.banner, fonts.bannerCharWidth, fonts.bodyHeight, 0,
                                      ratio * kBannerScale, minTinyLine);
        spec.tinyFont = pickNearest(choices.tiny, fonts.tinyCharWidth, fonts.tinyHeight, 0,
                                    ratio, minTinyLine);
        spec.qtyFont = pickNearest(choices.qty, fonts.bodyCharWidth, fonts.bodyHeight,
                                   fonts.lineGap, ratio, minBodyLine);
        for (int barcode : barcodes) {
            spec.barcodeHeight = barcode;
            Result attempt = LayoutDispensing(widthDots, heightDots, fonts, options, spec, gap);
            lastAttempt = attempt;
            haveLast = true;
            if (!attempt.refused) {
                chosen = attempt;
                haveChosen = true;
                break;
            }
        }
        if (haveChosen) break;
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
    if (chosen.barcodeHeight < fullBarcode)
        messages.emplace_back("barcode height reduced to fit the dispensing label");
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
