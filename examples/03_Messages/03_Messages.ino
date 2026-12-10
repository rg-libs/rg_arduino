/*
  03_Messages - an IR remote talks to the gadget, the gadget answers.

  * When the IR receiver gets a key from a remote control, the sketch sends
    the message "ir" with the key code to the gadget.
  * The gadget shows the key on Lcd0 and answers with the message "blink"
    and a number of blinks.
  * The sketch blinks the LED of the board that many times.

  Wiring (extras/images/circuit-ir-receiver.svg): IR receiver (TSOP38238 or
  similar), OUT to pin 2, VCC to 5V, GND to GND. Any IR remote works.

  Needs the IRremote library (Library Manager: "IRremote" by shirriff,
  z3t0, ArminJo), version 4 or later.

  Gadget modules needed: CPU, Serial (Serial0), LcdDisplay (Lcd0).
  Copy gadget.lua into the gadget's CPU code.
*/

#include <RetroGadgets.h>
#include <IRremote.hpp>

#ifndef LED_BUILTIN
#define LED_BUILTIN 13
#endif

const int IR_PIN = 2;

RGArduino gadget;

int togglesLeft = 0;          // LED changes still to do
unsigned long lastToggle = 0;

// The gadget answers "blink" with the number of blinks.
void onBlink(RGMessage& message) {
	togglesLeft = (int)message.number(0) * 2;
}

void setup() {
	pinMode(LED_BUILTIN, OUTPUT);
	Serial.begin(115200);
	IrReceiver.begin(IR_PIN, DISABLE_LED_FEEDBACK);

	// The name must be a string literal: only the pointer is stored.
	gadget.on("blink", onBlink);
	gadget.begin(Serial);
}

void loop() {
	gadget.update();

	// A key from the remote (held keys repeat: send only the first press).
	if (IrReceiver.decode()) {
		if (!(IrReceiver.decodedIRData.flags & IRDATA_FLAGS_IS_REPEAT)) {
			gadget.send("ir", IrReceiver.decodedIRData.command);
		}
		IrReceiver.resume();
	}

	// Blink without stopping the loop: one LED change every 150 ms.
	if (togglesLeft > 0 && millis() - lastToggle >= 150) {
		lastToggle = millis();
		togglesLeft--;
		digitalWrite(LED_BUILTIN, togglesLeft % 2 ? HIGH : LOW);
	}
}
