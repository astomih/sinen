local sn = require("@sinen")
local phase = 0

function setup()
	assert(sn.Script.isHeadless())
	phase = 1
end

function ready()
	assert(phase == 1)
	phase = 2
end

function update()
	assert(phase >= 2)
	phase += 1
	if phase == 5 then
		sn.Log.info("Headless scene passed")
		sn.Event.quit()
	end
end

function draw()
	error("Unexpected draw callback")
end
