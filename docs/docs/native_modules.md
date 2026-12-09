# ネイティブ Lua モジュール

Sinen は実行中の Luau VM にネイティブモジュールを読み込み、モジュールの登録関数へ `lua_State*` を渡せます。Windows では DLL、Android では共有ライブラリ（`.so`）を使用します。

ネイティブモジュールはプロセス内で任意のコードを実行できます。信頼できるモジュールだけをロードしてください。

## C API

C++ の関数やクラスを簡潔に登録するには、ヘッダーオンリーの [C++ / Luau バインディング](luau_bind.md) を使用できます。

モジュールは `script/sinen_lua_module.h` と Luau の `lua.h` をインクルードし、C ABI で API バージョンと登録関数をエクスポートします。Luau の API シンボル自体は C++ linkage なので、ソースは C++ としてコンパイルしてください。

```cpp
#include <lua.h>
#include <script/sinen_lua_module.h>

static int hello(lua_State *L) {
  lua_pushstring(L, "hello from native code");
  return 1;
}

SINEN_LUA_MODULE_EXPORT uint32_t sinen_lua_module_get_api_version(void) {
  return SINEN_LUA_MODULE_API_VERSION;
}

SINEN_LUA_MODULE_EXPORT int sinen_lua_module_open(lua_State *L) {
  lua_newtable(L);
  lua_pushcfunction(L, hello, "my_native_module.hello");
  lua_setfield(L, -2, "hello");
  lua_setfield(L, LUA_REGISTRYINDEX,
               SINEN_LUA_PLUGIN_REGISTRY_PREFIX "my_native_module");
  return 0;
}
```

`sinen_lua_module_open` は保護された Lua C 関数として呼ばれます。登録が成功した場合は `0` を返してください。登録に失敗した場合は `luaL_error` を使用できます。任意の `sinen_lua_module_close(lua_State*)` をエクスポートすると、VM の終了前に呼ばれます。

関数やクラスは Luau C API を使って登録してください。モジュールはロード後から Luau VM が完全に閉じるまでアンロードされないため、登録した C 関数と `__gc` メタメソッドはその期間中有効です。

## ビルド

Sinen と同じ CMake ビルド内では、用意されたヘルパーを使えます。

```cmake
sinen_add_lua_module(my_native_module my_native_module.cpp)
```

Windows では `my_native_module.dll` が生成され、同じ Luau リビジョンへリンクされます。

モジュールと Sinen 本体は、同じソースツリーの Luau ヘッダー・ライブラリ、および互換性のあるコンパイラ設定でビルドしてください。

## Luau からロード

```luau
local sn = require("@sinen")
local ok, err = sn.Script.loadPlugin("my_native_module")
if not ok then
  error(err)
end

local nativeModule = require("@sinen/plugin/my_native_module")
print(nativeModule.hello())
```

拡張子を省略すると、Windows では `.dll`、Android では `.so` など、プラットフォームの拡張子が自動で補われます。プラグイン名にはディレクトリ区切りや絶対パスを指定できません。Windows ではカレントディレクトリを先に検索し、DLL が見つからなければ `sinen.exe` と同じディレクトリを検索します。Android では `loadPlugin("shader_compiler")` が APK 内の `libshader_compiler.so` をアプリのリンカー名前空間からロードします。それ以外の環境ではプロセスのカレントディレクトリ直下からロードされます。プラグインのモジュールテーブルは `SINEN_LUA_PLUGIN_REGISTRY_PREFIX` と同じプラグイン名を組み合わせたキーへ登録してください。ロード後は `require("@sinen/plugin/<プラグイン名>")` で取得できます。

C++ からは `sinen::Script::load_plugin(name)` を使用できます。失敗理由は `sinen::Script::getPluginError()` で取得できます。同じプラグインを再度指定した場合は既にロード済みとして成功します。従来の `loadNativeModule` は互換エイリアスとして残り、同じ検索規則が適用されます。

## nativefs

`SINEN_PLUGIN_NATIVEFS=ON` で構成すると、サンドボックス外の絶対パスを読み取れる `nativefs` プラグインをビルドします。このオプションはデフォルトで `OFF` です。生成されたプラグインを上記の検索先に置いてロードすると、`require("@sinen/plugin/nativefs")` から `read`、`readText`、`exists`、`enumerateDirectory`、`getCurrentDirectory`、`getAbsolutePath` を利用できます。

```luau
local sn = require("@sinen")
local ok, err = sn.Script.loadPlugin("nativefs")
if not ok then
  error(err)
end

local nativefs = require("@sinen/plugin/nativefs")
local text, readError = nativefs.readText("C:/data/example.txt")
if not text then
  error(readError)
end
```

`nativefs` は意図的に通常の `sn.Filesystem` のサンドボックスを迂回します。信頼できるスクリプトからだけロードしてください。

## ocean

スクリプトが有効な構成では `SINEN_PLUGIN_OCEAN` は標準で `ON` です。
`sn.Script.loadPlugin("ocean")` でロードし、`require("@sinen/plugin/ocean")` で取得します。
Phillips / JONSWAP の FFT 風浪と独立したうねり、水平変位、法線、白波マスク、再利用可能なメッシュバッファを生成します。
詳細は [Ocean の API とサンプル](https://github.com/astomih/sinen/blob/main/plugins/ocean/README.md) を参照してください。

## shader_compiler

`--sinen_shader_compiler=y` で構成すると、Slang と ShaderCompiler 実装を含む `shader_compiler` プラグインをビルドします。デフォルトで有効です。Slang はSinen本体にはリンクされません。

```luau
local sn = require("@sinen")
local ok, err = sn.Script.loadPlugin("shader_compiler")
if not ok then
  error(err)
end

local ShaderCompiler = require("@sinen/plugin/shader_compiler")
local compiled = ShaderCompiler.compile(
  "shader.slang",
  sn.ShaderStage.Fragment,
  sn.ShaderFormat.SPIRV
)
```

返される `code` は SPIR-V のバイナリ文字列です。`sn.Shader.fromSpirv(code, stage)` で読み込むか、`sn.Filesystem.writeText` で `.spv` ファイルに保存できます。保存したファイルは `sn.Shader.new(path, stage)` で読み込めます。`sn.Shader.compileAndLoad` を使う場合も、先にプラグインをロードしてください。
