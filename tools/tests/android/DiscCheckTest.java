package io.github.qilin1066.avf;

// The phone's disc check's message (DiscCheck) on a desktop JVM, from identify's own JSON.
public final class DiscCheckTest {
    static int checks;
    static void check(boolean value, String message) {
        ++checks;
        if (!value) throw new AssertionError(message);
    }
    public static void main(String[] args) {
        String wrong = "{\"ok\": false, \"title\": \"SUPER SMASH BROS. \\\"MELEE\\\"\", \"id\": \"GALE01\", \"version\": \"2\", "
            + "\"checked\": false, \"message\": \"This is SUPER SMASH BROS. \\\"MELEE\\\" (GALE01), another game. This download is for "
            + "Super Monkey Ball (USA), disc GMBE8P revision 0.\"}\n";
        check(("This is SUPER SMASH BROS. \"MELEE\" (GALE01), another game. This download is for Super Monkey Ball "
               + "(USA), disc GMBE8P revision 0.").equals(DiscCheck.message(wrong)), "the message, unescaped");
        check("a\\b/c\u00e9\nd".equals(DiscCheck.message("{\"message\": \"a\\\\b\\/c\\u00e9\\nd\"}")), "escapes");
        check("Second.".equals(DiscCheck.message("qilin: a line of its own\r\n{\"message\": \"First.\"}\r\n{\"ok\": false, \"message\": \"Second.\"}\r\n")),
              "the last answer, between other lines and Windows line ends");
        check(DiscCheck.message("") == null && DiscCheck.message(null) == null, "nothing said");
        check(DiscCheck.message("{\"ok\": false, \"message\": \"cut sho") == null, "a line cut short says nothing");
        check(DiscCheck.message("{\"message\": \"bad \\u12\"}") == null, "a bad escape says nothing");
        check(DiscCheck.message("{\"ok\": false, \"message\": \"\"}") == null, "an empty message says nothing");
        check(DiscCheck.message("error: \"message\": \"not JSON\"") == null, "only identify's object counts");
        String untried = "This is F-Zero GX for Europe (GFZP01 revision 0), a release that isn't officially supported. It is built by its likeness to "
            + "F-Zero GX (USA): that may stop, saying what is missing, and the game may show errors. Its main.dol's SHA-256 is 0123.";
        check(untried.equals(DiscCheck.untried("{\"ok\": true, \"checked\": false, \"message\": \"" + untried + "\"}")), "a release that isn't officially supported");
        check(DiscCheck.untried("{\"ok\": true, \"checked\": true, \"message\": \"This is One (USA): the right disc.\"}") == null, "a known disc");
        String other = "This is a disc (GALE01), another game.", forOne = " This download is for One (USA), disc GMBE8P revision 0.",
            forTwo = " This download is for Two (USA), disc GM2E8P revision 0.";
        check((other + "\n\nThis app is for:\nOne (USA), disc GMBE8P revision 0\nTwo (USA), disc GM2E8P revision 0")
              .equals(DiscCheck.together(java.util.Arrays.asList(other + forOne, other + forTwo))), "another game: said once, then the app's games");
        String revision = "This is One (USA), disc GMBE8P revision 1. This download is for revision 0 of that disc.";
        check(revision.equals(DiscCheck.together(java.util.Arrays.asList(revision, other + forTwo))), "another revision of one of the games");
        check("Not a disc.".equals(DiscCheck.together(java.util.Arrays.asList("Not a disc."))), "no disc at all");
        String out = "unpacking /d/disc.importing into /d/disc.importing.image, this once\nqilin-disc: /d/disc.importing: ";
        check("This is a RAR archive, which isn't read here.".equals(DiscCheck.unpackProblem(out + "a RAR archive, which isn't read here\n", "/d/disc.importing", 1)), "not an image");
        check("This archive can't be used: it can't be unpacked: why.".equals(DiscCheck.unpackProblem(out + "it can't be unpacked: why\r\n", "/d/disc.importing", 1)), "a damaged archive");
        check(DiscCheck.unpackProblem("", "/d/disc.importing", 137).contains("(137)"), "a tool that said nothing");
        System.out.println("Disc check message: " + checks + " checks passed");
    }
}
