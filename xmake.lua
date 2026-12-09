set_project("sinen")
set_version("0.0.5")
add_rules("mode.debug", "mode.release")
set_languages("cxx23")

local root = os.projectdir()
local output = path.absolute(get_config("builddir") or "build/xmake", root)
local vendor = path.join(output, "vendor/upstream")
local generated = path.join(output, "generated")
local android = is_plat("android")
local windows = is_plat("windows")
local mode = get_config("mode") or "release"
local debug = mode == "debug"

option("sinen_shader_compiler")
set_default(true)
option_end()
option("sinen_profiler")
set_default(true)
option_end()
option("sinen_cpp_tests")
set_default(not android)
option_end()
option("sinen_nativefs")
set_default(false)
option_end()

local slang = has_config("sinen_shader_compiler")

option("sinen_slang_generators")
set_default("")
set_showmenu(true)
set_description("Host Slang generator directory for Android")
option_end()

local function dependency(name, shared)
	target(name)
	set_kind(android and shared and "shared" or "static")
	set_default(false)
	set_targetdir("$(builddir)/vendor/native")
	if windows then
		set_runtimes(is_mode("debug") and "MDd" or "MD")
		add_defines("_CRT_SECURE_NO_WARNINGS", "_DISABLE_CONSTEXPR_MUTEX_CONSTRUCTOR")
	elseif android then
		add_cxflags("-fPIC", { force = true })
	end
end

for _, name in ipairs({ "box2d", "box3d" }) do
	dependency(name, true)
	set_languages("c17")
	add_files("libs/" .. name .. "/src/*.c")
	add_includedirs("libs/" .. name .. "/include", "libs/" .. name .. "/src")
	if not windows then
		add_defines("_POSIX_C_SOURCE=200809L")
	end
	if is_mode("debug") then
		add_defines(name == "box2d" and "B2_ENABLE_ASSERT" or "B3_ENABLE_ASSERT")
	end
	target_end()
end

-- KTX reader and the Basis Universal transcoder used by the texture loader.
dependency("ktx_read", true)
set_languages("c11", "cxx17")
local ktx = "libs/ktx-software/"
local basis = ktx .. "external/basis_universal/"
add_includedirs(
	ktx .. "lib/include", ktx .. "external", ktx .. "external/dfdutils",
	ktx .. "utils", ktx .. "other_include", basis, basis .. "zstd"
)
add_defines("LIBKTX", "KTX_FEATURE_KTX1", "KTX_FEATURE_KTX2", "KHRONOS_STATIC", "BASISU_NO_ITERATOR_DEBUG_LEVEL")
add_files(
	ktx .. "lib/src/*.c", ktx .. "lib/src/*.cpp", ktx .. "external/dfdutils/*.c",
	basis .. "transcoder/basisu_transcoder.cpp", basis .. "zstd/zstddeclib.c"
)
target_end()

dependency("msdfgen-core", true)
add_files("libs/msdfgen/core/*.cpp")
add_includedirs("libs/msdfgen")
add_defines("MSDFGEN_USE_CPP11", "MSDFGEN_PUBLIC=")
target_end()

dependency("meshoptimizer", false)
add_files("libs/meshoptimizer/src/*.cpp")
target_end()

dependency("cppdap", true)
add_includedirs("libs/cppdap/include", "libs/cppdap/third_party/json/single_include")
add_files("libs/cppdap/src/*.cpp")
add_defines("CPPDAP_JSON_NLOHMANN=1")
target_end()

dependency("sinen_vendor_luau", false)
local luau_modules = { "Ast", "Bytecode", "CodeGen", "Common", "Compiler", "Config", "Require", "VM" }
for _, name in ipairs(luau_modules) do
	add_files("libs/luau/" .. name .. "/src/*.cpp")
	add_includedirs("libs/luau/" .. name .. "/include")
end
add_includedirs(
	"libs/luau/VM/src",
	"libs/luau-debugger/debugger/include",
	"libs/luau-debugger/debugger/src",
	"libs/cppdap/include",
	"libs/cppdap/src",
	"libs/cppdap/third_party/json/single_include"
)
add_files("libs/luau-debugger/debugger/src/**.cpp")
add_deps("cppdap")
target_end()

if has_config("sinen_profiler") then
	dependency("TracyClient", true)
	add_files("libs/tracy/public/TracyClient.cpp")
	add_defines("TRACY_ENABLE", "TRACY_ON_DEMAND", "TRACY_ONLY_LOCALHOST")
	target_end()
end

if has_config("sinen_cpp_tests") then
	dependency("sinen_vendor_gtest", false)
	local gtest = "tests/cpp/googletest/googletest"
	add_files(gtest .. "/src/gtest-all.cc")
	add_includedirs(gtest, gtest .. "/include")
	target_end()
end

-- Build the pinned upstream projects that provide their own CMake build.
-- Each project gets its own build tree; there is no Sinen CMake project here.
target("sinen_vendor")
set_kind("phony")
set_default(false)
set_targetdir(vendor)
set_policy("build.fence", true)
set_values("sinen.slang", slang)
on_build(function(target)
	local config = import("core.project.config", { anonymous = true })
	local option = import("core.base.option", { anonymous = true })
	local find_tool = import("lib.detect.find_tool", { anonymous = true })

	local function copy_if_changed(source, destination)
		if not os.isfile(destination) or os.mtime(source) > os.mtime(destination) then
			os.cp(source, destination)
		end
	end

	local root = os.projectdir()
	local vendor = target:targetdir()
	local windows = target:is_plat("windows")
	local android = target:is_plat("android")
	local mode = config.mode() == "debug" and "Debug" or "Release"
	local toolchain = target:toolchain(windows and "msvc" or "ndk")
	local envs = toolchain and table.copy(toolchain:runenvs()) or {}
	local cmake = assert(find_tool("cmake"), "CMake is required to build SDL and Slang").program
	local jobs = tostring(option.get("jobs") or os.default_njob())
	local common = {
		"-G",
		"Ninja",
		"-DCMAKE_BUILD_TYPE=" .. mode,
		"-DBUILD_SHARED_LIBS=" .. (android and "ON" or "OFF"),
		"-DCMAKE_POLICY_VERSION_MINIMUM=3.5",
		"-DCMAKE_POSITION_INDEPENDENT_CODE=ON",
	}
	if windows then
		envs.VSLANG = "1033"
	elseif android then
		local ndk = config.get("ndk") or os.getenv("ANDROID_NDK_ROOT") or os.getenv("ANDROID_NDK_HOME")
		assert(ndk, "Use --ndk or set ANDROID_NDK_ROOT")
		table.join2(common, {
			"-DCMAKE_TOOLCHAIN_FILE=" .. path.join(ndk, "build/cmake/android.toolchain.cmake"),
			"-DANDROID_ABI=" .. target:arch(),
			"-DANDROID_PLATFORM=android-" .. (config.get("ndk_sdkver") or "28"),
			"-DANDROID_STL=c++_static",
		})
	end

	local function build(name, source, options, ...)
		local dir = path.join(vendor, name)
		local args = table.join({ "-S", path.join(root, source), "-B", dir }, common)
		for _, key in ipairs(table.orderkeys(options)) do
			table.insert(args, "-D" .. key .. "=" .. options[key])
		end
		local stamp = path.join(dir, "xmake-configure.txt")
		local signature = table.concat(args, "\n")
		if not os.isfile(path.join(dir, "build.ninja")) or not os.isfile(stamp) or io.readfile(stamp) ~= signature then
			cprint("${bright}configuring %s", name)
			os.vrunv(cmake, args, { envs = envs })
			io.writefile(stamp, signature)
		end
		local targets = { ... }
		if #targets > 0 then
			os.vrunv(cmake, table.join({ "--build", dir, "--parallel", jobs, "--target" }, targets), { envs = envs })
		end
		return dir
	end

	local libdir = path.join(vendor, "link")
	os.mkdir(libdir)
	local function stage(dir, pattern, name)
		local files = os.files(path.join(dir, pattern))
		assert(#files == 1, "Expected one upstream artifact matching %s in %s, found %d", pattern, dir, #files)
		local filename = windows and (name .. ".lib") or ("lib" .. name .. (android and ".so" or ".a"))
		copy_if_changed(files[1], path.join(libdir, filename))
	end
	local sdl = build("sdl-vulkan", "libs/SDL", {
		SDL_STATIC = android and "OFF" or "ON",
		SDL_SHARED = android and "ON" or "OFF",
		SDL_GPU = "OFF",
		SDL_RENDER = "OFF",
		SDL_VULKAN = "ON",
		SDL_TEST_LIBRARY = "OFF",
		SDL_TESTS = "OFF",
		SDL_EXAMPLES = "OFF",
		SDL_INSTALL = "OFF",
	}, android and "SDL3-shared" or "SDL3-static")
	stage(sdl, windows and "SDL3-static.lib" or android and "libSDL3.so" or "libSDL3.a", "SDL3")

	if target:values("sinen.slang") then
		local options = {
			SLANG_LIB_TYPE = "SHARED",
			SLANG_ENABLE_SLANG_GLSLANG = "OFF",
			SLANG_SLANG_LLVM_FLAVOR = "DISABLE",
			LZ4_BUILD_CLI = "OFF",
			SLANG_RHI_ENABLE = "OFF",
			SLANG_ENABLE_SLANG_RHI = "OFF",
			SLANG_ENABLE_SLANG_PROXY = "OFF",
			SLANG_EXCLUDE_DAWN = "ON",
			SLANG_EXCLUDE_TINT = "ON",
			SLANG_EMBED_CORE_MODULE = android and "OFF" or "ON",
			SLANG_EMBED_CORE_MODULE_SOURCE = android and "ON" or "OFF",
		}
		local disabled = { "GFX", "SLANGD", "SLANGC", "SLANGI", "TESTS", "EXAMPLES", "REPLAYER", "DXIL" }
		if android then
			table.join2(disabled, { "CUDA", "OPTIX", "NVAPI", "SLANGRT", "XLIB", "AFTERMATH" })
			options.SLANG_ENABLE_PREBUILT_BINARIES = "OFF"
		end
		for _, feature in ipairs(disabled) do
			options["SLANG_ENABLE_" .. feature] = "OFF"
		end
		if windows then
			options.CMAKE_C_FLAGS = "/utf-8"
		end
		local generators = config.get("sinen_slang_generators")
		if not generators or #generators == 0 then
			generators = os.getenv("SINEN_SLANG_GENERATORS_PATH")
		end
		if android and generators and #generators > 0 then
			options.SLANG_GENERATORS_PATH = path.absolute(generators, root)
		end
		local dir = build("slang", "plugins/shader_compiler/libs/slang", options, "slang")
		if windows then
			stage(dir, mode .. "/lib/slang-compiler*.lib", "slang-compiler")
			local dll = assert(os.files(path.join(dir, mode, "bin/slang-compiler*.dll"))[1], "No Slang compiler DLL")
			copy_if_changed(dll, path.join(path.directory(vendor), path.filename(dll)))
		else
			stage(dir, mode .. "/lib/libslang-compiler.so", "slang-compiler")
			stage(dir, "external/miniz/libminiz.so", "miniz")
		end
	end
end)
target_end()

-- Generate the license report from the pinned sources.
target("sinen_licenses")
set_kind("phony")
set_default(false)
set_policy("build.fence", true)
set_targetdir(generated)
on_build(function(target)
	local entries = {
		{ "Sinen", "https://github.com/astomih/sinen", "LICENSE.md", 0, "" },
		{ "SDL", "https://github.com/libsdl-org/SDL", "libs/SDL/LICENSE.txt", 0, "" },
		{ "cgltf", "https://github.com/jkuhlmann/cgltf", "libs/cgltf/LICENSE", 0, "" },
		{ "ufbx", "https://github.com/ufbx/ufbx", "libs/ufbx/LICENSE", 0, "" },
		{ "VRM.h", "https://github.com/infosia/VRM.h", "libs/vrm/LICENSE", 0, "" },
		{ "JSON for Modern C++", "https://github.com/nlohmann/json", "libs/vrm/nlohmann/LICENSE.MIT", 0, "" },
		{ "Box2D", "https://github.com/erincatto/box2d", "libs/box2d/LICENSE", 0, "" },
		{ "Box3D", "https://github.com/erincatto/box3d", "libs/box3d/LICENSE", 0, "" },
		{ "cppdap", "https://github.com/sssooonnnggg/cppdap", "libs/cppdap/LICENSE", 0, "" },
		{ "KTX-Software", "https://github.com/KhronosGroup/KTX-Software", "libs/ktx-software/LICENSE.md", 0, "" },
		{ "KTX-Software (Apache 2.0)", "https://github.com/KhronosGroup/KTX-Software", "libs/ktx-software/LICENSES/Apache-2.0.txt", 0, "" },
		{ "Luau", "https://github.com/luau-lang/luau", "libs/luau/LICENSE.txt", 0, "" },
		{
			"Luau Debugger",
			"https://github.com/sssooonnnggg/luau-debugger",
			"",
			0,
			"No license file is distributed in the pinned source revision.",
		},
		{ "meshoptimizer", "https://github.com/zeux/meshoptimizer", "libs/meshoptimizer/LICENSE.md", 0, "" },
		{ "miniaudio", "https://github.com/mackron/miniaudio", "libs/miniaudio/LICENSE", 0, "" },
		{ "OpenH264", "https://github.com/cisco/openh264", "libs/openh264/LICENSE", 0, "" },
		{ "minimp4", "https://github.com/lieff/minimp4", "libs/minimp4/LICENSE", 0, "" },
		{ "msdfgen", "https://github.com/Chlumsky/msdfgen", "libs/msdfgen/LICENSE.txt", 0, "" },
		{ "RapidJSON", "https://github.com/Tencent/rapidjson", "libs/rapidjson/license.txt", 0, "" },
		{
			"RenderDoc API",
			"https://github.com/baldurk/renderdoc",
			"libs/renderdoc/renderdoc_app.h",
			23,
			"MIT license for the in-application API header.",
		},
		{ "Slang", "https://github.com/shader-slang/slang", "plugins/shader_compiler/libs/slang/LICENSE", 0, "" },
		{ "SPIRV-Reflect", "https://github.com/KhronosGroup/SPIRV-Reflect", "libs/spirv-reflect/LICENSE", 0, "" },
		{ "stb", "https://github.com/nothings/stb", "libs/stb/LICENSE", 0, "" },
		{ "TinyEXR", "https://github.com/syoyo/tinyexr", "libs/tinyexr/LICENSE", 0, "" },
		{ "TLSF", "https://github.com/mattconte/tlsf", "libs/tlsf/LICENSE", 0, "" },
		{ "Tracy", "https://github.com/wolfpld/tracy", "libs/tracy/LICENSE", 0, "" },
		{ "volk", "https://github.com/zeux/volk", "libs/volk/LICENSE.md", 0, "" },
		{
			"Vulkan Memory Allocator",
			"https://github.com/GPUOpen-LibrariesAndSDKs/VulkanMemoryAllocator",
			"libs/VulkanMemoryAllocator/LICENSE.txt",
			0,
			"",
		},
		{ "HIDAPI", "https://github.com/libsdl-org/SDL", "libs/SDL/src/hidapi/LICENSE-bsd.txt", 0, "" },
		{ "yuv2rgb", "https://github.com/libsdl-org/SDL", "libs/SDL/src/video/yuv2rgb/LICENSE", 0, "" },
		{ "Lua (Luau)", "https://github.com/luau-lang/luau", "libs/luau/lua_LICENSE.txt", 0, "" },
		{ "JSON for Modern C++ (cppdap)", "https://github.com/nlohmann/json", "libs/cppdap/third_party/json/LICENSE.MIT", 0, "" },
		{ "Basis Universal", "https://github.com/BinomialLLC/basis_universal", "libs/ktx-software/external/basis_universal/LICENSE", 0, "" },
		{ "Basis Universal NOTICE", "https://github.com/BinomialLLC/basis_universal", "libs/ktx-software/external/basis_universal/NOTICE", 0, "" },
		{ "Zstandard", "https://github.com/facebook/zstd", "libs/ktx-software/external/basis_universal/zstd/LICENSE", 0, "" },
		{ "miniz (TinyEXR)", "https://github.com/richgel999/miniz", "libs/tinyexr/deps/miniz/LICENSE", 0, "" },
		{ "libbacktrace (Tracy)", "https://github.com/ianlancetaylor/libbacktrace", "libs/tracy/public/libbacktrace/LICENSE", 0, "" },
		{ "Slang (Apache 2.0)", "https://github.com/shader-slang/slang", "plugins/shader_compiler/libs/slang/LICENSES/Apache-2.0.txt", 0, "" },
		{ "cmark-gfm", "https://github.com/swiftlang/swift-cmark", "plugins/shader_compiler/libs/slang/external/cmark/COPYING", 0, "" },
		{ "fast_float", "https://github.com/fastfloat/fast_float", "plugins/shader_compiler/libs/slang/external/fast_float/LICENSE-MIT", 0, "" },
		{ "Lua (Slang)", "https://github.com/lua/lua", "plugins/shader_compiler/libs/slang/external/lua/LICENSE", 0, "" },
		{ "LZ4", "https://github.com/lz4/lz4", "plugins/shader_compiler/libs/slang/external/lz4/lib/LICENSE", 0, "" },
		{ "miniz (Slang)", "https://github.com/richgel999/miniz", "plugins/shader_compiler/libs/slang/external/miniz/LICENSE", 0, "" },
		{ "SPIRV-Headers", "https://github.com/KhronosGroup/SPIRV-Headers", "plugins/shader_compiler/libs/slang/external/spirv-headers/LICENSE", 0, "" },
		{ "unordered_dense", "https://github.com/martinus/unordered_dense", "plugins/shader_compiler/libs/slang/external/unordered_dense/LICENSE", 0, "" },
	}

	local output = path.join(target:targetdir(), "licenses_data.hpp")
	local root = os.projectdir()
	local lines = {}
	local max_chunks = 1
	for _, entry in ipairs(entries) do
		local name, url, file, max_lines, note = table.unpack(entry)
		local input = path.join(root, file)
		local license = ""
		if file ~= "" then
			assert(os.isfile(input), "Missing license file: %s", file)
			license = io.readfile(input, { encoding = "binary" })
			if max_lines > 0 then
				local excerpt = {}
				for line in license:gmatch("[^\r\n]+") do
					table.insert(excerpt, line)
					if #excerpt == max_lines then
						break
					end
				end
				license = table.concat(excerpt, "\n") .. "\n"
			end
		end
		local hex = license:gsub(".", function(char)
			return string.format("%02x", char:byte())
		end)
		local chunks = {}
		for offset = 1, #hex, 8000 do
			table.insert(chunks, string.format("%q", hex:sub(offset, offset + 7999)))
		end
		max_chunks = math.max(max_chunks, #chunks)
		table.insert(
			lines,
			string.format("    {%q, %q, %q, %q, {%s}},", name, url, file, note, table.concat(chunks, ", "))
		)
	end
	local content = [[#pragma once

#include <array>
#include <string_view>

namespace sinen::license_data {
struct EmbeddedLicense {
  std::string_view name;
  std::string_view url;
  std::string_view source;
  std::string_view note;
  std::array<std::string_view, ]] .. max_chunks .. [[> textHexChunks;
};

inline constexpr EmbeddedLicense entries[] = {
]] .. table.concat(lines, "\n") .. "\n};\n} // namespace sinen::license_data\n"
	if not os.isfile(output) or io.readfile(output) ~= content then
		os.mkdir(path.directory(output))
		io.writefile(output, content)
	end
end)
target_end()

local function vendor_includes()
	add_includedirs(
		"libs/SDL/include",
		"libs/rapidjson/include",
		"libs/tlsf",
		"libs/tinyexr",
		"libs/tinyexr/deps/miniz",
		"libs/miniaudio",
		"libs/stb",
		"libs/minimp4",
		"libs/volk",
		"libs/VulkanMemoryAllocator/include",
		"libs/renderdoc",
		"libs/box2d/include",
		"libs/box3d/include",
		"libs/meshoptimizer/src",
		"libs/openh264/codec/api",
		"libs/msdfgen",
		"libs/msdfgen/core",
		"libs/ktx-software/lib/include",
		"libs/ktx-software/external/dfdutils",
		"libs/cppdap/include",
		"libs/luau/VM/include",
		"libs/luau/Compiler/include",
		"libs/luau/Ast/include",
		"libs/luau/CodeGen/include",
		"libs/luau/Config/include",
		"libs/luau/Require/include",
		"libs/luau/Common/include",
		"libs/luau-debugger/debugger/include",
		"libs/tracy/public",
		"plugins/ocean/include",
		"plugins/shader_compiler/include",
		"plugins/nativefs/include",
		"tests/cpp/googletest/googletest/include",
		generated,
		path.join(vendor, "sdl-vulkan/include-revision")
	)
	if slang then
		add_includedirs("plugins/shader_compiler/libs/slang/include")
	end
end

local function common()
	add_deps("sinen_vendor", { inherit = false })
	set_targetdir(output)
	set_objectdir(path.join(output, ".objs"))
	add_includedirs("include", "include/sinen", "src")
	vendor_includes()
	local vulkan_sdk = os.getenv("VULKAN_SDK")
	if vulkan_sdk then
		add_includedirs(path.join(vulkan_sdk, "Include"))
	end
	add_defines(
		"SINEN_MODULE_CORE",
		"SINEN_MODULE_MATH",
		"SINEN_MODULE_PLATFORM",
		"SINEN_MODULE_AUDIO",
		"SINEN_MODULE_GPU",
		"SINEN_MODULE_GRAPHICS",
		"SINEN_MODULE_RENDERER",
		"SINEN_MODULE_PHYSICS",
		"SINEN_MODULE_SCRIPT"
	)
	add_defines(
		"MSDFGEN_PUBLIC=",
		"MSDFGEN_USE_CPP11",
		"KHRONOS_STATIC",
		"KTX_FEATURE_KTX1",
		"KTX_FEATURE_KTX2",
		"BASISU_NO_ITERATOR_DEBUG_LEVEL"
	)
	if has_config("sinen_profiler") then
		add_defines("SINEN_MODULE_PROFILER")
	end
	if android then
		add_cxflags("-fPIC", { force = true })
	elseif windows then
		add_cxflags("/bigobj", { force = true })
		set_runtimes(debug and "MDd" or "MD")
	end
end

local modules = { "core", "math", "platform", "audio", "gpu", "graphics", "renderer", "physics", "script" }
target("sinen_openh264")
set_kind("static")
common()
add_files(
	"libs/openh264/codec/common/src/*.cpp",
	"libs/openh264/codec/encoder/core/src/*.cpp",
	"libs/openh264/codec/encoder/plus/src/*.cpp",
	"libs/openh264/codec/processing/src/**.cpp"
)
add_includedirs(
	"libs/openh264/codec/api",
	"libs/openh264/codec/api/wels",
	"libs/openh264/codec/common/inc",
	"libs/openh264/codec/encoder/core/inc",
	"libs/openh264/codec/encoder/plus/inc",
	"libs/openh264/codec/processing/interface",
	"libs/openh264/codec/processing/src/common"
)
target_end()
for _, name in ipairs(modules) do
	target("sinen_" .. name)
	set_kind("static")
	common()
	add_files("src/" .. name .. "/**.cpp")
	if name == "core" then
		add_deps("sinen_licenses", { inherit = false })
		add_files("libs/tlsf/tlsf.c")
	elseif name == "platform" then
		add_files("libs/tinyexr/deps/miniz/miniz.c")
	elseif name == "gpu" then
		add_includedirs("libs/spirv-reflect")
		add_files("libs/spirv-reflect/spirv_reflect.c")
	elseif name == "script" then
		add_defines("SINEN_LUAU_CODEGEN")
	end
	if name == "graphics" then
		add_deps("sinen_openh264")
		add_includedirs("libs/cgltf", "libs/ufbx", "libs/vrm")
	end
	target_end()
end

local function link_vendor()
	local links = { "SDL3" }
	if slang then
		table.insert(links, "slang-compiler")
		if android then
			table.insert(links, "miniz")
		end
	end
	for _, lib in ipairs(links) do
		local filename = windows and (lib .. ".lib") or ("lib" .. lib .. (android and ".so" or ".a"))
		add_links(path.join(vendor, "link", filename))
	end
	add_deps("ktx_read", "box2d", "box3d", "msdfgen-core", "meshoptimizer", "sinen_vendor_luau")
	if has_config("sinen_profiler") then
		add_deps("TracyClient")
	end
	if windows then
		add_syslinks(
			"kernel32",
			"user32",
			"gdi32",
			"winmm",
			"imm32",
			"ole32",
			"oleaut32",
			"version",
			"uuid",
			"advapi32",
			"setupapi",
			"shell32",
			"dinput8",
			"ws2_32",
			"winspool",
			"comdlg32"
		)
	elseif android then
		add_syslinks("dl")
	else
		add_syslinks("dl", "pthread")
	end
end

target("sinen")
set_kind(android and "shared" or "binary")
common()
add_files("src/main.cpp", "src/debug_overlay.cpp")
if not android then
	add_tests("headless", {runargs = {"--headless"}, rundir = path.join(root, "tests/headless"), timeout = 10000})
end
if windows then
	add_files("docs/docs/icon/icon.rc")
	add_ldflags("/SUBSYSTEM:WINDOWS", { force = true })
elseif android then
	add_syslinks("android")
end
for _, name in ipairs(modules) do
	add_deps("sinen_" .. name)
end
link_vendor()
target_end()

local function lua_module(name, files)
	target(name)
	set_kind("shared")
	common()
	set_filename(
		(android and "lib" or "")
			.. name:gsub("^sinen_plugin_", "")
			.. (windows and ".dll" or ".so")
	)
	add_files(table.unpack(files))
	if name == "sinen_plugin_ocean" then
		add_deps("sinen_ocean")
	end
	link_vendor()
	target_end()
end

target("sinen_ocean")
set_kind("static")
common()
add_files("plugins/ocean/source/ocean.cpp")
target_end()
lua_module("sinen_plugin_ocean", { "plugins/ocean/source/plugin.cpp" })
if not android then
	lua_module(
		"sinen_plugin_luau_to_cpp",
		{ "plugins/luau_to_cpp/source/plugin.cpp", "plugins/luau_to_cpp/source/converter.cpp" }
	)
	target("sinen_luau_to_cpp")
	set_kind("binary")
	common()
	add_files("plugins/luau_to_cpp/source/cli.cpp", "plugins/luau_to_cpp/source/converter.cpp")
	link_vendor()
	target_end()
end

target("sinen_plugin_fps_collision")
set_kind("shared")
common()
set_filename(windows and "fps_collision.dll" or "fps_collision.so")
add_files("game/fps/plugin/plugin.cpp")
add_includedirs(path.join(output, "game/fps/plugin"))
add_deps("sinen_core")
link_vendor()
after_build(function(target)
	os.cp(target:targetfile(), path.join(root, "game/fps"))
end)
target_end()

if has_config("sinen_nativefs") then
	lua_module("sinen_plugin_nativefs", { "plugins/nativefs/source/nativefs.cpp" })
end
if slang then
	lua_module("sinen_plugin_shader_compiler", {
		"plugins/shader_compiler/source/plugin.cpp",
		"plugins/shader_compiler/source/shader_compiler.cpp",
	})
	target("sinen_plugin_shader_compiler")
	add_defines("SINEN_SHADER_COMPILER_PLUGIN_BUILD")
end

if has_config("sinen_cpp_tests") then
	if windows then
		lua_module("sinen_test_native_module", { "tests/cpp/native_module_fixture.cpp" })
		lua_module("sinen_test_failing_native_module", { "tests/cpp/native_module_failure_fixture.cpp" })
		lua_module("sinen_test_shared_binding_consumer", { "tests/cpp/shared_binding_consumer_fixture.cpp" })
		target("sinen_test_renderdoc")
		set_kind("shared")
		common()
		add_files("tests/cpp/renderdoc_fixture.cpp")
		target_end()
	end
	local function test_target(name, files, deps)
		target(name)
		set_kind("binary")
		set_default(false)
		common()
		add_files(table.unpack(files))
		add_files("tests/cpp/xmake_test_main.cpp")
		add_deps("sinen_vendor_gtest")
		for _, dep in ipairs(deps) do
			add_deps(dep)
		end
		link_vendor()
		if name == "sinen_spirv_shader_tests" then
			add_defines('SINEN_TEST_SOURCE_DIR="' .. root:gsub("\\", "/") .. '"')
		elseif name == "sinen_renderdoc_tests" then
			add_defines(
				'SINEN_TEST_RENDERDOC_PATH="' .. path.join(output, "sinen_test_renderdoc.dll"):gsub("\\", "/") .. '"'
			)
		elseif name == "sinen_ocean_render_tests" then
			add_defines(
				'SINEN_TEST_OCEAN_SOURCE="'
					.. path.join(root, "examples/graphics/ocean/ocean.slang"):gsub("\\", "/")
					.. '"'
			)
		elseif name == "sinen_engine_binding_tests" and windows then
			add_defines('SINEN_TEST_FPS_DIR="' .. path.join(root, "game/fps"):gsub("\\", "/") .. '"')
			add_deps("sinen_plugin_fps_collision")
		elseif name == "sinen_luau_binding_tests" and windows then
			add_defines(
				'SINEN_TEST_NATIVE_MODULE_PATH="'
					.. path.join(output, "sinen_test_native_module.dll"):gsub("\\", "/")
					.. '"',
				'SINEN_TEST_FAILING_NATIVE_MODULE_PATH="'
					.. path.join(output, "sinen_test_failing_native_module.dll"):gsub("\\", "/")
					.. '"',
				'SINEN_TEST_OCEAN_PATH="' .. path.join(output, "ocean.dll"):gsub("\\", "/") .. '"',
				'SINEN_TEST_LUAU_TO_CPP_DIR="' .. output:gsub("\\", "/") .. '"',
				'SINEN_TEST_FPS_DIR="' .. path.join(root, "game/fps"):gsub("\\", "/") .. '"'
			)
			add_defines('SINEN_TEST_SHARED_BINDING_CONSUMER_PATH="'
				.. path.join(output, "sinen_test_shared_binding_consumer.dll"):gsub("\\", "/") .. '"')
			add_deps(
				"sinen_test_native_module",
				"sinen_test_shared_binding_consumer",
				"sinen_test_failing_native_module",
				"sinen_plugin_ocean",
				"sinen_plugin_fps_collision"
			)
			if slang then
				add_defines(
					'SINEN_TEST_SHADER_COMPILER_PLUGIN_PATH="'
						.. path.join(output, "shader_compiler.dll"):gsub("\\", "/")
						.. '"'
				)
				add_deps("sinen_plugin_shader_compiler")
			end
			if has_config("sinen_nativefs") then
				add_defines(
					'SINEN_TEST_NATIVEFS_PATH="' .. path.join(output, "nativefs.dll"):gsub("\\", "/") .. '"',
					'SINEN_TEST_SOURCE_DIR="' .. root:gsub("\\", "/") .. '"'
				)
				add_deps("sinen_plugin_nativefs")
			end
		end
		set_rundir(output)
		add_tests("default")
		target_end()
	end
	test_target("sinen_allocator_tests", { "tests/cpp/allocator_tests.cpp" }, { "sinen_core" })
	test_target("sinen_license_report_tests", { "tests/cpp/license_report_tests.cpp" }, { "sinen_core" })
	test_target("sinen_ocean_tests", { "tests/cpp/ocean_tests.cpp" }, { "sinen_ocean" })
	local gi_files = { "tests/cpp/global_illumination_tests.cpp" }
	if windows then
		table.insert(gi_files, "tests/cpp/realtime_gi_tests.cpp")
	end
	test_target("sinen_global_illumination_tests", gi_files, {
		"sinen_renderer",
		"sinen_script",
		"sinen_graphics",
		"sinen_gpu",
		"sinen_platform",
		"sinen_audio",
		"sinen_physics",
		"sinen_core",
		"sinen_math",
	})
	test_target("sinen_dds_decoder_tests", { "tests/cpp/dds_decoder_tests.cpp" }, {})
	target("sinen_test_h264_decoder")
	set_kind("static")
	common()
	add_files("libs/openh264/codec/decoder/core/src/*.cpp", "libs/openh264/codec/decoder/plus/src/*.cpp")
	add_includedirs(
		"libs/openh264/codec/api/wels",
		"libs/openh264/codec/common/inc",
		"libs/openh264/codec/decoder/core/inc",
		"libs/openh264/codec/decoder/plus/inc"
	)
	add_deps("sinen_openh264")
	target_end()
	test_target("sinen_video_tests", { "tests/cpp/video_tests.cpp" }, {
		"sinen_graphics",
		"sinen_gpu",
		"sinen_platform",
		"sinen_core",
		"sinen_math",
		"sinen_openh264",
		"sinen_test_h264_decoder",
	})
	test_target(
		"sinen_external_file_tests",
		{ "tests/cpp/external_file_tests.cpp" },
		{ "sinen_platform", "sinen_core", "sinen_math" }
	)
	test_target(
		"sinen_spirv_shader_tests",
		{ "tests/cpp/spirv_shader_tests.cpp" },
		{ "sinen_gpu", "sinen_core", "sinen_math" }
	)
	test_target("sinen_engine_binding_tests", { "tests/cpp/engine_binding_tests.cpp" }, {
		"sinen_script",
		"sinen_graphics",
		"sinen_gpu",
		"sinen_platform",
		"sinen_audio",
		"sinen_physics",
		"sinen_renderer",
		"sinen_core",
		"sinen_math",
	})
	local luau_files = {
		"tests/cpp/luau_binding_tests.cpp",
		"tests/cpp/luau_bind_library_tests.cpp",
		"src/script/require_alias.cpp",
		"src/script/bindings/vec2_lua.cpp",
	}
	if windows then
		table.insert(luau_files, "tests/cpp/native_module_tests.cpp")
		table.insert(luau_files, "src/script/native_module.cpp")
	end
	test_target("sinen_luau_binding_tests", luau_files, { "sinen_math", "sinen_core" })
	if windows then
		test_target(
			"sinen_renderdoc_tests",
			{ "tests/cpp/renderdoc_tests.cpp" },
			{ "sinen_gpu", "sinen_core", "sinen_math", "sinen_test_renderdoc" }
		)
		if slang then
			test_target("sinen_ocean_render_tests", { "tests/cpp/ocean_render_tests.cpp" }, {
				"sinen_script",
				"sinen_ocean",
				"sinen_graphics",
				"sinen_gpu",
				"sinen_platform",
				"sinen_audio",
				"sinen_physics",
				"sinen_renderer",
				"sinen_core",
				"sinen_math",
				"sinen_plugin_shader_compiler",
			})
		end
		test_target(
			"sinen_gamepad_tests",
			{ "tests/cpp/gamepad_tests.cpp" },
			{ "sinen_platform", "sinen_core", "sinen_math" }
		)
		test_target("sinen_text_cache_tests", { "tests/cpp/text_cache_tests.cpp" }, {
			"sinen_script",
			"sinen_graphics",
			"sinen_gpu",
			"sinen_platform",
			"sinen_audio",
			"sinen_physics",
			"sinen_renderer",
			"sinen_core",
			"sinen_math",
		})
	end
end

if android then
	target("sinen_android_package")
	set_kind("phony")
	add_deps("sinen")
	add_deps("ktx_read", "box2d", "box3d", "msdfgen-core", "cppdap")
	if slang then
		add_deps("sinen_plugin_shader_compiler")
	end
	if has_config("sinen_profiler") then
		add_deps("TracyClient")
	end
	on_build(function(target)
		local app = target:dep("sinen")
		local abi = target:arch()
		local destination = path.join(os.projectdir(), "build/android/app/src/main/jniLibs", abi)
		local upstream = path.join(app:targetdir(), "vendor/upstream/link")
		os.mkdir(destination)
		for _, name in ipairs({
			"sinen",
			"ktx_read",
			"box2d",
			"box3d",
			"msdfgen-core",
			"cppdap",
			"TracyClient",
			"sinen_plugin_shader_compiler",
		}) do
			local dep = target:dep(name)
			if dep then
				os.cp(dep:targetfile(), destination)
			end
		end
		os.cp(path.join(upstream, "libSDL3.so"), destination)
		if target:dep("sinen_plugin_shader_compiler") then
			for _, name in ipairs({ "slang-compiler", "miniz" }) do
				os.cp(path.join(upstream, "lib" .. name .. ".so"), destination)
			end
		end
	end)
	target_end()
end
