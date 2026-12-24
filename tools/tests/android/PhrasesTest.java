package io.github.qilin1066.avf;

// The app's finished messages said in another language (Phrases) on a desktop JVM.
public final class PhrasesTest {
    private static int checks;
    private static void is(String got, String want) {
        ++checks;
        if (!want.equals(got)) throw new AssertionError("\"" + got + "\" should be \"" + want + "\"");
    }
    public static void main(String[] args) {
        String[] english = {"Compiling %1$s", "Compiling %1$s of %2$s files…", "%1$s failed (%2$s). See the build log.", "This app is for:",
                            "This is %1$s (%2$s), another game.", "a disc", "This is %1$s, disc %2$s revision %3$s.",
                            "This download is for revision %1$s of that disc."};
        String[] other = {"Kompilieren von %1$s", "%2$s Dateien, %1$s fertig…", "%1$s: fehlgeschlagen (%2$s).", "Diese App ist für:",
                          "Das ist %1$s (%2$s), ein anderes Spiel.", "eine Disc", "Das ist %1$s, Disc %2$s Revision %3$s.",
                          "Dieser Download ist für Revision %1$s dieser Disc."};
        is(Phrases.say("Compiling 3 of 120 files…", english, other), "120 Dateien, 3 fertig…");
        is(Phrases.say("Compiling a$1.cpp failed (1). See the build log.", english, other), "Kompilieren von a$1.cpp: fehlgeschlagen (1).");
        is(Phrases.say("This is a disc (GALE01), another game.\n\nThis app is for:\nOne (USA)", english, other),
           "Das ist eine Disc (GALE01), ein anderes Spiel.\n\nDiese App ist für:\nOne (USA)");
        is(Phrases.say("This is One (USA), disc GMBE8P revision 1. This download is for revision 0 of that disc.", english, other),
           "Das ist One (USA), Disc GMBE8P Revision 1. Dieser Download ist für Revision 0 dieser Disc.");
        is(Phrases.say("Nobody translated this.", english, other), "Nobody translated this.");
        System.out.println("The app's messages in another language: " + checks + " checks passed");
    }
}
