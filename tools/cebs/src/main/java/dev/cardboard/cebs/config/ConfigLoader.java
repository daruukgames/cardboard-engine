package dev.cardboard.cebs.config;

import dev.cardboard.cebs.config.TargetSpec.Kind;

import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Reads, probes and validates cebs.toml into an immutable ProjectConfig. */
public final class ConfigLoader {
    private static final Set<String> TOP_KEYS =
            Set.of("project", "build", "probes", "vars", "toolchain", "target", "action");
    private static final Set<String> TOOLCHAIN_KEYS =
            Set.of("cc", "cxx", "ar", "opt", "debug", "cflags", "cxxflags");
    private static final Set<String> TARGET_KEYS = Set.of(
            "kind", "group", "description", "output", "deps", "sources", "exclude", "includes",
            "cflags", "cxxflags", "libs", "ldflags", "linker", "inputs", "outputs",
            "command", "commands", "object_deps");
    private static final Set<String> ACTION_KEYS =
            Set.of("group", "description", "deps", "commands");

    private ConfigLoader() {
    }

    public static Path findConfig(Path root) {
        Path candidate = root.resolve("cebs.toml");
        return Files.isRegularFile(candidate) ? candidate : null;
    }

    /**
     * @param overrides variable overrides from the command line (for example opt/debug)
     * @param jobsOverride positive job count, or 0/-1 to use the project default
     */
    public static ProjectConfig load(Path root, Path configFile, Map<String, String> overrides, int jobsOverride) {
        Path absRoot = root.toAbsolutePath().normalize();
        Path absConfig = configFile.toAbsolutePath().normalize();
        if (!Files.isRegularFile(absConfig)) {
            throw new ConfigException("no " + absConfig.getFileName() + " found in " + absRoot
                    + " (run CEBS from the project root or pass --config PATH)");
        }
        String configDisplay = display(absRoot, absConfig);
        String text;
        try {
            text = Files.readString(absConfig, StandardCharsets.UTF_8);
        } catch (IOException e) {
            throw new ConfigException("cannot read " + configDisplay + ": " + e.getMessage(), e);
        }
        Toml.TomlTable top = Toml.parse(text, configDisplay);
        checkKeys(top, "top level", TOP_KEYS);

        Toml.TomlTable projectT = table(top, "project", "top level");
        checkKeys(projectT, "[project]", Set.of("name", "version", "description", "default_targets"));
        String name = optString(projectT, "name", "[project]", "Cardboard Project");
        String version = optString(projectT, "version", "[project]", "0.0.0");
        String description = optString(projectT, "description", "[project]", "");
        List<String> rawDefaults = stringList(projectT, "default_targets", "[project]");

        Toml.TomlTable buildT = table(top, "build", "top level");
        checkKeys(buildT, "[build]", Set.of("build_dir", "state_dir", "jobs", "max_log_lines"));
        String rawBuildDir = optString(buildT, "build_dir", "[build]", "build");
        String rawStateDir = optString(buildT, "state_dir", "[build]", ".cebs/state");
        long configJobs = optLong(buildT, "jobs", "[build]", 0);
        long configLogLines = optLong(buildT, "max_log_lines", "[build]", 5000);
        if (configLogLines < 100 || configLogLines > 1_000_000) {
            throw new ConfigException("[build].max_log_lines must be between 100 and 1000000");
        }

        // ---- variables, probes and toolchain defaults ----------------------
        LinkedHashMap<String, String> raw = new LinkedHashMap<>();
        Set<String> literals = new LinkedHashSet<>();
        Toml.TomlTable varsT = table(top, "vars", "top level");
        for (String key : varsT.keySet()) {
            raw.put(key, requireString(varsT.get(key), "[vars]." + key));
        }
        Toml.TomlTable probesT = table(top, "probes", "top level");
        List<String> probeWarnings = new ArrayList<>();
        for (String key : probesT.keySet()) {
            String command = requireString(probesT.get(key), "[probes]." + key);
            if (raw.containsKey(key)) {
                throw new ConfigException("[probes]." + key + " duplicates the variable '" + key + "' from [vars]");
            }
            ProbeResult probe = runProbe(absRoot, command);
            if (probe.exitCode != 0) {
                probeWarnings.add("[probes]." + key + " exited with " + probe.exitCode + "; using empty output");
            }
            raw.put(key, probe.stdout.trim());
            literals.add(key);
        }
        Toml.TomlTable toolT = table(top, "toolchain", "top level");
        checkKeys(toolT, "[toolchain]", TOOLCHAIN_KEYS);
        for (String key : toolT.keySet()) {
            if (raw.containsKey(key)) {
                throw new ConfigException("[toolchain]." + key + " duplicates the variable '" + key + "'");
            }
            raw.put(key, requireString(toolT.get(key), "[toolchain]." + key));
        }
        Map<String, String> toolDefaults = new LinkedHashMap<>();
        toolDefaults.put("cc", "cc");
        toolDefaults.put("cxx", "c++");
        toolDefaults.put("ar", "ar");
        toolDefaults.put("opt", "-O2");
        toolDefaults.put("debug", "-g");
        // A project that leaves cflags unset still gets the standard optimisation
        // and debug flags, so --debug / --release work without extra configuration.
        toolDefaults.put("cflags", "{opt} {debug}");
        toolDefaults.put("cxxflags", "{opt} {debug}");
        for (Map.Entry<String, String> e : toolDefaults.entrySet()) {
            raw.putIfAbsent(e.getKey(), e.getValue());
        }
        if (overrides != null) {
            for (Map.Entry<String, String> e : overrides.entrySet()) {
                raw.put(e.getKey(), e.getValue());
                literals.remove(e.getKey());
            }
        }

        Resolver resolver = new Resolver(raw, literals);
        resolver.builtins.put("root", absRoot.toString());
        resolver.builtins.put("config", absConfig.toString());
        String buildDirRel = normalizeDir(expand(rawBuildDir, resolver, "[build].build_dir"), "[build].build_dir");
        String stateDirRel = normalizeDir(expand(rawStateDir, resolver, "[build].state_dir"), "[build].state_dir");

        int jobs;
        if (jobsOverride > 0) {
            jobs = jobsOverride;
        } else if (configJobs > 0) {
            if (configJobs > 512) {
                throw new ConfigException("[build].jobs is unreasonably large (" + configJobs + ")");
            }
            jobs = (int) configJobs;
        } else {
            jobs = Math.max(1, Runtime.getRuntime().availableProcessors());
        }
        resolver.builtins.put("build", buildDirRel);
        resolver.builtins.put("state", stateDirRel);
        resolver.builtins.put("jobs", Integer.toString(jobs));

        String cc = resolver.resolve("cc", "toolchain");
        String cxx = resolver.resolve("cxx", "toolchain");
        String ar = resolver.resolve("ar", "toolchain");
        String opt = resolver.resolve("opt", "toolchain");
        String debug = resolver.resolve("debug", "toolchain");
        String cflags = resolver.resolve("cflags", "toolchain");
        String cxxflags = resolver.resolve("cxxflags", "toolchain");

        // Resolve every declared variable now so typos and cycles surface even
        // when the variable is only used by an unused target.
        for (String key : new ArrayList<>(raw.keySet())) {
            resolver.resolve(key, "variables");
        }
        Map<String, String> resolvedVars = new LinkedHashMap<>(resolver.resolved);

        // ---- targets and actions ------------------------------------------
        LinkedHashMap<String, TargetSpec> targets = new LinkedHashMap<>();
        Toml.TomlTable targetRoot = table(top, "target", "top level");
        for (Map.Entry<String, Object> e : targetRoot.asMap().entrySet()) {
            String targetName = e.getKey();
            if (!(e.getValue() instanceof Toml.TomlTable tt)) {
                throw new ConfigException("[target." + targetName + "] must be a table");
            }
            TargetSpec spec = parseTarget(targetName, tt, false, resolver);
            targets.put(targetName, spec);
        }
        Toml.TomlTable actionRoot = table(top, "action", "top level");
        for (Map.Entry<String, Object> e : actionRoot.asMap().entrySet()) {
            String actionName = e.getKey();
            if (!(e.getValue() instanceof Toml.TomlTable at)) {
                throw new ConfigException("[action." + actionName + "] must be a table");
            }
            if (targets.containsKey(actionName)) {
                throw new ConfigException("'" + actionName + "' is defined as both a target and an action");
            }
            TargetSpec spec = parseTarget(actionName, at, true, resolver);
            targets.put(actionName, spec);
        }
        if (targets.isEmpty()) {
            throw new ConfigException(configDisplay + ": no [target.*] or [action.*] tables are defined");
        }
        for (TargetSpec spec : targets.values()) {
            for (String dep : spec.deps()) {
                if (!targets.containsKey(dep)) {
                    throw new ConfigException("target '" + spec.name() + "' depends on unknown target '" + dep + "'");
                }
                if (dep.equals(spec.name())) {
                    throw new ConfigException("target '" + spec.name() + "' depends on itself");
                }
            }
            for (Map.Entry<String, List<String>> od : spec.objectDeps().entrySet()) {
                for (String dep : od.getValue()) {
                    if (!targets.containsKey(dep)) {
                        throw new ConfigException("target '" + spec.name() + "' object_deps."
                                + od.getKey() + " refers to unknown target '" + dep + "'");
                    }
                }
            }
        }

        List<String> defaults = new ArrayList<>(rawDefaults);
        for (String d : defaults) {
            if (!targets.containsKey(d)) {
                throw new ConfigException("[project].default_targets refers to unknown target '" + d + "'");
            }
        }
        if (defaults.isEmpty()) {
            for (TargetSpec spec : targets.values()) {
                if (spec.isArtifact()) {
                    defaults.add(spec.name());
                    break;
                }
            }
            if (defaults.isEmpty()) {
                defaults.add(targets.keySet().iterator().next());
            }
        }

        return new ProjectConfig(absRoot, absConfig, configDisplay, name, version, description,
                buildDirRel, stateDirRel, jobs, (int) configLogLines, defaults, targets,
                cc, cxx, ar, opt, debug, cflags, cxxflags, resolvedVars, probeWarnings);
    }

    private static TargetSpec parseTarget(String name, Toml.TomlTable t, boolean action, Resolver resolver) {
        String ctx = (action ? "action '" : "target '") + name + "'";
        checkKeys(t, ctx, action ? ACTION_KEYS : TARGET_KEYS);
        Kind kind = action
                ? Kind.RUN
                : Kind.parse(requiredString(t, "kind", ctx), ctx);

        String group = optString(t, "group", ctx, action ? "Actions" : switch (kind) {
            case STATIC, GENERATE -> "Engine";
            case EXE -> "Binaries";
            case RUN -> "Actions";
        });
        if (group.isBlank()) {
            throw new ConfigException(ctx + ": group must not be blank");
        }
        String description = optString(t, "description", ctx, "");
        List<String> deps = stringList(t, "deps", ctx);
        List<String> sources = expandedList(t, "sources", ctx, resolver);
        List<String> exclude = expandedList(t, "exclude", ctx, resolver);
        List<String> includes = expandedList(t, "includes", ctx, resolver);
        List<String> cflags = expandedList(t, "cflags", ctx, resolver);
        List<String> cxxflags = expandedList(t, "cxxflags", ctx, resolver);
        List<String> libs = expandedList(t, "libs", ctx, resolver);
        List<String> ldflags = expandedList(t, "ldflags", ctx, resolver);
        String linker = optExpanded(t, "linker", ctx, resolver);
        if (linker != null) {
            linker = linker.trim();
            if (!linker.equals("cc") && !linker.equals("cxx")) {
                throw new ConfigException(ctx + ": linker must be 'cc' or 'cxx'");
            }
        }
        List<String> inputs = expandedList(t, "inputs", ctx, resolver);
        List<String> outputs = expandedList(t, "outputs", ctx, resolver);
        String command = optExpanded(t, "command", ctx, resolver);
        List<String> commands = expandedList(t, "commands", ctx, resolver);
        Map<String, List<String>> objectDeps = new LinkedHashMap<>();
        if (t.has("object_deps")) {
            Object od = t.get("object_deps");
            if (!(od instanceof Toml.TomlTable odt)) {
                throw new ConfigException(ctx + ": object_deps must be a [target." + name + ".object_deps] table");
            }
            for (String key : odt.keySet()) {
                objectDeps.put(key, stringList(odt, key, ctx + ".object_deps"));
            }
        }

        String output = null;
        switch (kind) {
            case STATIC, EXE -> {
                if (!inputs.isEmpty() || !outputs.isEmpty() || command != null || !commands.isEmpty()) {
                    throw new ConfigException(ctx + ": inputs/outputs/command/commands are only valid for generate and run targets");
                }
                String rawOutput = optExpanded(t, "output", ctx, resolver);
                if (rawOutput == null || rawOutput.isBlank()) {
                    rawOutput = kind == Kind.STATIC ? "lib" + name + ".a" : name;
                }
                output = normalizeRelativeFile(rawOutput.trim(), ctx + ".output");
            }
            case GENERATE -> {
                if (sources.isEmpty() == false || !exclude.isEmpty() || !libs.isEmpty() || linker != null) {
                    throw new ConfigException(ctx + ": generate targets do not accept sources/exclude/libs/linker");
                }
                if (command == null || command.isBlank()) {
                    throw new ConfigException(ctx + ": generate targets require a command");
                }
                if (inputs.isEmpty() || outputs.isEmpty()) {
                    throw new ConfigException(ctx + ": generate targets require non-empty inputs and outputs");
                }
                if (!commands.isEmpty()) {
                    throw new ConfigException(ctx + ": use command (singular) on generate targets");
                }
                for (String out : outputs) {
                    normalizeRelativeFile(out, ctx + ".outputs");
                }
            }
            case RUN -> {
                if (!sources.isEmpty() || exclude.size() > 0 || !libs.isEmpty() || command != null
                        || !inputs.isEmpty() || !outputs.isEmpty() || linker != null || !objectDeps.isEmpty()) {
                    throw new ConfigException(ctx + ": actions only accept group, description, deps and commands");
                }
                if (commands.isEmpty()) {
                    throw new ConfigException(ctx + ": actions require at least one command");
                }
            }
        }
        if (kind != Kind.STATIC && kind != Kind.EXE && !objectDeps.isEmpty()) {
            throw new ConfigException(ctx + ": object_deps is only valid on static and exe targets");
        }
        if (kind == Kind.STATIC || kind == Kind.EXE) {
            if (sources.isEmpty()) {
                throw new ConfigException(ctx + ": no sources configured");
            }
        }

        return new TargetSpec(name, kind, group, description, output, deps, sources, exclude, includes,
                cflags, cxxflags, libs, ldflags, linker, inputs, outputs, command, commands, objectDeps);
    }

    private static String normalizeDir(String value, String context) {
        String clean = value.trim().replace('\\', '/');
        if (clean.isEmpty()) {
            throw new ConfigException(context + " must not be empty");
        }
        Path p;
        try {
            p = Path.of(clean).normalize();
        } catch (RuntimeException e) {
            throw new ConfigException(context + " is not a valid path: " + value);
        }
        String normalized = p.toString().replace('\\', '/');
        if (p.isAbsolute() || normalized.isEmpty() || normalized.equals(".") || normalized.equals("..")
                || normalized.startsWith("../")) {
            throw new ConfigException(context + " must be a directory inside the project root (got '" + value + "')");
        }
        return normalized;
    }

    private static String normalizeRelativeFile(String value, String context) {
        String clean = value.trim().replace('\\', '/');
        if (clean.isEmpty()) {
            throw new ConfigException(context + " must not be empty");
        }
        Path p;
        try {
            p = Path.of(clean).normalize();
        } catch (RuntimeException e) {
            throw new ConfigException(context + " is not a valid path: " + value);
        }
        String normalized = p.toString().replace('\\', '/');
        if (p.isAbsolute() || normalized.isEmpty() || normalized.equals(".") || normalized.equals("..")
                || normalized.startsWith("../")) {
            throw new ConfigException(context + " must be a file path inside the project root (got '" + value + "')");
        }
        return normalized;
    }

    private static String expand(String template, Resolver resolver, String context) {
        if (template == null) {
            return null;
        }
        StringBuilder out = new StringBuilder();
        int i = 0;
        int n = template.length();
        while (i < n) {
            char c = template.charAt(i);
            if (c == '{') {
                int close = template.indexOf('}', i + 1);
                if (close > i + 1) {
                    String key = template.substring(i + 1, close);
                    if (isIdentifier(key)) {
                        out.append(resolver.resolve(key, context));
                        i = close + 1;
                        continue;
                    }
                }
            }
            out.append(c);
            i++;
        }
        return out.toString();
    }

    private static boolean isIdentifier(String s) {
        if (s.isEmpty() || !(Character.isLetter(s.charAt(0)) || s.charAt(0) == '_')) {
            return false;
        }
        for (int i = 1; i < s.length(); i++) {
            char c = s.charAt(i);
            if (!(Character.isLetterOrDigit(c) || c == '_')) {
                return false;
            }
        }
        return true;
    }

    private static ProbeResult runProbe(Path root, String command) {
        try {
            Process process = new ProcessBuilder("/bin/sh", "-c", command)
                    .directory(root.toFile())
                    .redirectError(ProcessBuilder.Redirect.DISCARD)
                    .start();
            byte[] stdout = process.getInputStream().readAllBytes();
            int code = process.waitFor();
            return new ProbeResult(code, new String(stdout, StandardCharsets.UTF_8));
        } catch (IOException e) {
            return new ProbeResult(127, "");
        } catch (InterruptedException e) {
            Thread.currentThread().interrupt();
            return new ProbeResult(130, "");
        }
    }

    private static String display(Path root, Path path) {
        if (path.startsWith(root)) {
            String rel = root.relativize(path).toString().replace('\\', '/');
            return rel.isEmpty() ? "." : rel;
        }
        return path.toString();
    }

    private static Toml.TomlTable table(Toml.TomlTable parent, String key, String ctx) {
        Object value = parent.get(key);
        if (value == null) {
            return new Toml.TomlTable();
        }
        if (!(value instanceof Toml.TomlTable t)) {
            throw new ConfigException(ctx + ": '" + key + "' must be a table");
        }
        return t;
    }

    private static void checkKeys(Toml.TomlTable table, String ctx, Set<String> allowed) {
        for (String key : table.keySet()) {
            if (!allowed.contains(key)) {
                throw new ConfigException(ctx + ": unknown key '" + key + "' (allowed: " + String.join(", ", allowed.stream().sorted().toList()) + ")");
            }
        }
    }

    private static String requireString(Object value, String ctx) {
        if (!(value instanceof String s)) {
            throw new ConfigException(ctx + " must be a string");
        }
        return s;
    }

    private static String requiredString(Toml.TomlTable table, String key, String ctx) {
        if (!table.has(key)) {
            throw new ConfigException(ctx + ": missing required key '" + key + "'");
        }
        return requireString(table.get(key), ctx + "." + key);
    }

    private static String optString(Toml.TomlTable table, String key, String ctx, String fallback) {
        if (!table.has(key)) {
            return fallback;
        }
        return requireString(table.get(key), ctx + "." + key);
    }

    private static String optExpanded(Toml.TomlTable table, String key, String ctx, Resolver resolver) {
        if (!table.has(key)) {
            return null;
        }
        return expand(requireString(table.get(key), ctx + "." + key), resolver, ctx + "." + key);
    }

    private static long optLong(Toml.TomlTable table, String key, String ctx, long fallback) {
        if (!table.has(key)) {
            return fallback;
        }
        Object value = table.get(key);
        if (!(value instanceof Long number)) {
            throw new ConfigException(ctx + "." + key + " must be an integer");
        }
        return number;
    }

    private static List<String> stringList(Toml.TomlTable table, String key, String ctx) {
        if (!table.has(key)) {
            return List.of();
        }
        Object value = table.get(key);
        if (!(value instanceof List<?> raw)) {
            throw new ConfigException(ctx + "." + key + " must be an array of strings");
        }
        List<String> out = new ArrayList<>();
        for (Object item : raw) {
            if (!(item instanceof String s)) {
                throw new ConfigException(ctx + "." + key + " must contain only strings");
            }
            out.add(s);
        }
        return out;
    }

    private static List<String> expandedList(Toml.TomlTable table, String key, String ctx, Resolver resolver) {
        List<String> raw = stringList(table, key, ctx);
        List<String> out = new ArrayList<>(raw.size());
        for (String item : raw) {
            out.add(expand(item, resolver, ctx + "." + key));
        }
        return out;
    }

    private record ProbeResult(int exitCode, String stdout) {
    }

    private static final class Resolver {
        private final Map<String, String> raw;
        private final Set<String> literals;
        private final Map<String, String> resolved = new LinkedHashMap<>();
        private final Map<String, String> builtins = new LinkedHashMap<>();
        private final LinkedHashSet<String> resolving = new LinkedHashSet<>();

        Resolver(Map<String, String> raw, Set<String> literals) {
            this.raw = raw;
            this.literals = literals;
        }

        String resolve(String name, String context) {
            if (builtins.containsKey(name)) {
                return builtins.get(name);
            }
            String cached = resolved.get(name);
            if (cached != null) {
                return cached;
            }
            String value = raw.get(name);
            if (value == null) {
                throw new ConfigException(context + ": unknown variable '{" + name + "}'");
            }
            if (literals.contains(name)) {
                resolved.put(name, value);
                return value;
            }
            if (!resolving.add(name)) {
                throw new ConfigException(context + ": circular variable reference: "
                        + String.join(" -> ", resolving) + " -> " + name);
            }
            String expanded = expand(value, this, context + " -> {" + name + "}");
            resolving.remove(name);
            resolved.put(name, expanded);
            return expanded;
        }
    }
}
