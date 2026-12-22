package dev.cardboard.cebs.config;

import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.LinkedHashSet;
import java.util.List;
import java.util.Map;
import java.util.Set;

/** Fully resolved project and toolchain configuration. */
public final class ProjectConfig {
    private static final List<String> PREFERRED_GROUPS =
            List.of("Engine", "Demos", "Checks", "Tools", "Actions", "Binaries");

    private final Path root;
    private final Path configFile;
    private final String configDisplay;
    private final String name;
    private final String version;
    private final String description;
    private final String buildDirRel;
    private final Path buildDir;
    private final String stateDirRel;
    private final Path stateDir;
    private final int jobs;
    private final int maxLogLines;
    private final List<String> defaultTargets;
    private final Map<String, TargetSpec> targets;
    private final List<String> groups;
    private final String cc;
    private final String cxx;
    private final String ar;
    private final String opt;
    private final String debug;
    private final String cflags;
    private final String cxxflags;
    private final Map<String, String> variables;
    private final List<String> probeWarnings;

    ProjectConfig(Path root, Path configFile, String configDisplay, String name, String version,
                  String description, String buildDirRel, String stateDirRel, int jobs, int maxLogLines,
                  List<String> defaultTargets, Map<String, TargetSpec> targets, String cc, String cxx,
                  String ar, String opt, String debug, String cflags, String cxxflags,
                  Map<String, String> variables, List<String> probeWarnings) {
        this.root = root;
        this.configFile = configFile;
        this.configDisplay = configDisplay;
        this.name = name;
        this.version = version;
        this.description = description;
        this.buildDirRel = buildDirRel;
        this.buildDir = root.resolve(buildDirRel).normalize();
        this.stateDirRel = stateDirRel;
        this.stateDir = root.resolve(stateDirRel).normalize();
        this.jobs = jobs;
        this.maxLogLines = maxLogLines;
        this.defaultTargets = List.copyOf(defaultTargets);
        this.targets = Collections.unmodifiableMap(new LinkedHashMap<>(targets));
        this.cc = cc;
        this.cxx = cxx;
        this.ar = ar;
        this.opt = opt;
        this.debug = debug;
        this.cflags = cflags;
        this.cxxflags = cxxflags;
        this.variables = Collections.unmodifiableMap(new LinkedHashMap<>(variables));
        this.probeWarnings = List.copyOf(probeWarnings);

        Set<String> present = new LinkedHashSet<>();
        for (TargetSpec spec : targets.values()) {
            present.add(spec.group());
        }
        List<String> ordered = new ArrayList<>();
        for (String preferred : PREFERRED_GROUPS) {
            if (present.remove(preferred)) {
                ordered.add(preferred);
            }
        }
        for (String group : present) {
            ordered.add(group);
        }
        this.groups = Collections.unmodifiableList(ordered);
    }

    public Path root() {
        return root;
    }

    public Path configFile() {
        return configFile;
    }

    public String configDisplay() {
        return configDisplay;
    }

    public String name() {
        return name;
    }

    public String version() {
        return version;
    }

    public String description() {
        return description;
    }

    public String buildDirRel() {
        return buildDirRel;
    }

    public Path buildDir() {
        return buildDir;
    }

    public String stateDirRel() {
        return stateDirRel;
    }

    public Path stateDir() {
        return stateDir;
    }

    public int jobs() {
        return jobs;
    }

    public int maxLogLines() {
        return maxLogLines;
    }

    public List<String> defaultTargets() {
        return defaultTargets;
    }

    public Map<String, TargetSpec> targets() {
        return targets;
    }

    public List<String> groups() {
        return groups;
    }

    public List<TargetSpec> targetsInGroup(String group) {
        List<TargetSpec> list = new ArrayList<>();
        for (TargetSpec spec : targets.values()) {
            if (spec.group().equals(group)) {
                list.add(spec);
            }
        }
        return list;
    }

    public List<TargetSpec> artifactTargets() {
        List<TargetSpec> list = new ArrayList<>();
        for (TargetSpec spec : targets.values()) {
            if (spec.isArtifact()) {
                list.add(spec);
            }
        }
        return list;
    }

    public TargetSpec target(String name) {
        return targets.get(name);
    }

    public boolean hasTarget(String name) {
        return targets.containsKey(name);
    }

    public String cc() {
        return cc;
    }

    public String cxx() {
        return cxx;
    }

    public String ar() {
        return ar;
    }

    public String opt() {
        return opt;
    }

    public String debug() {
        return debug;
    }

    public String cflags() {
        return cflags;
    }

    public String cxxflags() {
        return cxxflags;
    }

    public Map<String, String> variables() {
        return variables;
    }

    public List<String> probeWarnings() {
        return probeWarnings;
    }

    /** Root-relative path with forward slashes, or the absolute path when outside the root. */
    public String display(Path path) {
        Path abs = path.toAbsolutePath().normalize();
        if (!abs.startsWith(root)) {
            return abs.toString();
        }
        String rel = root.relativize(abs).toString().replace('\\', '/');
        return rel.isEmpty() ? "." : rel;
    }
}
