package dev.cardboard.cebs.tui;

import dev.cardboard.cebs.build.BuildNode;
import dev.cardboard.cebs.build.BuildPlan;
import dev.cardboard.cebs.build.BuildRecord;
import dev.cardboard.cebs.build.BuildResult;
import dev.cardboard.cebs.build.BuildRun;
import dev.cardboard.cebs.build.LogLine;
import dev.cardboard.cebs.build.NodeState;
import dev.cardboard.cebs.build.TextUtil;
import dev.cardboard.cebs.config.ProjectConfig;
import dev.cardboard.cebs.config.TargetSpec;
import dev.cardboard.cebs.tui.Theme.Style;
import dev.cardboard.cebs.tui.TuiApp.Focus;
import dev.cardboard.cebs.tui.TuiApp.Overlay;
import dev.cardboard.cebs.tui.TuiApp.Row;
import dev.cardboard.cebs.tui.TuiApp.Toast;
import dev.cardboard.cebs.tui.TuiApp.ToastKind;

import java.time.Instant;
import java.time.ZoneId;
import java.time.format.DateTimeFormatter;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/** Renders {@link TuiApp} state onto a {@link Canvas}. Runs on the UI thread only. */
final class Dashboard {
    static final int MIN_COLS = 52;
    static final int MIN_ROWS = 18;
    static final int WIDE_COLS = 104;
    static final int WIDE_ROWS = 28;

    private static final String[] SPINNER_UNICODE = {"⠋", "⠙", "⠹", "⠸", "⠼", "⠴", "⠦", "⠧", "⠇", "⠏"};
    private static final String[] SPINNER_ASCII = {"|", "/", "-", "\\"};
    private static final DateTimeFormatter TIME_FORMAT =
            DateTimeFormatter.ofPattern("HH:mm:ss").withZone(ZoneId.systemDefault());
    private static final DateTimeFormatter CLOCK_FORMAT =
            DateTimeFormatter.ofPattern("HH:mm").withZone(ZoneId.systemDefault());

    private final TuiApp app;
    private final ProjectConfig cfg;
    private final Theme t;
    private final boolean uni;
    private final String ell;

    Dashboard(TuiApp app) {
        this.app = app;
        this.cfg = app.cfg;
        this.t = app.theme;
        this.uni = t.unicode;
        this.ell = uni ? "…" : "...";
    }

    static boolean isWide(int cols, int rows) {
        return cols >= WIDE_COLS && rows >= WIDE_ROWS;
    }

    static boolean isUsable(int cols, int rows) {
        return cols >= MIN_COLS && rows >= MIN_ROWS;
    }

    void draw(Canvas c, int cols, int rows) {
        if (!isUsable(cols, rows)) {
            drawTiny(c, cols, rows);
            return;
        }
        boolean wide = isWide(cols, rows);
        if (app.wideLayout != wide) {
            app.wideLayout = wide;
            if (!wide && app.focus == Focus.HISTORY) {
                app.focus = Focus.TARGETS;
            }
        }
        drawHeader(c, cols, wide);
        if (wide) {
            drawWide(c, cols, rows);
        } else {
            drawCompact(c, cols, rows);
        }
        drawFooter(c, cols, rows);
        if (app.overlay != Overlay.NONE) {
            drawOverlay(c, cols, rows, wide);
        }
    }

    private String spin() {
        int frame = (int) ((System.currentTimeMillis() / 90) % SPINNER_UNICODE.length);
        return uni ? SPINNER_UNICODE[frame] : SPINNER_ASCII[frame % SPINNER_ASCII.length];
    }

    private static int clamp(int v, int min, int max) {
        return Math.max(min, Math.min(max, v));
    }

    // ------------------------------------------------------------------
    // Chrome: header, footer, tiny fallback
    // ------------------------------------------------------------------

    private void drawHeader(Canvas c, int cols, boolean wide) {
        c.fillRect(0, 0, cols, 1, t.header);
        int x = 1;
        x = c.text(x, 0, " CEBS ", t.headerBrand);
        x = c.text(x + 1, 0, TextUtil.truncate(cfg.name(), 26, ell), t.headerTitle);
        int nameEnd = x;
        x = c.text(x, 0, " " + cfg.version(), t.headerMuted);
        if (wide && cols - x > 44) {
            x = c.text(x, 0, "  " + glyph("·", "|") + "  " + cfg.configDisplay(), t.headerMuted);
        }
        if (wide && cols - x > 30) {
            x = c.text(x, 0, "  " + glyph("·", "|") + "  " + cfg.buildDirRel() + "/", t.headerMuted);
        }

        String status;
        Style style;
        if (app.building && app.activeRun != null) {
            status = spin() + " BUILDING " + progressPercent(app.activeRun) + "%";
            style = t.headerWarn;
        } else if (app.displayedRun != null && app.lastResult != null) {
            BuildResult r = app.lastResult;
            if (r.cancelled()) {
                status = mark("■", "!!") + " CANCELLED " + BuildResult.formatDuration(r.durationMillis());
                style = t.headerWarn;
            } else if (r.success()) {
                status = mark("✓", "OK") + " BUILD OK " + BuildResult.formatDuration(r.durationMillis());
                style = t.headerGood;
            } else {
                status = mark("✗", "XX") + " BUILD FAILED " + BuildResult.formatDuration(r.durationMillis());
                style = t.headerBad;
            }
        } else if (app.lastFailureMessage != null) {
            status = mark("✗", "XX") + " BUILD ERROR";
            style = t.headerBad;
        } else {
            status = glyph("●", "*") + " READY";
            style = t.headerGood;
        }
        int sw = TextUtil.width(status);
        if (cols - sw - 2 > nameEnd + 2) {
            c.text(cols - sw - 2, 0, status, style);
        }
    }

    private void drawFooter(Canvas c, int cols, int rows) {
        int y = rows - 1;
        c.fillRect(0, y, cols, 1, t.footer);
        Toast toast = app.toast;
        if (toast != null) {
            String icon;
            Style style;
            switch (toast.kind()) {
                case SUCCESS -> {
                    icon = mark("✓", "OK");
                    style = t.footerSuccess;
                }
                case ERROR -> {
                    icon = mark("✗", "XX");
                    style = t.footerError;
                }
                case WARN -> {
                    icon = glyph("!", "!");
                    style = t.footerWarn;
                }
                default -> {
                    icon = glyph("●", "*");
                    style = t.footer;
                }
            }
            c.textFitted(1, y, cols - 2, icon + " " + plain(toast.message()), style, ell);
            return;
        }
        List<String[]> hints = new ArrayList<>();
        if (app.building) {
            hints.add(new String[] {"x", "Cancel"});
            if (app.focus != Focus.TARGETS) {
                hints.add(new String[] {"↑↓", "Scroll"});
            }
            hints.add(new String[] {"Tab", "Pane"});
            hints.add(new String[] {"?", "Help"});
            hints.add(new String[] {"q", "Quit"});
        } else {
            switch (app.focus) {
                case TARGETS -> {
                    hints.add(new String[] {"Enter", "Build"});
                    hints.add(new String[] {"Space", "Select"});
                    hints.add(new String[] {"a", "Build all"});
                    if (!app.multiSelect.isEmpty()) {
                        hints.add(new String[] {"Esc", "Clear"});
                    }
                }
                case BOARD -> {
                    hints.add(new String[] {"↑↓", "Scroll tasks"});
                    hints.add(new String[] {"g/G", "Top/End"});
                }
                case HISTORY -> {
                    hints.add(new String[] {"↑↓", "Scroll history"});
                }
                case LOG -> {
                    hints.add(new String[] {"↑↓", "Scroll log"});
                    hints.add(new String[] {"End", "Follow"});
                }
            }
            hints.add(new String[] {"Tab", "Pane"});
            hints.add(new String[] {"c", "Clean"});
            hints.add(new String[] {"?", "Help"});
            hints.add(new String[] {"q", "Quit"});
        }
        // Help and Quit are always the last two hints; keep them on the right edge
        // when the full row does not fit so they never get pushed off-screen.
        int total = 0;
        for (String[] hint : hints) {
            total += hintWidth(hint[0], hint[1]);
        }
        int rightBound = cols;
        if (1 + total > cols && hints.size() >= 2) {
            int n = hints.size();
            String[] helpHint = hints.get(n - 2);
            String[] quitHint = hints.get(n - 1);
            int quitW = hintWidth(quitHint[0], quitHint[1]) - 2;
            int helpW = hintWidth(helpHint[0], helpHint[1]) - 2;
            int quitX = Math.max(1, cols - 1 - quitW);
            int helpX = quitX - 2 - helpW;
            if (helpX > 4) {
                drawHint(c, helpX, y, helpHint);
                drawHint(c, quitX, y, quitHint);
                rightBound = helpX - 2;
                hints = hints.subList(0, n - 2);
            }
        }
        int x = 1;
        for (String[] hint : hints) {
            int need = hintWidth(hint[0], hint[1]);
            if (x + need - 2 > rightBound) {
                break;
            }
            x = drawHint(c, x, y, hint);
        }
    }

    private int hintWidth(String key, String label) {
        return TextUtil.width(displayKey(key)) + 3 + TextUtil.width(label) + 2;
    }

    private String displayKey(String key) {
        return key.equals("↑↓") ? (uni ? "↑↓" : "Up/Dn") : key;
    }

    private int drawHint(Canvas c, int x, int y, String[] hint) {
        String key = displayKey(hint[0]);
        c.text(x, y, " " + key + " ", t.keycap);
        int after = c.text(x + TextUtil.width(key) + 3 + 1, y, hint[1], t.keyLabel);
        return after + 2;
    }

    private void drawTiny(Canvas c, int cols, int rows) {
        c.clear(t.screen);
        c.fillRect(0, 0, cols, 1, t.header);
        int x = c.text(1, 0, " CEBS ", t.headerBrand);
        c.textFitted(x + 1, 0, Math.max(0, cols - x - 2), cfg.name(), t.headerTitle, ell);
        int cy = Math.max(2, rows / 2);
        centerText(c, cy - 1, cols, "Terminal too small", t.errorBold);
        centerText(c, cy, cols, "Need at least " + MIN_COLS + " x " + MIN_ROWS + " cells", t.text);
        centerText(c, cy + 1, cols, "Now " + cols + " x " + rows + " " + glyph("·", "-") + " resize to continue", t.muted);
        if (rows > 1) {
            c.fillRect(0, rows - 1, cols, 1, t.footer);
            centerText(c, rows - 1, cols, "q quit", t.keyLabel);
        }
    }

    private void centerText(Canvas c, int y, int cols, String text, Style style) {
        int w = TextUtil.width(text);
        c.text(Math.max(0, (cols - w) / 2), y, TextUtil.truncate(text, cols, ell), style);
    }

    // ------------------------------------------------------------------
    // Wide layout
    // ------------------------------------------------------------------

    private void drawWide(Canvas c, int cols, int rows) {
        int top = 1;
        int contentH = rows - 2;
        int leftW = clamp(cols * 30 / 100, 32, 44);
        int rightX = leftW + 1;
        int rightW = cols - leftW - 1;

        drawTargetsPanel(c, 0, top, leftW, contentH);

        int statusH = clamp(rows / 4, 8, 11);
        int logH = clamp(rows * 28 / 100, 8, 15);
        int tasksH = contentH - statusH - logH - 2;
        if (tasksH < 6) {
            logH = Math.max(5, logH - (6 - tasksH));
            tasksH = contentH - statusH - logH - 2;
        }
        int y = top;
        drawStatusPanel(c, rightX, y, rightW, statusH);
        y += statusH + 1;
        drawTasksPanel(c, rightX, y, rightW, tasksH);
        y += tasksH + 1;
        drawLogPanel(c, rightX, y, rightW, logH);
    }

    private void drawCompact(Canvas c, int cols, int rows) {
        int top = 1;
        int contentH = rows - 2;
        int targetsH = clamp(rows * 30 / 100, 5, 9);
        int rem = contentH - targetsH - 2;
        int tasksH = clamp(rem * 45 / 100, 4, Math.max(4, rem - 5));
        int logH = Math.max(3, rem - tasksH);

        drawCompactTargetsPanel(c, 0, top, cols, targetsH);
        int y = top + targetsH + 1;
        drawTasksPanel(c, 0, y, cols, tasksH);
        y += tasksH + 1;
        drawLogPanel(c, 0, y, cols, logH);
    }

    // ------------------------------------------------------------------
    // Targets panel
    // ------------------------------------------------------------------

    private void drawTargetsPanel(Canvas c, int x, int y, int w, int h) {
        boolean focused = app.focus == Focus.TARGETS;
        String meta = app.multiSelect.isEmpty()
                ? (focused ? "Space select" : "")
                : app.multiSelect.size() + " selected";
        c.panel(x, y, w, h, "TARGETS", meta, focused ? t.borderFocus : t.border,
                focused ? t.panelTitle : t.panelTitleMuted, t.panelMeta, t.panel, uni);
        int ix = x + 1;
        int iy = y + 1;
        int iw = w - 2;
        int ih = h - 2;
        drawTargetColumn(c, ix, iy, iw, ih);
        if (app.rows.size() > ih && ih > 0) {
            scrollbar(c, x + w - 1, iy, ih, app.leftScroll, ih, app.rows.size(), focused ? t.borderFocus : t.border);
        }
    }

    private void drawCompactTargetsPanel(Canvas c, int x, int y, int w, int h) {
        boolean focused = app.focus == Focus.TARGETS;
        String meta = app.multiSelect.isEmpty()
                ? (focused ? "Space select" : "")
                : app.multiSelect.size() + " selected";
        c.panel(x, y, w, h, "TARGETS", meta, focused ? t.borderFocus : t.border,
                focused ? t.panelTitle : t.panelTitleMuted, t.panelMeta, t.panel, uni);
        int ix = x + 1;
        int iy = y + 1;
        int iw = w - 2;
        int ih = h - 2;
        int listW = iw;
        int dividerX = -1;
        if (iw >= 42) {
            listW = clamp(iw * 52 / 100, 24, iw - 22);
            dividerX = ix + listW;
        }
        drawTargetColumn(c, ix, iy, listW, ih);
        if (app.rows.size() > ih && ih > 0 && dividerX < 0) {
            scrollbar(c, x + w - 1, iy, ih, app.leftScroll, ih, app.rows.size(), focused ? t.borderFocus : t.border);
        }
        if (dividerX >= 0) {
            for (int yy = iy; yy < iy + ih; yy++) {
                c.putChar(dividerX, yy, uni ? '│' : '|', t.faint);
            }
            int detailX = dividerX + 2;
            int detailW = (ix + iw) - detailX;
            if (detailW >= 10) {
                drawTargetDetail(c, detailX, iy, detailW, ih);
            }
        }
    }

    private void drawTargetColumn(Canvas c, int ix, int iy, int iw, int ih) {
        app.ensureTargetVisible(ih);
        if (app.rows.isEmpty()) {
            c.textFitted(ix, iy, iw, "No targets defined in " + cfg.configDisplay(), t.faint, ell);
            return;
        }
        for (int r = 0; r < ih; r++) {
            int ri = app.leftScroll + r;
            if (ri >= app.rows.size()) {
                break;
            }
            drawTargetRow(c, ix, iy + r, iw, ri, app.rows.get(ri));
        }
    }

    private void drawTargetRow(Canvas c, int x, int y, int w, int rowIndex, Row row) {
        if (row.isGroup()) {
            String label = row.group().toUpperCase(Locale.ROOT);
            int gx = c.text(x + 1, y, label, t.groupTitle);
            int ruleStart = gx + 1;
            int ruleLen = (x + w) - ruleStart;
            if (ruleLen > 0) {
                c.hLine(ruleStart, y, ruleLen, uni ? '─' : '-', t.groupRule);
            }
            return;
        }
        TargetSpec spec = row.spec();
        boolean selected = rowIndex == app.selectedRow;
        boolean focusHere = app.focus == Focus.TARGETS;
        boolean checked = app.multiSelect.contains(spec.name());
        Style base = selected ? (focusHere ? t.selectedFocus : t.selected) : t.panel;
        if (selected) {
            c.fillRect(x, y, w, 1, base);
        }
        Style markerStyle = selected ? (focusHere ? base : t.selectedAccent) : t.panel;
        c.text(x, y, selected ? glyph("▌", ">") : " ", markerStyle);
        Style boxStyle = checked ? (selected && focusHere ? base : t.selectedAccent)
                : (selected ? t.selectedMuted : t.faint);
        c.text(x + 2, y, checked ? "[x]" : "[ ]", boxStyle);

        int bx = x + 6;
        String badge = TextUtil.padRight(spec.kind().badge(), 3);
        Style badgeStyle = selected ? (focusHere ? base.withAttrs(Theme.BOLD) : t.selectedAccent)
                : badgeFor(spec.kind());
        c.text(bx, y, badge, badgeStyle);

        int nx = bx + 4;
        int innerEnd = x + w; // exclusive; border lives at x + w
        int avail = innerEnd - nx;
        if (avail <= 0) {
            return;
        }
        String name = spec.name();
        int nameW = Math.min(TextUtil.width(name), Math.max(1, avail));
        if (avail > 14) {
            nameW = Math.min(nameW, Math.max(6, avail - 6));
        }
        Style nameStyle = selected ? base : t.text;
        int afterName = c.text(nx, y, TextUtil.truncate(name, nameW, ell), nameStyle);
        int left = innerEnd - afterName - 2;
        if (left > 3 && !spec.description().isBlank() && TextUtil.width(name) <= nameW) {
            Style descStyle = selected ? (focusHere ? base : t.selectedMuted) : t.faint;
            c.textFitted(afterName + 2, y, left, spec.description(), descStyle, ell);
        }
    }

    private Style badgeFor(TargetSpec.Kind kind) {
        return switch (kind) {
            case STATIC -> t.badgeEngine;
            case EXE -> t.badgeExe;
            case GENERATE -> t.badgeGen;
            case RUN -> t.badgeAction;
        };
    }

    /** Selected-target facts; shown in the compact targets panel and the wide status panel. */
    private void drawTargetDetail(Canvas c, int x, int y, int w, int h) {
        TargetSpec spec = app.selectedSpec();
        if (spec == null || h <= 0 || w <= 0) {
            return;
        }
        int bottom = y + h;
        int row = y;
        int end = c.text(x, row, TextUtil.padRight(spec.kind().badge(), 3), badgeFor(spec.kind()));
        String name = spec.name();
        int maxName = Math.max(1, w - 4);
        c.textFitted(x + 4, row, maxName, name, t.boldText, ell);
        row++;

        if (!spec.description().isBlank() && row < bottom) {
            for (String line : TextUtil.wrap(spec.description(), w)) {
                if (row >= bottom) {
                    break;
                }
                c.textFitted(x, row++, w, line, t.muted, ell);
            }
        }
        if (row >= bottom) {
            return;
        }
        if (spec.isAction()) {
            row = drawLabel(c, x, row, w, bottom, "action");
            if (row < bottom) {
                c.textFitted(x, row++, w, spec.commands().isEmpty() ? "-" : String.join(" " + glyph("·", ";") + " ", spec.commands()),
                        t.faint, ell);
            }
        } else {
            if (!spec.deps().isEmpty()) {
                row = drawLabel(c, x, row, w, bottom, "needs");
                if (row < bottom) {
                    c.textFitted(x, row++, w, String.join(", ", spec.deps()), t.info, ell);
                }
            } else if (row < bottom) {
                row = drawLabel(c, x, row, w, bottom, "needs");
                if (row < bottom) {
                    c.textFitted(x, row++, w, glyph("nothing", "nothing"), t.faint, ell);
                }
            }
            if (spec.output() != null && !spec.output().isBlank() && row < bottom) {
                row = drawLabel(c, x, row, w, bottom, "output");
                if (row < bottom) {
                    c.textFitted(x, row++, w, cfg.buildDirRel() + "/" + spec.output(), t.faint, ell);
                }
            }
        }
        if (row < bottom && !app.multiSelect.isEmpty()) {
            row = drawLabel(c, x, row, w, bottom, "queued");
            if (row < bottom) {
                c.textFitted(x, row, w, String.join(", ", app.multiSelect), t.accent, ell);
            }
        }
    }

    private int drawLabel(Canvas c, int x, int row, int w, int bottom, String label) {
        if (row >= bottom) {
            return row;
        }
        c.textFitted(x, row, w, label.toUpperCase(Locale.ROOT), t.faint.bold(), ell);
        return row + 1;
    }

    // ------------------------------------------------------------------
    // Status panel (wide) and board header info
    // ------------------------------------------------------------------

    private void drawStatusPanel(Canvas c, int x, int y, int w, int h) {
        boolean focused = app.focus == Focus.HISTORY;
        String meta = cfg.buildDirRel() + "/" + glyph(" · ", " | ") + app.jobs + " workers"
                + (app.force ? glyph(" · ", " | ") + "force" : "");
        c.panel(x, y, w, h, "STATUS", meta, focused ? t.borderFocus : t.border,
                focused ? t.panelTitle : t.panelTitleMuted, t.panelMeta, t.panel, uni);
        int ix = x + 1;
        int iy = y + 1;
        int iw = w - 2;
        int ih = h - 2;
        if (iw < 20 || ih <= 0) {
            return;
        }
        int leftW = iw >= 64 ? Math.min(iw - 30, iw * 58 / 100) : iw;
        boolean split = iw - leftW >= 26;
        if (split) {
            drawStatusColumn(c, ix, iy, leftW, ih);
            int divX = ix + leftW + 1;
            for (int yy = iy; yy < iy + ih; yy++) {
                c.putChar(divX, yy, uni ? '│' : '|', t.faint);
            }
            drawHistoryColumn(c, divX + 2, iy, (ix + iw) - (divX + 2), ih);
        } else {
            drawStatusColumn(c, ix, iy, leftW, ih);
        }
    }

    private void drawHistoryColumn(Canvas c, int x, int y, int w, int h) {
        if (w < 8 || h <= 0) {
            return;
        }
        boolean focused = app.focus == Focus.HISTORY;
        int row = y;
        int bottom = y + h;
        c.textFitted(x, row, w, "RECENT BUILDS", focused ? t.accentBold : t.panelTitleMuted, ell);
        row++;
        app.historyVisibleRows = Math.max(1, bottom - row);
        if (app.history.isEmpty()) {
            if (row < bottom) {
                c.textFitted(x, row, w, "No builds recorded yet", t.faint, ell);
            }
            return;
        }
        int maxScroll = Math.max(0, app.history.size() - app.historyVisibleRows);
        if (app.historyScroll > maxScroll) {
            app.historyScroll = maxScroll;
        }
        for (int i = 0; row < bottom; i++, row++) {
            int idx = app.history.size() - 1 - (app.historyScroll + i);
            if (idx < 0) {
                break;
            }
            BuildRecord r = app.history.get(idx);
            drawHistoryRow(c, x, row, w, r);
        }
    }

    private void drawHistoryRow(Canvas c, int x, int y, int w, BuildRecord r) {
        String mark;
        Style markStyle;
        if (r.cancelled()) {
            mark = glyph("■", "!");
            markStyle = t.warn;
        } else if (r.success()) {
            mark = glyph("✓", "+");
            markStyle = t.success;
        } else {
            mark = glyph("✗", "x");
            markStyle = t.error;
        }
        int cx = c.text(x, y, mark + " ", markStyle);
        String time = CLOCK_FORMAT.format(Instant.ofEpochMilli(r.epochMillis()));
        cx = c.text(cx, y, time + " ", t.muted);
        String dur = TextUtil.padLeft(BuildResult.formatDuration(r.durationMillis()), 5);
        cx = c.text(cx, y, dur + " ", t.faint);
        int left = (x + w) - cx;
        if (left <= 0) {
            return;
        }
        String targets = r.targets() == null || r.targets().isBlank() ? "(defaults)" : r.targets().replace(',', ' ');
        String detail = r.built() + " built";
        if (r.cached() > 0) {
            detail += " " + r.cached() + " cached";
        }
        if (r.failed() > 0) {
            detail += " " + r.failed() + " failed";
        }
        if (left >= TextUtil.width(targets) + TextUtil.width(detail) + 2) {
            cx = c.text(cx, y, targets, t.text);
            c.textFitted(cx + 2, y, (x + w) - cx - 2, detail, r.failed() > 0 ? t.error : t.faint, ell);
        } else {
            c.textFitted(cx, y, left, targets + " " + glyph("·", "-") + " " + detail, r.failed() > 0 ? t.error : t.muted, ell);
        }
    }

    private void drawStatusColumn(Canvas c, int x, int y, int w, int h) {
        int row = y;
        int bottom = y + h;
        int innerW = w;

        // Headline
        if (app.building && app.activeRun != null) {
            BuildRun run = app.activeRun;
            int done = countState(run, NodeState.DONE);
            int cached = countState(run, NodeState.CACHED);
            int failed = countState(run, NodeState.FAILED);
            int runningNow = countState(run, NodeState.RUNNING);
            String headline = spin() + " Building " + String.join(", ", run.plan().requestedTargets());
            c.textFitted(x, row++, innerW, headline, t.accentBold, ell);
            if (row < bottom) {
                String detail = run.plan().size() + " tasks " + glyph("·", "-") + " " + runningNow + " running "
                        + glyph("·", "-") + " " + done + " built";
                if (cached > 0) {
                    detail += " " + glyph("·", "-") + " " + cached + " cached";
                }
                if (failed > 0) {
                    detail += " " + glyph("·", "-") + " " + failed + " failed";
                }
                if (app.cancelRequested) {
                    detail += " " + glyph("·", "-") + " cancelling";
                }
                c.textFitted(x, row++, innerW, detail, failed > 0 ? t.error : t.muted, ell);
            }
        } else if (app.displayedRun != null && app.lastResult != null) {
            BuildResult r = app.lastResult;
            String targetList = String.join(", ", r.requestedTargets());
            if (r.cancelled()) {
                c.textFitted(x, row++, innerW, glyph("■", "!!") + " Build cancelled " + glyph("·", "-") + " " + targetList, t.warn.bold(), ell);
            } else if (r.success()) {
                c.textFitted(x, row++, innerW, glyph("✓", "OK") + " Build complete " + glyph("·", "-") + " " + targetList, t.successBold, ell);
            } else {
                c.textFitted(x, row++, innerW, glyph("✗", "XX") + " Build failed " + glyph("·", "-") + " " + targetList, t.errorBold, ell);
            }
            if (row < bottom) {
                c.textFitted(x, row++, innerW, summaryCounts(r), t.muted, ell);
            }
            if (!r.success() && !r.cancelled()) {
                for (String failed : r.failedTaskTitles()) {
                    if (row >= bottom) {
                        break;
                    }
                    c.textFitted(x, row++, innerW, glyph("  ✗ ", "  x ") + failed, t.error, ell);
                }
            }
        } else if (app.displayedRun != null && app.lastFailureMessage != null) {
            c.textFitted(x, row++, innerW, glyph("✗", "XX") + " Build crashed", t.errorBold, ell);
            if (row < bottom) {
                c.textFitted(x, row++, innerW, plain(app.lastFailureMessage), t.error, ell);
            }
        } else {
            c.textFitted(x, row++, innerW, glyph("●", "*") + " Ready to build", t.accentBold, ell);
            if (row < bottom) {
                String hint = "Pick a target, press Enter. Space toggles multi-select.";
                c.textFitted(x, row++, innerW, hint, t.muted, ell);
            }
        }

        // Selected target / multi-selection summary
        if (row < bottom) {
            row++;
            TargetSpec spec = app.selectedSpec();
            if (spec != null) {
                int end = c.text(x, row, TextUtil.padRight(spec.kind().badge(), 3), badgeFor(spec.kind()));
                c.textFitted(end + 1, row, Math.max(0, innerW - 4), spec.name(), t.boldText, ell);
                row++;
                if (!spec.description().isBlank() && row < bottom) {
                    for (String line : TextUtil.wrap(spec.description(), innerW)) {
                        if (row >= bottom) {
                            break;
                        }
                        c.textFitted(x, row++, innerW, line, t.muted, ell);
                    }
                }
            }
            if (!app.multiSelect.isEmpty() && row < bottom) {
                String queued = "Queued: " + String.join(", ", app.multiSelect);
                c.textFitted(x, row++, innerW, queued, t.accent, ell);
            }
        }
        if (row < bottom && app.toast == null) {
            // Leave one quiet hint at the bottom when there is room.
            if (row < bottom - 1) {
                row = bottom - 1;
            }
            String hint = app.focus == Focus.HISTORY ? "Up/Down scrolls history" : "Tab moves focus between panes";
            c.textFitted(x, row, innerW, hint, t.faint, ell);
        }
    }

    private String summaryCounts(BuildResult r) {
        String sep = " " + glyph("·", "-") + " ";
        StringBuilder sb = new StringBuilder();
        sb.append(r.total()).append(" tasks ").append(glyph("·", "-")).append(" ").append(r.built()).append(" built");
        if (r.cached() > 0) {
            sb.append(sep).append(r.cached()).append(" cached");
        }
        if (r.failed() > 0) {
            sb.append(sep).append(r.failed()).append(" failed");
        }
        if (r.skipped() > 0) {
            sb.append(sep).append(r.skipped()).append(" skipped");
        }
        if (r.cancelledTasks() > 0) {
            sb.append(sep).append(r.cancelledTasks()).append(" cancelled");
        }
        return sb.toString();
    }

    /** Replaces typographic glyphs with ASCII equivalents when the terminal is in ASCII mode. */
    private String plain(String text) {
        if (uni || text == null) {
            return text;
        }
        StringBuilder sb = new StringBuilder(text.length());
        for (int i = 0; i < text.length(); i++) {
            char ch = text.charAt(i);
            if (ch < 0x80) {
                sb.append(ch);
            } else {
                sb.append(switch (ch) {
                    case '…' -> "...";
                    case '·' -> "-";
                    case '↑' -> "^";
                    case '↓' -> "v";
                    case '←' -> "<";
                    case '→' -> ">";
                    case '✓' -> "+";
                    case '✗' -> "x";
                    case '■' -> "!";
                    case '●' -> "*";
                    default -> "?";
                });
            }
        }
        return sb.toString();
    }

    // ------------------------------------------------------------------
    // Task board
    // ------------------------------------------------------------------

    private void drawTasksPanel(Canvas c, int x, int y, int w, int h) {
        boolean focused = app.focus == Focus.BOARD;
        BuildRun run = app.displayedRun;
        String meta;
        if (run == null) {
            meta = "no build yet";
        } else {
            int total = run.plan().size();
            int finished = 0;
            int runningNow = 0;
            int failed = 0;
            for (BuildNode n : run.plan().nodes()) {
                if (n.state.finished()) {
                    finished++;
                } else if (n.state == NodeState.RUNNING) {
                    runningNow++;
                }
                if (n.state == NodeState.FAILED) {
                    failed++;
                }
            }
            meta = finished + "/" + total + " tasks";
            if (app.building && runningNow > 0) {
                meta += glyph(" · ", " | ") + runningNow + " running";
            }
            if (failed > 0) {
                meta += glyph(" · ", " | ") + failed + " failed";
            }
        }
        c.panel(x, y, w, h, "TASKS", meta, focused ? t.borderFocus : t.border,
                focused ? t.panelTitle : t.panelTitleMuted, t.panelMeta, t.panel, uni);
        int ix = x + 1;
        int iy = y + 1;
        int iw = w - 2;
        int ih = h - 2;
        if (iw <= 0 || ih <= 0) {
            return;
        }
        if (run == null) {
            drawBoardIdle(c, ix, iy, iw, ih);
            return;
        }
        BuildPlan plan = run.plan();
        List<BuildNode> nodes = plan.nodes();
        int barRow = iy;
        drawProgress(c, ix, barRow, iw, run);
        int listY = iy + 1;
        int listH = ih - 1;
        app.boardPage = Math.max(1, listH);
        if (listH <= 0 || nodes.isEmpty()) {
            return;
        }
        int maxTop = Math.max(0, nodes.size() - listH);
        int start;
        if (app.boardManual) {
            app.boardTop = clamp(app.boardTop, 0, maxTop);
            start = app.boardTop;
        } else {
            start = autoBoardTop(run, nodes, listH);
            app.boardTop = start;
        }
        app.boardRenderedTop = start;
        for (int r = 0; r < listH; r++) {
            int idx = start + r;
            if (idx >= nodes.size()) {
                break;
            }
            drawTaskRow(c, ix, listY + r, iw, idx, nodes.get(idx), run);
        }
        if (nodes.size() > listH) {
            scrollbar(c, x + w - 1, listY, listH, start, listH, nodes.size(), focused ? t.borderFocus : t.border);
        }
    }

    private void drawBoardIdle(Canvas c, int x, int y, int w, int h) {
        int row = y;
        int bottom = y + h;
        if (row < bottom) {
            c.textFitted(x, row++, w, "No build in this session yet.", t.muted, ell);
        }
        if (row < bottom) {
            TargetSpec spec = app.selectedSpec();
            if (spec != null) {
                String targets = app.multiSelect.isEmpty() ? spec.name() : String.join(", ", app.multiSelect);
                c.textFitted(x, row++, w, "Enter builds " + targets + ".", t.faint, ell);
            }
        }
        if (row < bottom) {
            c.textFitted(x, row++, w, "a builds every library and executable. Tab scrolls panes.", t.faint, ell);
        }
        if (row < bottom) {
            c.textFitted(x, row++, w, "Recent history lives in HISTORY on wide terminals.", t.faint, ell);
        }
    }

    private int progressPercent(BuildRun run) {
        int total = run.plan().totalWeight();
        if (total <= 0) {
            return 100;
        }
        return clamp((int) ((long) run.completedWeight() * 100 / total), 0, 100);
    }

    private void drawProgress(Canvas c, int x, int y, int w, BuildRun run) {
        int totalW = Math.max(1, run.plan().totalWeight());
        int pct = progressPercent(run);
        int failed = 0;
        for (BuildNode n : run.plan().nodes()) {
            if (n.state == NodeState.FAILED) {
                failed++;
            }
        }
        boolean complete = run.isFinished() && run.result() != null && run.result().success();
        Style barStyle = complete ? t.successBold : (failed > 0 || run.isCancelled()) ? t.errorBold
                : (run.isFinished() ? t.accentBold : t.accent);
        String fill = glyph("█", "#");
        String rest = glyph("░", "-");

        String right = pct + "%";
        BuildNode active = null;
        if (!run.isFinished()) {
            for (BuildNode n : run.plan().nodes()) {
                if (n.state == NodeState.RUNNING) {
                    active = n;
                    break;
                }
            }
        }
        String activity = "";
        if (active != null && w >= 64) {
            String line = active.currentLine;
            activity = active.kindBadge() + " " + (line == null || line.isBlank() ? active.title() : TextUtil.sanitize(line).trim());
            right = pct + "% " + glyph("·", "|") + " " + activity + "   ";
        }
        int rightW = TextUtil.width(right);
        int barW = w - rightW - 2;
        if (barW < 8) {
            c.textFitted(x, y, w, pct + "%", barStyle, ell);
            return;
        }
        int filled = (int) Math.round((double) clamp(run.completedWeight(), 0, totalW) / totalW * barW);
        filled = clamp(filled, 0, barW);
        if (barW >= 10) {
            c.text(x, y, fill.repeat(filled), barStyle);
            c.text(x + filled, y, rest.repeat(barW - filled), t.fgOnPanel(t.trackColor, 0));
        }
        c.textFitted(x + barW + 1, y, rightW, right, failed > 0 ? t.error : t.muted, ell);
    }

    private int autoBoardTop(BuildRun run, List<BuildNode> nodes, int listH) {
        int maxTop = Math.max(0, nodes.size() - listH);
        int focus = -1;
        if (!run.isFinished()) {
            for (int i = 0; i < nodes.size(); i++) {
                if (nodes.get(i).state == NodeState.RUNNING) {
                    focus = i;
                    break;
                }
            }
            if (focus < 0) {
                for (int i = 0; i < nodes.size(); i++) {
                    if (nodes.get(i).state == NodeState.PENDING) {
                        focus = i;
                        break;
                    }
                }
            }
            if (focus < 0) {
                return maxTop;
            }
            return clamp(focus - Math.max(1, listH / 3), 0, maxTop);
        }
        for (int i = 0; i < nodes.size(); i++) {
            if (nodes.get(i).state == NodeState.FAILED) {
                return clamp(i - Math.max(1, listH / 3), 0, maxTop);
            }
        }
        for (int i = 0; i < nodes.size(); i++) {
            if (nodes.get(i).state == NodeState.CANCELLED) {
                return clamp(i - Math.max(1, listH / 3), 0, maxTop);
            }
        }
        return maxTop;
    }

    private void drawTaskRow(Canvas c, int x, int y, int w, int index, BuildNode node, BuildRun run) {
        NodeState state = node.state;
        String stateGlyph;
        Style glyphStyle;
        switch (state) {
            case PENDING -> {
                stateGlyph = glyph("·", ".");
                glyphStyle = t.faint;
            }
            case RUNNING -> {
                stateGlyph = spin();
                glyphStyle = t.accentBold;
            }
            case DONE -> {
                stateGlyph = glyph("✓", "+");
                glyphStyle = t.successBold;
            }
            case CACHED -> {
                stateGlyph = "=";
                glyphStyle = t.info;
            }
            case FAILED -> {
                stateGlyph = glyph("✗", "x");
                glyphStyle = t.errorBold;
            }
            case SKIPPED -> {
                stateGlyph = glyph("–", "-");
                glyphStyle = t.faint;
            }
            case CANCELLED -> {
                stateGlyph = glyph("■", "!");
                glyphStyle = t.warn.bold();
            }
            default -> {
                stateGlyph = "?";
                glyphStyle = t.muted;
            }
        }
        if (state == NodeState.RUNNING && app.building) {
            c.fillRect(x, y, w, 1, t.panelAlt);
        }
        c.text(x, y, stateGlyph, glyphStyle);

        // Right-hand metadata: what the row says at its right edge.
        String rightMeta = "";
        Style metaStyle = t.faint;
        long elapsedMillis = 0;
        if (node.startedNanos != 0) {
            long end = node.finishedNanos != 0 ? node.finishedNanos : System.nanoTime();
            elapsedMillis = Math.max(0, (end - node.startedNanos) / 1_000_000);
        }
        switch (state) {
            case RUNNING -> {
                rightMeta = BuildResult.formatDuration(elapsedMillis);
                metaStyle = t.accent;
            }
            case DONE -> {
                if (elapsedMillis >= 100) {
                    rightMeta = BuildResult.formatDuration(elapsedMillis);
                }
            }
            case CACHED -> rightMeta = "cached";
            case FAILED -> {
                rightMeta = node.error == null ? "failed" : node.error;
                metaStyle = t.error;
            }
            case SKIPPED -> {
                rightMeta = node.error == null ? "skipped" : node.error;
            }
            case CANCELLED -> {
                rightMeta = elapsedMillis >= 100 ? "stopped " + BuildResult.formatDuration(elapsedMillis) : "stopped";
                metaStyle = t.warn;
            }
            default -> {
                // Pending rows carry no trailing metadata.
            }
        }
        int maxMeta = Math.max(0, w / 3);
        if (TextUtil.width(rightMeta) > maxMeta) {
            rightMeta = TextUtil.truncate(rightMeta, maxMeta, ell);
        }
        int metaW = TextUtil.width(rightMeta);
        int metaX = x + w - metaW;

        // [glyph] [kind] [target ·] title ............................ meta
        int cx = x + 2;
        String badge = TextUtil.padRight(node.kindBadge(), 3);
        Style badgeStyle;
        if (state == NodeState.RUNNING) {
            badgeStyle = t.accentBold;
        } else if (state == NodeState.FAILED) {
            badgeStyle = t.errorBold;
        } else if (state == NodeState.DONE) {
            badgeStyle = t.text.bold();
        } else if (state == NodeState.CACHED || state == NodeState.SKIPPED) {
            badgeStyle = t.faint;
        } else {
            badgeStyle = t.muted;
        }
        cx = c.text(cx, y, badge, badgeStyle);
        cx++;

        String title = node.title();
        if (w >= 70) {
            // Include the owning target when there is room, keeping source files compact.
            String targetPart = node.target() + " " + glyph("›", ">") + " ";
            int remaining = metaX - cx - 3;
            if (remaining > 16) {
                cx = c.textFitted(cx, y, remaining, targetPart, state == NodeState.RUNNING ? t.accent : t.faint, ell);
            }
        }
        int titleW = metaX - cx - 2;
        Style titleStyle;
        if (state == NodeState.RUNNING) {
            titleStyle = t.accentBold;
        } else if (state == NodeState.DONE) {
            titleStyle = t.text;
        } else if (state == NodeState.FAILED) {
            titleStyle = t.error;
        } else if (state == NodeState.CACHED || state == NodeState.SKIPPED || state == NodeState.CANCELLED) {
            titleStyle = t.muted;
        } else {
            titleStyle = t.muted;
        }
        if (titleW > 0) {
            c.textFitted(cx, y, titleW, title, titleStyle, ell);
        }
        if (metaW > 0) {
            c.text(metaX, y, rightMeta, metaStyle);
        }
    }

    private static int countState(BuildRun run, NodeState state) {
        int n = 0;
        for (BuildNode node : run.plan().nodes()) {
            if (node.state == state) {
                n++;
            }
        }
        return n;
    }

    // ------------------------------------------------------------------
    // Log panel
    // ------------------------------------------------------------------

    /** One visual line in the wrapped log. */
    private record LogRow(String prefix, Style prefixStyle, String text, Style textStyle, boolean raw) {
    }

    private void drawLogPanel(Canvas c, int x, int y, int w, int h) {
        boolean focused = app.focus == Focus.LOG;
        BuildRun run = app.displayedRun;
        String meta;
        if (run == null) {
            meta = "empty";
        } else if (app.logScroll > 0) {
            meta = glyph("↑ ", "^ ") + app.logScroll + " lines " + glyph("· ", "| ") + "End follows";
            if (focused) {
                meta = "scroll " + app.logScroll + " " + glyph("· ", "| ") + "End follows";
            }
        } else {
            meta = "following";
        }
        c.panel(x, y, w, h, "LOG", meta, focused ? t.borderFocus : t.border,
                focused ? t.panelTitle : t.panelTitleMuted, t.panelMeta, t.panel, uni);
        int ix = x + 1;
        int iy = y + 1;
        int iw = w - 2;
        int ih = h - 2;
        if (iw <= 0 || ih <= 0) {
            return;
        }
        app.logPage = Math.max(1, ih);
        List<LogRow> lines = wrapLog(run, iw);
        int total = lines.size();
        app.logTotalRows = total;
        int maxScroll = Math.max(0, total - ih);
        app.logMaxScroll = maxScroll;
        if (app.logScroll > maxScroll) {
            app.logScroll = maxScroll;
        }
        if (lines.isEmpty()) {
            String message = run == null ? "Build output will appear here. Press Enter on a target to start."
                    : "Waiting for output" + glyph("…", "...");
            c.textFitted(ix, iy, iw, message, t.faint, ell);
            return;
        }
        int start = Math.max(0, total - ih - app.logScroll);
        for (int r = 0; r < ih; r++) {
            int idx = start + r;
            if (idx >= total) {
                break;
            }
            LogRow row = lines.get(idx);
            int cx = ix;
            if (!row.prefix().isEmpty()) {
                cx = c.text(cx, iy + r, row.prefix(), row.prefixStyle());
            }
            int avail = (ix + iw) - cx;
            if (avail > 0) {
                c.textFitted(cx, iy + r, avail, row.text(), row.textStyle(), ell);
            }
        }
        // Thin scroll indicator on the panel border while scrolled or building.
        if (total > ih) {
            scrollbar(c, x + w - 1, iy, ih, start, ih, total, focused ? t.borderFocus : t.border);
        }
    }

    private List<LogRow> wrapLog(BuildRun run, int width) {
        List<LogRow> out = new ArrayList<>();
        if (run == null) {
            return out;
        }
        List<LogLine> raw = run.log().snapshot();
        if (raw.isEmpty()) {
            return out;
        }
        int timeW = 8;
        boolean withTime = width >= 28;
        int prefixW = withTime ? timeW + 4 : 2; // "HH:mm:ss  x "
        int bodyW = Math.max(8, width - prefixW);
        for (LogLine line : raw) {
            String text = TextUtil.sanitize(line.text() == null ? "" : line.text());
            String stamp = withTime ? TIME_FORMAT.format(Instant.ofEpochMilli(line.timeMillis())) : "";
            String mark;
            Style markStyle;
            Style bodyStyle;
            switch (line.kind()) {
                case COMMAND -> {
                    mark = "$";
                    markStyle = t.accent;
                    bodyStyle = t.logCommand;
                }
                case OUTPUT -> {
                    mark = glyph("│", "|");
                    markStyle = t.faint;
                    bodyStyle = outputStyle(text);
                }
                case ERROR -> {
                    mark = "!";
                    markStyle = t.errorBold;
                    bodyStyle = t.logError;
                }
                case SUCCESS -> {
                    mark = glyph("✓", "+");
                    markStyle = t.success;
                    bodyStyle = t.logSuccess;
                }
                case CACHED -> {
                    mark = "=";
                    markStyle = t.info;
                    bodyStyle = t.faint;
                }
                case INFO -> {
                    mark = "i";
                    markStyle = t.info;
                    bodyStyle = t.info;
                }
                case RUN -> {
                    mark = glyph("▶", ">");
                    markStyle = t.accentBold;
                    bodyStyle = t.text.bold();
                }
                default -> {
                    mark = " ";
                    markStyle = t.muted;
                    bodyStyle = t.text;
                }
            }
            String prefix = withTime ? stamp + "  " + mark + " " : mark + " ";
            Style prefixStyle = withTime ? t.faint : markStyle;
            boolean singleLine = line.kind() == LogLine.Kind.COMMAND || line.kind() == LogLine.Kind.RUN
                    || line.kind() == LogLine.Kind.CACHED;
            if (singleLine) {
                out.add(new LogRow(prefix, prefixStyle, TextUtil.truncate(text, bodyW, ell), bodyStyle, false));
                continue;
            }
            List<String> wrapped = TextUtil.wrap(text, bodyW);
            String contPrefix = " ".repeat(TextUtil.width(prefix));
            for (int i = 0; i < wrapped.size(); i++) {
                out.add(new LogRow(i == 0 ? prefix : contPrefix, prefixStyle, wrapped.get(i), bodyStyle, false));
            }
        }
        return out;
    }

    private Style outputStyle(String text) {
        String lower = text.toLowerCase(Locale.ROOT);
        if (lower.contains("error:") || lower.contains("undefined reference") || lower.contains("fatal:")
                || lower.startsWith("error") || lower.contains(": error ") || lower.contains("failed")) {
            return t.logError;
        }
        if (lower.contains("warning:") || lower.startsWith("warning")) {
            return t.logWarn;
        }
        if (lower.startsWith("ok ") || lower.startsWith("pass") || lower.contains(" passed") || lower.contains("all tests")) {
            return t.logSuccess;
        }
        return t.muted;
    }

    // ------------------------------------------------------------------
    // Overlays
    // ------------------------------------------------------------------

    private void drawOverlay(Canvas c, int cols, int rows, boolean wide) {
        switch (app.overlay) {
            case HELP -> drawHelp(c, cols, rows, wide);
            case CONFIRM_CLEAN -> drawConfirm(c, cols, rows, "Clean build outputs?",
                    List.of("This deletes " + cfg.buildDirRel() + "/ and " + cfg.stateDirRel() + "/, including",
                            "cached signatures and recent build history.",
                            "",
                            "Sources, docs and checked-in headers are not touched.",
                            "Targets that were built will rebuild from scratch."),
                    "y", "Yes, clean", "Cancel");
            case CONFIRM_QUIT -> drawConfirm(c, cols, rows, "Quit while building?",
                    List.of("A build is still running.",
                            "",
                            "Quitting cancels it and stops all worker processes.",
                            "Completed tasks keep their state; partial outputs are rebuilt next time."),
                    "y", "Cancel build and quit", "Keep building");
            default -> {
                // Nothing to draw.
            }
        }
    }

    private record HelpItem(String key, String label) {
    }

    private void drawHelp(Canvas c, int cols, int rows, boolean wide) {
        List<HelpItem> nav = List.of(
                new HelpItem("↑/↓  k/j", "Move selection or scroll the focused pane"),
                new HelpItem("Tab  Shift+Tab", "Switch focus: targets, tasks, history, log"),
                new HelpItem("←/→  h/l", "Switch focus (same as Tab)"),
                new HelpItem("PgUp  PgDn", "Move by a page"),
                new HelpItem("Home/End  g/G", "First or last item; End in the log follows output"),
                new HelpItem("Space", "Toggle multi-select on the highlighted target"),
                new HelpItem("Esc", "Clear multi-selection, resume log, or return to targets"));
        List<HelpItem> act = List.of(
                new HelpItem("Enter  r", "Build highlighted target, or all multi-selected targets"),
                new HelpItem("a", "Build every library, executable and generator"),
                new HelpItem("x  Ctrl+C", "Cancel the running build"),
                new HelpItem("c", "Clean build outputs and CEBS state (asks first)"),
                new HelpItem("?", "Open this help"),
                new HelpItem("q", "Quit (asks first if a build is running)"));

        int boxW = Math.min(cols - 4, wide ? 94 : 76);
        int pad = 2;
        int bodyW = boxW - pad * 2;
        int keyW = Math.min(19, Math.max(10, bodyW / 3));
        int labelX = keyW + 2;
        int labelW = Math.max(8, bodyW - labelX);

        List<String[]> lines = new ArrayList<>(); // {kind, key, label}
        lines.add(new String[] {"title", "NAVIGATE", ""});
        for (HelpItem item : nav) {
            addHelpItem(lines, item, labelW);
        }
        lines.add(new String[] {"blank", "", ""});
        lines.add(new String[] {"title", "BUILD", ""});
        for (HelpItem item : act) {
            addHelpItem(lines, item, labelW);
        }

        List<String> note = List.of(
                "Each task is cached by a SHA-256 signature of its command, inputs, and compiler depfile.",
                "Actions that open a window or need keyboard input are best run from the CLI, for example "
                        + "`./cebs run demo`, because the dashboard captures their output instead of handing "
                        + "them the terminal.");
        List<String> wrappedNote = new ArrayList<>();
        for (String n : note) {
            wrappedNote.addAll(TextUtil.wrap(n, bodyW - 2));
        }

        int innerRows = lines.size() + 1 + wrappedNote.size();
        int boxH = Math.min(rows - 2, innerRows + 4); // border + blank + close hint + border
        int bx = Math.max(0, (cols - boxW) / 2);
        int by = Math.max(0, (rows - boxH) / 2);

        c.fillRect(bx + 2, by + 1, boxW, boxH, t.screen);
        c.panel(bx, by, boxW, boxH, "CEBS Dashboard Help", "any key closes", t.overlayBorder, t.overlayTitle,
                t.panelMeta, t.overlayPanel, uni);
        int x = bx + pad;
        int row = by + 2;
        int bottom = by + boxH - 2 - 1; // leave the last inner row for the close hint
        for (String[] line : lines) {
            if (row > bottom) {
                break;
            }
            switch (line[0]) {
                case "title" -> c.textFitted(x, row, bodyW, plain(line[1]), t.overlayTitle, ell);
                case "blank" -> {
                    // Spacer row.
                }
                default -> {
                    c.text(x, row, TextUtil.padRight(TextUtil.truncate(plain(line[1]), keyW, ell), keyW), t.overlayKey);
                    c.textFitted(x + labelX, row, labelW, plain(line[2]), t.overlayKeyLabel, ell);
                }
            }
            row++;
        }
        if (!wrappedNote.isEmpty()) {
            row++;
            for (String line : wrappedNote) {
                if (row > bottom) {
                    break;
                }
                c.textFitted(x, row++, bodyW, plain(line), t.faint, ell);
            }
        }
        String closing = "Press any key to close";
        c.text(Math.max(x, bx + (boxW - TextUtil.width(closing)) / 2), by + boxH - 2, closing, t.overlayKeyLabel);
    }

    private void addHelpItem(List<String[]> lines, HelpItem item, int labelW) {
        List<String> wrapped = TextUtil.wrap(item.label(), labelW);
        if (wrapped.isEmpty()) {
            wrapped = List.of("");
        }
        for (int i = 0; i < wrapped.size(); i++) {
            lines.add(new String[] {"item", i == 0 ? item.key() : "", wrapped.get(i)});
        }
    }

    private void drawConfirm(Canvas c, int cols, int rows, String title, List<String> body,
                             String yesKey, String yesLabel, String noLabel) {
        int boxW = Math.min(cols - 4, 68);
        int textW = boxW - 6;
        List<String> lines = new ArrayList<>();
        for (String b : body) {
            if (b.isEmpty()) {
                lines.add("");
            } else {
                lines.addAll(TextUtil.wrap(b, textW));
            }
        }
        int boxH = Math.min(rows - 2, 2 + 1 + lines.size() + 1 + 1);
        int bx = Math.max(0, (cols - boxW) / 2);
        int by = Math.max(0, (rows - boxH) / 2);
        c.fillRect(bx + 2, by + 1, boxW, boxH, t.screen);
        c.panel(bx, by, boxW, boxH, title, "", t.overlayBorder, t.overlayTitle, t.panelMeta, t.overlayPanel, uni);
        int row = by + 2;
        int bottom = by + boxH - 2;
        for (String line : lines) {
            if (row > bottom) {
                break;
            }
            c.textFitted(bx + 3, row++, textW, line, t.overlayKeyLabel, ell);
        }
        if (bottom >= by + 2) {
            int x = bx + 3;
            x = c.text(x, bottom, " " + yesKey + " ", t.overlayKey);
            x = c.text(x + 1, bottom, yesLabel, t.overlayKeyLabel);
            x = c.text(x + 2, bottom, " Esc/N ", t.overlayKey);
            c.text(x + 1, bottom, noLabel, t.overlayKeyLabel);
        }
    }

    // ------------------------------------------------------------------
    // Shared decorations
    // ------------------------------------------------------------------

    private void scrollbar(Canvas c, int col, int top, int height, int start, int visible, int total, Style baseStyle) {
        if (height <= 0 || total <= visible) {
            return;
        }
        int thumb = clamp((int) Math.round((double) height * visible / total), 1, height);
        int maxStart = Math.max(1, total - visible);
        int offset = clamp((int) Math.round((double) (height - thumb) * clamp(start, 0, maxStart) / maxStart), 0, height - thumb);
        char thumbGlyph = uni ? '┃' : '#';
        for (int i = 0; i < thumb; i++) {
            c.putChar(col, top + offset + i, thumbGlyph, t.recolor(baseStyle, t.accentColor));
        }
    }

    private String glyph(String unicodeGlyph, String asciiGlyph) {
        return uni ? unicodeGlyph : asciiGlyph;
    }

    private String mark(String unicodeGlyph, String asciiGlyph) {
        return uni ? unicodeGlyph : asciiGlyph;
    }
}
