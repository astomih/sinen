local sn = require("@sinen")
local Combat = require("./combat")
local Hud = {}
local rgb, v2 = sn.Color.new, sn.Vec2.new
local white = rgb(0.95, 0.97, 0.93, 1)
local ice = rgb(0.45, 0.96, 0.91, 1)
local amber = rgb(1, 0.72, 0.34, 1)
local quiet = rgb(0.69, 0.79, 0.81, 1)
local navy = rgb(0.035, 0.081, 0.13, 0.94)
local groove = rgb(0.20, 0.30, 0.35, 1)
local center = sn.Pivot.TopCenter

function Hud.draw(font: sn.Font, s: Combat.State, phase: string, controller: string?, camera: sn.Camera3D)
	local size = sn.Window.size()
	local scale = math.max(0.1, math.min(size.x / 1120, size.y / 630))
	local w, h = size.x / scale, size.y / scale
	local pass = sn.Graphics.begin2DPass()
	local function box(x: number, y: number, width: number, height: number, c: sn.Color)
		if width > 0 then
			pass:drawRect(sn.Rect.new(x * scale, y * scale, width * scale, height * scale), c)
		end
	end
	local function text(str: string, x: number, y: number, pt: number, c: sn.Color, anchor: sn.Pivot?)
		pass:drawText(
			str,
			sn.TextStyle.new(font, c, math.max(1, math.round(pt * scale * 0.74))),
			sn.TextTransform.new(v2(x * scale, y * scale), 0, anchor or sn.Pivot.TopLeft)
		)
	end
	local function bar(x: number, y: number, width: number, fraction: number, c: sn.Color)
		box(x, y, width, 5, groove)
		box(x, y, width * math.clamp(fraction, 0, 1), 5, c)
	end
	local function bindings(x: number, y: number)
		local labels = if controller
			then { "左スティック", "RB  /  LB", "RT", "LT" }
			else { "W A S D", "↑  /  ↓", "Space", "F" }
		for i, action in
			{ "左右移動・上昇下降", "接近  /  離脱", "射撃（長押し）", "ブレード（17 m 以内）" }
		do
			text(labels[i], x, y + (i - 1) * 26, 16, ice)
			text(action, x + 136, y + (i - 1) * 26, 16, white)
		end
	end
	local accept = if controller then "A" else "Enter"
	local back = if controller then "B" else "Q"
	if phase == "title" then
		local y = (h - 510) / 2
		box(32, y, 425, 510, navy)
		box(32, y, 425, 4, ice)
		text("沿岸迎撃作戦   /   可変機部隊", 57, y + 31, 17, ice)
		text("TIDEBREAK", 53, y + 65, 62, white)
		text("海峡を封鎖した敵機を 3 機撃破せよ。", 57, y + 155, 19, white)
		text("誘導弾でシールドを破壊。48 m まで接近すると", 57, y + 195, 15, quiet)
		text("ロボットに変形し、敵のコアを攻撃できる。", 57, y + 219, 15, quiet)
		box(57, y + 258, 374, 1, groove)
		bindings(57, y + 278)
		text(controller or "キーボード", 57, y + 391, 14, quiet)
		box(57, y + 429, 170, 49, ice)
		text(accept .. "    出撃", 142, y + 438, 21, navy, center)
		text(back .. "    戻る", 251, y + 443, 16, quiet)
	elseif phase == "paused" or phase == "won" or phase == "lost" then
		local x, y = (w - 418) / 2, (h - 364) / 2
		box(x, y, 418, 364, navy)
		box(x, y, 418, 4, if phase == "lost" then amber else ice)
		text("TIDEBREAK    /    海峡迎撃", x + 27, y + 22, 16, ice)
		text(
			if phase == "paused" then "一時停止" elseif phase == "won" then "海峡を奪還" else "機体損失",
			x + 25,
			y + 54,
			42,
			white
		)
		if phase == "paused" then
			bindings(x + 28, y + 128)
			text(controller or "キーボード", x + 28, y + 239, 15, quiet)
		else
			text(string.format("撃破数     %d / 3", s.cleared), x + 28, y + 134, 22, white)
			text(
				string.format("作戦時間     %d 分 %02d 秒", math.floor(s.time / 60), math.floor(s.time) % 60),
				x + 28,
				y + 180,
				19,
				quiet
			)
			text(string.format("機体耐久     %d %%", s.hp), x + 28, y + 220, 19, quiet)
		end
		box(x + 28, y + 289, 180, 46, ice)
		text(
			accept .. (if phase == "paused" then "    再開" else "    再出撃"),
			x + 118,
			y + 296,
			21,
			navy,
			center
		)
		text(back .. "    戻る", x + 249, y + 300, 17, quiet)
	else
		local contact = Combat.contacts[s.index]
		local distance = (s.enemy - s.pos):length()
		box(24, 22, 282, 84, navy)
		text(string.format("迎撃目標    %02d / 03", s.index), 38, 30, 14, quiet)
		text(contact.name, 38, 49, 22, white)
		text(
			if s.shield > 0 then "シールド" else "コア",
			291,
			52,
			16,
			if s.shield > 0 then ice else amber,
			sn.Pivot.TopRight
		)
		bar(
			39,
			88,
			252,
			if s.shield > 0 then s.shield / contact.shield else s.hull / contact.hull,
			if s.shield > 0 then ice else amber
		)
		box(w - 167, 22, 143, 57, navy)
		text(string.format("耐久    %03d", s.hp), w - 152, 28, 18, white)
		bar(w - 152, 63, 113, s.hp / 100, if s.hp < 35 then amber else ice)
		if s.hull > 0 then
			local screen = camera:worldToScreen(s.enemy, size)
			local x, y = screen.x / scale, screen.y / scale
			local radius = math.clamp(1300 / (distance + 8), 12, 88)
			local c = if s.aim or s.enemyHit > 0 then amber else white
			for _, dx in { -1, 1 } do
				for _, dy in { -1, 1 } do
					local cx, cy = x + dx * radius, y + dy * radius
					box(if dx < 0 then cx else cx - 8, cy, 8, 2, c)
					box(cx, if dy < 0 then cy else cy - 8, 2, 8, c)
				end
			end
			box(x - 41, y - radius - 24, 82, 21, navy)
			text(string.format("%d m", math.round(distance)), x, y - radius - 25, 15, white, center)
			if s.aim then
				box(w / 2 - 89, 30, 178, 32, navy)
				text("敵照準  /  回避", w / 2, 33, 18, amber, center)
			end
		else
			box(w / 2 - 103, h * 0.30, 206, 43, navy)
			text("目標撃破", w / 2, h * 0.30 + 4, 25, ice, center)
		end
		box(24, h - 95, 342, 73, navy)
		box(24, h - 95, 4, 73, if s.mech then amber else ice)
		text(if s.mech then "ROBOT   /   ロボット" else "FIGHTER   /   戦闘機", 40, h - 87, 21, white)
		local hint = if s.mech
			then (if distance <= Combat.bladeRange
				then (if s.blade > 0 then "ブレード充填中" else "ブレード射程内")
				else "パルスライフル射程内")
			elseif s.shield == 0 then "コア露出   /   接近して変形"
			else "誘導弾ロック   /   シールドを狙え"
		text(hint, 40, h - 52, 16, if s.mech then amber else ice)
		box(w - 380, h - 60, 356, 38, navy)
		text(
			if controller
				then "RB 接近   LB 離脱   RT 射撃   LT 斬撃"
				else "↑ 接近   ↓ 離脱   Space 射撃   F 斬撃",
			w - 202,
			h - 54,
			16,
			quiet,
			center
		)
		if s.hit > 0 then
			local tint = rgb(1, 0.28, 0.12, s.hit * 2.4)
			box(0, 0, w, 7, tint)
			box(0, h - 7, w, 7, tint)
		end
	end
	sn.Graphics.endPass(pass)
end

return Hud
