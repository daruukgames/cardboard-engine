package dev.cardboard.cebs.tui;

import dev.cardboard.cebs.build.TextUtil;
import dev.cardboard.cebs.tui.Theme.Style;

/** A fixed-size cell grid that renders itself to ANSI escape sequences. */
public final class Canvas {
    private final int width;
    private final int height;
    private final int[] glyphs;
    private final Style[] styles;

    public Canvas(int width, int height, Style base) {
        this.width = Math.max(1, width);
        this.height = Math.max(1, height);
        this.glyphs = new int[this.width * this.height];
        this.styles = new Style[this.width * this.height];
        clear(base);
    }

    public int width() {
        return width;
    }

    public int height() {
        return height;
    }

    public void clear(Style style) {
        for (int i = 0; i < glyphs.length; i++) {
            glyphs[i] = ' ';
            styles[i] = style;
        }
    }

    public void put(int x, int y, int codePoint, Style style) {
        if (x < 0 || y < 0 || x >= width || y >= height) {
            return;
        }
        int idx = y * width + x;
        glyphs[idx] = codePoint;
        styles[idx] = style;
    }

    public void putChar(int x, int y, char c, Style style) {
        put(x, y, c, style);
    }

    /** Draws text, clipping at the canvas edges. Returns the x after the last glyph. */
    public int text(int x, int y, String value, Style style) {
        if (value == null || y < 0 || y >= height) {
            return x;
        }
        int cx = x;
        for (int i = 0; i < value.length(); ) {
            int cp = value.codePointAt(i);
            i += Character.charCount(cp);
            if (cp < 0x20 || cp == 0x7f) {
                cp = ' ';
            }
            if (cx >= width) {
                break;
            }
            if (cx >= 0) {
                put(cx, y, cp, style);
            }
            cx++;
        }
        return cx;
    }

    /** Draws text with a hard maximum width, truncating with an ellipsis if needed. */
    public int textFitted(int x, int y, int maxWidth, String value, Style style, String ellipsis) {
        if (maxWidth <= 0) {
            return x;
        }
        String fitted = TextUtil.truncate(value == null ? "" : value, maxWidth, ellipsis);
        return text(x, y, fitted, style);
    }

    public void fillRect(int x, int y, int w, int h, Style style) {
        int x0 = Math.max(0, x);
        int y0 = Math.max(0, y);
        int x1 = Math.min(width, x + Math.max(0, w));
        int y1 = Math.min(height, y + Math.max(0, h));
        for (int yy = y0; yy < y1; yy++) {
            int row = yy * width;
            for (int xx = x0; xx < x1; xx++) {
                glyphs[row + xx] = ' ';
                styles[row + xx] = style;
            }
        }
    }

    public void hLine(int x, int y, int length, char glyph, Style style) {
        for (int i = 0; i < length; i++) {
            putChar(x + i, y, glyph, style);
        }
    }

    public void vLine(int x, int y, int length, char glyph, Style style) {
        for (int i = 0; i < length; i++) {
            putChar(x, y + i, glyph, style);
        }
    }

    /**
     * Draws a framed panel with an optional title and right-aligned meta text.
     * The interior is filled with the background of {@code fill}.
     */
    public void panel(int x, int y, int w, int h, String title, String meta,
                      Style borderStyle, Style titleStyle, Style metaStyle, Style fill, boolean unicode) {
        if (w < 2 || h < 2) {
            return;
        }
        fillRect(x, y, w, h, fill);
        char tl = unicode ? '╭' : '+';
        char tr = unicode ? '╮' : '+';
        char bl = unicode ? '╰' : '+';
        char br = unicode ? '╯' : '+';
        char hz = unicode ? '─' : '-';
        char vt = unicode ? '│' : '|';
        putChar(x, y, tl, borderStyle);
        putChar(x + w - 1, y, tr, borderStyle);
        putChar(x, y + h - 1, bl, borderStyle);
        putChar(x + w - 1, y + h - 1, br, borderStyle);
        hLine(x + 1, y, w - 2, hz, borderStyle);
        hLine(x + 1, y + h - 1, w - 2, hz, borderStyle);
        vLine(x, y + 1, h - 2, vt, borderStyle);
        vLine(x + w - 1, y + 1, h - 2, vt, borderStyle);
        if (title != null && !title.isEmpty() && w > 6) {
            String t = " " + title + " ";
            text(x + 2, y, TextUtil.truncate(t, Math.max(0, w - 5), unicode ? "…" : "..."), titleStyle == null ? borderStyle : titleStyle);
        }
        if (meta != null && !meta.isEmpty() && w > 10) {
            int available = w - 6 - (title == null ? 0 : TextUtil.width(title) + 2);
            if (available > 1) {
                String m = TextUtil.truncate(meta, available, unicode ? "…" : "...");
                text(x + w - 2 - TextUtil.width(m), y, m, metaStyle == null ? borderStyle : metaStyle);
            }
        }
    }

    /** Serialises the canvas as one full repaint. */
    public String render(Theme theme) {
        StringBuilder sb = new StringBuilder(width * height * 3 + height * 24 + 64);
        int lastFg = Integer.MIN_VALUE;
        int lastBg = Integer.MIN_VALUE;
        int lastAttrs = Integer.MIN_VALUE;
        for (int y = 0; y < height; y++) {
            sb.append("\u001B[").append(y + 1).append(";1H");
            int row = y * width;
            for (int x = 0; x < width; x++) {
                Style s = styles[row + x];
                int fg = theme.color ? s.fg() : Style.NO_COLOR;
                int bg = theme.color ? s.bg() : Style.NO_COLOR;
                int attrs = s.attrs();
                if (fg != lastFg || bg != lastBg || attrs != lastAttrs) {
                    appendSgr(sb, fg, bg, attrs, theme);
                    lastFg = fg;
                    lastBg = bg;
                    lastAttrs = attrs;
                }
                int cp = glyphs[row + x];
                sb.appendCodePoint(cp == 0 ? ' ' : cp);
            }
            sb.append("\u001B[0m\u001B[K");
        }
        return sb.toString();
    }

    private static void appendSgr(StringBuilder sb, int fg, int bg, int attrs, Theme theme) {
        sb.append("\u001B[0");
        if ((attrs & Theme.BOLD) != 0) {
            sb.append(";1");
        }
        if ((attrs & Theme.DIM) != 0) {
            sb.append(";2");
        }
        if ((attrs & Theme.ITALIC) != 0) {
            sb.append(";3");
        }
        if ((attrs & Theme.UNDERLINE) != 0) {
            sb.append(";4");
        }
        if ((attrs & Theme.INVERSE) != 0) {
            sb.append(";7");
        }
        if (theme.color) {
            if (fg != Style.NO_COLOR) {
                appendColor(sb, 38, fg, theme.truecolor);
            }
            if (bg != Style.NO_COLOR) {
                appendColor(sb, 48, bg, theme.truecolor);
            }
        }
        sb.append('m');
    }

    private static void appendColor(StringBuilder sb, int layer, int rgb, boolean truecolor) {
        if (truecolor) {
            sb.append(';').append(layer).append(";2;")
                    .append((rgb >> 16) & 0xff).append(';')
                    .append((rgb >> 8) & 0xff).append(';')
                    .append(rgb & 0xff);
        } else {
            sb.append(';').append(layer).append(";5;").append(xterm256(rgb));
        }
    }

    private static final int[] CUBE_LEVELS = {0, 95, 135, 175, 215, 255};
    private static final int[][] PALETTE_256 = buildPalette();

    private static int[][] buildPalette() {
        int[][] palette = new int[256][3];
        int idx = 16;
        for (int r = 0; r < 6; r++) {
            for (int g = 0; g < 6; g++) {
                for (int b = 0; b < 6; b++) {
                    palette[idx++] = new int[] {CUBE_LEVELS[r], CUBE_LEVELS[g], CUBE_LEVELS[b]};
                }
            }
        }
        for (int i = 0; i < 24; i++) {
            int v = 8 + i * 10;
            palette[232 + i] = new int[] {v, v, v};
        }
        return palette;
    }

    private static int xterm256(int rgb) {
        int r = (rgb >> 16) & 0xff;
        int g = (rgb >> 8) & 0xff;
        int b = rgb & 0xff;
        int best = 16;
        int bestDist = Integer.MAX_VALUE;
        for (int i = 16; i < 256; i++) {
            int[] p = PALETTE_256[i];
            int dr = r - p[0];
            int dg = g - p[1];
            int db = b - p[2];
            int dist = 3 * dr * dr + 4 * dg * dg + 2 * db * db;
            if (dist < bestDist) {
                bestDist = dist;
                best = i;
            }
        }
        return best;
    }
}
