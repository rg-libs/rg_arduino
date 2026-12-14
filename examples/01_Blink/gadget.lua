local arduino = require("rg_arduino")

arduino.Begin(gdt.Serial0)
arduino.Scan()

function eventChannel1(sender, event)
	arduino.Event(event)
end

function update()
	arduino.Update()
end
