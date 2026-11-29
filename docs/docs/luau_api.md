# [Luau API](https://github.com/astomih/sinen/blob/main/api/sinen/init.luau)

`sn.RenderDoc` によるGPUフレームキャプチャの設定と使用方法は
[RenderDoc](renderdoc.md)を参照してください。

## 2D 座標

2D 描画は左上原点です。

- `(0, 0)` はウィンドウの左上
- x は右方向に増加
- y は下方向に増加
- `Rect.new(x, y, width, height)` の `x, y` は矩形の左上
- `Graphics.drawRect` / `Graphics.drawImage` は `Rect` の左上を基準に描画
- `Graphics.drawText` の `position` は描画される文字列の左上

中心や右下など別の基準点から矩形を作りたい場合は `Pivot` 付きの `Rect.new` を使います。

```luau
local rect = sn.Rect.new(sn.Pivot.Center, sn.Vec2.new(400, 300), sn.Vec2.new(120, 80))
sn.Graphics.drawRect(rect, sn.Color.new(1, 1, 1, 1))
```

新しい描画コードでは `Render2DPass` を明示的に作り、描画命令を pass に対して発行します。カメラを省略した場合はウィンドウ座標が使われます。pass は作成したフレーム内で `Graphics.endPass(pass)` に渡して終了してください。

```luau
local uiCamera = sn.Camera2D.new()
uiCamera:resize(sn.Vec2.new(1280, 720))

local pass = sn.Graphics.begin2DPass(uiCamera)
pass:drawText("HUD", style, transform)
sn.Graphics.endPass(pass)
```

## 3D Pass

3D 描画は明示的な `Render3DPass` で囲みます。カメラと描画先はpass、再利用可能なPipeline・Texture・Uniformの組は`Material`に属します。GPU command bufferの終了とフレームのsubmitは`Graphics`が管理します。

```luau
local camera = sn.Camera3D.new()
camera:lookat(sn.Vec3.new(1, 1, 3), sn.Vec3.new(0), sn.Vec3.new(0, 1, 0))

local pass = sn.Graphics.begin3DPass(camera)
pass:drawModel(model, transform)
sn.Graphics.endPass(pass)

sn.Graphics.drawText("HUD", font, sn.Vec2.new(20, 20))
```

## Material

カスタムPipelineとそのリソースは`Material`にまとめ、描画命令へ明示的に渡します。`GraphicsPipeline`は`build()`してからMaterialを作成してください。Materialの内容はdraw命令を発行した時点でcommand streamへ反映されるため、同じMaterialのUniformを更新しながら複数回描画できます。

```luau
pipeline:build()

local material = sn.Material.new(pipeline)
material:setTexture("normalMap", normalTexture)
material:setUniformBuffer("MaterialData", materialBuffer)

local pass = sn.Graphics.begin3DPass(camera)
pass:drawModel(model, transform, material)
sn.Graphics.endPass(pass)
```

Materialを省略すると組み込みPipelineとModelのBaseColor Textureが使われます。Pass上の`setGraphicsPipeline`、`setTexture`、`setUniformBuffer`は互換用として残されていますが、新しいコードではMaterialを使用してください。

## プロシージャル 3D モデル

`sn.MeshBuilder` は Luau から頂点・三角形・基本形状を組み立て、`Model` に変換できます。`vertex()` が返す頂点番号は Luau 側に合わせて 1 始まりです。

```luau
local builder = sn.MeshBuilder.new()
builder:addSphere(1.0, 16, 32, sn.Color.new(0.9, 0.4, 0.2, 1.0))

local model = builder:toModel()
local transform = sn.Transform.new()

local pass = sn.Graphics.begin3DPass(camera)
pass:drawModel(model, transform)
sn.Graphics.endPass(pass)
```

RenderTexture へ描画する場合は、第2引数に対象を渡します。

```luau
local pass = sn.Graphics.begin3DPass(camera, renderTexture)
pass:drawModel(model, transform)
sn.Graphics.endPass(pass)
```

`begin2D` / `begin3D` / `finish` と `beginRenderTarget` / `endRenderTarget` は既存コードとの互換性のため残されています。

## 外部ファイル

通常のアセットパスはプロジェクトまたはアーカイブ内に制限されています。プロジェクト外のファイルは、ユーザーがファイルダイアログで選択するか、ウィンドウへドロップした場合に限って `ExternalFile` として読み込めます。絶対パス自体はLuauへ公開されません。

```luau
sn.FileDialog.open(function(files: { sn.ExternalFile }, err: string?)
	if err then
		sn.Log.error(err)
		return
	end
	if files[1] then
		local texture = sn.Texture.new(files[1])
	end
end, {
	{ name = "Images", pattern = "png;jpg;jpeg;ktx2" },
})
```

ドラッグ＆ドロップは省略可能なグローバルコールバックで受け取ります。

```luau
function fileDropped(file: sn.ExternalFile)
	local model = sn.Model.new(file)
end
```

`ExternalFile` は `Texture.new`、`Model.new`、`Sound.new`、`Font.new` に直接渡せます。`read()` で読み取り専用の `Buffer` を取得することもできます。外部モデルを読み込む場合は、参照データを同梱した `.glb` や `.vrm` を使用してください。

`Model.new` はアセットパス、`ExternalFile`、`Buffer` から VRM 0.x / 1.0 を読み込めます。初期姿勢と埋め込みテクスチャを使い、glTF の PBR マテリアルで描画します。

VRM に骨格アニメーションを適用するには、VRM と同じノード名とローカル座標系に変換したアニメーションを GLB として用意し、`animationPath` にアセットパスを指定します。読み込み完了後に `playAnimation` で名前付きクリップを先頭から再生し、`update` にデルタ秒を渡してループを進めます。指定した名前が見つからない場合、`playAnimation` は `false` を返します。

```luau
local model = sn.Model.new("avatar.vrm", { animationPath = "avatar_animations.glb" })
local renderer = sn.PBRRenderer.new()
-- ready() で呼び出す
model:playAnimation("Idle_Loop")
-- update() で呼び出す
model:update(sn.Time.delta())
-- 3D パス内で呼び出す
renderer:drawModel(pass, model, transform)
```

## レイトレーシング対応確認

レイトレーシング機能を使う前に `sn.Raytracing.isDeviceSupported()` を確認してください。互換用に `sn.Raytracing.isSupported()` も同じ結果を返します。

```luau
if not sn.Raytracing.isDeviceSupported() then
	return
end
```

Ray query は別機能として `sn.Raytracing.isRayQuerySupported()` で確認します。対応していないデバイスで、確認用 API 以外の `sn.Raytracing` API を呼ぶと Lua エラーになります。

## シェーダーリソースバインディング

Sinen で Slang/HLSL シェーダーを書く場合、リソースの binding は backend のシェーダーフォーマットに合わせます。

### SPIR-V

頂点シェーダー:

- `set = 0`: サンプリングされたテクスチャ、続いてストレージテクスチャ、続いてストレージバッファ
- `set = 1`: 均一バッファ

フラグメントシェーダー:

- `set = 2`: サンプリングされたテクスチャ、続いてストレージテクスチャ、続いてストレージバッファ
- `set = 3`: 均一バッファ

Compute シェーダー:

- `set = 0`: ストレージバッファ
- `set = 1`: 均一バッファ

Ray tracing pipeline シェーダー:

- `set = 4`: アクセラレーション構造、続いてストレージバッファ
- `set = 5`: 均一バッファ

Graphics / compute シェーダー内の Ray query:

- `set = 6`: アクセラレーション構造

例:

```hlsl
[[vk::binding(0, 6)]]
RaytracingAccelerationStructure scene;

[[vk::binding(0, 0)]]
RWByteAddressBuffer outputPixels;
```

### DXBC / DXIL

頂点シェーダー:

- `t[n], space0`: サンプリングされたテクスチャ、続いてストレージテクスチャ、続いてストレージバッファ
- `s[n], space0`: サンプリングされたテクスチャに対応するインデックスのサンプラー
- `b[n], space1`: 均一バッファ

ピクセルシェーダー:

- `t[n], space2`: サンプリングされたテクスチャ、続いてストレージテクスチャ、続いてストレージバッファ
- `s[n], space2`: サンプリングされたテクスチャに対応するインデックスのサンプラー
- `b[n], space3`: 均一バッファ

Compute シェーダー:

- `u[n], space0`: ストレージバッファ
- `b[n], space1`: 均一バッファ

Ray tracing pipeline シェーダー:

- `t[n], space4`: アクセラレーション構造
- `u[n], space4`: ストレージバッファ
- `b[n], space5`: 均一バッファ

Graphics / compute シェーダー内の Ray query:

- `t[n], space6`: アクセラレーション構造

例:

```hlsl
RaytracingAccelerationStructure scene : register(t0, space6);
RWByteAddressBuffer outputPixels : register(u0, space0);
```

## 即時モード GUI

`sn.Gui` は小さな immediate-mode GUI レイヤーです。`draw()` から毎フレーム widget を呼ぶと、その場で描画され、新しい入力状態が戻り値で返ります。

```luau
local enabled = false
local volume = 0.5

function draw()
	if sn.Gui.button("Play", sn.Rect.new(20, 20, 120, 32)) then
		print("clicked")
	end

	enabled = sn.Gui.checkbox("Enabled", enabled, sn.Rect.new(20, 64, 160, 28))
	volume = sn.Gui.sliderFloat("Volume", volume, 0.0, 1.0, sn.Rect.new(20, 104, 240, 28))
end
```

スクロールが必要な一覧では、スクロール量を Luau 側で保持し、`scrollVertical()` の戻り値で更新します。

```luau
local scrollY = 0.0
local viewport = sn.Rect.new(20, 80, 360, 480)

function draw()
	scrollY = sn.Gui.scrollVertical(scrollY, viewport, 900, 48)
end
```

## Video API

`sn.VideoWriter` は、出力先の拡張子が `.mp4` の場合（大文字・小文字を区別しません）、OpenH264 と minimp4 を使って H.264/MP4 を書き出します。それ以外は従来の AVI/MJPEG 形式です。MP4 は偶数の幅・高さ、最大 3840×2160、1〜60 FPS に対応します。`addFrame` は RGB8/RGBA8/BGR8/BGRA8、行ストライド、1〜100 の画質指定に対応し、アルファ値は無視します。`close` でファイルを確定し、戻り値を確認してください。MP4 は映像のみで、音声は含みません。

`addEncodedFrame` は AVI 向けの JPEG フレーム専用です。`sn.VideoReader` は現在 AVI/MJPEG のみ対応しています。MP4 の再生には外部プレイヤーを使用してください。

Emscripten でもシングルスレッドの MP4 エンコードに対応します。出力先は仮想ファイルシステム上のパス（例: `/capture.mp4`）を使ってください。Emscripten では `user://` スキームは使用できません。

```luau
local writer = sn.VideoWriter.new()
assert(writer:open("capture.mp4", 640, 360, 30), writer:lastError())
assert(writer:addFrame(pixels, 640, 360, "rgba8", 90), writer:lastError())
assert(writer:close(), writer:lastError())
```

```luau
local writer = sn.VideoWriter.new()
if writer:open("capture.avi", 640, 360, 30) then
	-- pixels は RGB8/RGBA8/BGR8/BGRA8 の sn.Buffer
	writer:addFrame(pixels, 640, 360, "rgba8", 90)
	writer:close()
end

local reader = sn.VideoReader.new()
if reader:open("capture.avi") then
	local info = reader:info()
	local frame = reader:readFrame(0)
	reader:close()
end
```
