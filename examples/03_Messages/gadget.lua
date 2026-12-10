local arduino = require("rg_arduino")

local lcd = gdt.Lcd0
local presses = 0
local doubled = 0
local uptime = 0

-- the LCD has 2 lines of 16 characters: the second line starts at character 17
local function show()
	local line1 = "x2: " .. tostring(doubled)
	local line2 = "up: " .. tostring(uptime) .. " s"
	lcd.Text = string.format("%-16s%-16s", line1, line2)
end

-- Begin connects the Serial module to event channel 1;
-- connect the button to channel 2 (or do it in the Multitool)
gdt.CPU0.EventChannels[2] = gdt.LedButton0

arduino.Begin(gdt.Serial0)

-- messages sent by the sketch with gadget.send(name, ...)
arduino.On("count", function(n)
	doubled = n
	show()
end)

arduino.On("uptime", function(seconds)
	uptime = seconds
	show()
end)

show()

function eventChannel1(sender, event)
	arduino.Event(event)
end

-- the button: tell the sketch how many times it was pressed
function eventChannel2(sender, event)
	if event.ButtonDown then
		presses = presses + 1
		arduino.Send("pressed", presses)
	end
end

function update()
	arduino.Update()
end
