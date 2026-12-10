/*
  01_Blink - the simplest rg_arduino sketch.

  Blinks the Led0 of the gadget every 500 ms.

  Wiring (extras/images/circuit-board.svg): only the USB cable to the PC.
  The gadget talks to the board through its Serial module, at 115200 baud.

  Gadget modules needed: CPU, Serial (Serial0), Led (Led0).
  Copy gadget.lua into the gadget's CPU code.
*/

#include <RetroGadgets.h>

RGArduino gadget;

bool ledOn = false;
unsigned long lastToggle = 0;

void setup() {
	Serial.begin(115200);
	gadget.begin(Serial);
}

void loop() {
	gadget.update();  // reads the serial port, never blocks

	if (gadget.connected() && millis() - lastToggle >= 500) {
		lastToggle = millis();
		ledOn = !ledOn;
		gadget.set("Led0.State", ledOn);
	}
}
