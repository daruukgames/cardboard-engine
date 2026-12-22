package dev.cardboard.cebs.config;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.Collections;
import java.util.Comparator;
import java.util.List;
import java.util.regex.Pattern;
import java.util.stream.Stream;

/** Relative-path glob expansion with *, ?, character classes and **. */
public final class Glob {
    private Glob() {
    }

    public static boolean hasWildcard(String pattern) {
        return pattern.indexOf('*') >= 0 || pattern.indexOf('?') >= 0 || pattern.indexOf('[') >= 0;
    }

    public static String normalize(String pattern) {
        String p = pattern.replace('\\', '/');
        while (p.startsWith("./")) {
            p = p.substring(2);
        }
        return p;
    }

    /** Expands a pattern to sorted, root-relative paths. Missing literals yield no entries. */
    public static List<String> expand(Path root, String rawPattern) {
        String pattern = normalize(rawPattern);
        if (!hasWildcard(pattern)) {
            Path literal = root.resolve(pattern).normalize();
            return Files.isRegularFile(literal) ? List.of(pattern) : List.of();
        }
        int wildcard = firstWildcard(pattern);
        String prefix = pattern.substring(0, wildcard);
        int slash = prefix.lastIndexOf('/');
        String baseRel = slash < 0 ? "" : prefix.substring(0, slash);
        Path base = baseRel.isEmpty() ? root : root.resolve(baseRel);
        if (!Files.isDirectory(base)) {
            return List.of();
        }
        Pattern regex = Pattern.compile(globToRegex(pattern));
        List<String> found = new ArrayList<>();
        try (Stream<Path> walk = Files.walk(base)) {
            walk.filter(Files::isRegularFile).forEach(path -> {
                Path rel = root.relativize(path);
                String key = rel.toString().replace('\\', '/');
                if (regex.matcher(key).matches()) {
                    found.add(key);
                }
            });
        } catch (IOException e) {
            throw new ConfigException("cannot scan '" + baseRel + "' for pattern '" + rawPattern + "': " + e.getMessage());
        }
        found.sort(Comparator.naturalOrder());
        return Collections.unmodifiableList(found);
    }

    public static boolean matches(String rawPattern, String relativePath) {
        return Pattern.compile(globToRegex(normalize(rawPattern))).matcher(normalize(relativePath)).matches();
    }

    private static int firstWildcard(String pattern) {
        int at = pattern.length();
        for (char c : new char[] {'*', '?', '['}) {
            int i = pattern.indexOf(c);
            if (i >= 0 && i < at) {
                at = i;
            }
        }
        return at;
    }

    private static String globToRegex(String glob) {
        StringBuilder re = new StringBuilder("^");
        int i = 0;
        int n = glob.length();
        while (i < n) {
            char c = glob.charAt(i);
            if (c == '*') {
                if (i + 1 < n && glob.charAt(i + 1) == '*') {
                    i += 2;
                    if (i < n && glob.charAt(i) == '/') {
                        re.append("(?:.*/)?");
                        i++;
                    } else {
                        re.append(".*");
                    }
                } else {
                    re.append("[^/]*");
                    i++;
                }
            } else if (c == '?') {
                re.append("[^/]");
                i++;
            } else if (c == '[') {
                int close = glob.indexOf(']', i + 1);
                if (close < 0) {
                    re.append("\\[");
                    i++;
                } else {
                    String body = glob.substring(i + 1, close);
                    if (body.startsWith("!")) {
                        body = "^" + body.substring(1);
                    }
                    re.append('[').append(body).append(']');
                    i = close + 1;
                }
            } else {
                if ("\\.^$|(){}+".indexOf(c) >= 0) {
                    re.append('\\');
                }
                re.append(c);
                i++;
            }
        }
        re.append('$');
        return re.toString();
    }
}
