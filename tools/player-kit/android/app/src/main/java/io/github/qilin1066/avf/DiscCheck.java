package io.github.qilin1066.avf;

// What `qilin identify --json` said of a disc (recomp/src/identify.cpp's to_json: one object on a
// line, "message" its last field), for the player when the disc is refused: "This is ..., another
// game." rather than only "Disc check failed (3)". No Android classes, so a desktop JVM tests it
// (tools/tests/android/DiscCheckTest.java).
final class DiscCheck {
    private DiscCheck() {}

    private static final String FOR = " This download is for ";

    // The answers of every game's check, for a disc that none of them takes, as one message. Each
    // says what the disc is, then which one game it was compared with: what it is is said once, and
    // the discs the app takes are named together. An answer about another revision of one of the
    // app's discs is the one that matters: the others only say it is another game.
    static String together(java.util.Collection<String> answers) {
        java.util.LinkedHashSet<String> said = new java.util.LinkedHashSet<>(), wanted = new java.util.LinkedHashSet<>();
        for (String answer : answers) {
            if (answer.endsWith(" of that disc.")) return answer;
            int at = answer.indexOf(FOR);
            said.add(at < 0 ? answer : answer.substring(0, at));
            if (at >= 0) wanted.add(answer.substring(at + FOR.length()).replaceFirst("\\.$", ""));
        }
        String text = String.join("\n\n", said);
        return wanted.isEmpty() ? text : text + "\n\nThis app is for:\n" + String.join("\n", wanted);
    }

    // Why `qilin-disc unpack` couldn't unpack `archive`, from its output: "qilin-disc: <archive>: <why>".
    static String unpackProblem(String output, String archive, int code) {
        String start = "qilin-disc: " + archive + ": ", found = null;
        for (String line : output.split("[\r\n]+")) if (line.startsWith(start)) found = line.substring(start.length());
        if (found == null) return "The disc check failed (" + code + "). See the troubleshooting log.";
        if (found.startsWith("a ") || found.startsWith("one part ")) return "This is " + found + ".";
        return "This archive can't be used: " + found + ".";
    }

    // What the player is told of a disc the app takes though the project hasn't tried its release (another
    // region's or revision's): identify's message, or null for a disc it knows.
    static String untried(String output) {
        String said = message(output);
        return said != null && said.contains(", a release that isn't officially supported.") ? said : null;
    }

    // The message of the last identify answer in `output` (the program's lines, other text
    // around them), or null if there is none.
    static String message(String output) {
        if (output == null) return null;
        String found = null;
        for (String line : output.split("\r?\n")) {
            int at = line.indexOf("\"message\": \"");
            if (!line.startsWith("{") || at < 0) continue;
            String text = unescape(line, at + "\"message\": \"".length());
            if (text != null && !text.isEmpty()) found = text;
        }
        return found;
    }

    // A JSON string's text from `from` (just after its opening quote) to its closing quote.
    private static String unescape(String line, int from) {
        StringBuilder out = new StringBuilder();
        for (int i = from; i < line.length(); ++i) {
            char c = line.charAt(i);
            if (c == '"') return out.toString();
            if (c != '\\') { out.append(c); continue; }
            if (++i >= line.length()) return null;
            char e = line.charAt(i);
            switch (e) {
                case 'n': out.append('\n'); break;
                case 't': out.append('\t'); break;
                case 'r': out.append('\r'); break;
                case 'b': out.append('\b'); break;
                case 'f': out.append('\f'); break;
                case 'u':
                    if (i + 4 >= line.length()) return null;
                    try {
                        out.append((char) Integer.parseInt(line.substring(i + 1, i + 5), 16));
                    } catch (NumberFormatException bad) {
                        return null;
                    }
                    i += 4;
                    break;
                default: out.append(e);  // \" \\ \/
            }
        }
        return null;  // (no closing quote: cut short)
    }
}
