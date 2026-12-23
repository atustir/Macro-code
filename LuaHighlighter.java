package com.codemacro;

import java.util.ArrayList;
import java.util.Arrays;
import java.util.HashSet;
import java.util.List;
import java.util.Set;

public final class LuaHighlighter {
    public static final int DEFAULT = 0;
    public static final int KEYWORD = 1;
    public static final int API = 2;
    public static final int STRING = 3;
    public static final int NUMBER = 4;
    public static final int COMMENT = 5;
    public static final int OPERATOR = 6;
    public static final int CONSTANT = 7;

    private static final Set<String> KEYWORDS = new HashSet<>(Arrays.asList(
            "and", "break", "do", "else", "elseif", "end", "for", "function", "goto", "if", "in",
            "local", "not", "or", "repeat", "return", "then", "until", "while"));

    private static final Set<String> CONSTANTS = new HashSet<>(Arrays.asList("true", "false", "nil"));

    private static final Set<String> API_NAMES = new HashSet<>(Arrays.asList(
            "forward", "back", "left", "right", "jump", "sneak", "sprint", "stopMoving", "releaseAll",
            "key", "tap", "attack", "use", "click", "selectSlot", "inventory", "drop", "look", "turnTo",
            "lookAt", "getPos", "getYaw", "getPitch", "walk", "walkTo", "wait", "waitTicks", "now",
            "isRunning", "stop", "log", "print",
            "breakBlock", "placeBlock", "placeAgainst", "interactBlock", "blockInReach", "isSolid",
            "setBlockMode", "blockReady", "getBlockPos"));

    public static final class Span {
        public final int start;
        public final int end;
        public final int type;

        Span(int start, int end, int type) {
            this.start = start;
            this.end = end;
            this.type = type;
        }
    }

    public static List<Span> highlight(CharSequence src) {
        List<Span> out = new ArrayList<>();
        int n = src.length();
        int i = 0;
        while (i < n) {
            char c = src.charAt(i);
            if (c == '-' && i + 1 < n && src.charAt(i + 1) == '-') {
                int end = commentEnd(src, i + 2, n);
                out.add(new Span(i, end, COMMENT));
                i = end;
            } else if (c == '"' || c == '\'') {
                int end = stringEnd(src, i, n, c);
                out.add(new Span(i, end, STRING));
                i = end;
            } else if (c == '[' && longBracketLevel(src, i, n) >= 0) {
                int end = longEnd(src, i, n, longBracketLevel(src, i, n));
                out.add(new Span(i, end, STRING));
                i = end;
            } else if (isDigit(c) || (c == '.' && i + 1 < n && isDigit(src.charAt(i + 1)))) {
                int end = numberEnd(src, i, n);
                out.add(new Span(i, end, NUMBER));
                i = end;
            } else if (isIdentStart(c)) {
                int end = i + 1;
                while (end < n && isIdentPart(src.charAt(end))) end++;
                String word = src.subSequence(i, end).toString();
                int type = DEFAULT;
                if (KEYWORDS.contains(word)) type = KEYWORD;
                else if (CONSTANTS.contains(word)) type = CONSTANT;
                else if (API_NAMES.contains(word)) type = API;
                if (type != DEFAULT) out.add(new Span(i, end, type));
                i = end;
            } else if ("+-*/%^#=<>~(){}[];:,.".indexOf(c) >= 0) {
                out.add(new Span(i, i + 1, OPERATOR));
                i++;
            } else {
                i++;
            }
        }
        return out;
    }

    private static int commentEnd(CharSequence s, int from, int n) {
        if (from < n && s.charAt(from) == '[') {
            int level = longBracketLevel(s, from, n);
            if (level >= 0) return longEnd(s, from, n, level);
        }
        int i = from;
        while (i < n && s.charAt(i) != '\n') i++;
        return i;
    }

    private static int stringEnd(CharSequence s, int from, int n, char quote) {
        int i = from + 1;
        while (i < n) {
            char c = s.charAt(i);
            if (c == '\\') {
                i += 2;
                continue;
            }
            if (c == quote) return i + 1;
            if (c == '\n') return i;
            i++;
        }
        return n;
    }

    private static int longBracketLevel(CharSequence s, int from, int n) {
        int i = from + 1;
        int level = 0;
        while (i < n && s.charAt(i) == '=') {
            level++;
            i++;
        }
        return (i < n && s.charAt(i) == '[') ? level : -1;
    }

    private static int longEnd(CharSequence s, int from, int n, int level) {
        int i = from + level + 2;
        while (i < n) {
            if (s.charAt(i) == ']') {
                int j = i + 1;
                int eq = 0;
                while (j < n && s.charAt(j) == '=') {
                    eq++;
                    j++;
                }
                if (eq == level && j < n && s.charAt(j) == ']') return j + 1;
            }
            i++;
        }
        return n;
    }

    private static int numberEnd(CharSequence s, int from, int n) {
        int i = from;
        if (s.charAt(i) == '0' && i + 1 < n && (s.charAt(i + 1) == 'x' || s.charAt(i + 1) == 'X')) {
            i += 2;
            while (i < n && Character.digit(s.charAt(i), 16) >= 0) i++;
            return i;
        }
        while (i < n && (isDigit(s.charAt(i)) || s.charAt(i) == '.')) i++;
        if (i < n && (s.charAt(i) == 'e' || s.charAt(i) == 'E')) {
            int j = i + 1;
            if (j < n && (s.charAt(j) == '+' || s.charAt(j) == '-')) j++;
            if (j < n && isDigit(s.charAt(j))) {
                i = j;
                while (i < n && isDigit(s.charAt(i))) i++;
            }
        }
        return i;
    }

    private static boolean isDigit(char c) {
        return c >= '0' && c <= '9';
    }

    private static boolean isIdentStart(char c) {
        return c == '_' || (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
    }

    private static boolean isIdentPart(char c) {
        return isIdentStart(c) || isDigit(c);
    }
}
