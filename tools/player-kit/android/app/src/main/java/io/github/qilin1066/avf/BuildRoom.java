package io.github.qilin1066.avf;

// Whether the phone has room for a game's build, said before it starts. No Android classes, so a
// desktop JVM tests it (tools/tests/android/BuildRoomTest.java).
final class BuildRoom {
    private BuildRoom() {}

    // What a build takes from nothing, at the least: the compiler's files (69 MB), the game's C++ (up to
    // 97 MB, Super Monkey Ball 2's), its compiled files and its library (170 MB with the C++ for F-Zero GX,
    // measured on a PC), and some to spare. Never measured on a phone.
    static final long LEAST_MB = 400;
    // The most that earlier files count for: the C++ and the library are written anew each time.
    private static final long KIT_MB = 69, OBJECTS_MB = 100;

    // The bytes still needed of `totalMb`, with `kit` bytes of the compiler's files and `objects` bytes of
    // the game's compiled files there already.
    static long needed(long totalMb, long kit, long objects) {
        return Math.max(0, (totalMb << 20) - Math.min(Math.max(0, kit), KIT_MB << 20) - Math.min(Math.max(0, objects), OBJECTS_MB << 20));
    }

    // Why the build can't start with `free` bytes (0 or less: not known, so not refused), or null.
    static String refusal(long free, long kit, long objects) {
        long needed = needed(LEAST_MB, kit, objects);
        if (free <= 0 || free >= needed) return null;
        return "This phone has " + (free >> 20) + " MB free, and building the game needs at least " + up(needed)
            + " MB. Free some space, then tap Build again.";
    }

    // What to say before a build that may just fit, or null: `comfortableMb` is game.txt's build_space_mb.
    static String warning(long free, long comfortableMb, long kit, long objects) {
        long needed = needed(comfortableMb, kit, objects);
        if (free <= 0 || free >= needed) return null;
        return "This phone has " + (free >> 20) + " MB free, and " + up(needed)
            + " MB is a safe amount for building the game. If the room runs out, the build stops, and what is already compiled is kept.";
    }

    private static long up(long bytes) { return (bytes + (1L << 20) - 1) >> 20; }
}
