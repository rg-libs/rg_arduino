local arduino = require("rg_arduino")

local gauge = gdt.Gauge0
local lcd = gdt.Lcd0
local led = gdt.Led0
local knob = gdt.Knob0

local moisture = 0
local dry = false

-- the knob, from -100 to 100, sets the dry threshold from 10 % to 60 %
local function threshold(): number
	return math.floor(35 + knob.Value / 4)
end

local function show()
	gauge.Value = moisture
	local status = dry and "WATER ME!" or "OK"
	-- the LCD has 2 lines of 16 characters
	local line1 = "Soil " .. moisture .. "%"
	local line2 = status .. " <" .. threshold() .. "%"
	lcd.Text = string.format("%-16s%-16s", line1, line2)
	led.State = dry
	led.Color = Color(255, 0, 0)
end

-- sent by the sketch every second
arduino.On("moisture", function(percent)
	moisture = percent
	local nowDry = moisture < threshold()
	if nowDry ~= dry then
		dry = nowDry
		-- the sketch lights the LED of the board while the soil is dry
		arduino.Send("dry", dry)
	end
	show()
end)

-- a board that restarts must hear the current state again
arduino.OnConnect(function()
	arduino.Send("dry", dry)
end)

arduino.Begin(gdt.Serial0)
arduino.Scan()
show()

function eventChannel1(sender, event)
	arduino.Event(event)
end

function update()
	arduino.Update()
end
