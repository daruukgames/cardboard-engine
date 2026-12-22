package dev.cardboard.cebs.tui;

/**
 * The "warm cardboard" palette. When colour is unavailable every style falls
 * back to text attributes and the renderer relies on markers (not hue) for
 * selection and state.
 */
public final class Theme {
    public static final int BOLD = 1;
    public static final int DIM = 2;
    public static final int ITALIC = 4;
    public static final int UNDERLINE = 8;
    public static final int INVERSE = 16;

    public record Style(int fg, int bg, int attrs) {
        public static final int NO_COLOR = -1;

        public Style withFg(int color) {
            return new Style(color, bg, attrs);
        }

        public Style withBg(int color) {
            return new Style(fg, color, attrs);
        }

        public Style withAttrs(int extra) {
            return new Style(fg, bg, attrs | extra);
        }

        public Style bold() {
            return withAttrs(BOLD);
        }

        public boolean has(int flag) {
            return (attrs & flag) != 0;
        }
    }

    public final boolean color;
    public final boolean truecolor;
    public final boolean unicode;

    private final int hardBg;

    public final Style screen;
    public final Style header;
    public final Style headerBrand;
    public final Style headerTitle;
    public final Style headerMuted;
    public final Style headerGood;
    public final Style headerBad;
    public final Style headerWarn;

    public final Style panel;
    public final Style panelAlt;
    public final Style panelFocus;
    public final Style border;
    public final Style borderFocus;
    public final Style panelTitle;
    public final Style panelTitleMuted;
    public final Style panelMeta;

    public final Style text;
    public final Style boldText;
    public final Style muted;
    public final Style faint;
    public final Style accent;
    public final Style accentBold;
    public final Style success;
    public final Style successBold;
    public final Style error;
    public final Style errorBold;
    public final Style warn;
    public final Style info;

    public final Style selected;
    public final Style selectedFocus;
    public final Style selectedMuted;
    public final Style selectedAccent;

    public final Style groupTitle;
    public final Style groupRule;
    public final Style badgeEngine;
    public final Style badgeExe;
    public final Style badgeAction;
    public final Style badgeCheck;
    public final Style badgeGen;
    public final Style badgeNeutral;

    public final Style footer;
    public final Style keycap;
    public final Style keyLabel;
    public final Style footerError;
    public final Style footerSuccess;
    public final Style footerWarn;
    public final Style footerMuted;

    public final Style overlayShade;
    public final Style overlayPanel;
    public final Style overlayBorder;
    public final Style overlayTitle;
    public final Style overlayKey;
    public final Style overlayKeyLabel;
    public final Style logError;
    public final Style logWarn;
    public final Style logCommand;
    public final Style logSuccess;
    public final Style logInfo;
    public final Style toastError;
    public final Style toastSuccess;
    public final Style toastWarn;
    public final Style toastInfo;

    public final int bgColor;
    public final int panelColor;
    public final int goodColor;
    public final int errorColor;
    public final int warnColor;
    public final int accentColor;
    public final int infoColor;
    public final int mutedColor;
    public final int faintColor;
    public final int trackColor;

    public Theme(boolean color, boolean truecolor, boolean unicode) {
        this.color = color;
        this.truecolor = truecolor && color;
        this.unicode = unicode;

        int bg = 0x14110E;
        int panelBg = 0x1D1814;
        int panelAltBg = 0x231D17;
        int headerBg = 0x2A2119;
        int borderC = 0x4B3C2E;
        int textC = 0xF2E7D7;
        int mutedC = 0xA18F7D;
        int faintC = 0x67584A;
        int accentC = 0xE8A55C;
        int accentHiC = 0xFFD191;
        int goodC = 0xA8D38B;
        int errorC = 0xFF7068;
        int warnC = 0xF4C35A;
        int infoC = 0x7CC9C1;
        int selBg = 0x3E2E21;
        int selFocusBg = 0xE8A55C;

        this.bgColor = bg;
        this.panelColor = panelBg;
        this.goodColor = goodC;
        this.errorColor = errorC;
        this.warnColor = warnC;
        this.accentColor = accentC;
        this.infoColor = infoC;
        this.mutedColor = mutedC;
        this.faintColor = faintC;
        this.trackColor = 0x352A21;
        this.hardBg = bg;

        screen = s(textC, bg, 0);
        header = s(textC, headerBg, 0);
        headerBrand = s(0x1B140E, accentC, BOLD);
        headerTitle = s(accentHiC, headerBg, BOLD);
        headerMuted = s(mutedC, headerBg, 0);
        headerGood = s(goodC, headerBg, BOLD);
        headerBad = s(errorC, headerBg, BOLD);
        headerWarn = s(warnC, headerBg, BOLD);

        panel = s(textC, panelBg, 0);
        panelAlt = s(textC, panelAltBg, 0);
        panelFocus = s(textC, panelBg, 0);
        border = s(borderC, panelBg, 0);
        borderFocus = s(accentC, panelBg, 0);
        panelTitle = s(accentHiC, panelBg, BOLD);
        panelTitleMuted = s(mutedC, panelBg, BOLD);
        panelMeta = s(faintC, panelBg, 0);

        text = s(textC, panelBg, 0);
        boldText = s(textC, panelBg, BOLD);
        muted = s(mutedC, panelBg, 0);
        faint = s(faintC, panelBg, 0);
        accent = s(accentC, panelBg, 0);
        accentBold = s(accentHiC, panelBg, BOLD);
        success = s(goodC, panelBg, 0);
        successBold = s(goodC, panelBg, BOLD);
        error = s(errorC, panelBg, 0);
        errorBold = s(errorC, panelBg, BOLD);
        warn = s(warnC, panelBg, 0);
        info = s(infoC, panelBg, 0);

        if (color) {
            selected = s(0xFFF3E2, selBg, 0);
            selectedFocus = s(0x1B140E, selFocusBg, BOLD);
            selectedMuted = s(0xD6C3AB, selBg, 0);
            selectedAccent = s(0xFFD191, selBg, BOLD);
        } else {
            selected = s(textC, panelBg, INVERSE);
            selectedFocus = s(textC, panelBg, INVERSE | BOLD);
            selectedMuted = s(textC, panelBg, INVERSE);
            selectedAccent = s(textC, panelBg, INVERSE | BOLD);
        }

        groupTitle = s(accentC, panelBg, BOLD);
        groupRule = s(0x3B2F25, panelBg, 0);
        badgeEngine = s(color ? 0xFFD191 : textC, color ? 0x3E2F22 : panelBg, BOLD);
        badgeExe = s(color ? 0x8BD3CC : textC, color ? 0x1F3532 : panelBg, BOLD);
        badgeAction = s(color ? 0xF4C35A : textC, color ? 0x3A2F1F : panelBg, BOLD);
        badgeCheck = s(color ? 0xA8D38B : textC, color ? 0x26351F : panelBg, BOLD);
        badgeGen = s(color ? 0xC7B2F2 : textC, color ? 0x302A40 : panelBg, BOLD);
        badgeNeutral = s(mutedC, color ? 0x2B241E : panelBg, BOLD);

        int footerBg = 0x1A1511;
        footer = s(mutedC, footerBg, 0);
        keycap = s(0x1B140E, accentC, BOLD);
        keyLabel = s(mutedC, footerBg, 0);
        footerError = s(errorC, footerBg, BOLD);
        footerSuccess = s(goodC, footerBg, BOLD);
        footerWarn = s(warnC, footerBg, BOLD);
        footerMuted = s(faintC, footerBg, 0);

        overlayShade = s(textC, bg, 0);
        overlayPanel = s(textC, panelAltBg, 0);
        overlayBorder = s(accentC, panelAltBg, 0);
        overlayTitle = s(accentHiC, panelAltBg, BOLD);
        overlayKey = s(0x1B140E, accentC, BOLD);
        overlayKeyLabel = s(textC, panelAltBg, 0);

        logError = s(errorC, panelBg, 0);
        logWarn = s(warnC, panelBg, 0);
        logCommand = s(mutedC, panelBg, DIM);
        logSuccess = s(goodC, panelBg, 0);
        logInfo = s(infoC, panelBg, 0);
        toastError = s(0xFFF3E2, 0x8E2F2B, BOLD);
        toastSuccess = s(0x14200F, goodC, BOLD);
        toastWarn = s(0x241A08, warnC, BOLD);
        toastInfo = s(0x0E211F, infoC, BOLD);
    }

    private Style s(int fg, int bg, int attrs) {
        if (!color) {
            return new Style(Style.NO_COLOR, Style.NO_COLOR, attrs);
        }
        return new Style(fg, bg, attrs);
    }

    /** A style with the panel background and a custom foreground, honouring --no-color. */
    public Style fgOnPanel(int fg, int attrs) {
        if (!color) {
            return new Style(Style.NO_COLOR, Style.NO_COLOR, attrs);
        }
        return new Style(fg, panelColor, attrs);
    }

    /** A style with the footer background, honouring --no-color. */
    public Style fgOnFooter(int fg, int attrs) {
        if (!color) {
            return new Style(Style.NO_COLOR, Style.NO_COLOR, attrs);
        }
        return new Style(fg, 0x1A1511, attrs);
    }

    /** Replaces colour on a style while keeping text attributes and background. */
    public Style recolor(Style base, int fg) {
        if (!color) {
            return new Style(Style.NO_COLOR, Style.NO_COLOR, base.attrs());
        }
        return new Style(fg, base.bg(), base.attrs());
    }

    public Style onBackground(Style base, int bg) {
        if (!color) {
            return new Style(Style.NO_COLOR, Style.NO_COLOR, base.attrs());
        }
        return new Style(base.fg(), bg, base.attrs());
    }

    public String glyph(String unicodeGlyph, String asciiGlyph) {
        return unicode ? unicodeGlyph : asciiGlyph;
    }

    public int hardBg() {
        return hardBg;
    }
}
