local arduino = require("rg_arduino")

local lcd = gdt.Lcd0
local received = 0

-- the LCD has 2 lines of 16 characters
lcd.Text = string.format("%-16s%-16s", "Press a key", "on the remote")

-- sent by the sketch when the IR receiver gets a key
arduino.On("ir", function(command)
	received += 1
	local line1 = string.format("Key 0x%02X", command)
	local line2 = "Received: " .. received
	lcd.Text = string.format("%-16s%-16s", line1, line2)
	-- answer: the board blinks its LED 3 times
	arduino.Send("blink", 3)
end)

arduino.Begin(gdt.Serial0)
arduino.Scan()

function eventChannel1(sender, event)
	arduino.Event(event)
end

function update()
	arduino.Update()
end
