# 20 レイトレーシング

このサンプルは Luau の `sn.Raytracing` API で三角形を描画します。

- `main.luau` は BLAS/TLAS の生成、レイトレーシングパイプラインの構築、シェーダーテーブルのアップロード、レイの発射を行い、ストレージバッファの結果をテクスチャとして表示します。
- `raytrace.slang` にはレイ生成、ミス、最近接ヒットのエントリーポイントがあります。

レイトレーシング用のシェーダーリソースは SPIR-V の set 4 / DX の space 4 を使います。アクセラレーション構造は `vk::binding(0, 4)` / `register(t0, space4)` から、ストレージバッファはその領域の後にある `vk::binding(8, 4)` / `register(u0, space4)` から始まります。

Vulkan KHR レイトレーシングに対応したデバイスが必要です。

`raytrace.slang` を変更した場合は、このディレクトリで各ステージの SPIR-V を再生成してください。

```sh
slangc raytrace.slang -entry RayGenMain -target spirv -profile spirv_1_4 -emit-spirv-directly -matrix-layout-row-major -o raytrace.rgen.spv
slangc raytrace.slang -entry MissMain -target spirv -profile spirv_1_4 -emit-spirv-directly -matrix-layout-row-major -o raytrace.rmiss.spv
slangc raytrace.slang -entry ClosestHitMain -target spirv -profile spirv_1_4 -emit-spirv-directly -matrix-layout-row-major -o raytrace.rchit.spv
```
