package dev.cardboard.cebs.config;

import java.util.ArrayList;
import java.util.List;

/**
 * Splits flag strings into argv entries with POSIX-ish quote handling.
 * Commands themselves are run through /bin/sh; this helper is only for
 * turning values like {@code cflags} and {@code libs} into compiler arguments.
 */
public final class ShellWords {
    private ShellWords() {
    }

    public static List<String> split(String text, String context) {
        List<String> words = new ArrayList<>();
        if (text == null) {
            return words;
        }
        StringBuilder word = new StringBuilder();
        boolean inWord = false;
        int i = 0;
        int n = text.length();
        while (i < n) {
            char c = text.charAt(i);
            if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
                if (inWord) {
                    words.add(word.toString());
                    word.setLength(0);
                    inWord = false;
                }
                i++;
                continue;
            }
            inWord = true;
            if (c == '\'') {
                i++;
                int close = text.indexOf('\'', i);
                if (close < 0) {
                    throw new ConfigException(context + ": unterminated single quote in \"" + text + "\"");
                }
                word.append(text, i, close);
                i = close + 1;
            } else if (c == '"') {
                i++;
                boolean closed = false;
                while (i < n) {
                    char d = text.charAt(i++);
                    if (d == '"') {
                        closed = true;
                        break;
                    }
                    if (d == '\\' && i < n) {
                        char next = text.charAt(i);
                        if (next == '"' || next == '\\' || next == '$' || next == '`') {
                            word.append(next);
                            i++;
                            continue;
                        }
                    }
                    word.append(d);
                }
                if (!closed) {
                    throw new ConfigException(context + ": unterminated double quote in \"" + text + "\"");
                }
            } else if (c == '\\') {
                if (i + 1 >= n) {
                    throw new ConfigException(context + ": trailing backslash in \"" + text + "\"");
                }
                word.append(text.charAt(i + 1));
                i += 2;
            } else {
                word.append(c);
                i++;
            }
        }
        if (inWord) {
            words.add(word.toString());
        }
        return words;
    }

    /** Quotes one argument for readable command lines and log output. */
    public static String quote(String arg) {
        if (arg.isEmpty()) {
            return "''";
        }
        boolean safe = true;
        for (int i = 0; i < arg.length(); i++) {
            char c = arg.charAt(i);
            boolean ok = Character.isLetterOrDigit(c) || "-_./:@%+=,".indexOf(c) >= 0;
            if (!ok) {
                safe = false;
                break;
            }
        }
        if (safe) {
            return arg;
        }
        return "'" + arg.replace("'", "'\\''") + "'";
    }

    public static String join(List<String> args) {
        StringBuilder sb = new StringBuilder();
        for (String arg : args) {
            if (sb.length() > 0) {
                sb.append(' ');
            }
            sb.append(quote(arg));
        }
        return sb.toString();
    }
}
