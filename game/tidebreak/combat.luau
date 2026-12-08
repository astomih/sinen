local sn = require("@sinen")
local v3 = sn.Vec3.new
local Combat = {}

Combat.contacts = {
	{ name = "KITE", depth = -150, hull = 64, shield = 30, cycle = 2.8, fan = 0 },
	{ name = "OSPREY", depth = -315, hull = 82, shield = 45, cycle = 2.4, fan = 1 },
	{ name = "HALCYON", depth = -510, hull = 112, shield = 60, cycle = 2.0, fan = 2 },
}
Combat.deployRange, Combat.foldRange, Combat.bladeRange = 48, 58, 17

type Shot = { pos: sn.Vec3, velocity: sn.Vec3, kind: string, life: number }
type Spark = { pos: sn.Vec3, velocity: sn.Vec3, life: number, hostile: boolean }
export type Input = { side: number, lift: number, thrust: number, fire: boolean, blade: boolean }

function Combat.new()
	local first = Combat.contacts[1]
	return {
		pos = v3(0, 14, 0),
		bank = 0,
		mech = false,
		fold = 0,
		hp = 100,
		time = 0,
		index = 1,
		enemy = v3(0, 14, first.depth),
		hull = first.hull,
		shield = first.shield,
		nextVolley = first.cycle,
		aim = nil :: sn.Vec3?,
		gun = 0,
		blade = 0,
		swing = 0,
		hit = 0,
		enemyHit = 0,
		cleared = 0,
		result = "",
		travel = 0,
		barrel = 1,
		shots = {} :: { Shot },
		sparks = {} :: { Spark },
		sounds = {} :: { string },
	}
end
export type State = typeof(Combat.new())

local function burst(s: State, pos: sn.Vec3, count: number, hostile: boolean)
	for i = 1, count do
		local a = i * 2.39996
		local y = 1 - 2 * (i - 0.5) / count
		local r = math.sqrt(1 - y * y)
		table.insert(
			s.sparks,
			{
				pos = pos,
				velocity = v3(math.cos(a) * r, y, math.sin(a) * r) * v3(4 + i % 9),
				life = 0.25 + 0.05 * (i % 9),
				hostile = hostile,
			}
		)
	end
end

local function damageEnemy(s: State, damage: number, kind: string)
	if s.hull <= 0 then
		return
	end
	local shield = s.shield
	s.shield = math.max(0, shield - damage)
	-- The exposed core deflects the fighter's long-range missiles.
	if kind ~= "missile" then
		s.hull = math.max(0, s.hull - math.max(0, damage - shield))
	end
	s.enemyHit = 0.16
	burst(s, s.enemy, 6, true)
	if shield > 0 and s.shield == 0 then
		table.insert(s.sounds, "break")
	end
	if s.hull == 0 then
		s.cleared += 1
		s.travel = 1.35
		s.aim = nil
		table.clear(s.shots)
		burst(s, s.enemy, 36, true)
		table.insert(s.sounds, "break")
	end
end

local function fire(s: State, pos: sn.Vec3, velocity: sn.Vec3, kind: string, life: number)
	table.insert(s.shots, { pos = pos, velocity = velocity, kind = kind, life = life })
end

local function advanceShots(s: State, dt: number)
	for i = #s.shots, 1, -1 do
		local shot = s.shots[i]
		local hostile = shot.kind == "enemy"
		local target = if hostile then s.pos else s.enemy
		local offset = target - shot.pos
		if shot.kind == "missile" and offset:length() > 0.01 then
			shot.velocity = shot.velocity:lerp(offset:normalize() * v3(90), 1 - math.exp(-8 * dt))
		end
		local step = shot.velocity * v3(dt)
		local t = math.clamp(offset:dot(step) / math.max(0.00001, step:dot(step)), 0, 1)
		local hit = (offset - step * v3(t)):length() < (if hostile then 2.1 else 3.6)
		shot.pos += step
		shot.life -= dt
		if hit or shot.life <= 0 then
			table.remove(s.shots, i)
		end
		if hit then
			if hostile then
				s.hp = math.max(0, s.hp - 13)
				s.hit = 0.32
				burst(s, s.pos, 9, false)
				table.insert(s.sounds, "hit")
				if s.hp == 0 then
					s.result = "lost"
					return
				end
			else
				damageEnemy(s, if shot.kind == "missile" then 15 else 6, shot.kind)
				if s.hull == 0 then
					return
				end
			end
		end
	end
end

function Combat.step(s: State, input: Input, dt: number)
	if s.result ~= "" then
		return
	end
	s.time += dt
	for i = #s.sparks, 1, -1 do
		local p = s.sparks[i]
		p.life -= dt
		p.pos += p.velocity * v3(dt)
		if p.life <= 0 then
			table.remove(s.sparks, i)
		end
	end
	s.hit = math.max(0, s.hit - dt)
	s.enemyHit = math.max(0, s.enemyHit - dt)
	s.swing = math.max(0, s.swing - dt)
	s.gun = math.max(0, s.gun - dt)
	s.blade = math.max(0, s.blade - dt)

	if s.hull == 0 then
		s.travel -= dt
		if s.travel <= 0 then
			if s.index == #Combat.contacts then
				s.result = "won"
				return
			end
			s.index += 1
			local nextContact = Combat.contacts[s.index]
			s.hull, s.shield = nextContact.hull, nextContact.shield
			s.nextVolley = nextContact.cycle
			s.hp = math.min(100, s.hp + 18)
		else
			return
		end
	end

	local contact = Combat.contacts[s.index]
	local orbit = s.time * (0.60 + s.index * 0.12)
	s.enemy = v3(math.sin(orbit) * (4 + 2 * s.index), 14 + math.sin(orbit * 1.7) * 3, contact.depth)
	local speed = if s.mech then 19 else 55
	local forward = if s.mech then input.thrust * speed else 15 + input.thrust * speed
	local side = if s.mech then 23 else 17
	s.pos = v3(
		math.clamp(s.pos.x + input.side * side * dt, -26, 26),
		math.clamp(s.pos.y + input.lift * side * dt, 5, 28),
		math.clamp(s.pos.z - forward * dt, contact.depth + 5, contact.depth + 180)
	)
	s.bank += ((-input.side * (if s.mech then 8 else 32)) - s.bank) * (1 - math.exp(-6 * dt))
	local offset = s.enemy - s.pos
	local distance = offset:length()
	local mech = if s.mech then distance < Combat.foldRange else distance <= Combat.deployRange
	if mech ~= s.mech then
		s.mech = mech
		table.insert(s.sounds, "shift")
	end
	s.fold = math.clamp(s.fold + (if mech then 2.6 else -2.6) * dt, 0, 1)

	if input.blade and mech and distance <= Combat.bladeRange and s.blade == 0 then
		s.swing, s.blade = 0.42, 1.45
		s.pos = s.enemy - offset:normalize() * v3(math.min(5.5, distance))
		table.insert(s.sounds, "blade")
		damageEnemy(s, 27, "blade")
		if s.hull == 0 then
			return
		end
	end
	if input.fire and s.gun == 0 then
		s.barrel *= -1
		local origin = s.pos + v3(s.barrel * 1.0, 0, -1.1)
		if mech then
			fire(s, origin, (s.enemy - origin):normalize() * v3(125), "pulse", 0.55)
			s.gun = 0.24
			table.insert(s.sounds, "pulse")
		else
			fire(s, origin, v3(s.barrel * 13, 0, -60), "missile", 3)
			s.gun = 0.8
			table.insert(s.sounds, "missile")
		end
	end

	s.nextVolley -= dt
	if s.nextVolley <= 0.72 and not s.aim then
		s.aim = s.pos:copy()
	end
	if s.nextVolley <= 0 and s.aim then
		local direction = (s.aim - s.enemy):normalize()
		for i = -contact.fan, contact.fan do
			fire(s, s.enemy, (direction + v3(i * 0.13, 0, 0)):normalize() * v3(30 + s.index * 4), "enemy", 6)
		end
		s.aim = nil
		s.nextVolley = contact.cycle
	end
	advanceShots(s, dt)
end

return Combat
