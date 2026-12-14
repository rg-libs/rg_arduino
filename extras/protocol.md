# rg_arduino protocol, version 1

The gadget (Lua library in `retro/`) and the sketch (Arduino library in `src/`) talk over the serial port with lines of text. You only need this page to write your own client (for a board or language without the Arduino library) or to debug with the Serial Monitor.

## Lines

* One command per line. A line ends with `\n`; a `\r` before it is ignored (`Serial.println` sends `\r\n`).
* A protocol line starts with `@`, then the command word in capitals, then its arguments, separated by one or more spaces.
* A line from the sketch that doesn't start with `@` is not a command: the gadget prints it in its console (`arduino: <line>`). So, once connected, `Serial.println("debug")` in a sketch still shows up somewhere.
* An unknown command gets `@ERR <id> "unknown command <WORD>"`, where `<id>` is its first argument when that is a number, else `0`. So a sketch waiting for an answer to a command the gadget doesn't know (a newer protocol) gets its error.
* The Arduino library reads lines up to `RGARDUINO_LINE_SIZE` bytes (96 on AVR boards, 256 elsewhere). A longer line is dropped and reported as an error on the sketch side. Keep strings sent to small boards short.

## Values

|Type|Written as|Examples|
|-|-|-|
|number|decimal, optional sign, fraction and exponent|`12`, `-1.5`, `2e3`|
|boolean|`true` or `false`|`true`|
|nil|`nil`|`nil`|
|string|double quotes; escapes `\"`, `\\`, `\n`, `\r`, `\t`|`"Hello \"world\""`|
|colour|`#RRGGBB` or `#RRGGBBAA`, hexadecimal|`#FF8000`, `#FFFFFF80`|
|vector|`(x,y)` or `(x,y,z)`, no spaces inside|`(10,20)`, `(1,0.5,2)`|

On the gadget a colour is a `Color` (`ColorRGBA` when it has alpha) and a vector a `vec2` / `vec3`. A value of another type (table, module, sprite sheet...) can't be sent: the gadget answers with `@ERR`.

In the game `Color`, `vec2` and `vec3` are the same kind of value, so the gadget tells them apart by their content when it sends one: a fully transparent colour (alpha 0) is sent as a vector, and a `vec3` with `Z` = 0 as `(x,y)`.

## Paths

A path names what a command acts on. No spaces inside.

|Path|Meaning|
|-|-|
|`Led0.State`|property `State` of module `gdt.Led0`|
|`LedStrip0.States[3]`|element 3 (counted from 1) of an array property|
|`AudioChip0:PlaySynthNote`|method of a module, called as `gdt.AudioChip0:PlaySynthNote(...)`|
|`game.score`|field `score` of a table the gadget exposed as `game` (`arduino.Expose("game", t)`)|
|`game:AddScore`|function `AddScore` of an exposed table, called as `t.AddScore(...)` (no `self`)|

The gadget can limit which modules the sketch reaches (`expose` option of `arduino.Begin`); a path outside the list gets `@ERR`. Exposed tables are always reachable.

## Commands

### Handshake

|Line|Sent by|Meaning|
|-|-|-|
|`@HELLO 1`|both|"I'm here, protocol version 1". The other side answers `@READY 1`.|
|`@READY 1`|both|Answer to `@HELLO`.|

* The gadget sends `@HELLO 1` when the serial connection opens, then every second until it gets `@READY` or `@HELLO`.
* The sketch sends `@HELLO 1` from `begin()`, and answers every `@HELLO` with `@READY 1`.
* While `arduino.Scan()` looks for the board, the gadget opens the available ports one after the other and sends `@HELLO 1` on each, until one answers. Nothing else changes for the sketch.
* After a handshake (sending `@READY` or receiving it) both sides are connected. The gadget forgets all watches; the sketch sends its watches again. This covers a board that restarts when the port opens (Uno, Nano, Mega) and a gadget turned off and on.
* A different version number: the receiver answers `@ERR 0 "protocol version N not supported"` and stays disconnected.
* Before the handshake the gadget ignores every line except `@HELLO` and `@READY`, commands and text alike, with no `@ERR`. The sketch can't see the port close, so after the gadget is turned off it keeps sending; those lines arrive all together when the gadget opens the port again, some cut in half while the port is reopened. A sketch sends commands only once `connected()` is true.

### Sketch → gadget

|Line|Answer|Meaning|
|-|-|-|
|`@SET <path> <value>`|none, `@ERR 0 ...` on failure|Set a property or an exposed field.|
|`@GET <id> <path>`|`@RET <id> <value>`|Read a property or an exposed field.|
|`@CALL <id> <path> [values...]`|`@RET <id> [values...]`|Call a module method or an exposed function. All its return values are sent back. Id `0`: no `@RET` (errors still come as `@ERR 0`).|
|`@WATCH <path>`|`@VAL <path> <value>` now, then on every change|The gadget checks the value once per tick and sends it when it is different (`~=`) from the last one sent. Watching a path twice is the same as once.|
|`@UNWATCH <path>`|none|Stop a watch.|
|`@MSG <name> [values...]`|none|Named message for the gadget code (`arduino.On(name, fn)`). A message with no handler gets `@ERR 0 "no handler for message <name>"`.|

### Gadget → sketch

|Line|Meaning|
|-|-|
|`@RET <id> [values...]`|Answer to `@GET` / `@CALL` with the same id.|
|`@ERR <id> <string>`|The command with this id failed; id `0` for commands without an id.|
|`@VAL <path> <value>`|A watched value, sent on `@WATCH` and when it changes.|
|`@MSG <name> [values...]`|Named message from the gadget code (`arduino.Send(name, ...)`); handled by `gadget.on(name, fn)` in the sketch.|

### Request ids

The sketch picks the id of a `@GET` / `@CALL` (a counter, 1 to 65535, never 0) and the gadget repeats it in the answer. So the sketch knows which request an answer belongs to even if other lines (`@VAL`, `@MSG`, a late answer to a request that timed out) arrive in between. The Arduino library does this for you.

## Example session

```
gadget: @HELLO 1
sketch: @READY 1
sketch: @SET Led0.State true
sketch: @GET 1 Knob0.Value
gadget: @RET 1 42
sketch: @WATCH LedButton0.ButtonState
gadget: @VAL LedButton0.ButtonState false
sketch: @CALL 0 VideoChip0:Clear #000040
sketch: temperature 21.5
gadget: (prints "arduino: temperature 21.5")
gadget: @VAL LedButton0.ButtonState true
sketch: @GET 2 Knob9.Value
gadget: @ERR 2 "no module Knob9"
gadget: @MSG score 120 "Player 1"
```
