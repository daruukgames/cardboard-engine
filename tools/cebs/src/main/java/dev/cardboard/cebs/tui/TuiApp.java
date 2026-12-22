package dev.cardboard.cebs.tui;

import dev.cardboard.cebs.build.BuildListener;
import dev.cardboard.cebs.build.BuildNode;
import dev.cardboard.cebs.build.BuildPlan;
import dev.cardboard.cebs.build.BuildRecord;
import dev.cardboard.cebs.build.BuildResult;
import dev.cardboard.cebs.build.BuildRun;
import dev.cardboard.cebs.build.HistoryStore;
import dev.cardboard.cebs.build.LogLine;
import dev.cardboard.cebs.build.StateStore;
import dev.cardboard.cebs.build.PlanBuilder;
import dev.cardboard.cebs.config.ProjectConfig;
import dev.cardboard.cebs.config.TargetSpec;

import java.io.FileDescriptor;
import java.io.FileInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.PrintStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Locale;
import java.util.concurrent.BlockingQueue;
import java.util.concurrent.LinkedBlockingQueue;
import java.util.concurrent.TimeUnit;
import java.util.stream.Stream;

/**
 * Interactive terminal dashboard. This class owns all state and the keyboard
 * loop; {@link Dashboard} turns that state into frames.
 */
public final class TuiApp {
    enum Focus {
        TARGETS, BOARD, HISTORY, LOG
    }

    enum Overlay {
        NONE, HELP, CONFIRM_CLEAN, CONFIRM_QUIT
    }

    enum ToastKind {
        INFO, SUCCESS, WARN, ERROR
    }

    record Toast(String message, ToastKind kind, long expiresAt) {
    }

    /** A left-hand list row: either a group heading or a selectable target. */
    record Row(String group, TargetSpec spec) {
        boolean isGroup() {
            return spec == null;
        }
    }

    final ProjectConfig cfg;
    final Theme theme;
    final int jobs;
    final boolean force;
    final PrintStream err;

    final List<Row> rows = new ArrayList<>();
    final List<Integer> targetRows = new ArrayList<>();
    final LinkedHashSet<String> multiSelect = new LinkedHashSet<>();

    int selectedRow;
    int leftScroll;
    int targetPage = 10;

    Focus focus = Focus.TARGETS;
    Overlay overlay = Overlay.NONE;
    Toast toast;

    boolean wideLayout = true;

    // Rendering hints written by Dashboard so paging keys know their sizes.
    int boardRenderedTop;
    int boardPage = 8;
    int historyVisibleRows = 6;
    int logPage = 8;
    int logMaxScroll;
    int logTotalRows;

    // Build state (owned by the UI thread; worker callbacks only set uiDirty).
    BuildRun activeRun;
    BuildRun displayedRun;
    boolean building;
    boolean cancelRequested;
    boolean quitAfterBuild;
    volatile boolean buildThreadDone;
    volatile Throwable buildFailure;
    volatile boolean uiDirty;
    BuildResult lastResult;
    String lastFailureMessage;

    boolean boardManual;
    int boardTop;

    final HistoryStore historyStore;
    List<BuildRecord> history = List.of();
    int historyScroll;

    int logScroll;

    boolean running = true;
    private BlockingQueue<Key> keys;
    private Thread inputThread;

    TuiApp(ProjectConfig cfg, Theme theme, int jobs, boolean force, String initialTarget, PrintStream err) throws IOException {
        this.cfg = cfg;
        this.theme = theme;
        this.jobs = Math.max(1, jobs);
        this.force = force;
        this.err = err;
        this.historyStore = new HistoryStore(new StateStore(cfg.stateDir()));
        buildRows();
        selectInitial(initialTarget);
        reloadHistory();
        if (!cfg.probeWarnings().isEmpty()) {
            setToast(ToastKind.WARN, "Probe note: " + cfg.probeWarnings().get(0), 7000);
        }
    }

    public static int run(ProjectConfig cfg, String initialTarget, boolean force, boolean noColor, boolean ascii,
                          int jobs, PrintStream out, PrintStream err) throws IOException {
        boolean noColorEnv = System.getenv("NO_COLOR") != null;
        boolean color = !noColor && !noColorEnv && TerminalSession.colors256();
        String colorTerm = System.getenv("COLORTERM");
        boolean truecolor = color && colorTerm != null
                && (colorTerm.toLowerCase(Locale.ROOT).contains("truecolor")
                || colorTerm.toLowerCase(Locale.ROOT).contains("24bit"));
        boolean unicode = !ascii && unicodeLocale();
        Theme theme = new Theme(color, truecolor, unicode);

        TerminalSession session = TerminalSession.open(out);
        TuiApp app = null;
        try {
            app = new TuiApp(cfg, theme, jobs, force, initialTarget, err);
            app.attachInput();
            return app.loop(session);
        } finally {
            if (app != null) {
                app.shutdownBuild();
            }
            session.close();
        }
    }

    private static boolean unicodeLocale() {
        String lang = System.getenv("LC_ALL");
        if (lang == null || lang.isEmpty()) {
            lang = System.getenv("LC_CTYPE");
        }
        if (lang == null || lang.isEmpty()) {
            lang = System.getenv("LANG");
        }
        if (lang == null || lang.isEmpty()) {
            lang = System.getProperty("stdout.encoding", "");
        }
        String upper = lang.toUpperCase(Locale.ROOT);
        return upper.contains("UTF-8") || upper.contains("UTF8");
    }

    // ------------------------------------------------------------------
    // Target list
    // ------------------------------------------------------------------

    private void buildRows() {
        for (String group : cfg.groups()) {
            rows.add(new Row(group, null));
            for (TargetSpec spec : cfg.targetsInGroup(group)) {
                targetRows.add(rows.size());
                rows.add(new Row(group, spec));
            }
        }
        if (!targetRows.isEmpty()) {
            selectedRow = targetRows.get(0);
        }
    }

    private void selectInitial(String initialTarget) {
        if (targetRows.isEmpty()) {
            return;
        }
        if (initialTarget != null) {
            for (int row : targetRows) {
                if (rows.get(row).spec().name().equals(initialTarget)) {
                    selectedRow = row;
                    return;
                }
            }
        }
        for (String preferred : cfg.defaultTargets()) {
            for (int row : targetRows) {
                if (rows.get(row).spec().name().equals(preferred)) {
                    selectedRow = row;
                    return;
                }
            }
        }
    }

    TargetSpec selectedSpec() {
        if (selectedRow < 0 || selectedRow >= rows.size()) {
            return null;
        }
        return rows.get(selectedRow).spec();
    }

    /** Targets that Enter/r would build: the multi-selection, or the highlighted target. */
    List<String> selectedTargets() {
        if (!multiSelect.isEmpty()) {
            return new ArrayList<>(multiSelect);
        }
        TargetSpec spec = selectedSpec();
        return spec == null ? List.of() : List.of(spec.name());
    }

    private int selectedTargetIndex() {
        int idx = targetRows.indexOf(selectedRow);
        return idx < 0 ? 0 : idx;
    }

    void ensureTargetVisible(int visibleRows) {
        if (visibleRows <= 0 || rows.isEmpty()) {
            targetPage = Math.max(1, visibleRows);
            return;
        }
        targetPage = visibleRows;
        if (selectedRow < leftScroll) {
            leftScroll = selectedRow;
        } else if (selectedRow >= leftScroll + visibleRows) {
            leftScroll = selectedRow - visibleRows + 1;
        }
        leftScroll = Math.max(0, Math.min(leftScroll, Math.max(0, rows.size() - visibleRows)));
    }

    private void moveSelection(int delta) {
        if (targetRows.isEmpty()) {
            return;
        }
        int idx = Math.max(0, Math.min(targetRows.size() - 1, selectedTargetIndex() + delta));
        selectedRow = targetRows.get(idx);
    }

    private void firstTarget() {
        if (!targetRows.isEmpty()) {
            selectedRow = targetRows.get(0);
        }
    }

    private void lastTarget() {
        if (!targetRows.isEmpty()) {
            selectedRow = targetRows.get(targetRows.size() - 1);
        }
    }

    private void toggleMulti() {
        TargetSpec spec = selectedSpec();
        if (spec == null) {
            return;
        }
        if (!multiSelect.remove(spec.name())) {
            multiSelect.add(spec.name());
            moveSelection(1);
        }
    }

    // ------------------------------------------------------------------
    // History / toast / focus
    // ------------------------------------------------------------------

    void reloadHistory() {
        history = List.copyOf(historyStore.recent(40));
        if (historyScroll > maxHistoryScroll()) {
            historyScroll = maxHistoryScroll();
        }
    }

    private int maxHistoryScroll() {
        return Math.max(0, history.size() - Math.max(1, historyVisibleRows));
    }

    void setToast(ToastKind kind, String message, long millis) {
        toast = new Toast(message == null ? "" : message, kind, System.currentTimeMillis() + Math.max(500, millis));
    }

    void setToast(ToastKind kind, String message) {
        setToast(kind, message, kind == ToastKind.ERROR ? 7000 : 4500);
    }

    private List<Focus> focusOrder() {
        List<Focus> order = new ArrayList<>();
        order.add(Focus.TARGETS);
        order.add(Focus.BOARD);
        if (wideLayout) {
            order.add(Focus.HISTORY);
        }
        order.add(Focus.LOG);
        return order;
    }

    private void cycleFocus(int direction) {
        List<Focus> order = focusOrder();
        int idx = order.indexOf(focus);
        if (idx < 0) {
            focus = order.get(0);
            return;
        }
        int next = Math.floorMod(idx + direction, order.size());
        focus = order.get(next);
    }

    // ------------------------------------------------------------------
    // Build lifecycle
    // ------------------------------------------------------------------

    private final class UiListener implements BuildListener {
        @Override
        public void onBuildStarted(BuildRun run) {
            uiDirty = true;
        }

        @Override
        public void onNodeStarted(BuildRun run, BuildNode node) {
            uiDirty = true;
        }

        @Override
        public void onNodeFinished(BuildRun run, BuildNode node) {
            uiDirty = true;
        }

        @Override
        public void onNodeSkipped(BuildRun run, BuildNode node) {
            uiDirty = true;
        }

        @Override
        public void onLog(BuildRun run, LogLine line) {
            uiDirty = true;
        }

        @Override
        public void onBuildFinished(BuildRun run, BuildResult result) {
            uiDirty = true;
        }
    }

    private void startSelected() {
        if (building) {
            setToast(ToastKind.WARN, "A build is already running · press x to cancel it");
            return;
        }
        List<String> targets = selectedTargets();
        if (targets.isEmpty()) {
            setToast(ToastKind.WARN, "No target selected");
            return;
        }
        startBuild(targets);
    }

    private void startAllArtifacts() {
        if (building) {
            setToast(ToastKind.WARN, "A build is already running · press x to cancel it");
            return;
        }
        List<String> names = new ArrayList<>();
        for (TargetSpec spec : cfg.artifactTargets()) {
            names.add(spec.name());
        }
        if (names.isEmpty()) {
            setToast(ToastKind.WARN, "This project defines no buildable artifacts");
            return;
        }
        startBuild(names);
    }

    private void startBuild(List<String> targets) {
        BuildPlan plan;
        try {
            plan = new PlanBuilder(cfg, new StateStore(cfg.stateDir())).build(targets);
        } catch (RuntimeException e) {
            setToast(ToastKind.ERROR, e.getMessage() == null ? "Could not create the build plan" : e.getMessage(), 8000);
            return;
        }
        BuildRun run = new BuildRun(plan, cfg, jobs, force, historyStore, new UiListener());
        activeRun = run;
        displayedRun = run;
        building = true;
        cancelRequested = false;
        quitAfterBuild = false;
        buildThreadDone = false;
        buildFailure = null;
        lastResult = null;
        lastFailureMessage = null;
        boardManual = false;
        boardTop = 0;
        historyScroll = 0;
        logScroll = 0;
        uiDirty = true;
        Thread thread = new Thread(() -> {
            Throwable failure = null;
            try {
                run.execute();
            } catch (Throwable t) {
                failure = t;
            } finally {
                buildFailure = failure;
                buildThreadDone = true;
                uiDirty = true;
            }
        }, "cebs-tui-build");
        thread.setDaemon(true);
        thread.start();
    }

    private void requestCancel() {
        if (!building || activeRun == null) {
            setToast(ToastKind.INFO, "Nothing is building right now");
            return;
        }
        if (cancelRequested) {
            setToast(ToastKind.INFO, "Already cancelling · press q to quit once workers stop");
            return;
        }
        cancelRequested = true;
        setToast(ToastKind.INFO, "Cancelling build · waiting for running tasks to stop");
    }

    private void checkBuildDone() {
        if (!building || !buildThreadDone) {
            return;
        }
        building = false;
        cancelRequested = false;
        BuildRun run = activeRun;
        Throwable failure = buildFailure;
        activeRun = null;
        BuildResult result = run == null ? null : run.result();
        if (result == null) {
            String message = failure == null ? "build thread ended without a result"
                    : failure.getClass().getSimpleName() + ": " + failure.getMessage();
            lastFailureMessage = message;
            lastResult = null;
            setToast(ToastKind.ERROR, "Build crashed: " + message, 8000);
        } else {
            lastResult = result;
            lastFailureMessage = null;
            reloadHistory();
            if (result.cancelled()) {
                setToast(ToastKind.WARN, result.summary());
            } else if (result.success()) {
                setToast(ToastKind.SUCCESS, result.summary());
            } else {
                String first = result.failedTaskTitles().isEmpty() ? "" : " · " + result.failedTaskTitles().get(0);
                setToast(ToastKind.ERROR, result.summary() + first, 8000);
            }
        }
        if (quitAfterBuild) {
            quitAfterBuild = false;
            running = false;
        }
        uiDirty = true;
    }

    /** Used by the finally block in run(): stop workers before restoring the terminal. */
    private void shutdownBuild() {
        BuildRun run = activeRun;
        if (run != null && building) {
            run.cancel();
            long deadline = System.currentTimeMillis() + 1500;
            while (!buildThreadDone && System.currentTimeMillis() < deadline) {
                try {
                    Thread.sleep(25);
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    break;
                }
            }
        }
    }

    // ------------------------------------------------------------------
    // Clean
    // ------------------------------------------------------------------

    private void requestClean() {
        if (building) {
            setToast(ToastKind.WARN, "Wait for the running build to finish, or cancel it with x");
            return;
        }
        overlay = Overlay.CONFIRM_CLEAN;
    }

    private void performClean() {
        List<Path> targets = List.of(cfg.buildDir(), cfg.stateDir());
        long files = 0;
        long bytes = 0;
        for (Path target : targets) {
            Path abs = target.toAbsolutePath().normalize();
            if (abs.equals(cfg.root()) || !abs.startsWith(cfg.root())) {
                setToast(ToastKind.ERROR, "Refusing to remove '" + abs + "': it is not inside the project root", 8000);
                return;
            }
            try {
                if (!Files.exists(abs)) {
                    continue;
                }
                List<Path> paths;
                try (Stream<Path> walk = Files.walk(abs)) {
                    paths = walk.sorted(Comparator.reverseOrder()).toList();
                }
                for (Path p : paths) {
                    if (Files.isRegularFile(p)) {
                        files++;
                        try {
                            bytes += Files.size(p);
                        } catch (IOException ignored) {
                            // Size is informational only.
                        }
                    }
                    Files.deleteIfExists(p);
                }
            } catch (IOException e) {
                setToast(ToastKind.ERROR, "Clean failed for " + cfg.display(abs) + ": " + e.getMessage(), 8000);
                return;
            }
        }
        displayedRun = null;
        activeRun = null;
        lastResult = null;
        lastFailureMessage = null;
        boardManual = false;
        boardTop = 0;
        logScroll = 0;
        historyScroll = 0;
        history = List.of();
        focus = Focus.TARGETS;
        setToast(ToastKind.SUCCESS, "Clean complete · removed " + files + " files ("
                + dev.cardboard.cebs.build.TextUtil.formatBytes(bytes) + ") from "
                + cfg.buildDirRel() + " and " + cfg.stateDirRel());
    }

    // ------------------------------------------------------------------
    // Main loop
    // ------------------------------------------------------------------

    private void attachInput() {
        keys = new LinkedBlockingQueue<>();
        InputStream in = new FileInputStream(FileDescriptor.in);
        inputThread = new Thread(() -> {
            try {
                while (running) {
                    Key key = readKey(in);
                    keys.put(key);
                    if (key == Key.EOF) {
                        break;
                    }
                }
            } catch (IOException e) {
                try {
                    keys.put(Key.EOF);
                } catch (InterruptedException ignored) {
                    Thread.currentThread().interrupt();
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
            }
        }, "cebs-tui-input");
        inputThread.setDaemon(true);
        inputThread.start();
    }

    private int loop(TerminalSession session) throws IOException {
        Dashboard dashboard = new Dashboard(this);
        TerminalSession.Size size = session.size();
        long lastSizeCheck = 0;
        long lastFrame = 0;
        boolean clearFirst = true;
        boolean dirty = true;
        while (running) {
            try {
                Key key = keys.poll(70, TimeUnit.MILLISECONDS);
                while (key != null && running) {
                    handleKey(key);
                    // Worker callbacks flip uiDirty themselves; an idle key press
                    // has to request its own repaint.
                    uiDirty = true;
                    key = keys.poll();
                }
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                running = false;
                break;
            }
            if (uiDirty) {
                uiDirty = false;
                dirty = true;
            }
            checkBuildDone();
            if (!running) {
                break;
            }
            if (cancelRequested && building && activeRun != null) {
                activeRun.cancel();
            }
            long now = System.currentTimeMillis();
            if (now - lastSizeCheck >= 220) {
                lastSizeCheck = now;
                TerminalSession.Size fresh = session.size();
                if (fresh.cols() != size.cols() || fresh.rows() != size.rows()) {
                    size = fresh;
                    clearFirst = true;
                    dirty = true;
                    if (!Dashboard.isWide(size.cols(), size.rows()) && focus == Focus.HISTORY) {
                        focus = Focus.TARGETS;
                    }
                }
            }
            if (toast != null && now >= toast.expiresAt()) {
                toast = null;
                dirty = true;
            }
            boolean animate = building;
            if (dirty || (animate && now - lastFrame >= 80)) {
                Canvas canvas = new Canvas(size.cols(), size.rows(), theme.screen);
                dashboard.draw(canvas, size.cols(), size.rows());
                session.writeFrame(canvas.render(theme), clearFirst);
                clearFirst = false;
                dirty = false;
                lastFrame = now;
            }
        }
        return 0;
    }

    // ------------------------------------------------------------------
    // Keyboard handling
    // ------------------------------------------------------------------

    private void handleKey(Key key) {
        if (key == Key.EOF) {
            cancelForExit();
            running = false;
            return;
        }
        if (overlay != Overlay.NONE) {
            handleOverlayKey(key);
            return;
        }
        switch (key.name()) {
            case "ctrl-c" -> {
                if (building) {
                    if (cancelRequested) {
                        overlay = Overlay.CONFIRM_QUIT;
                    } else {
                        requestCancel();
                    }
                } else {
                    running = false;
                }
                return;
            }
            case "tab" -> {
                cycleFocus(1);
                return;
            }
            case "shift-tab" -> {
                cycleFocus(-1);
                return;
            }
            case "up" -> {
                vertical(-1);
                return;
            }
            case "down" -> {
                vertical(1);
                return;
            }
            case "pgup" -> {
                page(-1);
                return;
            }
            case "pgdn" -> {
                page(1);
                return;
            }
            case "home" -> {
                jumpStart();
                return;
            }
            case "end" -> {
                jumpEnd();
                return;
            }
            case "left" -> {
                cycleFocus(-1);
                return;
            }
            case "right" -> {
                cycleFocus(1);
                return;
            }
            case "space" -> {
                if (focus == Focus.TARGETS) {
                    toggleMulti();
                }
                return;
            }
            case "enter" -> {
                if (focus == Focus.TARGETS) {
                    startSelected();
                } else {
                    focus = Focus.TARGETS;
                }
                return;
            }
            case "esc" -> {
                escapePressed();
                return;
            }
            case "char" -> handleChar(key.text());
            default -> {
                // Backspace and unknown keys are intentionally ignored.
            }
        }
    }

    private void handleChar(String text) {
        if (text == null || text.isEmpty()) {
            return;
        }
        switch (text) {
            case "q", "Q" -> requestQuit();
            case "?" -> overlay = Overlay.HELP;
            case "r", "R" -> {
                if (focus == Focus.TARGETS) {
                    startSelected();
                }
            }
            case "a", "A" -> startAllArtifacts();
            case "x", "X" -> requestCancel();
            case "c", "C" -> requestClean();
            case "j" -> vertical(1);
            case "k" -> vertical(-1);
            case "h" -> cycleFocus(-1);
            case "l" -> cycleFocus(1);
            case "g" -> jumpStart();
            case "G" -> jumpEnd();
            default -> {
                // Other characters are ignored.
            }
        }
    }

    private void requestQuit() {
        if (building) {
            overlay = Overlay.CONFIRM_QUIT;
        } else {
            running = false;
        }
    }

    private void cancelForExit() {
        if (building && activeRun != null) {
            cancelRequested = true;
            activeRun.cancel();
        }
    }

    private void handleOverlayKey(Key key) {
        Overlay current = overlay;
        overlay = Overlay.NONE;
        if (key == Key.EOF) {
            cancelForExit();
            running = false;
            return;
        }
        if (current == Overlay.HELP) {
            return;
        }
        if (key.name().equals("char") && (key.text().equals("y") || key.text().equals("Y"))) {
            if (current == Overlay.CONFIRM_CLEAN) {
                performClean();
            } else if (current == Overlay.CONFIRM_QUIT) {
                quitAfterBuild = true;
                cancelRequested = true;
                if (activeRun != null) {
                    activeRun.cancel();
                }
                if (!building) {
                    running = false;
                } else {
                    setToast(ToastKind.INFO, "Stopping workers, then quitting…", 10000);
                }
            }
            return;
        }
        if (key.name().equals("esc") || (key.name().equals("char") && (key.text().equals("n") || key.text().equals("N")))
                || key.name().equals("ctrl-c")) {
            return;
        }
        // Any other key keeps the overlay open? No: help closes on any key, confirmations act as cancel.
        if (current == Overlay.CONFIRM_CLEAN || current == Overlay.CONFIRM_QUIT) {
            overlay = current;
        }
    }

    private void escapePressed() {
        if (!multiSelect.isEmpty()) {
            multiSelect.clear();
            setToast(ToastKind.INFO, "Multi-selection cleared");
        } else if (focus == Focus.LOG && logScroll > 0) {
            logScroll = 0;
        } else if (focus != Focus.TARGETS) {
            focus = Focus.TARGETS;
        }
    }

    /** Up/down style movement in the focused pane. */
    private void vertical(int delta) {
        switch (focus) {
            case TARGETS -> moveSelection(delta);
            case BOARD -> {
                prepareBoardManual();
                int max = Math.max(0, boardSize() - Math.max(1, boardPage));
                boardTop = clamp(boardTop + delta, 0, max);
            }
            case HISTORY -> historyScroll = clamp(historyScroll + delta, 0, maxHistoryScroll());
            case LOG -> logScroll = clamp(logScroll - delta, 0, logMaxScroll);
        }
    }

    private void page(int direction) {
        switch (focus) {
            case TARGETS -> moveSelection(direction * Math.max(1, targetPage - 1));
            case BOARD -> {
                prepareBoardManual();
                int step = Math.max(1, boardPage - 1);
                int max = Math.max(0, boardSize() - Math.max(1, boardPage));
                boardTop = clamp(boardTop + direction * step, 0, max);
            }
            case HISTORY -> historyScroll = clamp(historyScroll + direction * Math.max(1, historyVisibleRows),
                    0, maxHistoryScroll());
            case LOG -> logScroll = clamp(logScroll - direction * Math.max(1, logPage), 0, logMaxScroll);
        }
    }

    private void jumpStart() {
        switch (focus) {
            case TARGETS -> firstTarget();
            case BOARD -> {
                prepareBoardManual();
                boardTop = 0;
            }
            case HISTORY -> historyScroll = 0;
            case LOG -> logScroll = logMaxScroll;
        }
    }

    private void jumpEnd() {
        switch (focus) {
            case TARGETS -> lastTarget();
            case BOARD -> {
                prepareBoardManual();
                boardTop = Math.max(0, boardSize() - Math.max(1, boardPage));
            }
            case HISTORY -> historyScroll = maxHistoryScroll();
            case LOG -> logScroll = 0;
        }
    }

    private void prepareBoardManual() {
        if (!boardManual) {
            boardManual = true;
            boardTop = boardRenderedTop;
        }
    }

    private int boardSize() {
        return displayedRun == null ? 0 : displayedRun.plan().size();
    }

    private static int clamp(int value, int min, int max) {
        return Math.max(min, Math.min(max, value));
    }

    // ------------------------------------------------------------------
    // Raw key decoding
    // ------------------------------------------------------------------

    record Key(String name, String text) {
        static final Key UP = new Key("up", null);
        static final Key DOWN = new Key("down", null);
        static final Key LEFT = new Key("left", null);
        static final Key RIGHT = new Key("right", null);
        static final Key HOME = new Key("home", null);
        static final Key END = new Key("end", null);
        static final Key PGUP = new Key("pgup", null);
        static final Key PGDN = new Key("pgdn", null);
        static final Key TAB = new Key("tab", null);
        static final Key SHIFT_TAB = new Key("shift-tab", null);
        static final Key ENTER = new Key("enter", null);
        static final Key SPACE = new Key("space", null);
        static final Key ESC = new Key("esc", null);
        static final Key BACKSPACE = new Key("backspace", null);
        static final Key CTRL_C = new Key("ctrl-c", null);
        static final Key EOF = new Key("eof", null);
        static final Key UNKNOWN = new Key("unknown", null);
    }

    private static Key readKey(InputStream in) throws IOException {
        int b = in.read();
        if (b < 0) {
            return Key.EOF;
        }
        switch (b) {
            case 3:
                return Key.CTRL_C;
            case 9:
                return Key.TAB;
            case 10:
            case 13:
                return Key.ENTER;
            case 27:
                return readEscape(in);
            case 8:
            case 127:
                return Key.BACKSPACE;
            case 32:
                return Key.SPACE;
            default:
                break;
        }
        if (b < 0x20) {
            return Key.UNKNOWN;
        }
        if (b < 0x80) {
            return new Key("char", String.valueOf((char) b));
        }
        int length = (b >> 5) == 0x6 ? 2 : (b >> 4) == 0xE ? 3 : (b >> 3) == 0x1E ? 4 : 1;
        byte[] bytes = new byte[length];
        bytes[0] = (byte) b;
        for (int i = 1; i < length; i++) {
            int next = readWithTimeout(in, 20);
            if (next < 0) {
                return Key.UNKNOWN;
            }
            bytes[i] = (byte) next;
        }
        String text = new String(bytes, StandardCharsets.UTF_8);
        if (text.length() == 1 && (text.charAt(0) < 0x20 || text.charAt(0) == 0x7f)) {
            return Key.UNKNOWN;
        }
        return new Key("char", text);
    }

    private static Key readEscape(InputStream in) throws IOException {
        int next = readWithTimeout(in, 35);
        if (next == -2 || next == -1) {
            return Key.ESC;
        }
        if (next != '[' && next != 'O') {
            return Key.ESC;
        }
        StringBuilder params = new StringBuilder();
        for (int i = 0; i < 16; i++) {
            int c = readWithTimeout(in, 35);
            if (c < 0) {
                return Key.ESC;
            }
            char ch = (char) c;
            if (ch >= 0x40 && ch <= 0x7e) {
                switch (ch) {
                    case 'A':
                        return Key.UP;
                    case 'B':
                        return Key.DOWN;
                    case 'C':
                        return Key.RIGHT;
                    case 'D':
                        return Key.LEFT;
                    case 'H':
                        return Key.HOME;
                    case 'F':
                        return Key.END;
                    case 'Z':
                        return Key.SHIFT_TAB;
                    case '~':
                        return tildeKey(params.toString());
                    default:
                        return Key.UNKNOWN;
                }
            }
            params.append(ch);
        }
        return Key.ESC;
    }

    private static Key tildeKey(String params) {
        String code = params;
        int semicolon = code.indexOf(';');
        if (semicolon >= 0) {
            code = code.substring(0, semicolon);
        }
        return switch (code) {
            case "1", "7" -> Key.HOME;
            case "4", "8" -> Key.END;
            case "5" -> Key.PGUP;
            case "6" -> Key.PGDN;
            default -> Key.UNKNOWN;
        };
    }

    /**
     * Reads one byte, waiting up to {@code timeoutMillis} for it to become
     * available. Returns -2 on timeout and -1 on end of input.
     */
    private static int readWithTimeout(InputStream in, long timeoutMillis) throws IOException {
        long deadline = System.nanoTime() + timeoutMillis * 1_000_000L;
        while (in.available() == 0) {
            if (System.nanoTime() >= deadline) {
                return -2;
            }
            try {
                Thread.sleep(3);
            } catch (InterruptedException e) {
                Thread.currentThread().interrupt();
                return -1;
            }
        }
        return in.read();
    }
}
