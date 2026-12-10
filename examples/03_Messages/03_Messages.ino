/*
  03_Messages - named messages in both directions.

  * When LedButton0 is pressed, the gadget sends the message "pressed" with the
    number of presses. The sketch answers with "count" (that number times 2).
  * Every 2 seconds the sketch sends "uptime" (seconds since the start).
  * The gadget shows both values on Lcd0.

  Wiring: only the USB cable to the PC.

  Gadget modules needed: CPU, Serial (Serial0), LedButton (LedButton0),
  LcdDisplay (Lcd0).
  Copy gadget.lua into the gadget's CPU code.
*/

#include <RetroGadgets.h>

RGArduino gadget;

unsigned long lastUptime = 0;

// Called for every "pressed" message from the gadget.
void onPressed(RGMessage& message) {
	long presses = (long)message.number(0);
	gadget.send("count", presses * 2);
}

void setup() {
	Serial.begin(115200);

	// The name must be a string literal: only the pointer is stored.
	gadget.on("pressed", onPressed);
	gadget.begin(Serial);
}

void loop() {
	gadget.update();

	if (gadget.connected() && millis() - lastUptime >= 2000) {
		lastUptime = millis();
		gadget.send("uptime", millis() / 1000);
	}
}
