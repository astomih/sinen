# Sinen

Sinen は Luau を使うクリエイティブコーディング向けのフレームワークです。

<p align="center"><a href="https://astomih.github.io/sinen"><img src="https://raw.githubusercontent.com/astomih/sinen/main/docs/docs/logo/logo_bg_white.png" width="480" alt="Sinen のロゴ"></a></p>

## 最初のプログラム

```luau
local sn = require("@sinen")
local font: sn.Font = sn.Font.new(32)

function draw()
	sn.Graphics.drawText(
		"Hello World!",
		sn.TextStyle.new(font, sn.Color.new(1.0), 32),
		sn.TextTransform.new(sn.Window.center(), 0.0, sn.Pivot.Center)
	)
end
```

![最初のプログラムの実行画面](https://raw.githubusercontent.com/astomih/sinen/refs/heads/main/examples/screenshot/01.png)

## ビルド

Sinen の描画には Vulkan 1.3 以上に対応したデバイスとドライバーが必要です。動的レンダリング、Synchronization 2、タイムラインセマフォ、D32/S8 深度ステンシル形式を使用します。レイトレーシングは対応デバイスでのみ利用できます。

以下の Windows Debug ビルドには、Visual Studio 2026 の C++ ツールチェーン、xmake、CMake、Ninja、Vulkan SDK が必要です。

```bat
build\generate_msvc2026-debug.bat
build\build_msvc2026-debug.bat
```

組み込みシェーダーのソースを変更した場合は、`slangc.exe` と `xxd.exe` を PATH に追加し、`build\build_builtin_shaders.bat` を実行してから Sinen を再ビルドしてください。

Android をビルドする場合は、`ANDROID_NDK_ROOT` に Android NDK のパスを設定し、上の Windows Debug ビルドに続けて `build\generate_android.bat` と `build\build_android.bat` を実行します。

## ゲーム

ゲームロジックの自動テストには、ウィンドウを開かずに Luau を実行する [ヘッドレスモード](docs/docs/tutorial.md#ヘッドレスモード) を使えます。

リポジトリを VS Code で開き、**実行とデバッグ**から **Games** を選択して **F5** を押します。Debug 実行ファイルがまだない場合は、先に `generate_msvc2026` と `build_msvc2026` のタスクを実行してください。マウス、矢印キー、またはゲームパッドでゲームを選べます。ゲームのメニューでは **Q** でセレクターに戻ります（RIDGELINE では **B** も使えます）。

[FOUNDRY](game/fps/README.md) は工業施設のドローン格納庫を舞台にした、シングルプレイの PBR FPS です。

[RIDGELINE](game/racing/README.md) はアナログゲームパッド操作に対応した PBR サーキットレースです。

[TIDEBREAK](game/tidebreak/README.md) は、敵との距離に応じて戦闘機とロボットに変形する空中戦アクションです。

## ドキュメント

[![ドキュメントのビルド](https://github.com/astomih/sinen/actions/workflows/documents.yml/badge.svg)](https://github.com/astomih/sinen/actions/workflows/documents.yml)

[Sinen ドキュメント](https://astomih.github.io/sinen)

ローカルでプレビューするには、Python の仮想環境を有効にし（CI は Python 3.13）、リポジトリのルートから以下を実行します。

```sh
cd docs
python -m pip install -r requirements-docs.txt
zensical serve
```

静的サイトを `docs/site/` に生成するには、`docs/` で `zensical build --clean` を実行します。GitHub Pages には GitHub Actions から公開します。初回設定時は **Settings → Pages → Source** を **GitHub Actions** に設定してください。
