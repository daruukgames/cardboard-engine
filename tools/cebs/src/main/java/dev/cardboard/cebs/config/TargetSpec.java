package dev.cardboard.cebs.config;

import java.util.List;
import java.util.Map;

/** One build target or action, after variable expansion and validation. */
public record TargetSpec(
        String name,
        Kind kind,
        String group,
        String description,
        String output,
        List<String> deps,
        List<String> sources,
        List<String> exclude,
        List<String> includes,
        List<String> cflags,
        List<String> cxxflags,
        List<String> libs,
        List<String> ldflags,
        String linker,
        List<String> inputs,
        List<String> outputs,
        String command,
        List<String> commands,
        Map<String, List<String>> objectDeps) {

    public enum Kind {
        STATIC("static", "LIB", "Archive"),
        EXE("exe", "EXE", "Link"),
        GENERATE("generate", "GEN", "Generate"),
        RUN("run", "RUN", "Action");

        private final String configName;
        private final String badge;
        private final String verb;

        Kind(String configName, String badge, String verb) {
            this.configName = configName;
            this.badge = badge;
            this.verb = verb;
        }

        public String configName() {
            return configName;
        }

        public String badge() {
            return badge;
        }

        public String verb() {
            return verb;
        }

        public static Kind parse(String text, String context) {
            for (Kind k : values()) {
                if (k.configName.equalsIgnoreCase(text)) {
                    return k;
                }
            }
            throw new ConfigException(context + ": unknown kind '" + text
                    + "' (expected static, exe, generate or run)");
        }
    }

    public TargetSpec {
        deps = List.copyOf(deps);
        sources = List.copyOf(sources);
        exclude = List.copyOf(exclude);
        includes = List.copyOf(includes);
        cflags = List.copyOf(cflags);
        cxxflags = List.copyOf(cxxflags);
        libs = List.copyOf(libs);
        ldflags = List.copyOf(ldflags);
        inputs = List.copyOf(inputs);
        outputs = List.copyOf(outputs);
        commands = List.copyOf(commands);
        objectDeps = Map.copyOf(objectDeps);
    }

    public boolean isAction() {
        return kind == Kind.RUN;
    }

    public boolean isArtifact() {
        return kind != Kind.RUN;
    }
}
