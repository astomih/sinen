local sn = require("@sinen")
local Combat = require("./combat")
local Scene = require("./scene")
local Hud = require("./hud")

local kb, key = sn.Keyboard, sn.Scancode
local pad, btn = sn.Gamepad, sn.GamepadButton
local phase = "title"
local s = Combat.new()
local view: Scene.View
local font: sn.Font
local audio: { [string]: sn.Sound } = {}
local controller: string? = nil
local titleClock = 0
local loaded = false
local fromLauncher = sn.Filesystem.exists("/tidebreak/main.luau")

local function pressed(k: sn.Scancode, b: sn.GamepadButton)
	return kb.isPressed(k) or pad.isPressed(b)
end

local function held(k: sn.Scancode)
	return kb.isDown(k) or kb.isPressed(k)
end

local function button(b: sn.GamepadButton)
	return pad.isDown(b) or pad.isPressed(b)
end

local function readInput(): Combat.Input
	local stick = pad.getLeftStick()
	return {
		side = math.clamp(stick.x + (if held(key.D) then 1 else 0) - (if held(key.A) then 1 else 0), -1, 1),
		lift = math.clamp(stick.y + (if held(key.W) then 1 else 0) - (if held(key.S) then 1 else 0), -1, 1),
		thrust = (if held(key.UP) or button(btn.RIGHTSHOULDER) then 1 else 0)
			- (if held(key.DOWN) or button(btn.LEFTSHOULDER) then 1 else 0),
		fire = pad.getRightTrigger() > 0.2 or held(key.SPACE),
		blade = pad.getLeftTrigger() > 0.2 or held(key.F),
	}
end

local function setController()
	controller = if pad.isConnected() then pad.getName() or "Gamepad" else nil
	if controller then
		sn.Log.info("TIDEBREAK gamepad: " .. controller)
	end
end

function setup()
	sn.Window.rename("Sinen | TIDEBREAK")
	sn.Mouse.setRelative(false)
	sn.Graphics.resetGraphicsPipeline()
	sn.Graphics.setClearColor(sn.Color.new(0.31, 0.53, 0.70, 1))
	view = Scene.new()
	font = sn.Font.new(44)
	for _, name in { "missile", "pulse", "shift", "blade", "break", "hit" } do
		local sound = sn.Sound.new("assets/" .. name .. ".wav")
		sound:setVolume(if name == "pulse" then 0.19 else 0.32)
		audio[name] = sound
	end
	setController()
end

function ready()
	loaded = true
end

function update()
	if not loaded then
		return
	end
	local dt = math.clamp(sn.Time.delta(), 0, 0.08)
	local lostPad = controller ~= nil and not pad.isConnected()
	if (controller ~= nil) ~= pad.isConnected() then
		setController()
	end
	if phase == "playing" and (lostPad or not sn.Window.hasFocus() or pressed(key.ESCAPE, btn.START)) then
		phase = "paused"
		return
	end
	if phase == "title" then
		titleClock += dt
	end
	if not sn.Window.hasFocus() then
		return
	end
	if phase ~= "playing" then
		if pressed(key.Q, btn.B) then
			if fromLauncher then
				sn.Script.load("/main.luau")
			else
				sn.Event.quit()
			end
		elseif pressed(key.ENTER, btn.A) or (phase == "paused" and pad.isPressed(btn.START)) then
			if phase ~= "paused" then
				s = Combat.new()
			end
			phase = "playing"
		end
		return
	end
	local input = readInput()
	local steps = math.max(1, math.ceil(dt * 90))
	for _ = 1, steps do
		Combat.step(s, input, dt / steps)
	end
	for _, name in s.sounds do
		audio[name]:restart()
		audio[name]:play()
	end
	table.clear(s.sounds)
	if s.result ~= "" then
		phase = s.result
	end
end

function draw()
	if not loaded then
		return
	end
	Scene.draw(view, s, phase == "title", titleClock)
	Hud.draw(font, s, phase, controller, view.camera)
end
