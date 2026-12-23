package io.github.qilin1066.avf;

import java.util.ArrayList;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;
import java.util.regex.Matcher;
import java.util.regex.Pattern;

// The games' descriptions, as games.sh's write_game_txt writes them for every system's download:
// game.txt, and <game>.txt over it. No Android classes, so a desktop JVM tests it
// (tools/tests/android/GameListTest.java).
final class GameList {
    private static final Pattern GAME_KEY = Pattern.compile("\\{game:(\\w+)\\}");

    private GameList() {}

    // A description's name=value lines.
    static Map<String, String> parse(String text) {
        Map<String, String> values = new LinkedHashMap<>();
        for (String line : text.split("\r?\n")) {
            int at = line.indexOf('=');
            if (at > 0 && !line.trim().startsWith("#")) values.put(line.substring(0, at).trim(), line.substring(at + 1).trim());
        }
        return values;
    }

    // game.txt's games, in their order.
    static List<String> names(Map<String, String> base) {
        List<String> names = new ArrayList<>();
        for (String name : base.getOrDefault("games", "").split("[;,]"))
            if (!name.trim().isEmpty()) names.add(name.trim());
        return names;
    }

    // step.1, step.2 and so on, as many as there are.
    static List<String> steps(Map<String, String> game) {
        List<String> steps = new ArrayList<>();
        for (int i = 1; game.containsKey("step." + i); ++i) steps.add(game.get("step." + i));
        return steps;
    }

    // A command's words, each with {game:key} and the {name}s of values filled in after the split:
    // a path or a title with spaces stays one word. An unfilled {name} is an error, not an argument.
    static List<String> command(String template, Map<String, String> game, Map<String, String> values) {
        List<String> words = new ArrayList<>();
        for (String word : template.trim().split("\\s+")) {
            Matcher key = GAME_KEY.matcher(word);
            StringBuffer filled = new StringBuffer();
            while (key.find()) key.appendReplacement(filled, Matcher.quoteReplacement(game.getOrDefault(key.group(1), "")));
            key.appendTail(filled);
            String result = filled.toString();
            boolean known = !word.contains("{") || !word.equals(result);
            for (Map.Entry<String, String> value : values.entrySet()) {
                String name = "{" + value.getKey() + "}";
                if (!result.contains(name)) continue;
                result = result.replace(name, value.getValue());
                known = true;
                break;
            }
            if (!known) throw new IllegalArgumentException("Unknown name in the game's description: " + word);
            words.add(result);
        }
        return words;
    }
}
