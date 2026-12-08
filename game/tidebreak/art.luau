local sn = require("@sinen")
local Art = {}
local v3, rgb = sn.Vec3.new, sn.Color.new
local mesh = sn.MeshBuilder.new
local ivory = rgb(0.88, 0.94, 0.93, 1)
local slate = rgb(0.18, 0.28, 0.38, 1)
local dark = rgb(0.075, 0.13, 0.22, 1)
local vermilion = rgb(1, 0.33, 0.14, 1)
local ice = rgb(0.34, 0.99, 0.98, 1)
local gold = rgb(1, 0.78, 0.28, 1)
local function shade(c: sn.Color, n: number)
	return rgb(c.r * n, c.g * n, c.b * n, 1)
end

local function face(m: sn.MeshBuilder, a: sn.Vec3, b: sn.Vec3, c: sn.Vec3, d: sn.Vec3?, tint: sn.Color)
	local n = (b - a):cross(c - a):normalize()
	local color = shade(tint, math.clamp(0.78 + n.y * 0.18 - n.x * 0.12 + n.z * 0.05, 0.45, 1))
	local i, j, k = m:vertex(a, n, nil, color), m:vertex(b, n, nil, color), m:vertex(c, n, nil, color)
	if d then
		m:quad(i, j, k, m:vertex(d, n, nil, color))
	else
		m:triangle(i, j, k)
	end
end

-- Each cross section specifies depth, centre X/Y, half-width and half-height.
local outline =
	{ { -0.68, 1 }, { 0.68, 1 }, { 1, 0.48 }, { 1, -0.48 }, { 0.68, -1 }, { -0.68, -1 }, { -1, -0.48 }, { -1, 0.48 } }
local function shell(m: sn.MeshBuilder, sections: { { number } }, tint: sn.Color)
	local prev: { sn.Vec3 } = {}
	for i, section in sections do
		local z, x, y, w, h = table.unpack(section)
		local ring: { sn.Vec3 } = {}
		for _, p in outline do
			table.insert(ring, v3(x + p[1] * w, y + p[2] * h, z))
		end
		for j = 1, #ring do
			local k = j % #ring + 1
			if i == 1 then
				face(m, ring[j], ring[k], v3(x, y, z), nil, tint)
			else
				face(m, prev[k], prev[j], ring[j], ring[k], tint)
			end
			if i == #sections then
				face(m, ring[k], ring[j], v3(x, y, z), nil, tint)
			end
		end
		prev = ring
	end
end

local function block(
	m: sn.MeshBuilder,
	x: number,
	y: number,
	z: number,
	w: number,
	h: number,
	d: number,
	tint: sn.Color
)
	shell(m, { { z - d / 2, x, y, w / 2, h / 2 }, { z + d / 2, x, y, w / 2, h / 2 } }, tint)
end

function Art.airframe()
	local body, head = mesh(), mesh()
	shell(
		body,
		{ { -2.55, 0, 0, 0.08, 0.09 }, { -0.52, 0, 0.08, 0.69, 0.48 }, { 0.6, 0, 0, 0.84, 0.56 }, { 1.3, 0, 0, 0.5, 0.35 } },
		ivory
	)
	shell(
		body,
		{ { -1.66, 0, 0.27, 0.06, 0.06 }, { -0.62, 0, 0.47, 0.42, 0.26 }, { 0.18, 0, 0.48, 0.46, 0.19 } },
		slate
	)
	block(body, 0, 0.63, -0.51, 0.16, 0.09, 0.7, ice)
	block(body, 0, 0.03, 1.32, 0.74, 0.38, 0.14, dark)
	block(body, 0, 0.04, 1.41, 0.42, 0.22, 0.06, ice)
	block(head, 0, 0, 0, 0.77, 0.72, 0.67, ivory)
	block(head, 0, 0.06, -0.34, 0.65, 0.2, 0.08, ice)
	for _, side in { -1, 1 } do
		block(head, side * 0.38, 0.31, 0.04, 0.1, 0.65, 0.15, vermilion)
	end
	local wings, legs, arms = {} :: { sn.Model }, {} :: { sn.Model }, {} :: { sn.Model }
	for _, side in { -1, 1 } do
		local wing, leg, arm = mesh(), mesh(), mesh()
		shell(
			wing,
			{ { -0.95, side * 0.05, 0, 0.09, 0.11 }, { 0.65, side * 1.18, 0, 1.25, 0.11 }, { 1.35, side * 1.5, 0, 1.48, 0.08 } },
			ivory
		)
		shell(wing, { { 0.71, side * 2.38, 0.025, 0.07, 0.12 }, { 1.36, side * 2.7, 0.025, 0.28, 0.1 } }, vermilion)
		block(wing, side * 0.6, 0.13, 0.86, 0.55, 0.075, 0.43, slate)
		shell(leg, { { -1.05, 0, 0, 0.22, 0.2 }, { -0.23, 0, 0, 0.42, 0.37 }, { 0.92, 0, 0, 0.39, 0.42 } }, ivory)
		block(leg, 0, 0.17, -0.72, 0.53, 0.28, 0.61, slate)
		block(leg, 0, 0, 0.94, 0.64, 0.65, 0.23, dark)
		block(leg, 0, 0, 1.08, 0.48, 0.41, 0.09, ice)
		block(leg, 0, 0.37, 0.41, 0.35, 0.09, 0.65, vermilion)
		shell(
			leg,
			{ { 0.02, side * 0.20, 0.45, 0.06, 0.13 }, { 0.86, side * 0.28, 0.81, 0.08, 0.53 }, {
				1.13,
				side * 0.28,
				0.82,
				0.06,
				0.50,
			} },
			slate
		)
		block(leg, 0, 0, -1.06, 0.33, 0.22, 0.06, dark)
		block(arm, 0, 0, -0.34, 0.65, 0.58, 0.77, ivory)
		block(arm, 0, 0, 0.30, 0.37, 0.34, 0.64, dark)
		block(arm, 0, 0, 0.67, 0.50, 0.47, 0.72, slate)
		block(arm, 0, 0.27, -0.35, 0.42, 0.1, 0.48, vermilion)
		table.insert(wings, wing:toModel())
		table.insert(legs, leg:toModel())
		table.insert(arms, arm:toModel())
	end
	local blade = mesh()
	shell(blade, { { -3.9, 0, 0, 0.035, 0.015 }, { -0.52, 0, 0, 0.23, 0.07 }, { 0, 0, 0, 0.10, 0.055 } }, ice)
	return { body = body:toModel(), head = head:toModel(), wings = wings, legs = legs, arms = arms, blade = blade:toModel() }
end

function Art.guardian(index: number)
	local m = mesh()
	local armor = if index == 1 then slate elseif index == 2 then rgb(0.42, 0.19, 0.30, 1) else rgb(0.28, 0.19, 0.38, 1)
	shell(
		m,
		{ { -2, 0, 0, 0.6, 0.5 }, { -0.3, 0, 0, 1.85, 1.30 }, { 1.3, 0, 0, 1.35, 0.91 }, { 1.65, 0, 0, 0.72, 0.54 } },
		armor
	)
	block(m, 0, 0, 1.68, 1.14, 0.69, 0.16, gold)
	for _, side in { -1, 1 } do
		shell(
			m,
			{ { -2, side * 2.1, 0.1, 1.0, 0.26 }, { -0.45, side * 2.15, 0.4, 1.55, 0.32 }, {
				1.2,
				side * 1.54,
				0.2,
				0.32,
				0.26,
			} },
			vermilion
		)
		for j = 1, index do
			local x = side * (1.7 + j * 0.68)
			block(m, x, -0.12, -1.15, 0.53, 0.74, 2.5, armor)
			block(m, x, -0.12, 0.13, 0.32, 0.34, 0.12, gold)
		end
	end
	return m:toModel()
end

local function orb(tint: sn.Color)
	local m = mesh()
	m:addSphere(1, 6, 10, tint)
	return m:toModel()
end

function Art.effects()
	return { missile = orb(ivory), pulse = orb(ice), enemy = orb(vermilion), spark = orb(gold), glow = orb(ice) }
end

function Art.strait()
	local m = mesh()
	-- A horizon gradient and low sun beyond the last sea stack.
	local sky = {
		{ -160, 0.98, 0.66, 0.44 },
		{ 50, 1, 0.76, 0.55 },
		{ 230, 0.66, 0.77, 0.83 },
		{ 600, 0.25, 0.46, 0.66 },
		{ 1800, 0.10, 0.20, 0.43 },
	}
	for i = 2, #sky do
		local a, b = sky[i - 1], sky[i]
		local function skyVertex(x: number, row: { number })
			return m:vertex(v3(x, row[1], -1650), nil, nil, rgb(row[2], row[3], row[4], 1))
		end
		m:quad(skyVertex(-4000, a), skyVertex(4000, a), skyVertex(4000, b), skyVertex(-4000, b))
	end
	local sun = rgb(1, 0.92, 0.72, 1)
	local center = v3(388, 124, -1570)
	for i = 1, 64 do
		local a, b = (i - 1) * math.pi / 32, i * math.pi / 32
		m:triangle(
			m:vertex(center, nil, nil, sun),
			m:vertex(center + v3(math.cos(a) * 65, math.sin(a) * 65, 0), nil, nil, sun),
			m:vertex(center + v3(math.cos(b) * 65, math.sin(b) * 65, 0), nil, nil, sun)
		)
	end
	local function water(x: number, z: number, c: sn.Color)
		return m:vertex(v3(x, 0, z), nil, nil, c)
	end
	local near, far = rgb(0.12, 0.46, 0.53, 1), rgb(0.59, 0.73, 0.73, 1)
	m:quad(water(-3200, 400, near), water(3200, 400, near), water(3200, -1600, far), water(-3200, -1600, far))
	local seed = 1699
	local function noise()
		seed = (seed * 48271) % 2147483647
		return seed / 2147483647
	end
	for i = 1, 840 do
		local x, z = (noise() - 0.5) * 420, 110 - noise() * 1100
		local length, width = 0.7 + noise() * 4, 0.16 + noise() * 0.4
		local tint = if i % 6 == 0 then rgb(0.94, 0.84, 0.66, 1) else rgb(0.55, 0.79, 0.79, 1)
		face(m, v3(x - length, 0.07, z), v3(x, 0.07, z + width), v3(x + length, 0.07, z), nil, tint)
	end
	-- Basalt islands have a lighter horizontal band above the dark waterline.
	for i = 1, 118 do
		local z = 95 - noise() * 1220
		local side = if i % 2 == 0 then 1 else -1
		local radius = 4 + noise() * 18
		local x = side * (49 + radius + noise() * 180)
		local height = 4 + noise() * 42
		local c = if z < -710 then rgb(0.46, 0.53, 0.61, 1) else rgb(0.24, 0.37, 0.44, 1)
		local layers = { { -3, 1.24 }, { height * 0.62, 1 }, { height * 0.78, 0.94 }, { height, 0.76 } }
		local rings: { { sn.Vec3 } } = {}
		for _, layer in layers do
			local ring = {}
			for k = 1, 7 do
				local a = k * math.pi * 2 / 7 + i
				table.insert(
					ring,
					v3(
						x + math.cos(a) * radius * layer[2],
						layer[1] + math.sin(a * 2) * height * 0.09,
						z + math.sin(a) * radius * layer[2]
					)
				)
			end
			table.insert(rings, ring)
		end
		for j = 1, 7 do
			local k = j % 7 + 1
			for l = 1, 3 do
				face(
					m,
					rings[l][j],
					rings[l + 1][j],
					rings[l + 1][k],
					rings[l][k],
					if l == 2 then shade(c, 1.15) else c
				)
			end
			face(m, rings[4][k], rings[4][j], v3(x, height + 1, z), nil, rgb(0.47, 0.56, 0.51, 1))
		end
	end
	for i = 0, 12 do
		local x, z = (if i % 2 == 0 then -1 else 1) * 31, 24 - i * 49
		block(m, x, 1, z, 4.3, 2, 4.3, slate)
		block(m, x, 3.6, z, 1.65, 4.8, 1.65, ivory)
		block(m, x, 6.1, z, 1.9, 0.75, 1.9, vermilion)
		block(m, x, 7.1, z, 0.35, 1.35, 0.35, gold)
	end
	return m:toModel()
end

return Art
