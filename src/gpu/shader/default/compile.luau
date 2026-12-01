--!strict

local sn = require("@sinen")

type SourceTask = {
	src: string,
	out: string,
	stage: any,
}

local sourceTasks: { SourceTask } = {
	{
		src = "renderer_gi.slang",
		out = "renderer_gi.comp",
		stage = sn.ShaderStage.Compute,
	},
	{
		src = "shader.slang",
		out = "shader.frag",
		stage = sn.ShaderStage.Fragment,
	},
	{
		src = "font.slang",
		out = "font.frag",
		stage = sn.ShaderStage.Fragment,
	},
	{
		src = "shader.slang",
		out = "shader.vert",
		stage = sn.ShaderStage.Vertex,
	},
	{
		src = "shader_instance.slang",
		out = "shader_instance.vert",
		stage = sn.ShaderStage.Vertex,
	},
	{
		src = "rect_color.slang",
		out = "rect_color.frag",
		stage = sn.ShaderStage.Fragment,
	},
	{
		src = "cubemap.slang",
		out = "cubemap.frag",
		stage = sn.ShaderStage.Fragment,
	},
	{
		src = "cubemap.slang",
		out = "cubemap.vert",
		stage = sn.ShaderStage.Vertex,
	},
	{
		src = "renderer_vertex.slang",
		out = "renderer_vertex.vert",
		stage = sn.ShaderStage.Vertex,
	},
	{
		src = "renderer_skinned.slang",
		out = "renderer_skinned.vert",
		stage = sn.ShaderStage.Vertex,
	},
	{
		src = "renderer_pbr.slang",
		out = "renderer_pbr.frag",
		stage = sn.ShaderStage.Fragment,
	},
	{
		src = "renderer_pbr_ibl.slang",
		out = "renderer_pbr_ibl.frag",
		stage = sn.ShaderStage.Fragment,
	},
	{
		src = "renderer_npr.slang",
		out = "renderer_npr.frag",
		stage = sn.ShaderStage.Fragment,
	},
}

function setup()
	local ok, err = pcall(function()
		local loaded, loadError = sn.Script.loadPlugin("shader_compiler")
		if not loaded then
			error("Failed to load shader compiler plugin: " .. loadError)
		end
		local ShaderCompiler = require("@sinen/plugin/shader_compiler")

		for _, task in sourceTasks do
			local out = task.out .. ".spv"
			local compiled = ShaderCompiler.compile(task.src, task.stage, sn.ShaderFormat.SPIRV)
			if #compiled.code == 0 or not sn.Filesystem.writeText(out, compiled.code) then
				error("Failed to write " .. out)
			end
			local bytes = sn.Filesystem.read(out)
			local symbol = string.gsub(out, "[^%w]", "_")
			if not bytes or not sn.Filesystem.write(out .. ".hpp", bytes:toHeader(symbol)) then
				error("Failed to write " .. out .. ".hpp")
			end
			sn.Log.info("Wrote " .. out)
		end
	end)
	if not ok then
		sn.Log.error(tostring(err))
	end
	sn.Event.quit()
end

return {}
