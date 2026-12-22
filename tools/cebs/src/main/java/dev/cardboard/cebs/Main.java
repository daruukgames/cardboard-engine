package dev.cardboard.cebs;

import dev.cardboard.cebs.build.BuildException;
import dev.cardboard.cebs.build.BuildPlan;
import dev.cardboard.cebs.build.BuildResult;
import dev.cardboard.cebs.build.BuildRun;
import dev.cardboard.cebs.build.HistoryStore;
import dev.cardboard.cebs.build.PlainReporter;
import dev.cardboard.cebs.build.PlanBuilder;
import dev.cardboard.cebs.build.StateStore;
import dev.cardboard.cebs.build.TextUtil;
import dev.cardboard.cebs.config.ConfigException;
import dev.cardboard.cebs.config.ConfigLoader;
import dev.cardboard.cebs.config.ProjectConfig;
import dev.cardboard.cebs.config.TargetSpec;
import dev.cardboard.cebs.tui.TerminalSession;
import dev.cardboard.cebs.tui.TuiApp;

import java.io.FileDescriptor;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.PrintStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;
import java.util.stream.Stream;

/** CEBS command-line entry point. */
public final class Main {
    public static final String VERSION = "1.0.0";

    private static final String HELP = """
            CEBS - Cardboard Engine Build System %s

            USAGE
              cebs                         Open the interactive build dashboard (TUI)
              cebs tui [target]            Open the dashboard, optionally on a target
              cebs build [target...]       Build targets in plain mode (default: project defaults)
              cebs run [action...]         Build dependencies and run actions (default: run)
              cebs test                    Shortcut for `cebs run test`
              cebs plan [target...]        Print the ordered task graph without building
              cebs list                    List targets, groups and descriptions
              cebs clean                   Remove build outputs and CEBS state
              cebs doctor                  Check toolchain, libraries and terminal support
              cebs version                 Print the CEBS version
              cebs help                    Show this help

            OPTIONS
              -C, --directory DIR          Use DIR as the project directory
                  --config FILE            Use an alternate build file (default: cebs.toml)
              -j, --jobs N                 Number of parallel tasks (default: config / CPU count)
                  --force                  Rebuild every cacheable task (same as -B)
                  --verbose, -v            Print every command line
                  --plain                  Never open the TUI; use plain build output
                  --debug                  Compile with -O0 -g3
                  --release                Compile with -O3 -g
                  --no-color               Disable ANSI colour
                  --ascii                  Use ASCII-only glyphs in the TUI/plain output
                  --build-only             With `clean`, keep .cebs/state and signatures
              -h, --help                   Show this help
              -V, --version                Print the CEBS version

            EXAMPLES
              ./cebs                       Beautiful dashboard: pick a target, press Enter
              ./cebs build demo            Build the engine and the diorama demo
              ./cebs build all             Build every library, executable and generator (not actions)
              ./cebs run test              Build and run unit tests and render tests
              ./cebs -j 4 --force build    Rebuild everything with four workers
            """.formatted(VERSION);

    private Main() {
    }

    public static void main(String[] args) {
        PrintStream out = new PrintStream(new FileOutputStream(FileDescriptor.out), true, StandardCharsets.UTF_8);
        PrintStream err = new PrintStream(new FileOutputStream(FileDescriptor.err), true, StandardCharsets.UTF_8);
        int code = run(args, out, err);
        out.flush();
        err.flush();
        System.exit(code);
    }

    public static int run(String[] args, PrintStream out, PrintStream err) {
        Options options;
        try {
            options = Options.parse(args);
        } catch (ConfigException e) {
            err.println("cebs: " + e.getMessage());
            err.println("Try `cebs help`.");
            return 2;
        }
        if (options.help || "help".equals(options.command)) {
            out.print(HELP);
            return 0;
        }
        if (options.version || "version".equals(options.command)) {
            out.println("CEBS " + VERSION + " · Cardboard Engine Build System");
            return 0;
        }

        Path cwd = Path.of("").toAbsolutePath().normalize();
        String launcher = System.getProperty("cebs.launcher.root");
        Path launcherRoot = (launcher == null || launcher.isBlank()) ? null : Path.of(launcher).toAbsolutePath().normalize();
        Path base;
        if (options.directory != null) {
            base = cwd.resolve(options.directory).toAbsolutePath().normalize();
        } else if (ConfigLoader.findConfig(cwd) != null) {
            base = cwd;
        } else if (launcherRoot != null && ConfigLoader.findConfig(launcherRoot) != null) {
            base = launcherRoot;
        } else {
            base = cwd;
        }

        Path configFile;
        Path root;
        if (options.configFile != null) {
            configFile = base.resolve(options.configFile).toAbsolutePath().normalize();
            root = configFile.getParent() == null ? base : configFile.getParent();
        } else {
            configFile = ConfigLoader.findConfig(base);
            if (configFile == null) {
                configFile = base.resolve("cebs.toml");
            }
            root = base;
        }

        String command = options.command == null ? "tui" : options.command;
        int exit;
        try {
            ProjectConfig cfg = ConfigLoader.load(root, configFile, options.variableOverrides(), options.jobs);
            exit = switch (command) {
                case "tui" -> runTui(cfg, options, out, err);
                case "build", "b" -> runBuild(cfg, options.positionals, options, out, err);
                case "run" -> runActions(cfg, options.positionals, options, out, err);
                case "test" -> runTestShortcut(cfg, options, out, err);
                case "plan" -> runPlan(cfg, options, out, err);
                case "list", "ls" -> runList(cfg, options, out, err);
                case "clean" -> runClean(cfg, options, out, err);
                case "doctor" -> runDoctor(cfg, options, out, err);
                default -> {
                    err.println("cebs: unknown command '" + command + "'");
                    err.println("Try `cebs help`.");
                    yield 2;
                }
            };
            if (command.equals("build") || command.equals("b") || command.equals("run")
                    || command.equals("test") || command.equals("tui")) {
                // Surface probe warnings once per invocation on stderr so they
                // never disappear at the bottom of a long build.
                for (String warning : cfg.probeWarnings()) {
                    err.println("cebs: warning: " + warning);
                }
            }
            return exit;
        } catch (ConfigException | BuildException e) {
            err.println("cebs: " + e.getMessage());
            return 2;
        }
    }

    private static int runTui(ProjectConfig cfg, Options options, PrintStream out, PrintStream err) {
        if (options.positionals.size() > 1) {
            err.println("cebs: tui accepts at most one target name");
            return 2;
        }
        String initial = options.positionals.isEmpty() ? null : options.positionals.get(0);
        if (initial != null && !cfg.hasTarget(initial)) {
            err.println("cebs: unknown target '" + initial + "'");
            return 2;
        }
        if (!options.plain && TerminalSession.isInteractive()) {
            try {
                return TuiApp.run(cfg, initial, options.force, options.noColor, options.ascii, cfg.jobs(), out, err);
            } catch (IOException e) {
                err.println("cebs: cannot start the TUI: " + e.getMessage());
                err.println("cebs: falling back to plain output (use --plain to skip the TUI explicitly)");
            }
        } else if (!options.plain) {
            err.println("cebs: standard input/output is not a terminal; using plain output");
        }
        return runBuild(cfg, List.of(), options, out, err);
    }

    /** Expands the convenience name "all" into every non-action target. */
    private static List<String> expandTargets(ProjectConfig cfg, List<String> targets) {
        List<String> out = new ArrayList<>();
        for (String t : targets) {
            if (t.equals("all") && !cfg.hasTarget("all")) {
                for (TargetSpec spec : cfg.artifactTargets()) {
                    out.add(spec.name());
                }
            } else {
                out.add(t);
            }
        }
        return out;
    }

    private static int runBuild(ProjectConfig cfg, List<String> targets, Options options, PrintStream out, PrintStream err) {
        StateStore state = new StateStore(cfg.stateDir());
        BuildPlan plan;
        try {
            plan = new PlanBuilder(cfg, state).build(expandTargets(cfg, targets));
        } catch (ConfigException | BuildException e) {
            err.println("cebs: " + e.getMessage());
            return 2;
        }
        boolean color = colorEnabled(options, out);
        boolean unicode = !options.ascii && unicodeLocale();
        PlainReporter reporter = new PlainReporter(out, color, options.verbose, unicode);
        BuildRun run = new BuildRun(plan, cfg, cfg.jobs(), options.force, new HistoryStore(state), reporter);
        BuildResult result = run.execute();
        return result.success() ? 0 : (result.cancelled() ? 130 : 1);
    }

    private static int runActions(ProjectConfig cfg, List<String> names, Options options, PrintStream out, PrintStream err) {
        List<String> requested = names.isEmpty() ? List.of(defaultAction(cfg)) : names;
        List<String> actions = new ArrayList<>();
        for (String name : requested) {
            TargetSpec spec = cfg.target(name);
            String resolved = name;
            if (spec == null || !spec.isAction()) {
                // Convenience alias: `cebs run clouds` launches [action.run-clouds].
                TargetSpec alias = cfg.target("run-" + name);
                if (alias != null && alias.isAction()) {
                    resolved = "run-" + name;
                    spec = alias;
                }
            }
            if (spec == null) {
                err.println("cebs: unknown action '" + name + "'. Run `cebs list` to see actions.");
                return 2;
            }
            if (!spec.isAction()) {
                err.println("cebs: '" + name + "' is a " + spec.kind().configName()
                        + " target, not an action. Use `cebs build " + name + "` or try `cebs run " + name
                        + "` if an action named run-" + name + " exists.");
                return 2;
            }
            actions.add(resolved);
        }
        return runBuild(cfg, actions, options, out, err);
    }

    /** The action run by a bare `cebs run`: "run", then "run-demo", then a sole action. */
    private static String defaultAction(ProjectConfig cfg) {
        for (String candidate : List.of("run", "run-demo")) {
            TargetSpec spec = cfg.target(candidate);
            if (spec != null && spec.isAction()) {
                return candidate;
            }
        }
        List<String> all = new ArrayList<>();
        for (TargetSpec spec : cfg.targets().values()) {
            if (spec.isAction()) {
                all.add(spec.name());
            }
        }
        if (all.size() == 1) {
            return all.get(0);
        }
        throw new ConfigException("this project has no default action; pass one of: "
                + (all.isEmpty() ? "(none defined)" : String.join(", ", all)));
    }

    private static int runTestShortcut(ProjectConfig cfg, Options options, PrintStream out, PrintStream err) {
        if (!options.positionals.isEmpty()) {
            err.println("cebs: `cebs test` takes no extra arguments; use `cebs run test` or `cebs build TARGET`");
            return 2;
        }
        if (!cfg.hasTarget("test")) {
            err.println("cebs: this project has no action named 'test'");
            return 2;
        }
        return runBuild(cfg, List.of("test"), options, out, err);
    }

    private static int runPlan(ProjectConfig cfg, Options options, PrintStream out, PrintStream err) {
        BuildPlan plan;
        try {
            plan = new PlanBuilder(cfg, new StateStore(cfg.stateDir())).build(expandTargets(cfg, options.positionals));
        } catch (ConfigException | BuildException e) {
            err.println("cebs: " + e.getMessage());
            return 2;
        }
        boolean color = colorEnabled(options, out);
        out.println();
        out.println((color ? "\u001B[1m" : "") + "CEBS plan · " + cfg.name() + " " + cfg.version() + (color ? "\u001B[0m" : ""));
        out.println((color ? "\u001B[2m" : "") + "  " + plan.describe() + " · " + cfg.jobs() + " workers · build dir "
                + cfg.buildDirRel() + (options.force ? " · force" : "") + (color ? "\u001B[0m" : ""));
        out.println();
        int index = 1;
        int idxWidth = Integer.toString(plan.size()).length();
        for (var node : plan.nodes()) {
            String idx = TextUtil.padLeft(Integer.toString(index++), idxWidth);
            String badge = TextUtil.padRight(node.kindBadge(), 3);
            String target = TextUtil.padRight(node.target(), targetWidth(cfg));
            out.println("  " + idx + "  " + (color ? "\u001B[33m" : "") + badge + (color ? "\u001B[0m" : "")
                    + "  " + target + "  " + node.title());
            if (options.verbose) {
                out.println("        " + (color ? "\u001B[2m" : "") + node.commandLabel() + (color ? "\u001B[0m" : ""));
            }
        }
        out.println();
        return 0;
    }

    private static int targetWidth(ProjectConfig cfg) {
        int w = 8;
        for (TargetSpec spec : cfg.targets().values()) {
            w = Math.max(w, spec.name().length());
        }
        return Math.min(w, 24);
    }

    private static int runList(ProjectConfig cfg, Options options, PrintStream out, PrintStream err) {
        if (!options.positionals.isEmpty()) {
            err.println("cebs: `list` takes no arguments");
            return 2;
        }
        boolean color = colorEnabled(options, out);
        int nameW = 4;
        for (String name : cfg.targets().keySet()) {
            nameW = Math.max(nameW, name.length());
        }
        nameW = Math.min(nameW, 24);
        out.println();
        out.println((color ? "\u001B[1m" : "") + cfg.name() + " " + cfg.version() + (color ? "\u001B[0m" : "")
                + (color ? "\u001B[2m" : "") + " · " + cfg.targets().size() + " targets · default: "
                + String.join(", ", cfg.defaultTargets()) + (color ? "\u001B[0m" : ""));
        out.println();
        for (String group : cfg.groups()) {
            out.println((color ? "\u001B[33m\u001B[1m" : "") + group.toUpperCase() + (color ? "\u001B[0m" : ""));
            for (TargetSpec spec : cfg.targetsInGroup(group)) {
                String name = TextUtil.padRight(spec.name(), nameW);
                String kind = TextUtil.padRight(spec.kind().configName(), 8);
                String deps = spec.deps().isEmpty() ? "-" : String.join(", ", spec.deps());
                String detail = spec.description().isBlank() ? "" : spec.description();
                String extra = spec.kind() == TargetSpec.Kind.STATIC || spec.kind() == TargetSpec.Kind.EXE
                        ? " -> " + cfg.buildDirRel() + "/" + spec.output() : "";
                out.println("  " + (color ? "\u001B[1m" : "") + name + (color ? "\u001B[0m" : "") + "  "
                        + (color ? "\u001B[2m" : "") + kind + (color ? "\u001B[0m" : "") + "  "
                        + (color ? "\u001B[36m" : "") + deps + (color ? "\u001B[0m" : "") + "  " + detail + extra);
            }
            out.println();
        }
        return 0;
    }

    private static int runClean(ProjectConfig cfg, Options options, PrintStream out, PrintStream err) {
        if (!options.positionals.isEmpty()) {
            err.println("cebs: `clean` takes no positional arguments");
            return 2;
        }
        boolean color = colorEnabled(options, out);
        List<Path> targets = new ArrayList<>();
        targets.add(cfg.buildDir());
        if (!options.buildOnly) {
            targets.add(cfg.stateDir());
        }
        long[] removed = {0, 0};
        for (Path target : targets) {
            Path abs = target.toAbsolutePath().normalize();
            if (abs.equals(cfg.root()) || !abs.startsWith(cfg.root())) {
                err.println("cebs: refusing to remove '" + abs + "' because it is not a subdirectory of the project root");
                return 2;
            }
            try {
                if (Files.exists(abs)) {
                    try (Stream<Path> walk = Files.walk(abs)) {
                        List<Path> paths = walk.sorted(Comparator.reverseOrder()).toList();
                        for (Path p : paths) {
                            if (Files.isRegularFile(p)) {
                                removed[0]++;
                                try {
                                    removed[1] += Files.size(p);
                                } catch (IOException ignored) {
                                    // Size is informational only.
                                }
                            }
                            Files.deleteIfExists(p);
                        }
                    }
                }
            } catch (IOException e) {
                err.println("cebs: clean failed for " + cfg.display(abs) + ": " + e.getMessage());
                return 1;
            }
        }
        String mark = options.ascii || !unicodeLocale() ? "OK" : "✓";
        out.println((color ? "\u001B[32m\u001B[1m" : "") + " " + mark + " Clean complete"
                + (color ? "\u001B[0m" : "") + " · removed " + removed[0] + " files ("
                + TextUtil.formatBytes(removed[1]) + ") from "
                + String.join(" and ", targets.stream().map(cfg::display).toList()));
        return 0;
    }

    private static int runDoctor(ProjectConfig cfg, Options options, PrintStream out, PrintStream err) {
        if (!options.positionals.isEmpty()) {
            err.println("cebs: `doctor` takes no arguments");
            return 2;
        }
        boolean color = colorEnabled(options, out);
        boolean unicode = !options.ascii && unicodeLocale();
        String ok = unicode ? "✓" : "ok";
        String bad = unicode ? "✗" : "!!";
        String skip = unicode ? "–" : "-";
        String green = color ? "\u001B[32m" : "";
        String red = color ? "\u001B[31m" : "";
        String yellow = color ? "\u001B[33m" : "";
        String dim = color ? "\u001B[2m" : "";
        String bold = color ? "\u001B[1m" : "";
        String reset = color ? "\u001B[0m" : "";
        int issues = 0;

        out.println();
        out.println(bold + "CEBS doctor · " + cfg.name() + " " + cfg.version() + reset);
        out.println(dim + "  " + cfg.configDisplay() + " · " + cfg.buildDirRel() + " · " + cfg.jobs() + " workers" + reset);
        out.println();
        out.printf("  %-22s %-4s %s%n", "CHECK", "", "DETAIL");
        out.printf("  %-22s %-4s %s%n", "java", green + ok + reset,
                System.getProperty("java.version") + " (" + System.getProperty("java.vendor") + ")");
        String[][] compilers = {{"c compiler", cfg.cc()}, {"c++ compiler", cfg.cxx()}, {"archiver", cfg.ar()}};
        for (String[] item : compilers) {
            String first = firstLine(runCapture(cfg.root(), item[1] + " --version"));
            boolean found = first != null && !first.isBlank();
            if (!found) {
                issues++;
            }
            out.printf("  %-22s %-4s %s%n", item[0], found ? green + ok + reset : red + bad + reset,
                    found ? TextUtil.truncate(first, 70, "…") : "not found (" + item[1] + ")");
        }
        String pkg = firstLine(runCapture(cfg.root(), "pkg-config --version 2>/dev/null"));
        out.printf("  %-22s %-4s %s%n", "pkg-config", pkg == null || pkg.isBlank() ? yellow + skip + reset : green + ok + reset,
                pkg == null || pkg.isBlank() ? "not found (optional backends may drop out)" : pkg);
        String py = firstLine(runCapture(cfg.root(), "python3 --version 2>&1"));
        boolean pyOk = py != null && !py.isBlank();
        if (!pyOk) {
            issues++;
        }
        out.printf("  %-22s %-4s %s%n", "python3", pyOk ? green + ok + reset : red + bad + reset,
                pyOk ? py : "not found (shader/raytracer generators need it)");
        Map<String, String> vars = cfg.variables();
        probeRow(out, "glfw3", vars.get("glfw_libs"), "not detected (demos need GLFW)", green, yellow, skip, reset, ok);
        probeRow(out, "openal", vars.get("openal_libs"), "not detected (audio falls back to silent backend)", green, yellow, skip, reset, ok);
        probeRow(out, "python embed", vars.get("pyscript_libs"), "not detected (Python scripting builds stubs)", green, yellow, skip, reset, ok);
        boolean tty = TerminalSession.isInteractive();
        out.printf("  %-22s %-4s %s%n", "interactive TUI", tty ? green + ok + reset : yellow + skip + reset,
                tty ? "stdin/stdout is a terminal" + (TerminalSession.colors256() ? "" : " (basic colour)")
                        : "not a terminal; plain mode will be used");
        if (!cfg.probeWarnings().isEmpty()) {
            out.println();
            out.println(yellow + "  Probe notes" + reset);
            for (String warning : cfg.probeWarnings()) {
                out.println(yellow + "    · " + warning + reset);
            }
        }
        out.println();
        out.println(dim + "  CFLAGS   " + cfg.cflags() + reset);
        out.println(dim + "  CXXFLAGS " + cfg.cxxflags() + reset);
        out.println();
        if (issues == 0) {
            out.println("  " + green + bold + ok + " Ready to build" + reset + " · try `./cebs` or `./cebs build`");
        } else {
            out.println("  " + red + bold + bad + " " + issues + " required tool" + (issues == 1 ? " is" : "s are") + " missing" + reset);
        }
        out.println();
        return issues == 0 ? 0 : 1;
    }

    private static void probeRow(PrintStream out, String name, String value, String missing, String green,
                                 String yellow, String skip, String reset, String okMark) {
        boolean present = value != null && !value.isBlank();
        out.printf("  %-22s %-4s %s%n", name, present ? green + okMark + reset : yellow + skip + reset,
                present ? value : missing);
    }

    private static String runCapture(Path root, String command) {
        try {
            Process p = new ProcessBuilder("/bin/sh", "-c", command).directory(root.toFile())
                    .redirectErrorStream(true).start();
            String text = new String(p.getInputStream().readAllBytes(), StandardCharsets.UTF_8);
            p.waitFor();
            return text;
        } catch (IOException e) {
            return null;
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return null;
        }
    }

    private static String firstLine(String text) {
        if (text == null) {
            return null;
        }
        for (String line : text.split("\\R")) {
            if (!line.isBlank()) {
                return line.trim();
            }
        }
        return null;
    }

    private static boolean colorEnabled(Options options, PrintStream out) {
        if (options.noColor || System.getenv("NO_COLOR") != null) {
            return false;
        }
        String force = System.getenv("CLICOLOR_FORCE");
        if (force != null && !force.isEmpty() && !force.equals("0")) {
            return true;
        }
        String term = System.getenv("TERM");
        if (term == null || term.equals("dumb")) {
            return false;
        }
        return TerminalSession.isStdoutTty();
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
        String upper = lang.toUpperCase();
        return upper.contains("UTF-8") || upper.contains("UTF8");
    }

    private static final class Options {
        String command;
        final List<String> positionals = new ArrayList<>();
        Path directory;
        Path configFile;
        int jobs;
        boolean force;
        boolean verbose;
        boolean plain;
        boolean noColor;
        boolean ascii;
        boolean buildOnly;
        boolean help;
        boolean version;
        String debugMode;
        final Map<String, String> overrides = new LinkedHashMap<>();

        static Options parse(String[] args) {
            Options o = new Options();
            String debugMode = null;
            boolean afterDoubleDash = false;
            for (int i = 0; i < args.length; i++) {
                String arg = args[i];
                if (afterDoubleDash) {
                    o.positionals.add(arg);
                    continue;
                }
                if (arg.equals("--")) {
                    afterDoubleDash = true;
                    continue;
                }
                if (arg.equals("-h") || arg.equals("--help")) {
                    o.help = true;
                } else if (arg.equals("-V") || arg.equals("--version")) {
                    o.version = true;
                } else if (arg.equals("-C") || arg.equals("--directory")) {
                    o.directory = Path.of(requireValue(args, ++i, arg));
                } else if (arg.startsWith("--directory=")) {
                    o.directory = Path.of(arg.substring("--directory=".length()));
                } else if (arg.equals("--config")) {
                    o.configFile = Path.of(requireValue(args, ++i, arg));
                } else if (arg.startsWith("--config=")) {
                    o.configFile = Path.of(arg.substring("--config=".length()));
                } else if (arg.equals("-j") || arg.equals("--jobs")) {
                    o.jobs = parseJobs(requireValue(args, ++i, arg));
                } else if (arg.matches("-j\\d+")) {
                    o.jobs = parseJobs(arg.substring(2));
                } else if (arg.startsWith("--jobs=")) {
                    o.jobs = parseJobs(arg.substring("--jobs=".length()));
                } else if (arg.equals("--force") || arg.equals("-B")) {
                    o.force = true;
                } else if (arg.equals("--verbose") || arg.equals("-v")) {
                    o.verbose = true;
                } else if (arg.equals("--plain")) {
                    o.plain = true;
                } else if (arg.equals("--no-color")) {
                    o.noColor = true;
                } else if (arg.equals("--ascii")) {
                    o.ascii = true;
                } else if (arg.equals("--build-only")) {
                    o.buildOnly = true;
                } else if (arg.equals("--debug")) {
                    if ("release".equals(debugMode)) {
                        throw new ConfigException("--debug and --release cannot be combined");
                    }
                    debugMode = "debug";
                } else if (arg.equals("--release")) {
                    if ("debug".equals(debugMode)) {
                        throw new ConfigException("--debug and --release cannot be combined");
                    }
                    debugMode = "release";
                } else if (arg.startsWith("-") && arg.length() > 1) {
                    throw new ConfigException("unknown option '" + arg + "'");
                } else if (o.command == null) {
                    o.command = normalizeCommand(arg);
                    if (o.command == null) {
                        throw new ConfigException("unknown command '" + arg + "'. Try `cebs help`.");
                    }
                } else {
                    o.positionals.add(arg);
                }
            }
            if ("debug".equals(debugMode)) {
                o.overrides.put("opt", "-O0");
                o.overrides.put("debug", "-g3");
            } else if ("release".equals(debugMode)) {
                o.overrides.put("opt", "-O3");
                o.overrides.put("debug", "-g");
            }
            return o;
        }

        private static String normalizeCommand(String raw) {
            return switch (raw) {
                case "tui", "build", "b", "run", "test", "plan", "list", "ls", "clean", "doctor", "version", "help" -> raw;
                default -> null;
            };
        }

        private static String requireValue(String[] args, int index, String option) {
            if (index >= args.length) {
                throw new ConfigException("option " + option + " requires a value");
            }
            return args[index];
        }

        private static int parseJobs(String value) {
            try {
                int n = Integer.parseInt(value.trim());
                if (n < 1 || n > 512) {
                    throw new NumberFormatException();
                }
                return n;
            } catch (NumberFormatException e) {
                throw new ConfigException("--jobs expects an integer between 1 and 512 (got '" + value + "')");
            }
        }

        Map<String, String> variableOverrides() {
            return overrides;
        }
    }
}
