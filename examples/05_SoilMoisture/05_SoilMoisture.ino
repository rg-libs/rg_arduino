/*
  05_SoilMoisture - a plant monitor: the board measures, the gadget decides.

  * Once per second the sketch reads the soil moisture sensor and sends the
    moisture, 0 to 100 %, to the gadget as the message "moisture".
  * The gadget shows it on Gauge0 and Lcd0. Knob0 sets the dry threshold.
    When the soil gets drier than that, the gadget turns Led0 red and sends
    the message "dry" with true; when it is wet again, "dry" with false.
  * The sketch lights the LED of the board while the soil is dry.

  Wiring (extras/images/circuit-soil-moisture.svg): SparkFun soil moisture
  sensor, SIG to A0, VCC to 5V, GND to GND.
  Calibration: open the Serial Monitor without the game, or watch the gadget
  console ("raw = ..." lines), then set DRY_RAW to the reading in dry soil
  and WET_RAW to the reading with the probe in water.

  Gadget modules needed: CPU, Serial (Serial0), AnalogGauge (Gauge0),
  LcdDisplay (Lcd0), Led (Led0), Knob (Knob0).
  Copy gadget.lua into the gadget's CPU code.
*/

#include <RetroGadgets.h>

#ifndef LED_BUILTIN
#define LED_BUILTIN 13
#endif

const int SENSOR_PIN = A0;
const int DRY_RAW = 0;    // reading in dry soil
const int WET_RAW = 880;  // reading with the probe in water

RGArduino gadget;

unsigned long lastRead = 0;

// The gadget says whether the soil is dry.
void onDry(RGMessage& message) {
	digitalWrite(LED_BUILTIN, message.boolean(0) ? HIGH : LOW);
}

void setup() {
	pinMode(LED_BUILTIN, OUTPUT);
	Serial.begin(115200);

	// The name must be a string literal: only the pointer is stored.
	gadget.on("dry", onDry);
	gadget.begin(Serial);
}

void loop() {
	gadget.update();

	if (!gadget.connected()) return;

	if (millis() - lastRead >= 1000) {
		lastRead = millis();
		int raw = analogRead(SENSOR_PIN);
		long percent = (long)(raw - DRY_RAW) * 100 / (WET_RAW - DRY_RAW);
		percent = constrain(percent, 0, 100);
		gadget.send("moisture", percent);

		// A plain line: it shows in the gadget console, handy to calibrate.
		Serial.print("raw = ");
		Serial.println(raw);
	}
}
