# FOUNDRY アセットライセンス一覧

## Poly Haven

以下の素材には [CC0 1.0 Universal](https://creativecommons.org/publicdomain/zero/1.0/legalcode) が適用されます。作者名と配布元を記録しています。[Poly Haven のライセンス方針](https://polyhaven.com/license)

| 素材・用途 | 作者 | 同梱ファイル（`assets/` 内） | 配布元 |
| --- | --- | --- | --- |
| Concrete Floor（床） | eye-candy.xyz | `concrete_floor_diff_1k.ktx2`、`concrete_floor_nor_gl_1k.ktx2`、`concrete_floor_arm_1k.ktx2` | [Poly Haven](https://polyhaven.com/a/concrete_floor) |
| Concrete（壁） | Rob Tuytel | `concrete_diff_1k.ktx2`、`concrete_nor_gl_1k.ktx2`、`concrete_arm_1k.ktx2` | [Poly Haven](https://polyhaven.com/a/concrete) |
| Metal Plate（遮蔽物など） | Rob Tuytel | `metal_plate_diff_1k.ktx2`、`metal_plate_nor_gl_1k.ktx2`、`metal_plate_arm_1k.ktx2` | [Poly Haven](https://polyhaven.com/a/metal_plate) |
| Small Workshop（環境照明） | Dimitrios Savva（撮影）、Jarod Guest（処理） | `small_workshop_1k.exr` | [Poly Haven](https://polyhaven.com/a/small_workshop) |

テクスチャは配布元の 1K マップをミップマップ付き KTX2 に変換したものです。HDRI は配布元の 1K EXR を収録しています。

## Microsoft Rocketbox

女性警備員モデル「Security Female 01」は Microsoft Rocketbox の素材です。Shapeweld が VRM 0.x に変換した版を使用し、ゲーム用に両腕を下ろした姿勢に変更しています。同梱ファイルは `assets/security_female_01.vrm` と [MIT ライセンス本文](assets/security_female_01_LICENSE.txt) です。Copyright (c) 2020 Microsoft. [原典](https://github.com/microsoft/Microsoft-Rocketbox)・[VRM 配布元](https://shapeweld.com/free-vrm-models/rocketbox-security-female-01)

## Quaternius

待機の `Idle_Loop` と歩行の `Walk_Formal_Loop` は Quaternius の Universal Animation Library (Standard) の素材です。警備員の骨格に合わせて変換し、移動量はゲーム側で制御しています。同梱ファイルは `assets/security_female_01_animations.glb` です。[配布元](https://quaternius.com/packs/universalanimationlibrary.html)・[CC0 1.0 Universal](https://creativecommons.org/publicdomain/zero/1.0/)

## FOUNDRY 用に制作した素材

以下の素材にはリポジトリの [MIT ライセンス](../../LICENSE.md) が適用されます。

| 素材 | 対象 |
| --- | --- |
| 合成効果音 | `assets/breakup.wav`、`assets/damage.wav`、`assets/hit.wav`、`assets/pickup.wav`、`assets/pulse.wav`、`assets/reload.wav`、`assets/wave.wav` |
| 格納庫、ドローン、パルス装置などのモデル | [arena.luau](arena.luau) と [art.luau](art.luau) の `MeshBuilder` で生成 |

## Sinen 内蔵フォント

HUD は Sinen に内蔵された [M+ 1p medium](../../src/graphics/font/default/mplus-1p-medium.ttf) を使用します。著作権表示は「Copyright(c) 2017 M+ FONTS PROJECT」です。フォントに埋め込まれた M+ Fonts License は、商用・非商用を問わず、改変の有無にかかわらず、利用・複製・再配布を許可しており、フォントは無保証で提供されます。
