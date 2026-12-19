#pragma once

#include <string>
#include <vector>

/// Fit-to-label arithmetic: decides how many text lines a label can hold and
/// which optional blocks have to be dropped before the label is rendered.
/// Pure standard C++; the printout supplies the real font heights in dots.
namespace LabelFit {

struct Fonts {
    int bannerHeight {12};
    int bodyHeight {20};
    int tinyHeight {12};
    int priceHeight {32};
    int lineGap {0};
    /// Effective character width in dots for each role (wrapping depends on
    /// it, and it scales with the chosen font size).
    int bannerCharWidth {8};
    int bodyCharWidth {12};
    int tinyCharWidth {8};
    int priceCharWidth {12};
};

/// One printable font size: the protocol font id plus the scaling factors and
/// the resulting glyph metrics in dots. `fontIndex < 0` means "the caller's
/// default font at this size" (used by the preview and as the fallback when a
/// command set has no scalable font).
struct ScaledFont {
    int fontIndex {-1};
    int scaleX {1};
    int scaleY {1};
    int charWidth {0};
    int lineHeight {0};
    int lineGap {0};
    /// Average glyph advance as a fraction of `charWidth`. A fixed-pitch font
    /// advances one whole cell (1.0). The ZPL/PPLZ scalable font "0" (CG
    /// Triumvirate Bold Condensed) is proportional: measured on an Argox
    /// CX-2040 printout, 18 characters emitted on a `^A0N,10,8` cell printed
    /// 79 dots wide (~4.4 dots/char, 0.55 of the cell; digits and capitals
    /// reach 0.62). Wrapping on the cell width left half of every line empty
    /// and broke the address into twice as many lines as it needs.
    double advanceRatio {1.0};
};

/// Average glyph advance in dots for wrapping and alignment.
inline double Advance(const ScaledFont& font) {
    if (font.charWidth <= 0) return 1.0;
    const double ratio = font.advanceRatio > 0.0 ? font.advanceRatio : 1.0;
    const double advance = font.charWidth * ratio;
    return advance < 1.0 ? 1.0 : advance;
}

/// Characters that fit on one line of `widthDots` at the font's advance.
inline int CharsPerLine(int widthDots, const ScaledFont& font) {
    const int count = static_cast<int>(static_cast<double>(widthDots) / Advance(font));
    return count < 1 ? 1 : count;
}

/// Sizes the printer language can actually produce for each dispensing role.
/// Lists may be in any order; an empty list falls back to the base `Fonts`
/// metrics (the old fixed-size behaviour).
struct FontChoices {
    std::vector<ScaledFont> banner;
    std::vector<ScaledFont> body;
    std::vector<ScaledFont> tiny;
    std::vector<ScaledFont> qty;
};

struct Options {
    int dotsPerMm {8};
    bool useQR {false};
    bool printBarcodeFirst {true};
    bool hasPack {false};
    bool hasExpiry {false};
    bool hasPatient {false};
    bool dispensing {false};
    bool hasWarning {false};
    bool isPoison {false};
    /// Body lines the item description actually needs, wrapped for the label
    /// width. 0 means "unknown" (the settings preview) and asks for two lines.
    /// A QR code that would squeeze the name below that is shrunk instead.
    int nameLinesNeeded {0};

    // Dispensing content, wrapped at the chosen font size. Empty strings mean
    // "no text" (one line is still reserved for a required block).
    std::string patientName;
    std::string itemName;
    std::string instruction;
    std::string warningText;
    std::string poisonText;
    std::string dateText;
    std::string expiryText;
    std::string qtyText;

    // Supplier block (parsed from the receipt header) and the remaining
    // dispensing fields. The address is the header rows concatenated into one
    // line; the medicine name already carries generic, strength and form.
    std::string supplierName;
    std::string supplierAddress;
    std::string referenceText;
    std::string externalText;      // FOR EXTERNAL USE ONLY / NOT TO BE TAKEN
    std::string externalTextMs;    // UNTUK GUNAAN LUAR SAHAJA / JANGAN TELAN
    /// Pre-printed label: an empty patient/reference/date leaves a ruled blank
    /// line for handwriting at the counter.
    bool patientBlank {false};
    bool dateBlank {false};
    bool referenceBlank {false};
};

struct Result {
    bool refused {false};
    std::string refusalReason;

    bool showBanner {true};
    bool showPack {true};
    bool showId {true};
    bool showDate {true};
    bool showExpiry {true};

    int gap {2};
    int bannerHeight {0};
    int nameLines {1};
    int nameBlockHeight {0};

    /// Top of every block in dots, measured from the top of the printable
    /// area. The price tag pins the price to the bottom edge, so the blocks
    /// can no longer be stacked one after another: the printer and the
    /// settings preview both draw at these positions.
    int bannerTop {0};
    int barcodeTop {0};
    int nameTop {0};
    int priceTop {0};
    int idTop {0};
    int packHeight {0};
    int priceHeight {0};
    int idHeight {0};
    int barcodeHeight {0};
    int qrCell {0};
    int qrHeight {0};
    int qtyWidth {0};
    int instructionLines {2};
    int warningHeight {0};
    int poisonHeight {0};
    int contentHeight {0};

    /// Dispensing band geometry. The header band (address | date/ref) and the
    /// item band (name | qty / expiry) split the width into a left and a right
    /// column; the printer and preview draw the right column at the same
    /// `rightColumnWidth` in both bands. It is a third of the width (2:1 in
    /// favour of the address / item name), widened up to 45% only when the
    /// right-column texts need it.
    int columnGap {0};
    int rightColumnWidth {0};
    int headerTop {0};
    int headerHeight {0};
    int itemBandTop {0};
    int itemBandHeight {0};
    int qtyTop {0};
    int qtyLines {0};
    int qtyHeight {0};

    /// Dispensing block positions (dots from the top of the printable area).
    int dateTop {0};
    int expiryTop {0};
    int patientTop {0};
    int patientSeparatorTop {0};  // small rule between the patient and item band
    int itemTop {0};
    int separatorTop {0};
    int instructionTop {0};
    int warningTop {0};
    int poisonTop {0};
    int supplierAddressTop {0};
    int refTop {0};
    int externalTop {0};

    /// Dispensing block sizes and wrapped line counts.
    int bannerLineHeight {0};
    int bodyLineHeight {0};
    int tinyLineHeight {0};
    int bannerLines {0};
    int patientLines {0};
    int itemLines {0};
    int warningLines {0};
    int poisonLines {0};
    int patientHeight {0};
    int itemHeight {0};
    int instructionHeight {0};
    int separatorHeight {0};
    int supplierAddressLines {0};
    int supplierAddressHeight {0};
    int dateLines {0};
    int dateHeight {0};
    int refLines {0};
    int refHeight {0};
    int expiryLines {0};
    int expiryHeight {0};
    int externalLines {0};
    int externalEnLines {0};
    int externalMsLines {0};
    int externalHeight {0};

    /// Chosen font options for the dispensing blocks. `itemFont` is bigger than
    /// the body font so the item name stands out. `addressFont` is normally the
    /// tiny font, stepped down when that is what it takes to keep the supplier
    /// address on at most two lines.
    ScaledFont bannerFont;
    ScaledFont itemFont;
    ScaledFont bodyFont;
    ScaledFont tinyFont;
    ScaledFont addressFont;
    ScaledFont qtyFont;
    int scalePercent {100};

    /// Human-readable list of optional blocks that no longer fit.
    std::vector<std::string> dropped;
};

/// Price-tag layout: the banner and the barcode/QR keep the position the
/// settings ask for (top, or above the price when `printBarcodeFirst` is off),
/// the price is anchored to the bottom edge with the item id line above it,
/// and the item name wraps into every line that is left in between.
Result Compute(int widthDots, int heightDots, const Fonts& fonts, const Options& options);

/// Dispensing label: patient, item, instruction, quantity/barcode and the
/// mandatory warning / controlled-drug lines. The warning and poison line are
/// never dropped: if they cannot fit, `refused` is set.
///
/// With `choices` the layout picks the largest font size that fits (wrapping
/// the text at that size, down to a physical legibility floor and up to twice
/// the base height). Without it the base `Fonts` metrics are used once.
Result ComputeDispensing(int widthDots, int heightDots, const Fonts& fonts, const Options& options);
Result ComputeDispensing(int widthDots, int heightDots, const Fonts& fonts, const Options& options,
                         const FontChoices& choices);

/// Continuous size ladder around the base metrics, used by the settings
/// preview and tests where no printer language is involved.
FontChoices MakeScaledChoices(const Fonts& fonts);

/// Word-wrap identical to the printer's Text() wrapping. Returns the lines.
std::vector<std::string> WrapString(const std::string& str, int nCharPerLine);

}  // namespace LabelFit
