local sn = require("@sinen")
local Art = require("./art")
local Combat = require("./combat")
local Scene = {}
local v3 = sn.Vec3.new
local up = v3(0, 1, 0)

function Scene.new()
	return {
		camera = sn.Camera3D.new(),
		craft = Art.airframe(),
		sea = Art.strait(),
		fx = Art.effects(),
		enemies = { Art.guardian(1), Art.guardian(2), Art.guardian(3) },
		pose = sn.Transform.new(),
	}
end
export type View = typeof(Scene.new())

local function draw(view: View, pass: sn.Render3DPass, model: sn.Model, p: sn.Vec3, rotation: sn.Vec3, scale: sn.Vec3)
	local t = view.pose
	t.position, t.rotation, t.scale = p, rotation, scale
	pass:drawModel(model, t)
end

local function airframe(
	view: View,
	pass: sn.Render3DPass,
	p: sn.Vec3,
	fraction: number,
	yaw: number,
	roll: number,
	swing: number,
	time: number
)
	local m = view.craft
	local f = fraction * fraction * (3 - 2 * fraction)
	local a, b = math.rad(yaw), math.rad(roll)
	local sy, cy, sr, cr = math.sin(a), math.cos(a), math.sin(b), math.cos(b)
	local function part(model: sn.Model, x: number, y: number, z: number, pitch: number, bank: number, scale: sn.Vec3)
		local rx, ry = x * cr - y * sr, x * sr + y * cr
		local pos = p + v3(rx * cy + z * sy, ry, z * cy - rx * sy)
		draw(view, pass, model, pos, v3(pitch, yaw, bank + roll), scale)
	end
	part(m.body, 0, 0.38 * f, 0, -23 * f, 0, v3(1, 1, 1 - 0.52 * f))
	part(m.head, 0, 0.1 + 1.28 * f, 0.12, 0, 0, v3(0.35 + 0.65 * f))
	for i, side in { -1, 1 } do
		part(m.wings[i], side * 0.52, 0.04 + 0.18 * f, 0.26 + 0.35 * f, 12 * f, side * 67 * f, v3(1 - 0.35 * f, 1, 1))
		part(m.legs[i], side * (0.71 - 0.15 * f), -0.28 - 0.93 * f, 0.58 - 0.48 * f, 82 * f, side * 5 * f, v3(1))
		local attack = if side == 1 then swing else 0
		part(
			m.arms[i],
			side * (1.1 + 0.16 * f),
			-0.16 + 0.23 * f,
			0.12 - attack * 0.6,
			(78 - 85 * attack) * f,
			side * 9 * f,
			v3(1)
		)
	end
	if swing > 0 then
		part(m.blade, 1.3, -0.32, -1.2, -12, 0, v3(1.4, 1.1, 0.65 + swing * 0.7))
	end
	local plume = 0.8 + math.sin(time * 31) * 0.15
	for _, side in { -1, 1 } do
		part(
			view.fx.glow,
			side * (0.71 - 0.15 * f),
			-0.28 - 2 * f,
			1.77 - 1.48 * f,
			82 * f,
			0,
			v3(0.18, 0.16, plume * (1 - 0.5 * f))
		)
	end
end

function Scene.draw(view: View, s: Combat.State, title: boolean, clock: number)
	local size, camera = sn.Window.size(), view.camera
	local aspect = math.max(1, size.x) / math.max(1, size.y)
	local p = s.pos
	local fold, yaw, roll = s.fold, 0, s.bank
	if title then
		camera:perspective(44, aspect, 0.18, 2400)
		camera:lookat(v3(0, 18.6, 12.2), v3(0, 13.4, -4), up)
		p = v3(math.min(3.8, aspect * 1.85), 14 + math.sin(clock) * 0.13, 0)
		fold = math.clamp(0.5 - 1.2 * math.cos(clock * 0.52), 0, 1)
		yaw, roll = 131 + math.sin(clock * 0.38) * 12, -9
	else
		local offset = s.enemy - p
		yaw = math.deg(math.atan2(-offset.x, -offset.z)) * fold
		-- Keep both combatants in frame as lateral separation grows.
		local eye = p + v3(0, 3.9 + 1.2 * fold, 9.2 + 2.6 * fold)
		local target = p + v3(offset.x * 0.35, 1.5 - 1.8 * fold + offset.y * 0.3, -math.min(22, -offset.z * 0.7))
		camera:perspective(64 - 4 * fold, aspect, 0.18, 2400)
		camera:lookat(eye, target, up)
	end
	local pass = sn.Graphics.begin3DPass(camera)
	draw(view, pass, view.sea, v3(0), v3(0), v3(1))
	airframe(
		view,
		pass,
		p,
		fold,
		yaw,
		roll,
		math.sin(math.pi * math.clamp(s.swing / 0.42, 0, 1)),
		if title then clock else s.time
	)
	if not title then
		if s.hull > 0 then
			draw(
				view,
				pass,
				view.enemies[s.index],
				s.enemy,
				v3(0, math.sin(s.time) * 9, math.sin(s.time * 1.4) * 12),
				v3(1 + s.enemyHit)
			)
		end
		for _, shot in s.shots do
			local velocity = shot.velocity
			local hostile = shot.kind == "enemy"
			local r = if hostile then 0.62 elseif shot.kind == "missile" then 0.21 else 0.15
			local pitch = -math.deg(math.atan2(velocity.y, math.sqrt(velocity.x ^ 2 + velocity.z ^ 2)))
			draw(
				view,
				pass,
				view.fx[shot.kind],
				shot.pos,
				v3(pitch, math.deg(math.atan2(velocity.x, velocity.z)), 0),
				v3(r, r, r * 3.8)
			)
		end
		for _, spark in s.sparks do
			draw(
				view,
				pass,
				if spark.hostile then view.fx.spark else view.fx.glow,
				spark.pos,
				v3(0),
				v3(0.12 + spark.life * 0.45)
			)
		end
	end
	sn.Graphics.endPass(pass)
end

return Scene
