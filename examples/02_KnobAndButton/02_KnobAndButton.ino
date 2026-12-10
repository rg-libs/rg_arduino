/*
  02_KnobAndButton - read inputs from the board and from the gadget.

  * A potentiometer on A0 moves the needle of Gauge0 (0 to 100).
  * The button LedButton0 of the gadget lights the LED of the board
    (watch: the sketch is told when the button state changes).
  * Once per second the sketch reads Knob0.Value and prints it with a plain
    Serial.println. A line that doesn't start with "@" is not a command: the
    gadget shows it in its console ("arduino: knob = ...").

  Wiring: potentiometer middle pin to A0, the sides to 5V (or 3.3V) and GND.
  The LED is the built-in one. On 12-bit ADC boards (ESP32, Teensy, SAMD with
  analogReadResolution) change ANALOG_MAX.

  Gadget modules needed: CPU, Serial (Serial0), AnalogGauge (Gauge0),
  LedButton (LedButton0), Knob (Knob0).
  Copy gadget.lua into the gadget's CPU code.
*/

#include <RetroGadgets.h>

#ifndef LED_BUILTIN
#define LED_BUILTIN 13
#endif

const int POT_PIN = A0;
const int ANALOG_MAX = 1023;

RGArduino gadget;

int lastGauge = -1;
unsigned long lastGaugeTime = 0;
unsigned long lastKnobTime = 0;

// Called with the current state now, and every time the button changes.
void onButton(const RGValue& value) {
	digitalWrite(LED_BUILTIN, value.asBool() ? HIGH : LOW);
}

void setup() {
	pinMode(LED_BUILTIN, OUTPUT);
	Serial.begin(115200);

	// The path must be a string literal: only the pointer is stored.
	gadget.watch("LedButton0.ButtonState", onButton);
	gadget.begin(Serial);
}

void loop() {
	gadget.update();

	if (!gadget.connected()) return;

	// Potentiometer to gauge, at most every 50 ms and only when it changes.
	if (millis() - lastGaugeTime >= 50) {
		lastGaugeTime = millis();
		int percent = (int)(analogRead(POT_PIN) * 100L / ANALOG_MAX);
		if (percent != lastGauge) {
			lastGauge = percent;
			gadget.set("Gauge0.Value", percent);
		}
	}

	// Knob to the gadget console, once per second.
	if (millis() - lastKnobTime >= 1000) {
		lastKnobTime = millis();
		float knob = gadget.getNumber("Knob0.Value");  // -100 to 100
		Serial.print("knob = ");
		Serial.println(knob, 1);
	}
}
