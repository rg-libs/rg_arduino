/*
  04_ExposedFunctions - call a function of the gadget code and read its data.

  The gadget exposes a table "game" with a field "score" and a function
  "AddScore". When the button on pin 2 is pressed, the sketch calls
  game:AddScore(10) and gets the new score back. Once per second it also reads
  game.score and prints it with Serial.println (a plain line: it appears in
  the gadget console).

  Wiring (extras/images/circuit-button.svg): a push button between 5V and
  pin 2, and a 10k resistor between pin 2 and GND (pull-down): the pin reads
  HIGH while the button is pressed.
  Change BUTTON_PIN if pin 2 is not free on your board.

  Gadget modules needed: CPU, Serial (Serial0), LcdDisplay (Lcd0).
  Copy gadget.lua into the gadget's CPU code.
*/

#include <RetroGadgets.h>

const int BUTTON_PIN = 2;

RGArduino gadget;

bool lastButton = LOW;
unsigned long lastChange = 0;
unsigned long lastRead = 0;

void setup() {
	pinMode(BUTTON_PIN, INPUT);
	Serial.begin(115200);
	gadget.begin(Serial);
}

void loop() {
	gadget.update();

	if (!gadget.connected()) return;

	// Button press (low to high) with a 30 ms debounce.
	bool button = digitalRead(BUTTON_PIN);
	if (button != lastButton && millis() - lastChange >= 30) {
		lastChange = millis();
		lastButton = button;
		if (button == HIGH) {
			// Calls game.AddScore(10) in the gadget and waits for its result.
			double score = gadget.callNumber("game:AddScore", 10);
			if (gadget.lastError()[0] == 0) {
				Serial.print("AddScore returned ");
				Serial.println(score, 0);
			} else {
				Serial.print("AddScore failed: ");
				Serial.println(gadget.lastError());
			}
		}
	}

	// Read a field of the exposed table once per second.
	if (millis() - lastRead >= 1000) {
		lastRead = millis();
		double score = gadget.getNumber("game.score");
		Serial.print("score = ");
		Serial.println(score, 0);
	}
}
