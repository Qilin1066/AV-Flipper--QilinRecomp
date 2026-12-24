# F-Zero AX's arcade hardware

F-Zero AX (GFZJ8P) runs on a Triforce: a GameCube main board with an arcade board where the
controller ports are, a JVS I/O board for the cabinet's switches, wheel, pedals and lamps, a motor
board on the wheel, a licence-card reader, battery-backed memory, and a media board in place of the
disc drive's far side. `flipper/src/triforce/` stands in for all of it below the game's own arcade
library, which stays lifted: the library still builds the packets, keeps the records' checksums and
runs the coin rules.

**Seen** in scripted runs without a window or sound (Windows, 23 December 2026): the start and its
checks, the adjustment screen, attract mode with its tutorials and rankings, coins, a licence card
sold and read again in a later run, races with thirty machines, a time attack to its time limit and
the rankings after it, and the test menu, reached by a restart and left by one. Its input test page
names each control as it is pressed: steering, tilt, both paddles, both pedals, the four view
buttons, service and test are the right ones. The other pages were opened and left again; the output
test, the card reader's tests and the making of a special card were started and said they had
succeeded. The memory card test wasn't: the cabinet's card is slot B (the folder `card-b`), and the
page wants it put in while it is open.

Attract mode ran on by itself for three whole cycles.

Time attacks were driven to the finish by the game's own driver, through a debug switch in memory
that only the test program sets: Port Town with a licence card (first in the ranking, points and
play count on the card, read back at the next start) and without one (the name entry), and Mute City,
too slow for the ranking.

A race on Mute City was driven through its eight laps to the finish, the result sheet and the
rankings, once, by a program that read the machine's place and moved only the controls. A race left
standing ends with "Time is up". The first seconds of all six courses were seen.

The music was compared with the disc's own tracks in a captured file, from the card question into a
race: right tracks, right pitch and level. The effects heard on the starting grid, engines and
signals, were compared with the disc's samples too: the same bytes, the pitch the game asks for, and
its level. Effects of a race under way, and voices, weren't compared.

**Not seen:** the other courses to their finish, linked cabinets, lamps, a real wheel's force.
Nobody has played it by hand or listened to it.

**Our own model, not a copy of the hardware:** the I/O board's name and version numbers, the
main board's serial (zeros), no media board behind the rankings' memory, a wheel that turns itself
in the start-up test, a card reader that finishes at once and drops what it should print, and
tag `14`'s counters, always 0.

## Playing

| To | Keyboard | Gamepad |
|---|---|---|
| put in a coin | 5 | Back |
| start | Enter | Start |
| put the licence card in, or take it out | C | north button (Y on an Xbox pad) |
| open the test menu | F2 | none |
| move in the test menu, choose | 9, F2 | none |

At the first start, the adjustment screen asks for the wheel's and pedals' ends: steer all the way
left and right, tilt all the way up and down, press the accelerator and the brake down, then Start.
The game keeps them and doesn't ask again.

A game costs a coin, and a new licence card another. After Start the game asks for a card: put yours
in with the card button, or press the accelerator to go on without one or to buy one. The game
gives a new card out when play is over, and only then is it kept, as `licence-card.bin`: closing the
program before that loses it. Steering chooses in the menus and boost confirms.

**Licence cards.** One file is one card, in the program's save folder; a new one is good for 50 plays. `licence-card.bin` is the one the
card button puts in. Buying another moves it aside as `licence-card-1.bin`, then `-2` and so on; none is
ever overwritten. To play with an older card, close the program and swap the files' names. To keep a card
safe or take it to another computer, copy its file.

The card is written whole through a temporary file. Before it changes, the card as it was is copied to
`save-backups/licence-card.bin.history`; the five latest copies are kept, and the settings menu's "Previous
saves" lists them ("Arcade: licence-card") and puts one back at a restart, as it does for a memory card's
saves. A card moved aside takes its copies with it. The rankings and the machine's own memory
(`arcade-rankings.bin`, `arcade-backup.bin`) are kept so too, each as it was before a run first changed it.
If one of them, or the card, can't be written (a full disk, say), a notice says so; it is kept in memory and
tried again as the program closes.

**The test menu** is the arcade owner's: tests of the controls, lamps and card reader, the game's
assignments, the adjustment of wheel and pedals, race records and bookkeeping. F2 opens it, by a restart of the game, so not in the middle of a race. The service key (9)
moves down the list and F2 chooses. In the input test page, which shows each control as you use it, press 9
and F2 together to leave. Choose EXIT to leave the menu; the game starts again. Leave
the number of cabinets at one: with more, the game waits for a network that isn't there. Deleting
`arcade-backup.bin` brings the first settings back, and the adjustment screen with them.

Everything here was read from the game's own code and the published JVS standard. No firmware,
key or start-up program of the hardware is used, read or needed, and nothing is unlocked. Where
the game sends something not listed here, the program stops and names it.

| File | What it is |
|---|---|
| `inputs.hpp` | `Inputs` from the player, `Outputs` to the player: the only thing the input layer needs |
| `baseboard.*` | the 128-byte packet once a frame, and what is on the arcade board itself |
| `jvs.*` | the I/O board: switches, coins, analogue channels, lamps |
| `wheel.*` | the wheel's motor board, and the start-up test it must pass |
| `card_reader.*` | the reader, empty as its normal state |
| `host_ram.*` | a memory kept as a file |
| `triforce.*` | the replacements in the game, and the files |

## The packet

The game calls `SITransfer` on channel 0 with 128 bytes out and 128 back: `70`, a length, a list of
(tag, length, data), zeros, and a last byte that makes the sum FF. The answer begins `01`. A tag that
has nothing to say is left out of the answer; an entry of length 0 must not be sent for the JVS tags.

What comes back is the answer to the packet before: the library looks each JVS answer up among the
commands of its previous packet. The inputs in it are the newest all the same. Two tags are sent with
a length that is too small: `1F` says 0 and has four bytes, `21` says 2 and has three.

| Tag | Meaning |
|---|---|
| `10` | operator's switches, 0 for on (`40` test, `80` service), then the bus: `10` started, `01` a node has no address |
| `11`, `15`, `16` | serial number (16 characters, a dash fifth), firmware and logic versions |
| `12` | bus power and reset |
| `14` | four 16-bit counters (answered as zeros: the library stores them and nothing in the game reads them) |
| `1F` | 20 bytes; the fifth is the region: 1 Japan, 2 USA, 3 export |
| `21`, `22` | the serial ports' speeds |
| `23`, `24` | the serial ports' busy flags (only asked of firmware 00.34 and later; this one says 00.33) |
| `31`, `32` | bytes for and from serial port 0 (wheel) and 1 (card reader) |
| `40`+n | a JVS packet for node n; 0 is everybody |
| `60` | an output port of the board's own, set from the operator's levels |

## The cabinet's controls

| Control | JVS |
|---|---|
| Start, service | player 1 `80`, `40` |
| View change 1 to 4 (also up, down, left, right) | player 1 `20`, `10`, `08`, `04` |
| Boost | player 1 `02` |
| Paddles | player 2 `20` (taken to be left) and `10` (right) |
| Test | system `80` |
| Wheel, wheel tilt | channels 0 and 1, middle 8000 |
| Accelerator, brake | channels 4 and 5 |
| Lamps | output byte 0: start `80`, boost `40`, view 1 to 4 `20` `10` `08` `04` |

The deluxe cabinet has a moving seat with a belt and its own safety sensors. The game recognises it
by the I/O board's name; this board has another name, so the game runs as the standard cabinet.

### Default bindings

The keyboard's and the gamepad's are fixed (`input.cpp`). A steering wheel that SDL has no controller
layout for has no defaults: the player assigns its axes and buttons in the settings menu's Controls
page (`[wheel]` in the settings file), and the wheel column is a suggestion. Its axes go to the
cabinet's wheel and pedal channels as they are, in proportion and without a dead zone. That was tested
with a made-up wheel only.

| Control | Keyboard | Gamepad | Wheel |
|---|---|---|---|
| Steering | Left, Right | left stick across | the wheel |
| Wheel tilt | Down, Up | left stick up and down | none |
| Accelerator | X | right trigger | right pedal |
| Brake | Z | left trigger | middle pedal |
| Paddles | A, S | left and right shoulder | the paddles |
| Boost | Space | south button | first face button |
| Start | Enter | Start | Start |
| View 1 to 4 | 1, 2, 3, 4 | D-pad up, down, left, right | the hat |
| Coin | 5 | Back | Back |
| Service credit | 9 | none | none |
| Test menu | F2 | none | none |
| Licence card | C | north button | none |

A script (`AVF_INPUT`) and the touch controls drive the cabinet with a GameCube pad: the stick steers,
R and L are the pedals, the C stick across the paddles, A boosts, Y is the card, the D-pad the views,
and Z is a coin; Z with the C stick up is the test button, with it down the service button; Z and B
with it up are both at once, the way out of the input test page.

A key drives steering as a level: ramp it over about 0.15 s, not in one step. Hold a press for at
least one of the game's frames, since `Inputs` is read once a frame.

Force feedback (`[wheel] force_feedback`, off by default) gives `Outputs::wheel_force` to the wheel
the steering is assigned to, as one constant force along the steering axis through SDL's haptics
(`host/include/qilin/host/wheel_force.hpp`, `SdlForce` in `host/src/devices.hpp`). **It has never been
tested with a real wheel, and which way it pushes isn't known**: `force_reverse` turns it round.
- The force is at most half of what the wheel can give, at `force_strength = 100` (30 by default), and
  goes from none to that in no less than an eighth of a second, whatever the game asks.
- It is stopped while the motor is off, the menu is open or the window is without the focus, when the
  game stops talking to the board for 0.2 s, when the wheel is unplugged, and before the program ends
  or starts again, also by an error or a crash. Each push lasts a quarter of a second unless renewed,
  so a wheel that keeps to that lets go by itself when the program is killed.
- A wheel that SDL plays as a controller gets none.

## The wheel's motor

Four bytes: `80`+command, a, b, and their exclusive or in seven bits. The answer is four bytes, zero
when all is well. Command `04` is the force, `a*128 + b` with `80` as none; more turns the wheel
left. `00` switches the motor (b = 1 on), `7F` resets, the others set strengths and limits.

At its start the game resets the motor, waits about ten seconds, pushes each way for 60 frames,
needs the steering to move by ten or more, stores the middle of the ends as straight ahead and
creeps back to it. Without movement it stops with an error, so the board turns a wheel of its own
from the reset until the command `03` that ends the test, evenly either side of the middle. The
player's steering counts from then on.

With a blank `arcade-backup.bin` the adjustment screen follows (see "Playing").

## The licence card

With its settings at their defaults the game expects a reader, and stops if none answers. This one
always answers, with no card in it. It has every command the game asks for: `10`, `20`, `33`, `40`,
`53`, `78`, `7A`, `7C`, `80`, `A0`, `B0` and `D0`. The game's driver could send one more, `C1`, but
nothing in the game asks it to; it would stop the program by name. The game asks for a cleaning card at the first start of each day
and waits for it; the reader says at once that its heads are clean. The card button puts the player's card
(`licence-card.bin`) in the mouth or takes it out. A card the machine sells becomes that file
when it is given back; a card already there moves aside to `licence-card-1.bin` and so on. What is
printed on a card's face isn't kept.

## Memory, settings and the media board

`arcade-backup.bin` (64 KiB) is the battery-backed memory: test-menu settings, bookkeeping and
records. A blank one makes the game write its defaults. `arcade-rankings.bin` (3 MiB) is the part of
the media board's memory the rankings are in. Both are written whole through a temporary file, half
a second after the last change and when the program ends. A file of the wrong size stops the program
and is left alone.

The board reports no media board type, so the game never sends it a program from the disc and never
looks for a network: it runs as a cabinet on its own. Linked cabinets aren't there; turning on more
than one cabinet in the test menu makes the game wait for a network.

What the game expects of a cabinet alone, from its code: the link's start (800D86FC) waits for the media
board's memory to be ready, once, and then looks at the number of cabinets. With one it is done
(800DA81C, 800D70C4): no packet is made and nothing is waited for. That is the answer it gets.

The game makes each new licence card's number from the media board's serial number and the date and time to
the minute. There is no such serial here and none is made up, so the cards of every copy of this program
have the same machine's number in them; two cards differ by when they were bought.

The game asks for the arcade board's own TV format, 6. It has NTSC's lines and rate, and the game's
library calls it NTSC when asked, so the runtime shows it as NTSC. 24 MB of memory is enough: the
game says so in its log and uses the upper 24 MB, where a board has them, only for a font.

The C library's files can come from an attached debugger's computer. The title asks for one there
first; the lifted code finds no debugger, says so, and the game reads its disc.

The console's other EXI ports hold nothing. The game's link to a development host over them
(80205AE4 to 80207DE0) starts only when the console's EuRGB60 setting is on (80443FC0, set in main);
it is off on an NTSC console, so a normal start never tries it.

## The replaced functions

The `media_*` and `SI*` names are those in the build's description; the others are descriptions of
ours. The plan has to list every one as replaced.

| Address | Function |
|---|---|
| 80191480, 801904B4 | `SITransfer`, `SIIsChanBusy` |
| 80185238, 801861CC | `media_Init`, `media_RestoreDiskID` |
| 8018638C, 801863F8, 801864CC | `media_WriteAsync`, `media_Inquiry`, `media_Execute` |
| 801ADB64 | arcade board: identify |
| 801ADBD4, 801ADDD8 | backup memory: write, read one byte |
| 801ADFE4, 801AE2C0 | backup memory: write, read |
| 801AE5DC | backup memory: wait |
| 801AE614, 801AE730, 801AEA4C | media board's interrupt: control, status, handler |
| 801B6C24, 801B6D94 | media board: memory write, read |
| 801BBC88, 801BBCFC | media board: memory base, ready |
