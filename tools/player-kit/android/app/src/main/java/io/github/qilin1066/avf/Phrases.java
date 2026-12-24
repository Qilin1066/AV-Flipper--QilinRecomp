package io.github.qilin1066.avf;

import java.util.regex.Matcher;
import java.util.regex.Pattern;

// A message finished in English (with its numbers and names in it), found among the app's strings and
// said in the player's language, as the desktop launcher does it: the log and the tests keep the
// English. No Android classes, so a desktop JVM tests it (tools/tests/android/PhrasesTest.java);
// Words has the strings.
final class Phrases {
    private Phrases() {}

    private static final Pattern PLACE = Pattern.compile("%(\\d)\\$s");

    // `text` by the phrases `english`, each in its place in `other`: whole, else its lines and its
    // sentences each; what isn't among them stays as it is.
    static String say(String text, String[] english, String[] other) { return say(text, english, other, 0); }

    private static String say(String text, String[] english, String[] other, int depth) {
        if (text == null || text.isEmpty() || depth > 6) return text;
        String whole = one(text, english, other, depth);
        if (whole != null) return whole;
        int line = text.indexOf('\n');
        if (line >= 0) return say(text.substring(0, line), english, other, depth + 1) + "\n" + rest(text.substring(line + 1), english, other, depth);
        for (int at = text.indexOf(". "); at >= 0; at = text.indexOf(". ", at + 1)) {
            String first = one(text.substring(0, at + 1), english, other, depth);
            if (first != null) return first + " " + rest(text.substring(at + 2), english, other, depth);
        }
        return text;
    }
    // (What follows a line or a sentence: at the same depth, as a long message has many.)
    private static String rest(String text, String[] english, String[] other, int depth) {
        return say(text, english, other, depth);
    }

    // One phrase's worth, or null. Of the phrases that fit, the one with the most words of its own.
    private static String one(String text, String[] english, String[] other, int depth) {
        String best = null;
        int most = 0;
        for (int i = 0; i < english.length && i < other.length; ++i) {
            if (english[i].length() <= most) continue;
            Matcher found = pattern(english[i]).matcher(text);
            if (!found.matches()) continue;
            // (A sentence that ends in a place, and another after it: each is found by itself.)
            if (english[i].endsWith("$s.") && found.group(found.groupCount()).contains(". ")) continue;
            most = english[i].length();
            Matcher place = PLACE.matcher(other[i]);
            StringBuffer out = new StringBuffer();
            while (place.find()) {
                int which = Integer.parseInt(place.group(1));
                String value = which <= found.groupCount() ? found.group(which) : "";
                place.appendReplacement(out, Matcher.quoteReplacement(say(value, english, other, depth + 1)));
            }
            best = place.appendTail(out).toString();
        }
        return best;
    }

    // "Compiling %1$s of %2$s files…" as a pattern: the places in their order in the English.
    private static Pattern pattern(String english) {
        Matcher place = PLACE.matcher(english);
        StringBuffer out = new StringBuffer();
        int from = 0;
        for (; place.find(); from = place.end()) out.append(Pattern.quote(english.substring(from, place.start()))).append("(.+?)");
        return Pattern.compile(out.append(Pattern.quote(english.substring(from))).toString());
    }
}
