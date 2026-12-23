package io.github.qilin1066.avf;

import java.util.List;
import java.util.Map;

// The games' descriptions (GameList) on a desktop JVM, in the form games.sh writes them.
public final class GameListTest {
    static int checks;
    static void check(boolean value, String message) {
        ++checks;
        if (!value) throw new AssertionError(message);
    }
    public static void main(String[] args) {
        Map<String, String> base = GameList.parse("# a note = here\r\ngames=supermonkeyball; fzerogx\r\nidentify={qilin} identify {input} --json --build {game:build}\r\n");
        check(GameList.names(base).equals(List.of("supermonkeyball", "fzerogx")), "the games in order");
        check(base.size() == 2, "a comment isn't a value");
        Map<String, String> game = GameList.parse("title=F-Zero GX (in development)\nbuild=F-Zero GX (USA)\nstep.1=a\nstep.2=b\nstep.4=d\nempty=\n");
        check(GameList.steps(game).equals(List.of("a", "b")), "the steps, up to a gap");
        check("".equals(game.get("empty")), "an empty value");
        Map<String, String> values = Map.of("qilin", "/lib/q.so", "input", "/my discs/{kit} $1.iso", "kit", "/k", "gen", "/g", "tool:qilin-dsp", "/lib/dsp.so");
        check(GameList.command(base.get("identify"), game, values).equals(
            List.of("/lib/q.so", "identify", "/my discs/{kit} $1.iso", "--json", "--build", "F-Zero GX (USA)")),
            "a path and a title with spaces stay one word, and a path's own braces stay");
        check(GameList.command("{tool:qilin-dsp} lift main.dol --out {gen}/dsp_ucode.cpp", game, values).equals(
            List.of("/lib/dsp.so", "lift", "main.dol", "--out", "/g/dsp_ucode.cpp")), "a name inside a word");
        boolean refused = false;
        try {
            GameList.command("{tool:new} x", game, values);
        } catch (IllegalArgumentException e) {
            refused = true;
        }
        check(refused, "an unknown name is an error");
        System.out.println("Games' descriptions: " + checks + " checks passed");
    }
}
