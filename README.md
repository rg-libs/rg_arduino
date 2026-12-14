# rg_arduino

Control a Retro Gadgets gadget from an Arduino sketch, over the serial port.

Your board sets and reads the properties of the gadget's modules (`Led0.State`, `Knob0.Value`), calls their methods (`VideoChip0:Clear`), is told when a value changes, and exchanges messages with the gadget code. One repository holds both halves:

* the **gadget library** (Lua, folder `retro/`), imported into the gadget from the game;
* the **Arduino library** (C++, `src/` and `examples/`), installed in the Arduino IDE as **RetroGadgets**.

It works with any board that has a serial port: Arduino Uno, Nano, Mega, Leonardo, Nano Every, MKR, UNO R4, ESP32, ESP8266, Teensy, Raspberry Pi Pico. The game must run on the PC the board is plugged into.

## Setup in three steps

**1. The gadget.** Build a gadget with a CPU and a **Serial** module, plus the modules you want to control. In the Multitool asset list choose **Import library** → **SEARCH GITHUB** (or **FROM URL** with `https://github.com/rg-libs/rg_arduino`) and pick a release: the library goes into a folder named `rg_arduino`. Then write the CPU code:

```lua
local arduino = require("rg_arduino")

arduino.Begin(gdt.Serial0)
arduino.Scan()

function eventChannel1(sender, event)
	arduino.Event(event)
end

function update()
	arduino.Update()
end
```

`Begin` sets the Serial module (115200 baud, lines) and connects it to event channel 1 of the CPU; `Scan` looks for the port of the board; the two functions pass it the data and run it every tick.

**2. The board.** In the Arduino IDE open **Library Manager**, search **RetroGadgets** and install it (or **Sketch** → **Include Library** → **Add .ZIP Library** with a zip of this repository). Upload a sketch:

```cpp
#include <RetroGadgets.h>

RGArduino gadget;

void setup() {
	Serial.begin(115200);
	gadget.begin(Serial);
}

void loop() {
	gadget.update();
	gadget.set("Led0.State", (millis() / 500) % 2 == 0);  // blink the LED of the gadget
}
```

**3. Connect.** Close the Serial Monitor of the IDE (only one program can use the port), then turn the gadget on. `arduino.Scan()` tries the ports one after the other and keeps the one where the sketch answers, and the LED blinks. Without `Scan`, click the number on the Serial module until it shows the COM port of the board (the one the IDE shows in **Tools** → **Port**).

## What the sketch can do

|Sketch|What happens in the gadget|
|-|-|
|`gadget.set("Led0.State", true)`|`gdt.Led0.State = true`|
|`gadget.getNumber("Knob0.Value")`|reads `gdt.Knob0.Value` and waits for it (also `getInt`, `getBool`, `getString`)|
|`gadget.call("VideoChip0:Clear", RGColor(0, 0, 64))`|`gdt.VideoChip0:Clear(Color(0, 0, 64))`|
|`gadget.callNumber("CPU0:...", ...)`|calls and returns the first result (also `callBool`, `callString`, `callWait`)|
|`gadget.watch("LedButton0.ButtonState", onButton)`|calls `onButton` now and every time the value changes|
|`gadget.send("score", 10, "Player 1")`|runs the function the gadget code gave to `arduino.On("score", fn)`|
|`gadget.on("pressed", onPressed)`|runs `onPressed` when the gadget code calls `arduino.Send("pressed", ...)`|

Paths: `Module.Property`, `Module.Property[3]` (an element of an array property, counted from 1), `Module:Method`. Module names are the ones of `gdt` (`Led0`, `Gauge0` for an AnalogGauge, `Lcd0` for an LcdDisplay).

Values: numbers, `true` / `false`, strings, `RGColor(r, g, b)` / `RGColor(r, g, b, a)` for `Color`, `RGVector(x, y)` / `RGVector(x, y, z)` for `vec2` / `vec3`, `nullptr` for `nil`.

Requests that wait (`get…`, `call…` with a result) give up after 500 ms (`gadget.setTimeout(ms)`) and return 0, `false` or an empty string; `gadget.lastError()` says why (empty when all went well). `gadget.onError(fn)` is called for every error.

`Serial.println` still works for debugging: once connected, a line that isn't a command shows up in the gadget console as `arduino: <line>`.

## Advanced: the gadget code joins in

The gadget code can do more than let the board in:

```lua
-- messages from the sketch: gadget.send("temperature", 21.5)
arduino.On("temperature", function(celsius)
	gdt.Lcd0.Text = "T: " .. celsius
end)

-- messages to the sketch: gadget.on("pressed", fn) in the sketch
arduino.Send("pressed", 3)

-- a table of your own that the sketch can reach as game.score and game:AddScore
local game = { score = 0 }
function game.AddScore(n)
	game.score += n
	return game.score
end
arduino.Expose("game", game)

arduino.OnConnect(function() print("board connected") end)
arduino.OnDisconnect(function() print("board gone") end)
```

`arduino.Begin(serial, options)` takes:

|Option|Default|Meaning|
|-|-|-|
|`baudRate`|`115200`|Must match `Serial.begin` in the sketch.|
|`channel`|`1`|Event channel of the CPU used for the Serial module. `false`: connect it yourself (Multitool or code).|
|`expose`|all modules|List of module names the sketch may reach, for example `{ "Led0", "Knob0" }`. Exposed tables are always reachable.|
|`echo`|`true`|Print the lines of the sketch that aren't commands.|
|`scanTimeout`|`3`|Seconds `arduino.Scan()` waits for the sketch on each port.|

`arduino.IsConnected()` tells whether the board answered; `arduino.debugMode = true` prints every line sent and received, and the steps of `arduino.Scan()`.

`arduino.Scan()` makes one round over the ports: first the one set on the Serial module, then the others of `GetAvailablePorts()`. On each port it greets the sketch and waits `scanTimeout` seconds for the answer (an Uno restarts when the port opens); a port that doesn't open is skipped after one second. It stops at the first port that answers. With no answer the Serial module goes back to its port. With `arduino.debugMode = true` the console shows each port tried and the result (`rg_arduino: board found on port 3`, `rg_arduino: no board found`). The greeting `@HELLO 1` also reaches the other devices on the tried ports. `arduino.IsScanning()` is `true` while the round runs. To keep looking until a board is plugged in:

```lua
function update()
	if not arduino.IsConnected() and not arduino.IsScanning() then
		arduino.Scan()
	end
	arduino.Update()
end
```

## Examples

Each folder of `examples/` has the sketch and `gadget.lua`, the CPU code of the gadget for it. In the Arduino IDE they are under **File** → **Examples** → **RetroGadgets**. The pictures show an Arduino Nano; any board works, with the same pins. In the animations the board is simulated by the gadget code, which receives the lines the sketch would send.

### 01_Blink

The smallest program: the board blinks `Led0` of the gadget with `gadget.set("Led0.State", ...)`.

* Gadget: CPU, Serial, Led.
* Board: only the USB cable.

<img src="extras/images/gadget-blink.gif" width="370" alt="the led of the gadget blinking"> <img src="extras/images/circuit-board.svg" width="320" alt="arduino nano with only its usb cable">

Code: [`01_Blink.ino`](examples/01_Blink/01_Blink.ino) (the sketch) and [`gadget.lua`](examples/01_Blink/gadget.lua) (the CPU code of the gadget).

### 02_Potentiometer

A potentiometer on the board moves the needle of the gadget: the sketch reads it and sets `Gauge0.Value` with `gadget.set()` when the value changes.

* Gadget: CPU, Serial, AnalogGauge.
* Board: a potentiometer, middle pin to `A0`, the sides to 5V and GND.

<img src="extras/images/gadget-potentiometer.gif" width="370" alt="the gauge following the potentiometer"> <img src="extras/images/circuit-potentiometer.svg" width="320" alt="arduino nano with a potentiometer on A0">

Code: [`02_Potentiometer.ino`](examples/02_Potentiometer/02_Potentiometer.ino) (the sketch) and [`gadget.lua`](examples/02_Potentiometer/gadget.lua) (the CPU code of the gadget).

### 03_Messages

Messages both ways, with an IR remote control: when the IR receiver of the board gets a key, the sketch sends the message `ir` with the key code; the gadget shows it on `Lcd0` and answers with the message `blink`, and the board blinks its LED three times.

* Gadget: CPU, Serial, LcdDisplay.
* Board: an IR receiver (TSOP38238 or similar), OUT to pin 2, VCC to 5V, GND to GND, and any IR remote. The sketch needs the IRremote library (Library Manager).

<img src="extras/images/gadget-messages.gif" width="370" alt="the lcd showing the key received from the remote"> <img src="extras/images/circuit-ir-receiver.svg" width="320" alt="arduino nano with an ir receiver on pin 2">

Code: [`03_Messages.ino`](examples/03_Messages/03_Messages.ino) (the sketch) and [`gadget.lua`](examples/03_Messages/gadget.lua) (the CPU code of the gadget).

### 04_ExposedFunctions

A button on the board calls `game:AddScore(10)`, a function of the gadget code made reachable with `arduino.Expose`, and gets the new score back; once per second it also reads `game.score`.

* Gadget: CPU, Serial, LcdDisplay.
* Board: a push button between 5V and pin 2, and a 10k resistor between pin 2 and GND.

<img src="extras/images/gadget-exposed-functions.gif" width="370" alt="the score growing at each press"> <img src="extras/images/circuit-button.svg" width="320" alt="arduino nano with a push button on pin 2 and a pull-down resistor">

Code: [`04_ExposedFunctions.ino`](examples/04_ExposedFunctions/04_ExposedFunctions.ino) (the sketch) and [`gadget.lua`](examples/04_ExposedFunctions/gadget.lua) (the CPU code of the gadget).

### 05_SoilMoisture

A plant monitor: the board sends the soil moisture once per second; the gadget shows it on `Gauge0` and `Lcd0`, compares it with a threshold set by `Knob0`, turns `Led0` red when the soil is dry and tells the board, which lights its own LED. Calibrate `DRY_RAW` / `WET_RAW` with the `raw = ...` lines the sketch prints in the gadget console.

* Gadget: CPU, Serial, AnalogGauge, LcdDisplay, Led, Knob.
* Board: a soil moisture sensor, SIG to `A0`, VCC to 5V, GND to GND.

<img src="extras/images/gadget-soil-moisture.gif" width="370" alt="moisture on gauge and lcd, red led when dry"> <img src="extras/images/circuit-soil-moisture.svg" width="320" alt="arduino nano with a soil moisture sensor on A0">

Code: [`05_SoilMoisture.ino`](examples/05_SoilMoisture/05_SoilMoisture.ino) (the sketch) and [`gadget.lua`](examples/05_SoilMoisture/gadget.lua) (the CPU code of the gadget).

## Boards and limits

* Any `Stream` works: `gadget.begin(Serial1)` for a second hardware port, `SoftwareSerial`, the native USB serial of Leonardo, Teensy, RP2040, ESP32-S2/S3.
* Boards such as Uno, Nano and Mega restart when the gadget opens the port (the game turns DTR on, as the Serial Monitor does). The library repeats the greeting, so nothing is lost: just wait a second or two after turning the gadget on, or use `gadget.waitForGadget(ms)` / `gadget.connected()`. The gadget ignores the lines that arrive before the greeting, commands and text: they were sent to an earlier connection (the board doesn't see the gadget close the port) and would arrive all together, some cut in half.
* The sketch reads lines up to 96 bytes on AVR boards and 256 elsewhere: keep the strings sent to small boards short. Settings (define them before the include): `RGARDUINO_LINE_SIZE`, `RGARDUINO_MAX_WATCHES` (8), `RGARDUINO_MAX_HANDLERS` (8), `RGARDUINO_MAX_ARGS` (8), `RGARDUINO_DEFAULT_TIMEOUT` (500 ms).
* No heap: the library keeps its buffers inside the `RGArduino` object (about 330 bytes on an Uno).
* `watch` and `on` store the pointer of the path / name: pass string literals.
* Watches are checked once per gadget tick. A press shorter than a tick can be missed: for those, send a message from an event handler of the gadget.
* In the game `Color`, `vec2` and `vec3` are the same kind of value: a fully transparent colour reaches the sketch as a vector, and a `vec3` with `Z` = 0 as `(x, y)`.

## Troubleshooting

|Symptom|Check|
|-|-|
|The Serial module LEDs are red|The port number is wrong, or another program (Serial Monitor, plotter) has the port.|
|`arduino.Scan()` finds no board|The board is plugged in, the sketch is uploaded, the Serial Monitor is closed, the baud rates match. A board that starts slowly needs a higher `scanTimeout`.|
|Nothing happens, no errors|Same baud in `Serial.begin` and `Begin` (`baudRate`); `update()` called in `loop()` and `arduino.Update()` in `update()`; `eventChannel1` forwards the events.|
|`lastError()` says `timeout`|The gadget is off or not connected yet, or the gadget code is busy; raise `setTimeout`.|
|`no module X`|The module name: look at the name in the Multitool (`Gauge0`, not `AnalogGauge0`).|
|Strange characters in the console|The baud rates don't match.|

## Protocol

The two sides talk with lines of text (`@SET Led0.State true`, `@GET 7 Knob0.Value` → `@RET 7 42`). You can type them in a terminal to try the gadget without a board, or write a client for another language: [extras/protocol.md](extras/protocol.md).

## Repository layout

```
library.properties   Arduino library (name RetroGadgets)
lib.json             Retro library (root: retro)
src/                 Arduino library code
examples/            sketches, each with its gadget.lua
retro/               gadget library: the only folder imported into the gadget
extras/              protocol description
```

### Releases (maintainers)

One git tag is a release of both halves. Before tagging, raise `version` in `library.properties`: the Arduino Library Manager ignores a tag whose version it has already seen, while the game reads the tag name (`v1.2.0`). Same rules for both: [Semantic Versioning](https://semver.org), first number for changes that break existing sketches or gadget code; change `RGARDUINO_PROTOCOL_VERSION` and the Lua `VERSION` together, and only when the protocol changes in a way the other side can't understand.

The repository enters the Arduino Library Manager once, with a pull request to [arduino/library-registry](https://github.com/arduino/library-registry) that adds its URL to `repositories.txt`; from then on every new tag is picked up by itself. The GitHub topic `retro-gadgets-lib` makes the search of the game find it. Check with `arduino-lint --library-manager update --compliance strict` before tagging.

## License

MIT
