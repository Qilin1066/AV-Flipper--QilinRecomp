// The thread model (flipper/src/threads.cpp, os.cpp) without the game.
//
// The real scheduler and interrupt layer run "guest" functions written here
// in C++, entered through a function table as lifted code would be. Each test
// is a small program in the OS's API, and the order of events it records is
// checked against what the GameCube's OS does: priorities and preemption,
// sleeping on thread queues, priorities changed on the fly, suspend counts,
// exit values, the scheduler switched off, alarms, the interrupt mask, SRAM.
// mutexes and the priority their waiters lend, message queues, semaphores, what
// a restart hands on. (No game here links OSJoinThread, OSYieldThread or
// OSDetachThread: the tests wait as the games' code does, on a thread queue.)
//
// The build is the shape source's (GEZE8P) with the places it lacks added at
// made-up addresses. THREADS_TEST_SDK=<a game's disc ID> runs it all with that
// game's SDK facts (os.hpp's SdkFacts) instead.
#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <iterator>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "audio.hpp"
#include "boot.hpp"
#include "build.hpp"
#include "os.hpp"
#include "threads.hpp"
#include "builds.hpp"
#include "qilin/rt/report.hpp"

namespace rt = qilin::rt;
using rt::Cpu;

namespace avf {
void dsp_interrupt_enables(uint32_t) {}  // no DSP here
uint64_t ai_counter_next_step() { return UINT64_MAX; }  // nor its sample counter
bool card_busy() { return false; }      // nor memory cards
uint32_t g_dropped_at = 0, g_dropped_bytes = 0;
namespace gx {
void cpu_cache_dropped(uint32_t address, uint32_t bytes) { g_dropped_at = address, g_dropped_bytes = bytes; }  // nor a GPU
}
}  // namespace avf

namespace {

// The OS functions, at their addresses in the supported build (threads.cpp, os.cpp, build.hpp;
// main checks each against its replacement's name).
constexpr uint32_t kCreateThread = 0x801D8CD4u, kResumeThread = 0x801D915Cu, kSuspendThread = 0x801D93E4u,
                   kCancelThread = 0x801D8FA0u, kExitThread = 0x801D8EBCu, kSleepThread = 0x801D9554u,
                   kWakeupThread = 0x801D9640u, kInitThreadQueue = 0x801D877Cu, kDisableScheduler = 0x801D8798u,
                   kEnableScheduler = 0x801D87D8u, kGetCurrentThread = 0x801D878Cu, kSetThreadPriority = 0x801D9744u,
                   kGetThreadPriority = 0x801D9804u, kInitAlarm = 0x801D298Cu, kCreateAlarm = 0x801D29D8u,
                   kSetAlarm = 0x801D2C38u, kCancelAlarm = 0x801D2CA0u, kGetTime = 0x801D98B8u,
                   kTicksToCalendarTime = 0x801D9AD8u, kResetSystem = 0x801D7274u, kRegisterResetFunction = 0x801D7138u,
                   kSetInterruptHandler = 0x801D5888u, kMaskInterrupts = 0x801D5C04u, kUnmaskInterrupts = 0x801D5C8Cu,
                   kDisableInterrupts = 0x801D583Cu, kRestoreInterrupts = 0x801D5864u, kGetSoundMode = 0x801D810Cu,
                   kSetSoundMode = 0x801D818Cu, kLockSram = 0x801D7B9Cu, kUnlockSram = 0x801D7F90u,
                   kReschedule = 0x801D8CA4u, kReadRom = 0x801D7FE8u;
// (GEZE8P's OSInit and the four it calls: builds.cpp's OSInit, EXIInit, SIInit, DVDInit and __OSInitAudioSystem)
constexpr uint32_t kOSInit = 0x801D2154u, kEXIInit = 0x8023DB40u, kSIInit = 0x8023B390u, kDVDInit = 0x801DC6B8u,
                   kInitAudioSystem = 0x801D36F8u;
// The rest, made up where the shape source hasn't them.
constexpr uint32_t kInitMutex = 0x80005000u;
constexpr uint32_t kLockMutex = 0x80005010u;
constexpr uint32_t kUnlockMutex = 0x80005020u;
constexpr uint32_t kInitMessageQueue = 0x80005030u;
constexpr uint32_t kSendMessage = 0x80005040u;
constexpr uint32_t kReceiveMessage = 0x80005050u;
constexpr uint32_t kJamMessage = 0x80005060u;
constexpr uint32_t kInitSemaphore = 0x80005070u;
constexpr uint32_t kWaitSemaphore = 0x80005080u;
constexpr uint32_t kTryWaitSemaphore = 0x80005090u;
constexpr uint32_t kSignalSemaphore = 0x800050A0u;
constexpr uint32_t kSetAbsAlarm = 0x800050B0u;
constexpr uint32_t kSetPeriodicAlarm = 0x800050C0u;
constexpr uint32_t kIsThreadTerminated = 0x800050D0u;
constexpr uint32_t kGetResetCode = 0x801D752Cu;
constexpr uint32_t kGetSaveRegion = 0x800050F0u;
constexpr uint32_t kSetSaveRegion = 0x80005100u;
constexpr uint32_t kSetErrorHandler = 0x801D4910u;
constexpr uint32_t kLCStoreBlocks = 0x80005120u;
constexpr uint32_t kLCLoadBlocks = 0x80005130u;
constexpr uint32_t kGetEuRgb60Mode = 0x80005140u;
constexpr uint32_t kSetEuRgb60Mode = 0x80005150u;
constexpr uint32_t kGetLanguage = 0x80005160u;
constexpr uint32_t kSetLanguage = 0x80005170u;
constexpr uint32_t kMapPages = 0x80005820u, kProtectPages = 0x80005830u;
constexpr uint32_t kPageTableInit = 0x80005800u, kGetResetSwitchState = 0x80005810u,
                   kDCInvalidateRange = 0x801D39A0u;
constexpr qilin::Place kAdded[] = {
    {"game_PageTableInit", kPageTableInit, true},
    {"game_PageTableWords", 0x801A6710u, false},
    {"game_MemoryFlags", 0x801A6CE0u, false},
    {"game_MapPages", kMapPages, true},
    {"game_ProtectPages", kProtectPages, true},
    {"OSGetResetSwitchState", kGetResetSwitchState, true},
    {"OSInitMutex", kInitMutex, true},
    {"OSLockMutex", kLockMutex, true},
    {"OSUnlockMutex", kUnlockMutex, true},
    {"OSInitMessageQueue", kInitMessageQueue, true},
    {"OSSendMessage", kSendMessage, true},
    {"OSReceiveMessage", kReceiveMessage, true},
    {"OSJamMessage", kJamMessage, true},
    {"OSInitSemaphore", kInitSemaphore, true},
    {"OSWaitSemaphore", kWaitSemaphore, true},
    {"OSTryWaitSemaphore", kTryWaitSemaphore, true},
    {"OSSignalSemaphore", kSignalSemaphore, true},
    {"OSSetAbsAlarm", kSetAbsAlarm, true},
    {"OSSetPeriodicAlarm", kSetPeriodicAlarm, true},
    {"OSIsThreadTerminated", kIsThreadTerminated, true},
    {"OSGetSaveRegion", kGetSaveRegion, true},
    {"OSSetSaveRegion", kSetSaveRegion, true},
    {"LCStoreBlocks", kLCStoreBlocks, true},
    {"LCLoadBlocks", kLCLoadBlocks, true},
    {"OSGetEuRgb60Mode", kGetEuRgb60Mode, true},
    {"OSSetEuRgb60Mode", kSetEuRgb60Mode, true},
    {"OSGetLanguage", kGetLanguage, true},
    {"OSSetLanguage", kSetLanguage, true},
};
struct Named {
    uint32_t address;
    const char* name;
};
constexpr Named kNamed[] = {
    {kCreateThread, "OSCreateThread"}, {kResumeThread, "OSResumeThread"}, {kSuspendThread, "OSSuspendThread"},
    {kCancelThread, "OSCancelThread"}, {kExitThread, "OSExitThread"}, {kSleepThread, "OSSleepThread"},
    {kWakeupThread, "OSWakeupThread"}, {kInitThreadQueue, "OSInitThreadQueue"}, {kDisableScheduler, "OSDisableScheduler"},
    {kEnableScheduler, "OSEnableScheduler"}, {kGetCurrentThread, "OSGetCurrentThread"},
    {kSetThreadPriority, "OSSetThreadPriority"}, {kGetThreadPriority, "OSGetThreadPriority"}, {kInitAlarm, "OSInitAlarm"},
    {kCreateAlarm, "OSCreateAlarm"}, {kSetAlarm, "OSSetAlarm"}, {kCancelAlarm, "OSCancelAlarm"}, {kGetTime, "OSGetTime"},
    {kTicksToCalendarTime, "OSTicksToCalendarTime"}, {kResetSystem, "OSResetSystem"},
    {kRegisterResetFunction, "OSRegisterResetFunction"}, {kSetInterruptHandler, "__OSSetInterruptHandler"},
    {kMaskInterrupts, "__OSMaskInterrupts"}, {kUnmaskInterrupts, "__OSUnmaskInterrupts"},
    {kDisableInterrupts, "OSDisableInterrupts"}, {kRestoreInterrupts, "OSRestoreInterrupts"},
    {kGetSoundMode, "OSGetSoundMode"}, {kSetSoundMode, "OSSetSoundMode"}, {kLockSram, "__OSLockSram"},
    {kUnlockSram, "__OSUnlockSram"}, {kReadRom, "__OSReadROM"}, {kReschedule, "__OSReschedule"}, {kOSInit, "OSInit"}, {kDCInvalidateRange, "DCInvalidateRange"},
    {kInitMutex, "OSInitMutex"},
    {kLockMutex, "OSLockMutex"},
    {kUnlockMutex, "OSUnlockMutex"},
    {kInitMessageQueue, "OSInitMessageQueue"},
    {kSendMessage, "OSSendMessage"},
    {kReceiveMessage, "OSReceiveMessage"},
    {kJamMessage, "OSJamMessage"},
    {kInitSemaphore, "OSInitSemaphore"},
    {kWaitSemaphore, "OSWaitSemaphore"},
    {kTryWaitSemaphore, "OSTryWaitSemaphore"},
    {kSignalSemaphore, "OSSignalSemaphore"},
    {kSetAbsAlarm, "OSSetAbsAlarm"},
    {kSetPeriodicAlarm, "OSSetPeriodicAlarm"},
    {kIsThreadTerminated, "OSIsThreadTerminated"},
    {kGetResetCode, "OSGetResetCode"},
    {kGetSaveRegion, "OSGetSaveRegion"},
    {kSetSaveRegion, "OSSetSaveRegion"},
    {kSetErrorHandler, "OSSetErrorHandler"},
    {kLCStoreBlocks, "LCStoreBlocks"},
    {kLCLoadBlocks, "LCLoadBlocks"},
    {kGetEuRgb60Mode, "OSGetEuRgb60Mode"},
    {kSetEuRgb60Mode, "OSSetEuRgb60Mode"},
    {kGetLanguage, "OSGetLanguage"},
    {kSetLanguage, "OSSetLanguage"},
};

// Guest memory the tests use (MEM1, clear of the addresses the OS fixes).
constexpr uint32_t kThreadA = 0x80100000u, kThreadB = 0x80100400u, kStackA = 0x80110000u, kStackB = 0x80120000u,
                   kStackSize = 0x8000u, kQueue = 0x80130200u, kAlarm = 0x80130400u, kAlarm2 = 0x80130440u,
                   kCalendar = 0x80130600u,
                   kThreadC = 0x80100800u, kStackC = 0x80128000u, kMutex = 0x80130000u, kQueueArray = 0x80130300u,
                   kOut = 0x80130500u, kSemaphore = 0x80130580u, kBuffer = 0x80150000u,
                   kKept = 0x811FFF00u,  // (where F-Zero AX keeps its 256 bytes over a restart: 80207F08)
                   kSleepQueue = 0x80130700u, kResetInfo = 0x80130800u, kBi2 = 0x80140000u;

std::vector<std::string> g_log;
int g_failures = 0;

void note(const std::string& s) {
    g_log.push_back(s);
    if (std::getenv("THREADS_TEST_VERBOSE")) std::printf("  .. %s\n", s.c_str());
}

uint32_t os(Cpu& c, uint32_t fn, uint32_t a = 0, uint32_t b = 0, uint32_t d = 0, uint32_t e = 0, uint32_t f = 0,
            uint32_t g = 0, uint32_t h = 0) {
    c.r[3] = a, c.r[4] = b, c.r[5] = d, c.r[6] = e, c.r[7] = f, c.r[8] = g, c.r[9] = h;
    rt::call(c, fn);
    return c.r[3];
}
void create(Cpu& c, uint32_t thread, uint32_t entry, uint32_t param, uint32_t stack, int priority, bool detached = false) {
    if (!os(c, kCreateThread, thread, entry, param, stack, kStackSize, static_cast<uint32_t>(priority), detached))
        rt::fatal(&c, "OSCreateThread failed");
}

// A thread's state (+0x2C8): moribund (8) once it has ended, 0 once it has
// also left the list of active threads.
bool terminated(uint32_t thread) {
    const uint16_t state = rt::peek16(thread + 0x2C8);
    return state == 8 || state == 0;
}
// Wait for a thread to end, as OSJoinThread would: asleep on its join queue
// (+0x2E8), which its exit wakes; then its exit value (+0x2D8).
uint32_t join(Cpu& c, uint32_t thread) {
    while (!terminated(thread)) os(c, kSleepThread, thread + 0x2E8);
    return rt::peek32(thread + 0x2D8);
}

void expect(const char* test, const std::vector<std::string>& want) {
    if (g_log == want) {
        std::printf("ok   %s\n", test);
    } else {
        ++g_failures;
        std::printf("FAIL %s\n  want:", test);
        for (const auto& s : want) std::printf(" %s", s.c_str());
        std::printf("\n  got: ");
        for (const auto& s : g_log) std::printf(" %s", s.c_str());
        std::printf("\n");
    }
    g_log.clear();
}

// ---- the guest functions, at made-up addresses in the function table.
constexpr uint32_t kFnHigh = 0x80004000u, kFnLowWaker = 0x80004010u, kFnCounter = 0x80004030u, kFnExiter = 0x80004040u,
                   kFnSelf = 0x80004060u, kFnCancelled = 0x800040A0u, kFnWake = 0x800040B0u, kFnInterrupt = 0x800040C0u,
                   kFnNothing = 0x800040F0u, kFnResumeA = 0x80004100u, kFnLoopingHandler = 0x80004110u,
                   kFnReset = 0x80004120u, kFnRanInReset = 0x80004130u, kFnCancelledAlarm = 0x80004140u,
                   kFnRaiser = 0x80004150u, kFnRescheduler = 0x80004160u, kFnWhichAlarm = 0x80004170u,
                   kFnLowSender = 0x80004180u, kFnMutexTaker = 0x80004190u, kFnHolder = 0x800041A0u, kFnWanter = 0x800041B0u,
                   kFnMiddle = 0x800041C0u, kFnChain = 0x800041D0u, kFnChainWaiter = 0x800041E0u, kFnOwner = 0x800041F0u,
                   kFnPeriodic = 0x80004200u, kFnSemaphoreWaiter = 0x80004210u, kFnSleeper = 0x80004220u,
                   kFnFullSender = 0x80004230u, kFnCancelInterrupted = 0x80004240u, kFnCancelledByAlarm = 0x80004250u;

// A lifted loop as qilin lift emits it: each time round its back edge tests
// the poll flag and, when it's set, calls the poll hook (a safe point).
void lifted_loop(Cpu& c, int ms) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end)
        if (rt::poll_due()) c.hooks->poll(c);
}
// The same loop until the log holds `awaited` (a thread an alarm readied has run at a safe point).
// A fixed 100 ms window failed when this thread or the poll clock got no core for that long (a
// computer busy with builds); 30 s only bounds a hang. The order of the notes is still checked.
void lifted_loop_until(Cpu& c, const std::string& awaited) {
    const auto end = std::chrono::steady_clock::now() + std::chrono::seconds(30);
    const auto seen = [&] { return std::find(g_log.begin(), g_log.end(), awaited) != g_log.end(); };
    while (!seen() && std::chrono::steady_clock::now() < end)
        if (rt::poll_due()) c.hooks->poll(c);
}

void fn_high(Cpu& c) {  // runs as soon as it's resumed, and returns a value
    note("high " + std::to_string(c.r[3]));
    c.r[3] = 42;
}
void fn_low_waker(Cpu& c) {  // runs only when main sleeps; main preempts it on the wake-up
    note("low");
    os(c, kWakeupThread, kQueue);
    note("low-done");
    c.r[3] = 0;
}
void fn_counter(Cpu& c) {  // the sound library's way: a thread that raises another above itself
    note("counter " + std::to_string(os(c, kGetThreadPriority, os(c, kGetCurrentThread))));
    os(c, kSetThreadPriority, kThreadB, 10);  // B, ready at 20, now outranks it: runs at once
    note("counter-done");
    c.r[3] = 0;
}
void fn_exiter(Cpu& c) {  // OSExitThread from deep inside
    note("exiter");
    os(c, kExitThread, 99);
    note("not reached");
}
void fn_self(Cpu& c) {  // suspends itself; main resumes it
    note("self-suspend");
    os(c, kSuspendThread, os(c, kGetCurrentThread));
    note("self-resumed");
    c.r[3] = 0;
}
void fn_raiser(Cpu& c) {  // lowers itself below main: main runs before it goes on
    note("raiser");
    os(c, kSetThreadPriority, os(c, kGetCurrentThread), 24);
    note("raiser-done");
    c.r[3] = 0;
}
void fn_cancelled(Cpu& c) {
    note("cancel-me");
    os(c, kSuspendThread, os(c, kGetCurrentThread));
    note("FAIL cancelled thread resumed");
}
void fn_wake(Cpu& c) {  // an alarm handler that wakes the sleep queue's threads
    note("alarm-wakes");
    os(c, kWakeupThread, kSleepQueue);
}
void fn_cancelled_alarm(Cpu&) { note("FAIL a cancelled alarm fired"); }
void fn_rescheduler(Cpu& c) {  // an interrupt's callback as the GBA library's: readies A, then asks for the switch
    os(c, kResumeThread, kThreadA);
    os(c, kReschedule);
    note("handler-done");
}
void fn_interrupt(Cpu& c) {  // an interrupt handler: (interrupt, context)
    note("interrupt " + std::to_string(c.r[3]) + (avf::interrupts_enabled() ? " on" : " off"));
}
void fn_which_alarm(Cpu& c) {  // an alarm handler that says which alarm fired
    note(c.r[3] == kAlarm ? "alarm A" : "alarm B");
}
void fn_nothing(Cpu&) {}
void fn_resume_a(Cpu& c) {  // an alarm handler that readies thread A
    os(c, kResumeThread, kThreadA);
}
void fn_looping_handler(Cpu& c) {  // one that readies A, then loops: nothing may switch inside it
    os(c, kResumeThread, kThreadA);
    lifted_loop(c, 10);
    note("handler-done");
}
// A reset function (OSRegisterResetFunction): on its first call it readies a
// thread above main's and loops; none may run while the reset functions do.
void fn_reset(Cpu& c) {
    if (!c.r[3]) {
        create(c, kThreadA, kFnRanInReset, 0, kStackA, 8);
        os(c, kResumeThread, kThreadA);
        lifted_loop(c, 5);
    }
    c.r[3] = 1;
}
// Message queues and mutexes.
void fn_low_sender(Cpu& c) {  // runs only when main blocks; main preempts it on the send
    note("low");
    os(c, kSendMessage, kQueue, 7, 1);
    note("low-done");
    c.r[3] = 0;
}
void fn_mutex_taker(Cpu& c) {  // blocks on main's mutex
    note("taker");
    os(c, kLockMutex, kMutex);
    note("taker-has-mutex");
    os(c, kUnlockMutex, kMutex);
    note("taker-done");
    c.r[3] = 0;
}
// Priority inversion: a low thread holds a mutex a high one wants, and a middle one is ready.
void fn_holder(Cpu& c) {  // low
    os(c, kLockMutex, kMutex);
    note("low-locks");
    os(c, kResumeThread, kThreadB);  // the high one: runs at once, and blocks on the mutex
    note("low-goes-on");
    os(c, kResumeThread, kThreadC);  // the middle one: must not run before the mutex is free
    note("low-unlocks");
    os(c, kUnlockMutex, kMutex);
    note("low-done");
    c.r[3] = 0;
}
void fn_wanter(Cpu& c) {  // high
    note("high-wants");
    os(c, kLockMutex, kMutex);
    note("high-has-mutex");
    os(c, kUnlockMutex, kMutex);
    c.r[3] = 0;
}
void fn_middle(Cpu&) { note("middle"); }
void fn_chain(Cpu& c) {
    os(c, kLockMutex, kMutex + 0x40);
    os(c, kLockMutex, kMutex);
    note("FAIL the chain ran");
}
void fn_chain_waiter(Cpu& c) {
    os(c, kLockMutex, kMutex + 0x40);
    note("FAIL the chain's waiter ran");
}
void fn_owner(Cpu& c) {  // takes the mutex, then stays: ended with it held
    os(c, kLockMutex, kMutex);
    note("owner");
    os(c, kSuspendThread, os(c, kGetCurrentThread));
    os(c, kExitThread, 5);
}
int g_periodic = 0;
void fn_periodic(Cpu& c) {  // a periodic alarm's handler: counts, and wakes the sleepers at the third
    if (++g_periodic == 3) os(c, kWakeupThread, kSleepQueue);
}
void fn_semaphore_waiter(Cpu& c) {
    note("waits");
    note("had " + std::to_string(os(c, kWaitSemaphore, kSemaphore)));
}
void fn_sleeper(Cpu& c) {  // sleeps on the sleep queue
    note("sleeps");
    os(c, kSleepThread, kSleepQueue);
    note("awake");
}
void fn_full_sender(Cpu& c) {  // sends to a queue that is full
    note("sends");
    os(c, kSendMessage, kQueue, 5, 1);
    note("sent");
}
void fn_cancel_interrupted(Cpu& c) {  // an alarm handler that cancels the thread it interrupted (its context)
    note("alarm-cancels");
    os(c, kCancelThread, c.r[4]);
    note("handler-done");
}
void fn_cancelled_by_alarm(Cpu& c) {  // loops until an alarm's handler cancels it
    note("looping");
    os(c, kCreateAlarm, kAlarm2);
    c.r[3] = kAlarm2, c.r[5] = 0, c.r[6] = static_cast<uint32_t>(avf::kTimerHz / 500), c.r[7] = kFnCancelInterrupted;
    rt::call(c, kSetAlarm);
    lifted_loop(c, 5000);
    note("FAIL a thread cancelled by an interrupt ran on");
}
int g_dvd_inits = 0;
void fn_dvd_init(Cpu&) { ++g_dvd_inits; }

void fn_ran_in_reset(Cpu&) {
    std::printf("FAIL a thread ran while the reset functions did\n");
    std::fflush(nullptr);
}

// What qilin lift generates for a replaced function: a stub in the function
// table that hands the call to the runtime's registry.
template <uint32_t A>
void replaced(Cpu& c) {
    c.hooks->replaced(c, A);
}
#define STUB(a) {a, replaced<a>}

const rt::FunctionEntry kFunctions[] = {  // sorted at start-up
    {kFnHigh, fn_high},
    {kFnLowWaker, fn_low_waker},
    {kFnCounter, fn_counter},
    {kFnExiter, fn_exiter},
    {kFnSelf, fn_self},
    {kFnCancelled, fn_cancelled},
    {kFnWake, fn_wake},
    {kFnInterrupt, fn_interrupt},
    {kFnNothing, fn_nothing},
    {kFnResumeA, fn_resume_a},
    {kFnLoopingHandler, fn_looping_handler},
    {kFnReset, fn_reset},
    {kFnRanInReset, fn_ran_in_reset},
    {kFnCancelledAlarm, fn_cancelled_alarm},
    {kFnRaiser, fn_raiser},
    {kFnRescheduler, fn_rescheduler},
    {kFnWhichAlarm, fn_which_alarm},
    {kFnLowSender, fn_low_sender},
    {kFnMutexTaker, fn_mutex_taker},
    {kFnHolder, fn_holder},
    {kFnWanter, fn_wanter},
    {kFnMiddle, fn_middle},
    {kFnChain, fn_chain},
    {kFnChainWaiter, fn_chain_waiter},
    {kFnOwner, fn_owner},
    {kFnPeriodic, fn_periodic},
    {kFnSemaphoreWaiter, fn_semaphore_waiter},
    {kFnSleeper, fn_sleeper},
    {kFnFullSender, fn_full_sender},
    {kFnCancelInterrupted, fn_cancel_interrupted},
    {kFnCancelledByAlarm, fn_cancelled_by_alarm},
    {kDVDInit, fn_dvd_init},  // OSInit calls these four: other libraries', or lifted
    {kInitAudioSystem, fn_nothing},
    {kEXIInit, fn_nothing},
    {kSIInit, fn_nothing},
    STUB(kOSInit),
    STUB(kReadRom),
    STUB(kCreateThread),
    STUB(kResumeThread),
    STUB(kSuspendThread),
    STUB(kCancelThread),
    STUB(kExitThread),
    STUB(kSleepThread),
    STUB(kWakeupThread),
    STUB(kInitThreadQueue),
    STUB(kDisableScheduler),
    STUB(kEnableScheduler),
    STUB(kGetCurrentThread),
    STUB(kSetThreadPriority),
    STUB(kGetThreadPriority),
    STUB(kInitAlarm),
    STUB(kCreateAlarm),
    STUB(kSetAlarm),
    STUB(kCancelAlarm),
    STUB(kGetTime),
    STUB(kTicksToCalendarTime),
    STUB(kResetSystem),
    STUB(kRegisterResetFunction),
    STUB(kSetInterruptHandler),
    STUB(kMaskInterrupts),
    STUB(kUnmaskInterrupts),
    STUB(kDisableInterrupts),
    STUB(kRestoreInterrupts),
    STUB(kGetSoundMode),
    STUB(kSetSoundMode),
    STUB(kLockSram),
    STUB(kUnlockSram),
    STUB(kReschedule),
    STUB(kPageTableInit),
    STUB(kGetResetSwitchState),
    STUB(kMapPages),
    STUB(kProtectPages),
    STUB(kDCInvalidateRange),
    STUB(kInitMutex),
    STUB(kLockMutex),
    STUB(kUnlockMutex),
    STUB(kInitMessageQueue),
    STUB(kSendMessage),
    STUB(kReceiveMessage),
    STUB(kJamMessage),
    STUB(kInitSemaphore),
    STUB(kWaitSemaphore),
    STUB(kTryWaitSemaphore),
    STUB(kSignalSemaphore),
    STUB(kSetAbsAlarm),
    STUB(kSetPeriodicAlarm),
    STUB(kIsThreadTerminated),
    STUB(kGetResetCode),
    STUB(kGetSaveRegion),
    STUB(kSetSaveRegion),
    STUB(kSetErrorHandler),
    STUB(kLCStoreBlocks),
    STUB(kLCLoadBlocks),
    STUB(kGetEuRgb60Mode),
    STUB(kSetEuRgb60Mode),
    STUB(kGetLanguage),
    STUB(kSetLanguage),
};
#undef STUB

// ---- the tests, run in order by the main thread (priority 16).
void test_preemption(Cpu& c) {
    create(c, kThreadA, kFnHigh, 1, kStackA, 8);
    note("created");
    os(c, kResumeThread, kThreadA);  // outranks main: runs before this returns
    note("back");
    note("joined " + std::to_string(join(c, kThreadA)));
    expect("a higher priority thread runs as soon as it is resumed", {"created", "high 1", "back", "joined 42"});
}

void test_thread_queue(Cpu& c) {
    rt::poke32(kQueue, 0xDEADBEEFu), rt::poke32(kQueue + 4, 0xDEADBEEFu);
    os(c, kInitThreadQueue, kQueue);
    note(rt::peek32(kQueue) == 0 && rt::peek32(kQueue + 4) == 0 ? "empty" : "not empty");
    create(c, kThreadA, kFnLowWaker, 0, kStackA, 20);
    os(c, kResumeThread, kThreadA);  // lower priority: main goes on
    note("main");
    os(c, kSleepThread, kQueue);  // the waker runs; its wake-up readies main, which preempts it
    note("woken");
    join(c, kThreadA);
    note("joined");
    expect("sleeping on a queue runs a lower thread, and the wake-up preempts it", {"empty", "main", "low", "woken", "low-done", "joined"});
}

// OSSetThreadPriority and OSGetThreadPriority (AV-Flipper's sound library uses them).
void test_set_priority(Cpu& c) {
    create(c, kThreadA, kFnHigh, 10, kStackA, 20);
    os(c, kResumeThread, kThreadA);  // below main: waits
    note(std::to_string(os(c, kGetThreadPriority, kThreadA)) + " " + std::to_string(os(c, kGetThreadPriority, os(c, kGetCurrentThread))));
    note(std::to_string(os(c, kSetThreadPriority, kThreadA, 8)));  // now above main: runs before this returns
    note("back " + std::to_string(rt::peek32(kThreadA + 0x2D4)));
    join(c, kThreadA);
    note(std::to_string(os(c, kSetThreadPriority, os(c, kGetCurrentThread), 32)) + " " +
         std::to_string(os(c, kGetThreadPriority, os(c, kGetCurrentThread))));  // out of range: refused, unchanged
    expect("raising a ready thread above the caller runs it at once; 32 is refused",
           {"20 16", "high 10", "1", "back 8", "0 16"});

    // A thread lowering itself below main gives way; one raising another above itself gives way to it.
    create(c, kThreadA, kFnRaiser, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);
    note("main");
    join(c, kThreadA);
    create(c, kThreadA, kFnCounter, 0, kStackA, 12);
    create(c, kThreadB, kFnHigh, 11, kStackB, 20);
    os(c, kResumeThread, kThreadB);  // waits below main
    os(c, kResumeThread, kThreadA);  // runs at once, and raises B above itself
    note("main-again");
    join(c, kThreadA);
    join(c, kThreadB);
    // Main lowering itself below a ready thread runs that thread.
    create(c, kThreadA, kFnHigh, 12, kStackA, 20);
    os(c, kResumeThread, kThreadA);
    note("lowering");
    os(c, kSetThreadPriority, os(c, kGetCurrentThread), 24);
    note("main-lowered");
    os(c, kSetThreadPriority, os(c, kGetCurrentThread), 16);
    join(c, kThreadA);
    expect("a thread's own priority change gives the CPU to whoever is now best",
           {"raiser", "main", "raiser-done", "counter 12", "high 11", "counter-done", "main-again", "lowering", "high 12", "main-lowered"});
}

void test_suspend(Cpu& c) {
    // Suspend counts: a created thread starts at 1; two suspends need two more resumes.
    create(c, kThreadA, kFnHigh, 3, kStackA, 8);
    note(std::to_string(os(c, kSuspendThread, kThreadA)));
    note(std::to_string(os(c, kResumeThread, kThreadA)));
    note(std::to_string(os(c, kResumeThread, kThreadA)));  // 1 -> 0: runs before the call returns
    join(c, kThreadA);
    // A thread suspending itself runs again only once resumed.
    create(c, kThreadA, kFnSelf, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);
    note("main");
    os(c, kResumeThread, kThreadA);
    join(c, kThreadA);
    expect("suspend counts", {"1", "2", "high 3", "1", "self-suspend", "main", "self-resumed"});
}

void test_exit(Cpu& c) {
    create(c, kThreadA, kFnExiter, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);
    note("state " + std::to_string(rt::peek16(kThreadA + 0x2C8)) + " value " + std::to_string(join(c, kThreadA)));
    // The list of active threads (0x800000DC, linked at +0x2FC): a finished
    // thread stays on it, unless it was created detached.
    const auto active = [](uint32_t thread) {
        for (uint32_t t = rt::peek32(0x800000DCu); t; t = rt::peek32(t + 0x2FC))
            if (t == thread) return true;
        return false;
    };
    note(active(kThreadA) ? "listed" : "unlisted");
    create(c, kThreadA, kFnHigh, 4, kStackA, 8, true);  // detached from the start: gone as it ends
    create(c, kThreadB, kFnHigh, 5, kStackB, 20);
    note(active(kThreadA) && active(kThreadB) ? "both listed" : "missing");
    os(c, kResumeThread, kThreadA);
    note(std::string(active(kThreadA) ? "listed" : "unlisted") + " state " + std::to_string(rt::peek16(kThreadA + 0x2C8)));
    os(c, kCancelThread, kThreadB);  // never run: ends where it stands
    note("cancelled state " + std::to_string(rt::peek16(kThreadB + 0x2C8)) + (active(kThreadB) ? " listed" : " unlisted"));
    expect("OSExitThread ends a thread with its value; a detached one leaves the active list as it ends",
           {"exiter", "state 8 value 99", "listed", "both listed", "high 4", "unlisted state 0", "cancelled state 8 listed"});
}

// OSCancelThread on a thread that has ended does nothing, as the OS's does (its switch on the
// state returns for any but ready, running and waiting). A detached one already left the
// active list as it ended: unlinking it again from the neighbours it had then would cut the
// list where they have changed since.
void test_cancel_ended(Cpu& c) {
    const auto active = [](uint32_t thread) {
        for (uint32_t t = rt::peek32(0x800000DCu); t; t = rt::peek32(t + 0x2FC))
            if (t == thread) return true;
        return false;
    };
    create(c, kThreadA, kFnHigh, 1, kStackA, 8, true);  // detached
    create(c, kThreadB, kFnHigh, 2, kStackB, 20);
    create(c, kThreadC, kFnHigh, 3, kStackC, 20);
    os(c, kResumeThread, kThreadA);  // runs and ends: off the list, between its neighbours of then
    os(c, kCancelThread, kThreadB);  // never run: moribund, listed
    create(c, kThreadB, kFnHigh, 2, kStackB, 20);  // again: off the list and back on at its end, after C
    os(c, kCancelThread, kThreadA);  // ended: nothing
    note(std::string(active(kThreadB) ? "B" : "-") + (active(kThreadC) ? "C" : "-") + " state " + std::to_string(rt::peek16(kThreadA + 0x2C8)));
    os(c, kCancelThread, kThreadB), os(c, kCancelThread, kThreadC);
    expect("OSCancelThread on a thread that has ended changes nothing", {"high 1", "BC state 0"});
}

// With the scheduler off, the running thread keeps the CPU whatever it readies.
void test_scheduler_off(Cpu& c) {
    create(c, kThreadA, kFnHigh, 6, kStackA, 8);
    note(std::to_string(os(c, kDisableScheduler)));
    os(c, kResumeThread, kThreadA);  // outranks main, but can't run yet
    note("still-main");
    note(std::to_string(os(c, kEnableScheduler)));
    note("enabled");  // enabling doesn't switch by itself, as on the OS
    join(c, kThreadA);
    note("after");
    expect("OSDisableScheduler holds back a higher thread until the scheduler is on again",
           {"0", "still-main", "1", "enabled", "high 6", "after"});
}

// With the scheduler off, SelectThread (801D8A7C) returns at once: a thread that sleeps or
// suspends itself runs on, in that state, and leaves the CPU at the first switch after the
// scheduler is on again; woken or resumed before then, it never leaves.
void test_scheduler_off_self(Cpu& c) {
    const uint32_t me = os(c, kGetCurrentThread);
    const auto state = [me] { return std::to_string(rt::peek16(me + 0x2C8)) + "/" + std::to_string(rt::peek32(me + 0x2CC)); };
    create(c, kThreadA, kFnWake, 0, kStackA, 20);  // below main: waits
    os(c, kResumeThread, kThreadA);
    os(c, kDisableScheduler);
    os(c, kSleepThread, kSleepQueue);
    note("slept " + state());
    os(c, kEnableScheduler);
    note("enabled");
    os(c, kReschedule);  // A runs, and its wake-up gives main the CPU back
    note("back " + state());
    join(c, kThreadA);
    expect("with the scheduler off, a sleeping thread runs on until the scheduler next switches",
           {"slept 4/0", "enabled", "alarm-wakes", "back 2/0"});

    create(c, kThreadA, kFnWake, 0, kStackA, 20);
    os(c, kResumeThread, kThreadA);
    os(c, kDisableScheduler);
    os(c, kSleepThread, kSleepQueue);
    os(c, kWakeupThread, kSleepQueue);  // woken before it left
    note("woken " + state());
    os(c, kEnableScheduler);
    os(c, kReschedule);  // main is still the best: it stays
    note("stayed " + state());
    os(c, kDisableScheduler);
    const uint32_t suspended = os(c, kSuspendThread, me);  // no switch
    note(std::to_string(suspended) + " " + state());
    const uint32_t resumed = os(c, kResumeThread, me);
    note(std::to_string(resumed) + " " + state());
    os(c, kEnableScheduler);
    os(c, kReschedule);
    note("resumed " + state());
    join(c, kThreadA);  // A runs only now, and wakes no one
    expect("woken or resumed while the scheduler is off, it keeps the CPU",
           {"woken 1/0", "stayed 2/0", "0 1/1", "1 1/0", "resumed 2/0", "alarm-wakes"});
}

// __OSReschedule: outside an interrupt it switches to a higher thread readied while the
// scheduler was off; inside one (the GBA library's SI callback) it leaves the switch to the
// interrupt's end.
void test_reschedule(Cpu& c) {
    create(c, kThreadA, kFnHigh, 7, kStackA, 8);
    os(c, kDisableScheduler);
    os(c, kResumeThread, kThreadA);
    os(c, kEnableScheduler);
    note("enabled");
    os(c, kReschedule);
    note("rescheduled");
    join(c, kThreadA);
    create(c, kThreadA, kFnHigh, 9, kStackA, 8);
    os(c, kSetInterruptHandler, 19, kFnRescheduler);
    os(c, kUnmaskInterrupts, 0x80000000u >> 19);
    const uint32_t was = os(c, kDisableInterrupts);
    avf::raise_interrupt(19);
    os(c, kRestoreInterrupts, was);  // arrives here
    note("back");
    join(c, kThreadA);
    os(c, kMaskInterrupts, 0x80000000u >> 19);
    expect("__OSReschedule switches to a readied higher thread, and leaves it to an interrupt's end inside one",
           {"enabled", "high 7", "rescheduled", "handler-done", "high 9", "back"});
}

void test_cancellation(Cpu& c) {
    // The native thread must keep its object alive while it unwinds even if
    // the guest address is reused at once.
    for (int i = 0; i < 64; ++i) {
        create(c, kThreadA, kFnCancelled, 0, kStackA, 8);
        os(c, kResumeThread, kThreadA);
        os(c, kCancelThread, kThreadA);
        create(c, kThreadA, kFnHigh, 5, kStackA, 8);
        os(c, kResumeThread, kThreadA);
        join(c, kThreadA);
    }
    std::vector<std::string> expected;
    for (int i = 0; i < 64; ++i) { expected.push_back("cancel-me"); expected.push_back("high 5"); }
    expect("cancelled threads' addresses can be reused immediately", expected);
}

// Alarms due together (no safe point came between their times) fire in the order of their times,
// as the OS's alarm queue has them, whatever their addresses.
void test_alarm_order(Cpu& c) {
    const uint64_t ms = avf::kTimerHz / 1000;
    constexpr uint32_t kAlarmB = kAlarm + 0x40;
    const auto set = [&](uint32_t alarm, uint64_t ticks) {
        os(c, kCreateAlarm, alarm);
        c.r[3] = alarm, c.r[4] = 0, c.r[5] = 0, c.r[6] = static_cast<uint32_t>(ticks), c.r[7] = kFnWhichAlarm;
        rt::call(c, kSetAlarm);
    };
    const uint32_t was = os(c, kDisableInterrupts);
    set(kAlarm, 3 * ms);
    set(kAlarmB, 2 * ms);  // the later address, the earlier time
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
    os(c, kRestoreInterrupts, was);  // both arrive here
    expect("alarms due together fire in their times' order", {"alarm B", "alarm A"});
}

void test_alarm_and_sleep(Cpu& c) {
    // OSInitAlarm (AV-Flipper's EXI code calls it again) leaves the alarms working. An
    // alarm in 5 ms wakes main, asleep on a thread queue with nothing else to run: its
    // handler runs while every thread waits, as an interrupt. One cancelled never fires.
    const uint64_t ms = avf::kTimerHz / 1000;
    os(c, kInitAlarm);
    const auto t0 = std::chrono::steady_clock::now();
    os(c, kCreateAlarm, kAlarm);
    os(c, kCreateAlarm, kAlarm2);
    c.r[3] = kAlarm2, c.r[4] = 0, c.r[5] = 0, c.r[6] = static_cast<uint32_t>(2 * ms), c.r[7] = kFnCancelledAlarm;
    rt::call(c, kSetAlarm);
    c.r[3] = kAlarm, c.r[4] = 0, c.r[5] = 0, c.r[6] = static_cast<uint32_t>(5 * ms), c.r[7] = kFnWake;
    rt::call(c, kSetAlarm);
    note(rt::peek32(kAlarm) == kFnWake ? "armed" : "not armed");
    os(c, kCancelAlarm, kAlarm2);
    note(rt::peek32(kAlarm2) == 0 ? "cancelled" : "still armed");
    os(c, kInitAlarm);
    os(c, kSleepThread, kSleepQueue);
    const auto took = std::chrono::steady_clock::now() - t0;
    note("slept");
    note(took >= std::chrono::milliseconds(5) ? "on time" : "early");
    note(rt::peek32(kAlarm) == 0 ? "disarmed" : "armed");  // a one-shot alarm clears its handler
    expect("an alarm fires while every thread waits, on time, and wakes the sleeper; a cancelled one doesn't",
           {"armed", "cancelled", "alarm-wakes", "slept", "on time", "disarmed"});
}

// Interrupts by the OS's numbers: a handler runs with interrupts off at the
// next safe point; while the CPU has them off it waits; one the OS has masked
// is held until it's unmasked, as the hardware's line stays up.
void test_interrupts(Cpu& c) {
    os(c, kSetInterruptHandler, 19, kFnInterrupt);
    os(c, kSetInterruptHandler, 7, kFnInterrupt);
    os(c, kUnmaskInterrupts, 0x80000000u >> 19);
    const uint32_t was = os(c, kDisableInterrupts);
    avf::raise_interrupt(19);
    note("raised");
    os(c, kRestoreInterrupts, was);  // arrives here
    avf::raise_interrupt(7);        // masked since OSInit
    os(c, kRestoreInterrupts, 1);
    note("masked");
    note(os(c, kUnmaskInterrupts, 0x80000000u >> 7) == (0xFFFFFFE0u & ~(0x80000000u >> 19)) ? "mask-was-right" : "mask-was-wrong");
    os(c, kRestoreInterrupts, 1);
    note(os(c, kMaskInterrupts, 0x80000000u >> 7) & (0x80000000u >> 7) ? "still-masked" : "unmasked");
    expect("interrupts wait for the CPU's enable and the OS's mask", {"raised", "interrupt 19 off", "masked", "mask-was-right", "interrupt 7 off", "unmasked"});
}

// Safe points in lifted loops (poll_point, with the poll clock): an alarm
// that readies a higher thread switches to it inside a loop that calls
// nothing; not while interrupts are off, nor inside a handler that loops.
void test_safe_points(Cpu& c) {
    const uint64_t ms = avf::kTimerHz / 1000;
    const auto alarm_in = [&](uint64_t ticks, uint32_t handler) {
        os(c, kCreateAlarm, kAlarm);
        c.r[3] = kAlarm, c.r[4] = 0, c.r[5] = 0, c.r[6] = static_cast<uint32_t>(ticks), c.r[7] = handler;
        rt::call(c, kSetAlarm);
    };
    create(c, kThreadA, kFnHigh, 7, kStackA, 8);
    alarm_in(3 * ms, kFnResumeA);
    note("looping");
    lifted_loop_until(c, "high 7");
    note("loop-done");
    join(c, kThreadA);
    expect("a loop's back edge is a safe point: an alarm's thread runs inside it", {"looping", "high 7", "loop-done"});

    create(c, kThreadA, kFnHigh, 8, kStackA, 8);
    const uint32_t was = os(c, kDisableInterrupts);
    alarm_in(3 * ms, kFnResumeA);
    lifted_loop(c, 30);
    note("loop-done");
    os(c, kRestoreInterrupts, was);  // the alarm arrives here
    note("restored");
    join(c, kThreadA);
    expect("with interrupts off, a loop takes nothing", {"loop-done", "high 8", "restored"});

    create(c, kThreadA, kFnHigh, 9, kStackA, 8);
    alarm_in(3 * ms, kFnLoopingHandler);
    note("looping");
    lifted_loop_until(c, "high 9");
    note("loop-done");
    join(c, kThreadA);
    expect("a handler's loop switches nothing: the thread it readied runs after it",
           {"looping", "handler-done", "high 9", "loop-done"});
}

void test_message_queue(Cpu& c) {
    os(c, kInitMessageQueue, kQueue, kQueueArray, 2);
    create(c, kThreadA, kFnLowSender, 0, kStackA, 20);
    os(c, kResumeThread, kThreadA);
    note("main");
    os(c, kReceiveMessage, kQueue, kOut, 1);  // blocks: the sender runs; its send readies main, which preempts it
    note("got " + std::to_string(rt::peek32(kOut)));
    join(c, kThreadA);
    note("joined");
    expect("a blocking receive runs a lower thread, and the send preempts it", {"main", "low", "got 7", "low-done", "joined"});
    // FIFO order, a full queue refuses a non-blocking send, a jam goes first; the uncached view is the same queue.
    const uint32_t alias = kQueue | 0x40000000u;
    os(c, kInitMessageQueue, alias, kQueueArray, 2);
    note(std::to_string(os(c, kSendMessage, kQueue, 1, 0)));
    note(std::to_string(os(c, kSendMessage, alias, 2, 0)));
    note(std::to_string(os(c, kSendMessage, kQueue, 3, 0)));  // full
    os(c, kReceiveMessage, kQueue, kOut, 0);
    note("r" + std::to_string(rt::peek32(kOut)));
    note(std::to_string(os(c, kJamMessage, kQueue, 9, 0)));
    for (int i = 0; i < 2; ++i) {
        os(c, kReceiveMessage, kQueue, kOut, 0);
        note("r" + std::to_string(rt::peek32(kOut)));
    }
    note(std::to_string(os(c, kReceiveMessage, kQueue, kOut, 0)));  // empty
    expect("message queues keep order, refuse when full, jam to the front", {"1", "1", "0", "r1", "1", "r9", "r2", "0"});
}

// Queues made again, or changed, while a thread sleeps on them (a stack object's address used again).
void test_queues_made_again(Cpu& c) {
    os(c, kInitThreadQueue, kSleepQueue);
    create(c, kThreadA, kFnSleeper, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);
    os(c, kInitThreadQueue, kSleepQueue);  // another queue now, with nobody on it
    os(c, kWakeupThread, kSleepQueue);
    note("main");
    os(c, kCancelThread, kThreadA);
    expect("a thread queue made again has none of the old one's sleepers", {"sleeps", "main"});

    os(c, kInitMessageQueue, kQueue, kQueueArray, 1);
    rt::poke32(kQueueArray, 0), rt::poke32(kQueueArray + 4, 0);
    os(c, kSendMessage, kQueue, 1, 0);  // full
    create(c, kThreadA, kFnFullSender, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);
    rt::poke32(kQueue + 0x14, 2);  // it has room for two now
    os(c, kReceiveMessage, kQueue, kOut, 0);
    note("[1] = " + std::to_string(rt::peek32(kQueueArray + 4)));
    expect("a sender that slept goes by the queue's size as it is then", {"sends", "sent", "[1] = 5"});
}

void test_mutex(Cpu& c) {
    os(c, kInitMutex, kMutex);
    os(c, kLockMutex, kMutex);
    os(c, kLockMutex, kMutex);  // recursive
    create(c, kThreadA, kFnMutexTaker, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);  // runs, blocks on the mutex, main goes on
    os(c, kUnlockMutex, kMutex);     // still held once: nothing happens
    note("main-holds count=" + std::to_string(rt::peek32(kMutex + 0xC)));
    os(c, kUnlockMutex, kMutex);  // free: the taker outranks main and runs to the end
    note("main-done owner=" + std::to_string(rt::peek32(kMutex + 8)));
    join(c, kThreadA);
    expect("a mutex blocks its taker until the owner's last unlock, recursion included",
           {"taker", "main-holds count=1", "taker-has-mutex", "taker-done", "main-done owner=0"});

    create(c, kThreadA, kFnHolder, 0, kStackA, 20);
    create(c, kThreadB, kFnWanter, 0, kStackB, 8);
    create(c, kThreadC, kFnMiddle, 0, kStackC, 12);
    os(c, kResumeThread, kThreadA);  // below main: runs when main waits for it
    join(c, kThreadA);
    join(c, kThreadB);
    join(c, kThreadC);
    expect("a mutex's waiter lends its priority to the owner: no thread in between runs first",
           {"low-locks", "high-wants", "low-goes-on", "low-unlocks", "high-has-mutex", "middle", "low-done"});

    // Ended with the mutex held, by another thread or by itself: the mutex is free again.
    create(c, kThreadA, kFnOwner, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);
    note(rt::peek32(kMutex + 8) == kThreadA ? "held" : "not held");
    os(c, kCancelThread, kThreadA);
    note("owner " + std::to_string(rt::peek32(kMutex + 8)));
    create(c, kThreadA, kFnOwner, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);
    os(c, kResumeThread, kThreadA);
    note("value " + std::to_string(join(c, kThreadA)) + " owner " + std::to_string(rt::peek32(kMutex + 8)) + " terminated " +
         std::to_string(os(c, kIsThreadTerminated, kThreadA)));
    expect("a thread that ends lets go of its mutexes", {"owner", "held", "owner 0", "owner", "value 5 owner 0 terminated 1"});
}

// A mutex made again while a thread holds it: that thread's end leaves the new holder its mutex.
void test_mutex_made_again(Cpu& c) {
    os(c, kInitMutex, kMutex);
    create(c, kThreadA, kFnOwner, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);  // takes it, and stays
    os(c, kInitMutex, kMutex);
    os(c, kLockMutex, kMutex);
    os(c, kCancelThread, kThreadA);
    note(rt::peek32(kMutex + 8) == os(c, kGetCurrentThread) ? "main's" : "taken away");
    os(c, kUnlockMutex, kMutex);
    expect("a mutex made again isn't the old holder's", {"owner", "main's"});
}

// An alarm's handler cancels the thread it interrupted: the thread ends once the interrupt is over
// (its exit value untouched), and interrupts go on being delivered after it.
void test_cancel_from_interrupt(Cpu& c) {
    create(c, kThreadA, kFnCancelledByAlarm, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);  // above main: it runs at once, until the alarm's handler cancels it
    const uint32_t value = join(c, kThreadA);
    note(value == 0xFFFFFFFFu ? "joined -1" : "joined " + std::to_string(value));
    os(c, kCreateAlarm, kAlarm);
    c.r[3] = kAlarm, c.r[5] = 0, c.r[6] = static_cast<uint32_t>(avf::kTimerHz / 1000), c.r[7] = kFnWhichAlarm;
    rt::call(c, kSetAlarm);
    lifted_loop_until(c, "alarm A");
    expect("a thread cancelled by an interrupt's handler ends when the interrupt is over; interrupts go on",
           {"looping", "alarm-cancels", "handler-done", "joined -1", "alarm A"});
}

// Priorities lent through a chain of mutexes, and taken back as the waiters go; the owner's own
// priority changed meanwhile.
void test_lent_priority(Cpu& c) {
    os(c, kInitMutex, kMutex);
    os(c, kInitMutex, kMutex + 0x40);
    os(c, kLockMutex, kMutex);
    const uint32_t me = os(c, kGetCurrentThread);
    const auto priority = [me] { return std::to_string(rt::peek32(me + 0x2D0)); };
    create(c, kThreadA, kFnChain, 0, kStackA, 12);
    os(c, kResumeThread, kThreadA);
    note(priority());
    create(c, kThreadB, kFnChainWaiter, 0, kStackB, 8);
    os(c, kResumeThread, kThreadB);
    note("chain " + priority());
    os(c, kSetThreadPriority, me, 18);
    note("lowered " + priority() + "/" + std::to_string(os(c, kGetThreadPriority, me)));
    os(c, kSetThreadPriority, me, 16);
    os(c, kSuspendThread, kThreadB);
    note("suspended " + priority());
    os(c, kResumeThread, kThreadB);
    note("resumed " + priority());
    os(c, kCancelThread, kThreadB);
    note("cancelled " + priority());
    os(c, kCancelThread, kThreadA);
    note("restored " + priority());
    os(c, kUnlockMutex, kMutex);
    expect("priorities lent through a chain of mutexes arrive and are taken back",
           {"12", "chain 8", "lowered 8/18", "suspended 12", "resumed 8", "cancelled 12", "restored 16"});
}

void test_semaphore(Cpu& c) {
    os(c, kInitSemaphore, kSemaphore, 1);
    note(std::to_string(os(c, kWaitSemaphore, kSemaphore)));     // 1 -> 0
    note(std::to_string(os(c, kTryWaitSemaphore, kSemaphore)));  // 0: refused, unchanged
    note("count " + std::to_string(rt::peek32(kSemaphore)));
    create(c, kThreadA, kFnSemaphoreWaiter, 0, kStackA, 8);
    os(c, kResumeThread, kThreadA);  // waits; main goes on
    note("main");
    note("was " + std::to_string(os(c, kSignalSemaphore, kSemaphore)));  // the waiter outranks main and takes it
    join(c, kThreadA);
    note("count " + std::to_string(rt::peek32(kSemaphore)));
    expect("a semaphore counts, refuses a try at 0, and wakes its waiter",
           {"1", "0", "count 0", "waits", "main", "had 1", "was 0", "count 0"});
}

// OSSetAbsAlarm fires at a time of the time base (at once if it's past); OSSetPeriodicAlarm again
// and again until it's cancelled.
void test_other_alarms(Cpu& c) {
    const uint64_t ms = avf::kTimerHz / 1000;
    const uint32_t was = os(c, kDisableInterrupts);
    const auto at = [&](uint32_t alarm, uint64_t time) {
        os(c, kCreateAlarm, alarm);
        c.r[3] = alarm, c.r[5] = static_cast<uint32_t>(time >> 32), c.r[6] = static_cast<uint32_t>(time), c.r[7] = kFnWhichAlarm;
        rt::call(c, kSetAbsAlarm);
    };
    at(kAlarm, avf::time_base() + ms);
    at(kAlarm2, avf::time_base() - ms);  // past
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
    os(c, kRestoreInterrupts, was);
    g_periodic = 0;
    const uint64_t start = avf::time_base();
    os(c, kCreateAlarm, kAlarm);
    c.r[3] = kAlarm, c.r[5] = static_cast<uint32_t>(start >> 32), c.r[6] = static_cast<uint32_t>(start);
    c.r[7] = 0, c.r[8] = static_cast<uint32_t>(2 * ms), c.r[9] = kFnPeriodic;
    rt::call(c, kSetPeriodicAlarm);
    note(rt::peek32(kAlarm + 0x1C) == 2 * ms && rt::peek32(kAlarm + 0x24) == static_cast<uint32_t>(start) ? "period" : "no period");
    os(c, kSleepThread, kSleepQueue);
    note(g_periodic >= 3 ? "three" : "too few");
    os(c, kCancelAlarm, kAlarm);
    const int then = g_periodic;
    lifted_loop(c, 10);
    note(g_periodic == then ? "stopped" : "still firing");
    expect("alarms at an absolute time, and periodic ones", {"alarm B", "alarm A", "period", "three", "stopped"});
}

// What differs between the SDKs: an OSThread's size, the error table's, what OSInit does.
void test_sdk_facts(Cpu& c) {
    const avf::SdkFacts& f = avf::sdk();
    const uint32_t end = kThreadA + f.thread_size;
    for (uint32_t a = kThreadA + 0x30C; a < kThreadA + 0x320; a += 4) rt::poke32(a, 0x5A5A5A5Au);
    create(c, kThreadA, kFnHigh, 0, kStackA, 20);
    bool cleared = true, kept = true;
    for (uint32_t a = kThreadA + 0x30C; a < end; a += 4) cleared = cleared && rt::peek32(a) == 0;
    for (uint32_t a = end; a < kThreadA + 0x320; a += 4) kept = kept && rt::peek32(a) == 0x5A5A5A5Au;
    note(cleared ? "cleared" : "left");
    note(kept ? "in bounds" : "written past its end");
    os(c, kCancelThread, kThreadA);
    os(c, kSetErrorHandler, 5, kFnNothing);
    note(os(c, kSetErrorHandler, 5, 0) == kFnNothing ? "handler" : "no handler");
    note(g_dvd_inits == (f.init_starts_drive ? 1 : 0) ? "drive" : "wrong drive start");
    note(rt::peek16(0x800030E6u) == (f.init_starts_drive ? 0x8000 : 0) ? "device" : "wrong device code");
    avf::g_reset_button.store(true);
    note(std::to_string(os(c, kGetResetSwitchState)));
    avf::g_reset_button.store(false);
    note(std::to_string(os(c, kGetResetSwitchState)));
    expect("an OSThread is its SDK's size, OSInit does what its SDK's does, and the reset switch is read",
           {"cleared", "in bounds", "handler", "drive", "device", "1", "0"});
}

// A build without a row: the same three facts, from the instructions that tell them.
void test_sdk_of_code() {
    const uint32_t create_at = avf::build::at("OSCreateThread"), handler_at = avf::build::at("OSSetErrorHandler"),
                   init_at = avf::build::at("OSInit"), drive_at = avf::build::at("DVDInit");
    constexpr uint32_t kBlr = 0x4E800020u, kNop = 0x60000000u;
    const uint32_t at[] = {create_at, create_at + 4, handler_at, handler_at + 4, init_at, init_at + 4};
    uint32_t was[std::size(at)];
    for (size_t i = 0; i < std::size(at); ++i) was[i] = rt::peek32(at[i]), rt::poke32(at[i], i % 2 ? kBlr : kNop);
    const auto say = [] {
        const avf::SdkFacts f = avf::sdk_of_code();
        note(std::to_string(f.thread_size) + " " + std::to_string(f.error_handlers) + (f.init_starts_drive ? " drive" : " none"));
    };
    say();
    rt::poke32(create_at, 0x93DF0310u);   // stw r30, 0x310(r31)
    rt::poke32(handler_at, 0x28060010u);  // cmplwi r6, 16
    rt::poke32(init_at, 0x48000001u | ((drive_at - init_at) & 0x03FFFFFCu));  // bl DVDInit
    say();
    rt::poke32(create_at, 0x90010310u);  // (on the stack: a frame's, not the thread's)
    say();
    for (size_t i = 0; i < std::size(at); ++i) rt::poke32(at[i], was[i]);
    expect("an SDK's facts are read from the program", {"784 16 none", "792 17 drive", "784 17 drive"});
}

// F-Zero's page table: taken off the arena's end, empty, and described in the game's own words.
void test_page_table(Cpu& c) {
    const std::string_view id = avf::sdk().disc_id;
    if (id != "GFZE01" && id != "GFZJ8P") return;
    const uint32_t words = avf::build::at("game_PageTableWords"), arena_hi = avf::build::at("__OSArenaHi");
    const uint32_t was = rt::peek32(arena_hi), table = (was - 0x40000u) & ~0x3FFFFu;
    rt::poke32(table, 1);
    os(c, kPageTableInit);
    note(rt::peek32(arena_hi) == table && rt::peek32(table) == 0 ? "taken" : "not taken");
    note(rt::peek32(words) == ((table & 0x0FFFFFFFu) | 0xC0000000u) && rt::peek32(words + 4) == 1 && rt::peek32(words + 8) == 0x40000u &&
                 rt::peek32(words + 12) == 0x1000u && rt::peek32(words + 16) == 0 && rt::peek32(words + 20) == 0xFFFF0000u
             ? "described" : "not described");
    rt::poke32(arena_hi, was);
    expect("F-Zero's page table", {"taken", "described"});
}

// The main module's window: it shows the table as it was when mapped, then as it was when protected.
void test_page_window(Cpu& c) {
    if (avf::sdk().disc_id != "GFZE01") return;
    constexpr uint32_t kAt = 0x23800000u, kSize = 0x1800u;
    const uint32_t from = (kBuffer + 0xFFFu) & ~0xFFFu;
    std::vector<uint32_t> was(0x2000 / 4);
    for (uint32_t i = 0; i < was.size(); ++i) was[i] = rt::peek32(from + i * 4);
    rt::poke32(from, 1), rt::poke32(from + 0x1FFC, 2);
    os(c, kMapPages, kAt, from, kSize);
    note(rt::peek32(kAt) == 1 && rt::peek32(kAt + 0x1FFC) == 2 ? "mapped" : "not mapped");
    rt::poke32(from, 3);
    os(c, kProtectPages, 0x80000000u, 0x2000, 1);  // elsewhere
    note(rt::peek32(kAt) == 1 ? "as mapped" : "changed");
    os(c, kProtectPages, from, kSize, 1);
    note(rt::peek32(kAt) == 3 ? "complete" : "not complete");
    for (uint32_t i = 0; i < was.size(); ++i) rt::poke32(from + i * 4, was[i]);
    expect("the pages F-Zero GX maps", {"mapped", "as mapped", "complete"});
}

void test_locked_cache(Cpu& c) {
    for (uint32_t i = 0; i < 4096; i += 4) rt::poke32(kBuffer + i, 0x10000u + i), rt::poke32(0xE0000000u + i, 0);
    os(c, kLCLoadBlocks, 0xE0000000u, kBuffer, 0);  // 0: 128 blocks, 4 KB
    note(rt::peek32(0xE0000000u) == 0x10000u && rt::peek32(0xE0000FFCu) == 0x10FFCu ? "loaded" : "not loaded");
    rt::poke32(kBuffer + 0x20, 0), rt::poke32(kBuffer + 0x40, 0);
    os(c, kLCStoreBlocks, kBuffer | 0x40000000u, 0xE0000000u, 2);  // two blocks, through the uncached view
    note(rt::peek32(kBuffer + 0x20) == 0x10020u && rt::peek32(kBuffer + 0x40) == 0 ? "stored" : "not stored");
    os(c, kDCInvalidateRange, kBuffer, 64);
    note(avf::g_dropped_at == kBuffer && avf::g_dropped_bytes == 64 ? "told" : "not told");
    expect("the locked cache's transfers, and the graphics told of a dropped cache", {"loaded", "stored", "told"});
}

// SRAM's settings, as the game reads and writes them.
void test_sram(Cpu& c) {
    note(std::to_string(os(c, kGetSoundMode)));  // stereo: set_console's
    os(c, kSetSoundMode, 0);
    note(std::to_string(os(c, kGetSoundMode)));
    const uint32_t sram = os(c, kLockSram);
    note(avf::interrupts_enabled() ? "on" : "off");  // off while it's locked
    note(os(c, kLockSram) == 0 ? "locked" : "locked twice");
    // The checksum pair is over the four words from +0xC: the flags changed, so did it.
    uint16_t sum = 0, inverse = 0;
    for (uint32_t a = sram + 0x0C; a < sram + 0x14; a += 2) sum = uint16_t(sum + rt::peek16(a)), inverse = uint16_t(inverse + uint16_t(~rt::peek16(a)));
    note(sum == rt::peek16(sram) && inverse == rt::peek16(sram + 2) ? "checksum" : "bad checksum");
    os(c, kUnlockSram, 0);
    note(avf::interrupts_enabled() ? "on" : "off");
    os(c, kSetEuRgb60Mode, 1);  // bit 6 of +0x11, not one of the flags at +0x13
    note(std::to_string(os(c, kGetEuRgb60Mode)) + " " + std::to_string(*rt::guest_ptr(sram + 0x11)) + " " + std::to_string(*rt::guest_ptr(sram + 0x13)));
    os(c, kSetEuRgb60Mode, 0);
    os(c, kSetLanguage, 3);  // the byte at +0x12, under the checksum too
    sum = 0;
    for (uint32_t a = sram + 0x0C; a < sram + 0x14; a += 2) sum = uint16_t(sum + rt::peek16(a));
    note(std::to_string(os(c, kGetLanguage)) + " " + std::to_string(*rt::guest_ptr(sram + 0x12)) + (sum == rt::peek16(sram) ? " checksum" : " bad checksum"));
    os(c, kSetLanguage, 0);
    os(c, kLockSram);  // written in place by the game: the settings file still hears of it
    avf::g_game_set_stereo.store(-1);
    rt::poke8(sram + 0x13, 4);
    os(c, kUnlockSram, 1);
    note(std::to_string(avf::g_game_set_stereo.load()));
    expect("SRAM: the sound mode, the lock, the checksum, 60 Hz, the language", {"1", "0", "off", "locked", "checksum", "on", "1 64 0", "3 3 checksum", "1"});
}

// OSTicksToCalendarTime and OSGetTime: dates from the time base, which
// counts from 1 January 2000 local time as on the console.
std::string calendar(Cpu& c, int64_t ticks) {
    c.r[3] = static_cast<uint32_t>(uint64_t(ticks) >> 32), c.r[4] = static_cast<uint32_t>(ticks), c.r[5] = kCalendar;
    rt::call(c, kTicksToCalendarTime);
    char out[96];
    const auto f = [](unsigned i) { return static_cast<int>(rt::peek32(kCalendar + 4 * i)); };
    std::snprintf(out, sizeof out, "%04d-%02d-%02d %02d:%02d:%02d.%03d%03d wday %d yday %d", f(5), f(4) + 1, f(3), f(2),
                  f(1), f(0), f(8), f(9), f(6), f(7));
    return out;
}

void test_calendar(Cpu& c) {
    const int64_t s = int64_t(avf::kTimerHz), day = s * 86400;
    note(calendar(c, 0));
    note(calendar(c, -1 * s));  // a second before: 1999
    // 2024-02-29 (a leap day) 13:45:30.250128 (128 us is exactly 7776 ticks): 8825 days after 2000-01-01
    note(calendar(c, 8825 * day + (13 * 3600 + 45 * 60 + 30) * s + s / 4 + s * 128 / 1000000));
    note(calendar(c, 9819 * day));  // 2026-11-19
    expect("OSTicksToCalendarTime: dates, weekdays, leap days, before 2000",
           {"2000-01-01 00:00:00.000000 wday 6 yday 0", "1999-12-31 23:59:59.000000 wday 5 yday 364",
            "2024-02-29 13:45:30.250128 wday 4 yday 59", "2026-11-19 00:00:00.000000 wday 4 yday 322"});

    // The time base is the PC's local date and time.
    rt::call(c, kGetTime);
    const int64_t now = static_cast<int64_t>(uint64_t(c.r[3]) << 32 | c.r[4]);
    const std::string got = calendar(c, now).substr(0, 16);  // to the minute
    // To the minute, allowing the guest clock to trail the PC's by up to two
    // (a slow runner, or a minute that turns between the two readings).
    const std::time_t t = std::time(nullptr);
    char want[32];
    bool match = false;
    for (std::time_t back = 0; back <= 120 && !match; back += 60) {
        const std::time_t then = t - back;
        char minute[32];
        std::strftime(minute, sizeof minute, "%Y-%m-%d %H:%M", std::localtime(&then));
        if (back == 0) std::memcpy(want, minute, sizeof want);
        match = got == minute;
    }
    note(match ? "today" : got + " but it's " + want);
    expect("OSGetTime is the local date and time", {"today"});
}

// The memory map as lifted code reaches it (cpu.hpp's loads and stores): the
// locked cache is plain memory of its own, the uncached mirror is MEM1 again,
// and both take any access size.
void test_memory_map(Cpu& c) {
    using namespace qilin::rt;
    char line[96];
    write32(c, 0xE0000010u, 0x11223344u);  // the locked cache
    write16(c, 0xE0003FFEu, 0xBEEFu);      // its last two bytes
    write8(c, 0xE0000014u, 0x5Au);
    std::snprintf(line, sizeof line, "%08X %04X %02X %02X", read32(c, 0xE0000010u), read16(c, 0xE0003FFEu), read8(c, 0xE0000014u),
                  read8(c, 0xE0000011u));
    note(line);
    write32(c, 0x80001000u, 0xCAFEF00Du);  // MEM1, read back through its uncached mirror
    write32(c, 0xC0001004u, 0x01020304u);  // and written through it
    std::snprintf(line, sizeof line, "%08X %08X %04X", read32(c, 0xC0001000u), read32(c, 0x80001004u), read16(c, 0xC0001006u));
    note(line);
    expect("the locked cache and the uncached mirror are plain memory", {"11223344 BEEF 5A 22", "CAFEF00D 01020304 0304"});
}

}  // namespace

int main(int argc, char** argv) {
    static qilin::Build tested = qilin::pinned_build();
    static std::vector<qilin::Place> places(tested.places.begin(), tested.places.end());
    places.insert(places.end(), std::begin(kAdded), std::end(kAdded));
    tested.places = places;
    if (const char* sdk = std::getenv("THREADS_TEST_SDK")) tested.disc_id = sdk;
    qilin::set_running_build(tested);
    avf::set_command_line(argc, argv);
    // The addresses here are the replacements' own, by name.
    for (const Named& n : kNamed) {
        bool found = false;
        for (auto list : {avf::thread_replacements(), avf::os_replacements()})
            for (const auto& p : list) found |= p.address == n.address && std::strcmp(p.name, n.name) == 0;
        if (!found) {
            std::printf("FAIL %s isn't replaced at %08X\n", n.name, n.address);
            ++g_failures;
        }
    }
    // Every OS function the tests call is a replacement in the real build.
    static std::vector<rt::ReplacedEntry> replaced;
    for (auto list : {avf::thread_replacements(), avf::os_replacements()})
        for (const auto& p : list) replaced.push_back({p.address, "test", false});
    std::ranges::sort(replaced, {}, &rt::ReplacedEntry::address);
    static std::vector<rt::FunctionEntry> functions(std::begin(kFunctions), std::end(kFunctions));
    std::ranges::sort(functions, {}, &rt::FunctionEntry::address);
    rt::init({functions, replaced});
    rt::provide(avf::thread_replacements());
    rt::provide(avf::os_replacements());
    rt::set_poll(avf::poll_point);  // as the game's hardware layer does (hw.cpp)
    avf::start_poll_clock();

    static Cpu main_cpu = rt::new_cpu();
    main_cpu.r[1] = 0x80180000u;
    avf::init_threads(main_cpu);
    // OSInit, with the little of low memory it reads: an empty BI2.
    rt::poke32(0x800000F4u, kBi2);
    rt::poke32(0x80000028u, 24u << 20);  // the memory's size, as boot.cpp sets it
    avf::set_console(0, true, false, false);
    Cpu& c = main_cpu;
    rt::call(c, kOSInit);

    // The game's way out, OSResetSystem: a hot reset to the console's menu
    // closes the program; a restart starts it again with the same command line.
    // Each is a ctest of its own (CMakeLists.txt): the first must exit cleanly,
    // the second must come back and pass.
    if (const char* mode = std::getenv("THREADS_TEST_LEAVE")) {
        if (std::strcmp(mode, "shutdown") == 0) {
            rt::poke32(kResetInfo, kFnReset), rt::poke32(kResetInfo + 4, 127);
            os(c, kRegisterResetFunction, kResetInfo);
            os(c, kResetSystem, 1, 0, 1);
        }
        if (std::strcmp(mode, "restart") == 0) {
#if defined(_WIN32)
            _putenv("THREADS_TEST_LEAVE=restarted");
#else
            setenv("THREADS_TEST_LEAVE", "restarted", 1);
#endif
            for (uint32_t i = 0; i < 256; ++i) rt::poke8(kKept + i, static_cast<uint8_t>(i));
            os(c, kSetSaveRegion, kKept, kKept + 256);
            os(c, kResetSystem, 0, 0, 0);
        }
        if (std::strcmp(mode, "restarted") == 0) {
            std::printf("ok   OSResetSystem started the program again\n");
            os(c, kGetSaveRegion, kOut, kOut + 4);
            note(os(c, kGetResetCode) == 0x80000000u ? "restarted" : "cold");
            note(rt::peek32(kOut) == kKept && rt::peek32(kOut + 4) == kKept + 256 ? "region" : "no region");
            bool kept = true;
            for (uint32_t i = 0; i < 256; ++i) kept = kept && *rt::guest_ptr(kKept + i) == i;
            note(kept || !avf::sdk().init_starts_drive ? "kept" : "lost");  // (the 2001 SDK has no such region)
            expect("a restart hands on its reset code and the bytes to keep", {"restarted", "region", "kept"});
        }
    } else {
        os(c, kGetSaveRegion, kOut, kOut + 4);
        note(std::to_string(os(c, kGetResetCode)) + " " + std::to_string(rt::peek32(kOut)) + " " + std::to_string(rt::peek32(kOut + 4)));
        expect("a cold boot has no reset code and nothing kept", {"0 0 0"});
    }
    test_preemption(c);
    test_thread_queue(c);
    test_set_priority(c);
    test_suspend(c);
    test_exit(c);
    test_cancel_ended(c);
    test_scheduler_off(c);
    test_scheduler_off_self(c);
    test_reschedule(c);
    test_cancellation(c);
    test_alarm_and_sleep(c);
    test_alarm_order(c);
    test_interrupts(c);
    test_safe_points(c);
    test_message_queue(c);
    test_queues_made_again(c);
    test_mutex(c);
    test_mutex_made_again(c);
    test_cancel_from_interrupt(c);
    test_lent_priority(c);
    test_semaphore(c);
    test_other_alarms(c);
    test_sdk_facts(c);
    test_sdk_of_code();
    test_page_table(c);
    test_page_window(c);
    test_locked_cache(c);
    test_sram(c);
    test_calendar(c);
    test_memory_map(c);

    constexpr uint32_t font = 0x81000000u, yay0 = 0x59617930u;
    for (const auto& [offset, size] : {std::pair{0x1AFF00u, 0x4D000u}, std::pair{0x1FCF00u, 0x3000u}}) {
        rt::poke8(font + size - 1, 0xFF);
        if (os(c, kReadRom, font, size, offset) != 1 || rt::peek32(font) != yay0 || *rt::guest_ptr(font + size - 1) != 0) {
            std::printf("FAIL the font window at %06X did not return a padded Yay0 image\n", offset);
            ++g_failures;
        }
    }
    // (In one line: ctest's expression for it, reaching over all the lines in between, hung when the test failed.)
    const char* const left = std::getenv("THREADS_TEST_LEAVE");
    const bool restarted = left && std::strcmp(left, "restarted") == 0;
    std::printf("%s%s\n", g_failures ? "FAILED" : "all passed", restarted ? " after OSResetSystem started the program again" : "");
    rt::flush_log();
    std::fflush(nullptr);
    std::_Exit(g_failures ? 1 : 0);  // other guest threads are parked on host threads
}
