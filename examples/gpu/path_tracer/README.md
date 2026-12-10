# 22 パストレーサー

このサンプルは Luau の `sn.Raytracing` API を使い、小さなコーネルボックス風のシーンを描画します。既定の解像度とサンプル数は、一般的な開発用 GPU で単一のディスパッチが Windows の TDR 制限を超えないよう控えめに設定しています。

- `main.luau` は三角形のシーンを手続き的に構築し、BLAS/TLAS を生成してハードウェアレイトレーシングを実行し、ストレージバッファの描画結果を表示します。
- `path_tracer.slang` は一次レイ、反射レイ、シャドウレイを追跡し、レイトレーシング用ストレージバッファから三角形とマテリアルを読み取って、最終的な RGBA 画像を書き込みます。

レイトレーシング用のシェーダーリソースは SPIR-V の set 4 / DX の space 4 を使います。アクセラレーション構造は `vk::binding(0, 4)` / `register(t0, space4)` から、ストレージバッファはその領域の後にある `vk::binding(8, 4)` / `register(u0, space4)` から始まります。

Vulkan KHR レイトレーシングに対応したデバイスが必要です。

`path_tracer.slang` を変更した場合は、このディレクトリで各ステージの SPIR-V を再生成してください。

```sh
slangc path_tracer.slang -entry RayGenMain -target spirv -profile spirv_1_4 -emit-spirv-directly -matrix-layout-row-major -o path_tracer.rgen.spv
slangc path_tracer.slang -entry MissMain -target spirv -profile spirv_1_4 -emit-spirv-directly -matrix-layout-row-major -o path_tracer.rmiss.spv
slangc path_tracer.slang -entry ClosestHitMain -target spirv -profile spirv_1_4 -emit-spirv-directly -matrix-layout-row-major -o path_tracer.rchit.spv
```
