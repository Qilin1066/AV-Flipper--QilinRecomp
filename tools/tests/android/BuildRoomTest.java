package io.github.qilin1066.avf;

// The room a build needs (BuildRoom), on a desktop JVM: when it is refused, when warned of, and the numbers said.
public final class BuildRoomTest {
    private static int checks;
    private static void check(boolean ok, String what) {
        ++checks;
        if (!ok) throw new AssertionError(what);
    }
    private static final long MB = 1L << 20;

    public static void main(String[] args) {
        String none = BuildRoom.refusal(120 * MB, 0, 0);
        check(none != null && none.contains("has 120 MB free") && none.contains("at least 400 MB"), "a first build, far too little: " + none);
        check(BuildRoom.refusal(400 * MB - 1, 0, 0) != null && BuildRoom.refusal(400 * MB, 0, 0) == null, "the limit itself");
        check(BuildRoom.refusal(0, 0, 0) == null && BuildRoom.refusal(-1, 0, 0) == null, "not known: not refused");

        // What is there already counts, up to its share: the C++ and the library are written anew.
        String kept = BuildRoom.refusal(200 * MB, 69 * MB, 50 * MB);
        check(kept != null && kept.contains("at least 281 MB"), "the kit and the kept files count: " + kept);
        check(BuildRoom.refusal(281 * MB, 69 * MB, 50 * MB) == null, "enough with them");
        check(BuildRoom.needed(400, 5000 * MB, 5000 * MB) == 231 * MB, "never as if nothing were to be written");
        check(BuildRoom.needed(400, -1, -1) == 400 * MB, "sizes not known");
        String part = BuildRoom.refusal(100 * MB, 1, 0);
        check(part != null && part.contains("at least 400 MB"), "rounded up: " + part);

        String close = BuildRoom.warning(500 * MB, 1024, 69 * MB, 0);
        check(close != null && close.contains("has 500 MB free") && close.contains("955 MB is a safe amount"), "it may just fit: " + close);
        check(BuildRoom.warning(1024 * MB, 1024, 0, 0) == null && BuildRoom.warning(0, 1024, 0, 0) == null, "room enough, or not known");
        System.out.println("A build's room: " + checks + " checks passed");
    }
}
