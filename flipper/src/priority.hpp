// Host thread priorities: the threads that pace frames (the game's, the GPU
// command thread, the main loop that presents) ahead of the ones that only
// need to finish eventually (shader compiles, cache saves), so background work
// never takes the core a frame is waiting on.
//
// Best effort: Linux lets anyone lower a thread (nice) but raising one needs
// CAP_SYS_NICE or an RLIMIT_NICE allowance, so there `high` usually stays
// normal and the gap comes from the background threads alone.
#pragma once

#include <cstdint>
#include <span>

namespace avf {

enum class Priority { background, high };

// Sets the calling thread's priority. True if the system took it. On Windows
// `high` also joins the multimedia scheduler's "Games" class (MMCSS), so the
// thread isn't held back behind background work.
//
// On Android `background` also keeps the thread to the slower cores, where there are such
// (background_cpus). A thread's niceness only shares out a core two threads both want; which core
// a busy one gets the scheduler decides by its load, so a worker compiling flat out is put on a fast
// one, and the frame's threads, idle for part of each frame, find it taken and its caches theirs no more.
bool set_this_thread_priority(Priority p);

// The cores for background work, a bit each, by the cores' speeds (any unit; 0: not known): the
// fastest kinds are left to the game's thread, the GPU thread and the main one, kind by kind until
// those three have a core each, as long as two cores stay for the rest. 0: no such split (all the
// same, too few, or a speed not known), and nothing is kept from any.
uint64_t background_cpus(std::span<const uint32_t> speeds);
// How many cores this device's `background` threads are kept to, or 0: all.
unsigned background_cpu_count();

// Once, at start: Windows 11 throttles a process whose window is hidden or
// covered (slower cores, its timer request ignored); the game's clock runs
// regardless, so opt out. And a process started at normal priority goes to
// above normal (as Grabbed by the Ghoulies and Wii Play QilinRecomp have it): a
// busy machine's other programs (a build, say) then don't take the processor from
// the game's threads the multimedia scheduler doesn't lift, and `background`
// threads drop to the lowest level, at most level with other programs' ordinary
// threads. AVF_PRIORITY=normal keeps it normal. Elsewhere nothing.
void tune_process();

// The display's last vblank and refresh period, on the steady clock (ns), from
// the compositor (Windows: DwmGetCompositionTimingInfo). False where there are none.
bool display_vblank(uint64_t& vblank_ns, uint64_t& period_ns);

}  // namespace avf
