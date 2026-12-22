package dev.cardboard.cebs.tui;

import java.io.IOException;
import java.io.PrintStream;
import java.nio.charset.StandardCharsets;

/** Raw-mode terminal lifecycle using stty, with safe restore on exit. */
public final class TerminalSession implements AutoCloseable {
    public record Size(int cols, int rows) {
    }

    private static volatile Boolean stdinTty;
    private static volatile Boolean stdoutTty;
    private static volatile Boolean interactive;

    private final PrintStream out;
    private final String savedStty;
    private Thread shutdownHook;
    private boolean active;

    private TerminalSession(PrintStream out, String savedStty) {
        this.out = out;
        this.savedStty = savedStty;
    }

    public static boolean isStdinTty() {
        Boolean cached = stdinTty;
        if (cached == null) {
            cached = shellTest("test -t 0");
            stdinTty = cached;
        }
        return cached;
    }

    public static boolean isStdoutTty() {
        Boolean cached = stdoutTty;
        if (cached == null) {
            cached = shellTest("test -t 1");
            stdoutTty = cached;
        }
        return cached;
    }

    public static boolean isInteractive() {
        Boolean cached = interactive;
        if (cached == null) {
            cached = shellTest("test -t 0 && test -t 1 && test -t 2");
            interactive = cached;
        }
        return cached;
    }

    private static boolean shellTest(String script) {
        try {
            Process p = new ProcessBuilder("/bin/sh", "-c", script).inheritIO().start();
            return p.waitFor() == 0;
        } catch (IOException e) {
            return false;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return false;
        }
    }

    /** True when TERM looks like a terminal with at least 256-colour support. */
    public static boolean colors256() {
        String term = System.getenv("TERM");
        if (term == null) {
            return false;
        }
        term = term.toLowerCase();
        if (term.equals("dumb") || term.equals("linux") || term.equals("vt100") || term.equals("ansi")) {
            return false;
        }
        String ct = System.getenv("COLORTERM");
        return term.contains("256") || term.contains("xterm") || term.contains("kitty")
                || term.contains("alacritty") || term.contains("wezterm") || term.contains("foot")
                || term.contains("screen") || term.contains("tmux") || term.contains("truecolor")
                || (ct != null && !ct.isEmpty());
    }

    public static TerminalSession open(PrintStream out) throws IOException {
        if (!isInteractive()) {
            throw new IOException("standard input/output is not a terminal");
        }
        String saved = captureStty("-g < /dev/tty");
        if (saved == null || saved.isBlank()) {
            throw new IOException("stty could not read terminal settings");
        }
        TerminalSession session = new TerminalSession(out, saved.trim());
        session.enter();
        return session;
    }

    private void enter() throws IOException {
        int rc = runSttyWithInherit("stty -icanon -echo -isig -ixon -ixoff min 1 time 0 < /dev/tty");
        if (rc != 0) {
            throw new IOException("stty could not switch the terminal to raw input mode");
        }
        active = true;
        out.print("\u001B[?1049h\u001B[?25l\u001B[2J\u001B[H");
        out.print("\u001B[0m");
        out.flush();
        // The hook only matters for abnormal exits; close() normally removes it.
        shutdownHook = new Thread(this::close, "cebs-terminal-restore");
        Runtime.getRuntime().addShutdownHook(shutdownHook);
    }

    private static int runSttyWithInherit(String script) {
        try {
            Process p = new ProcessBuilder("/bin/sh", "-c", script).inheritIO().start();
            return p.waitFor();
        } catch (IOException e) {
            return 1;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return 130;
        }
    }

    private static String captureStty(String args) {
        try {
            Process p = new ProcessBuilder("/bin/sh", "-c", "stty " + args)
                    .redirectError(ProcessBuilder.Redirect.DISCARD).start();
            byte[] bytes = p.getInputStream().readAllBytes();
            int rc = p.waitFor();
            return rc == 0 ? new String(bytes, StandardCharsets.UTF_8).trim() : null;
        } catch (IOException e) {
            return null;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return null;
        }
    }

    public Size size() {
        String text = captureStty("size < /dev/tty");
        if (text != null) {
            String[] parts = text.trim().split("\\s+");
            if (parts.length == 2) {
                try {
                    int rows = Integer.parseInt(parts[0]);
                    int cols = Integer.parseInt(parts[1]);
                    if (cols > 0 && rows > 0) {
                        return new Size(cols, rows);
                    }
                } catch (NumberFormatException ignored) {
                    // Fall through to environment defaults.
                }
            }
        }
        int cols = parseIntEnv("COLUMNS", 120);
        int rows = parseIntEnv("LINES", 36);
        return new Size(Math.max(20, cols), Math.max(8, rows));
    }

    private static int parseIntEnv(String name, int fallback) {
        String value = System.getenv(name);
        if (value == null) {
            return fallback;
        }
        try {
            return Integer.parseInt(value.trim());
        } catch (NumberFormatException e) {
            return fallback;
        }
    }

    public boolean isActive() {
        return active;
    }

    public synchronized void writeFrame(String frame, boolean clearFirst) {
        if (!active) {
            return;
        }
        out.print("\u001B[?2026h");
        if (clearFirst) {
            out.print("\u001B[2J");
        }
        out.print(frame);
        out.print("\u001B[?2026l");
        out.flush();
    }

    @Override
    public synchronized void close() {
        if (!active) {
            return;
        }
        active = false;
        out.print("\u001B[0m\u001B[?25h\u001B[?1049l");
        out.flush();
        runSttyWithInherit("stty " + savedStty + " < /dev/tty");
        Thread h = shutdownHook;
        shutdownHook = null;
        if (h != null && Thread.currentThread() != h) {
            try {
                Runtime.getRuntime().removeShutdownHook(h);
            } catch (IllegalStateException ignored) {
                // JVM shutdown is already in progress.
            }
        }
    }
}
