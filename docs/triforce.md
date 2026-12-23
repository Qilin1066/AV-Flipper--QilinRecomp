# F-Zero AX's arcade hardware

F-Zero AX (GFZJ8P) runs on a Triforce: a GameCube main board with an arcade board where the
controller ports are, a JVS I/O board for the cabinet's switches, wheel, pedals and lamps, a motor
board on the wheel, a licence-card reader, battery-backed memory, and a media board in place of the
disc drive's far side. `flipper/src/triforce/` stands in for all of it below the game's own arcade
library, which stays lifted: the library still builds the packets, keeps the records' checksums and
runs the coin rules.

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

| Tag | Meaning |
|---|---|
| `10` | operator's switches, 0 for on (`40` test, `80` service), then the bus: `10` started, `01` a node has no address |
| `11`, `15`, `16` | serial number (16 characters, a dash fifth), firmware and logic versions |
| `12` | bus power and reset |
| `14` | four 16-bit counters (answered as zeros) |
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

For the input layer (`input.*`), which owns the bindings and may be told others by the player:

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

A key drives steering as a level: ramp it over about 0.15 s, not in one step. Hold a press for at
least one of the game's frames, since `Inputs` is read once a frame. Force feedback goes to a wheel
as a constant force from `Outputs::wheel_force`; on a gamepad, rumble follows its size.

## The wheel's motor

Four bytes: `80`+command, a, b, and their exclusive or in seven bits. The answer is four bytes, zero
when all is well. Command `04` is the force, `a*128 + b` with `80` as none; more turns the wheel
left. `00` switches the motor (b = 1 on), `7F` resets, the others set strengths and limits.

At its start the game resets the motor, waits about ten seconds, pushes each way for 60 frames,
needs the steering to move by ten or more, stores the middle of the ends as straight ahead and
creeps back to it. Without movement it stops with an error, so the board turns a wheel of its own
from the reset until the command `03` that ends the test, evenly either side of the middle. The
player's steering counts from then on.

## The licence card

With its settings at their defaults the game expects a reader, and stops if none answers. This one
always answers, with no card in it. The card button puts the player's card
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
