package dev.cardboard.cebs.config;

import java.util.ArrayList;
import java.util.Collections;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.Set;

/**
 * A small, dependency-free TOML reader covering the subset CEBS needs:
 * tables, dotted keys, basic and literal strings, integers, booleans and
 * (multi-line) arrays. Array-of-tables and inline tables are rejected with a
 * clear error instead of being silently misread.
 */
public final class Toml {
    private Toml() {
    }

    public static TomlTable parse(String text, String sourceName) {
        if (text.startsWith("\uFEFF")) {
            text = text.substring(1);
        }
        return new Parser(text, sourceName).parse();
    }

    public static final class TomlTable {
        private final LinkedHashMap<String, Object> values = new LinkedHashMap<>();

        public Object get(String key) {
            return values.get(key);
        }

        public boolean has(String key) {
            return values.containsKey(key);
        }

        public Set<String> keySet() {
            return Collections.unmodifiableSet(values.keySet());
        }

        public Map<String, Object> asMap() {
            return Collections.unmodifiableMap(values);
        }

        @Override
        public String toString() {
            return values.toString();
        }
    }

    private static final class Parser {
        private final String src;
        private final String name;
        private final TomlTable root = new TomlTable();
        private TomlTable current = root;
        private int pos;
        private int line = 1;
        private int col = 1;

        Parser(String src, String name) {
            this.src = src;
            this.name = name;
        }

        TomlTable parse() {
            while (true) {
                skipAll();
                if (eof()) {
                    break;
                }
                char c = peek();
                if (c == '[') {
                    if (peek(1) == '[') {
                        throw error("array-of-tables ([[...]]) is not supported by this TOML subset");
                    }
                    advance();
                    List<String> path = parseKeyPath();
                    skipSpaces();
                    expect(']');
                    endOfLine();
                    current = navigate(root, path);
                } else {
                    List<String> path = parseKeyPath();
                    skipSpaces();
                    expect('=');
                    advance();
                    skipSpaces();
                    Object value = parseValue();
                    assign(current, path, value);
                    endOfLine();
                }
            }
            return root;
        }

        private TomlTable navigate(TomlTable base, List<String> path) {
            TomlTable table = base;
            for (String key : path) {
                Object existing = table.values.get(key);
                if (existing == null) {
                    TomlTable child = new TomlTable();
                    table.values.put(key, child);
                    table = child;
                } else if (existing instanceof TomlTable child) {
                    table = child;
                } else {
                    throw error("'" + key + "' is already defined as a value, not a table");
                }
            }
            return table;
        }

        private void assign(TomlTable base, List<String> path, Object value) {
            TomlTable table = base;
            for (int i = 0; i < path.size() - 1; i++) {
                String key = path.get(i);
                Object existing = table.values.get(key);
                if (existing == null) {
                    TomlTable child = new TomlTable();
                    table.values.put(key, child);
                    table = child;
                } else if (existing instanceof TomlTable child) {
                    table = child;
                } else {
                    throw error("'" + key + "' is already defined as a value, not a table");
                }
            }
            String last = path.get(path.size() - 1);
            if (table.values.containsKey(last)) {
                throw error("duplicate key '" + last + "'");
            }
            table.values.put(last, value);
        }

        private List<String> parseKeyPath() {
            List<String> path = new ArrayList<>();
            skipSpaces();
            path.add(parseSimpleKey());
            while (true) {
                skipSpaces();
                if (peek() != '.') {
                    break;
                }
                advance();
                skipSpaces();
                path.add(parseSimpleKey());
            }
            return path;
        }

        private String parseSimpleKey() {
            if (eof()) {
                throw error("expected a key");
            }
            char c = peek();
            if (c == '"') {
                return parseBasicString();
            }
            if (c == '\'') {
                return parseLiteralString();
            }
            int start = pos;
            while (!eof()) {
                char k = peek();
                boolean ok = (k >= 'A' && k <= 'Z') || (k >= 'a' && k <= 'z')
                        || (k >= '0' && k <= '9') || k == '_' || k == '-';
                if (!ok) {
                    break;
                }
                advance();
            }
            if (pos == start) {
                throw error("expected a bare or quoted key, found '" + printable(peek()) + "'");
            }
            return src.substring(start, pos);
        }

        private Object parseValue() {
            if (eof()) {
                throw error("expected a value");
            }
            char c = peek();
            if (c == '"') {
                if (peek(1) == '"' && peek(2) == '"') {
                    throw error("multi-line strings are not supported by this TOML subset");
                }
                return parseBasicString();
            }
            if (c == '\'') {
                if (peek(1) == '\'' && peek(2) == '\'') {
                    throw error("multi-line strings are not supported by this TOML subset");
                }
                return parseLiteralString();
            }
            if (c == '[') {
                return parseArray();
            }
            if (c == '{') {
                throw error("inline tables are not supported by this TOML subset");
            }
            if (src.startsWith("true", pos) && isValueBoundary(pos + 4)) {
                advance(4);
                return Boolean.TRUE;
            }
            if (src.startsWith("false", pos) && isValueBoundary(pos + 5)) {
                advance(5);
                return Boolean.FALSE;
            }
            if (c == '+' || c == '-' || (c >= '0' && c <= '9')) {
                return parseInteger();
            }
            throw error("unsupported value starting with '" + printable(c) + "'");
        }

        private boolean isValueBoundary(int at) {
            if (at >= src.length()) {
                return true;
            }
            char c = src.charAt(at);
            return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '#' || c == ',' || c == ']';
        }

        private Object parseInteger() {
            int start = pos;
            if (peek() == '+' || peek() == '-') {
                advance();
            }
            int digits = 0;
            while (!eof()) {
                char c = peek();
                if ((c >= '0' && c <= '9')) {
                    digits++;
                    advance();
                } else if (c == '_') {
                    advance();
                } else {
                    break;
                }
            }
            if (digits == 0) {
                throw error("invalid integer");
            }
            String raw = src.substring(start, pos).replace("_", "");
            try {
                return Long.parseLong(raw);
            } catch (NumberFormatException e) {
                throw error("integer out of range: " + raw);
            }
        }

        private List<Object> parseArray() {
            expect('[');
            List<Object> values = new ArrayList<>();
            skipAll();
            if (peek() == ']') {
                advance();
                return values;
            }
            while (true) {
                skipAll();
                values.add(parseValue());
                skipAll();
                char c = peek();
                if (c == ',') {
                    advance();
                    skipAll();
                    if (peek() == ']') {
                        advance();
                        return values;
                    }
                } else if (c == ']') {
                    advance();
                    return values;
                } else {
                    throw error("expected ',' or ']' in array");
                }
            }
        }

        private String parseBasicString() {
            expect('"');
            StringBuilder out = new StringBuilder();
            while (!eof()) {
                char c = advance();
                if (c == '"') {
                    return out.toString();
                }
                if (c == '\n' || c == '\r') {
                    throw error("unterminated string");
                }
                if (c != '\\') {
                    out.append(c);
                    continue;
                }
                if (eof()) {
                    throw error("unterminated escape sequence");
                }
                char esc = advance();
                switch (esc) {
                    case 'b' -> out.append('\b');
                    case 't' -> out.append('\t');
                    case 'n' -> out.append('\n');
                    case 'f' -> out.append('\f');
                    case 'r' -> out.append('\r');
                    case '"' -> out.append('"');
                    case '\\' -> out.append('\\');
                    case 'u' -> out.append(parseUnicodeEscape(4));
                    case 'U' -> out.appendCodePoint(parseUnicodeHex(8));
                    default -> throw error("unsupported escape sequence '\\" + printable(esc) + "'");
                }
            }
            throw error("unterminated string");
        }

        private String parseLiteralString() {
            expect('\'');
            int start = pos;
            while (!eof()) {
                char c = peek();
                if (c == '\'') {
                    String value = src.substring(start, pos);
                    advance();
                    return value;
                }
                if (c == '\n' || c == '\r') {
                    throw error("unterminated literal string");
                }
                advance();
            }
            throw error("unterminated literal string");
        }

        private char parseUnicodeEscape(int digits) {
            return (char) parseUnicodeHex(digits);
        }

        private int parseUnicodeHex(int digits) {
            if (pos + digits > src.length()) {
                throw error("incomplete unicode escape");
            }
            String hex = src.substring(pos, pos + digits);
            for (int i = 0; i < digits; i++) {
                if (Character.digit(hex.charAt(i), 16) < 0) {
                    throw error("invalid unicode escape '\\u" + hex + "'");
                }
            }
            int cp = Integer.parseInt(hex, 16);
            if (!Character.isValidCodePoint(cp)) {
                throw error("invalid unicode code point '\\u" + hex + "'");
            }
            advance(digits);
            return cp;
        }

        private void endOfLine() {
            skipSpaces();
            if (!eof() && peek() == '#') {
                while (!eof() && peek() != '\n' && peek() != '\r') {
                    advance();
                }
            }
            if (eof()) {
                return;
            }
            char c = peek();
            if (c == '\r') {
                advance();
                if (!eof() && peek() == '\n') {
                    advance();
                }
                return;
            }
            if (c == '\n') {
                advance();
                return;
            }
            throw error("expected a newline after the value, found '" + printable(c) + "'");
        }

        private void skipSpaces() {
            while (!eof() && (peek() == ' ' || peek() == '\t')) {
                advance();
            }
        }

        private void skipAll() {
            while (!eof()) {
                char c = peek();
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
                    advance();
                } else if (c == '#') {
                    while (!eof() && peek() != '\n') {
                        advance();
                    }
                } else {
                    break;
                }
            }
        }

        private void expect(char wanted) {
            if (eof() || peek() != wanted) {
                String found = eof() ? "end of file" : "'" + printable(peek()) + "'";
                throw error("expected '" + wanted + "', found " + found);
            }
            advance();
        }

        private boolean eof() {
            return pos >= src.length();
        }

        private char peek() {
            return peek(0);
        }

        private char peek(int ahead) {
            int at = pos + ahead;
            return at < src.length() ? src.charAt(at) : '\0';
        }

        private char advance() {
            char c = src.charAt(pos++);
            if (c == '\n') {
                line++;
                col = 1;
            } else {
                col++;
            }
            return c;
        }

        private void advance(int count) {
            for (int i = 0; i < count; i++) {
                advance();
            }
        }

        private ConfigException error(String message) {
            return new ConfigException(name + ":" + line + ":" + col + ": " + message);
        }

        private static String printable(char c) {
            if (c == '\n') {
                return "\\n";
            }
            if (c == '\r') {
                return "\\r";
            }
            if (c == '\t') {
                return "\\t";
            }
            return String.valueOf(c);
        }
    }
}
