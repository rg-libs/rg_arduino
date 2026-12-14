local arduino = require("rg_arduino")

-- a table the sketch can reach: game.score and game:AddScore(...)
local game = { score = 0 }

local function show()
	gdt.Lcd0.Text = string.format("%-16s%-16s", "score", tostring(game.score))
end

-- called by the sketch as callNumber("game:AddScore", 10); no "self"
function game.AddScore(n)
	game.score = game.score + n
	show()
	return game.score
end

arduino.Expose("game", game)
arduino.Begin(gdt.Serial0)
arduino.Scan()
show()

function eventChannel1(sender, event)
	arduino.Event(event)
end

function update()
	arduino.Update()
end
