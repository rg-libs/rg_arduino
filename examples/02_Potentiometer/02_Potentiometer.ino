/*
  02_Potentiometer - a potentiometer on the board moves the needle of the
  gadget.

  The sketch reads the potentiometer and sets Gauge0.Value (0 to 100) with
  gadget.set(), only when the value changes.

  Wiring (extras/images/circuit-potentiometer.svg): potentiometer middle
  pin to A0, the sides to 5V (or 3.3V) and GND. On 12-bit ADC boards
  (ESP32, Teensy, SAMD with analogReadResolution) change ANALOG_MAX.

  Gadget modules needed: CPU, Serial (Serial0), AnalogGauge (Gauge0).
  Copy gadget.lua into the gadget's CPU code.
*/

#include <RetroGadgets.h>

const int POT_PIN = A0;
const int ANALOG_MAX = 1023;

RGArduino gadget;

int lastPercent = -1;

void setup() {
	Serial.begin(115200);
	gadget.begin(Serial);
}

void loop() {
	gadget.update();

	int percent = (int)(analogRead(POT_PIN) * 100L / ANALOG_MAX);
	if (gadget.connected() && percent != lastPercent) {
		lastPercent = percent;
		gadget.set("Gauge0.Value", percent);
	}
}
