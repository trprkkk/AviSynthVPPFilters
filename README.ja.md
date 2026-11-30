# AviSynthVPPFilters

[![build](https://github.com/trprkkk/AviSynthVPPFilters/actions/workflows/build.yml/badge.svg)](https://github.com/trprkkk/AviSynthVPPFilters/actions/workflows/build.yml)

[English](README.md) | **日本語**

[rigaya](https://github.com/rigaya) さんの NVEnc / QSVEnc の VPP (映像前処理) フィルタを、
ハードウェアエンコーダを使わないワークフローでも使えるように AviSynth+ プラグインとして
独立させたものです。同じソースから 2 本のプラグインをビルドします。

* `AvsNVVpp.dll` … CUDA バックエンド
* `AvsCLVpp.dll` … OpenCL バックエンド (NVIDIA / AMD / Intel の GPU で動作)

```avisynth
LoadPlugin("AvsNVVpp.dll")          # または AvsCLVpp.dll
Import("AviSynthVPPFilters.avsi")

VppUseBackend("nv")                # "nv" = CUDA, "cl" = OpenCL

VppDeband(range=20)
VppUnsharp(strength=0.8)
VppResize(1280, 720)

# NVEncC / QSVEncC と同じオプション文字列でまとめて指定することもできます
VppChain("--vpp-deband range=20 thre=15 --vpp-unsharp strength=0.8")
```

## 特徴

* **1 チェーン = アップロード 1 回 + ダウンロード 1 回**。フィルタ間のフレームは
  デバイス上に常駐したまま受け渡されます (`DevFrame`)。
* **CPU / CUDA / OpenCL で同一の数式**。共通ヘッダ `common/vpp_math.h` を CPU 参照実装・
  nvcc・OpenCL C の 3 者が同じようにインクルードするため、3 経路の数値が一致します
  (self test で検証)。
* **オプション名と範囲は NVEncC / QSVEncC に合わせています**。`--vpp-xxx` の文字列を
  そのまま渡せるので、普段のコマンドラインから移行しやすい構成です。

## ビルド

必要なもの:

| 項目 | 内容 |
| --- | --- |
| OS / コンパイラ | Windows x64, Visual Studio 2022 以降 (MSVC 19.44 / 19.51 で検証) |
| CMake | 3.20 以上 |
| CUDA | CUDA Toolkit。CUDA 版を作る場合のみ |
| OpenCL | `include/CL/*` にヘッダを同梱済み。`OpenCL.dll` は実行時に動的ロード |
| AviSynth+ | 3.7 系 (interface v11 互換テーブル、3.7.6 で検証)。ヘッダは `include/avisynth` に同梱 |

### OpenCL 版 (CMake + Visual Studio ジェネレータ)

```bat
scripts\build.bat
```

`build\Release\AvsCLVpp.dll` と `build\Release\vpp_selftest.exe` ができます。
CMake の既定ジェネレータを使うので、インストールされている最新の Visual Studio が
自動的に選ばれます。特定のバージョンに固定したい場合は `VPP_GENERATOR` を設定して
ください (例: `set VPP_GENERATOR=Visual Studio 17 2022`)。

CMake オプション `ENABLE_CUDA` の既定値は `OFF` です。
`scripts\build.bat -DENABLE_CUDA=ON` で CMake の CUDA 対応も使えますが、こちらは
**Visual Studio に CUDA のビルド統合が入っている**必要があります (入っていないと
`No CUDA toolset found` で止まります)。

### CUDA 版 (nvcc 直呼び)

Visual Studio に CUDA 統合が無い環境向けのフォールバックです。

```bat
scripts\build-direct.bat
```

`build-direct\AvsNVVpp.dll` と `build-direct\vpp_selftest_cuda.exe` ができます。
スクリプト先頭の `vcvars64.bat` / CUDA Toolkit のパスは、環境変数 `VCVARS` /
`VSINSTALLER` / `CUDA` / `VPP_CUDA_ARCH` で上書きできます (既定は Visual Studio 2022
Community、CUDA `v13.3`、`sm_75`)。

注意: CUDA 11.8 の nvcc は MSVC 19.44 の STL を受け付けません
(`STL1002: expected CUDA 12.4 or newer`)。その場合は CUDA 12.4 以降を使ってください。

### self test

```bat
build\Release\vpp_selftest.exe
build-direct\vpp_selftest_cuda.exe
```

8bit 4:2:0 / 10bit 4:2:0 / 16bit 4:4:4 の合成フレームに対し、各フィルタを CPU 参照実装と
CUDA / OpenCL で実行し、最大絶対誤差を表示します。許容差は 8bit で 2 LSB、10bit 以上で
3 LSB です。GPU が無い場合は終了コード 2 を返します。

検証済み環境: RTX 2060 SUPER (sm_75) / CUDA 13.3 / MSVC 19.44 と 19.51 / NVIDIA OpenCL。
17 フィルタ x 3 フォーマット (+ unsharp の半径/閾値、contrast の adaptive、shadow の
しきい値 0、rotate の 90/180/270、knn/nlmeans/curves/sbmorph/delogo/hqdn3d の
バリエーション) の 102 ケースが両バックエンドで PASS、最大誤差 2 LSB です。

参照実装との一致だけでは、参照側も同じ式で間違っている場合に差分 0 になって見抜け
ません。そのため self test では、参照を必要としない既知の値も検査します。

* 恒等設定 (`--vpp-tweak` / `--vpp-level` / `--vpp-rotate 90`+`270` /
  `--vpp-colorspace` の同じ matrix/range) が入力をそのまま返すこと
* 平坦なフレームがデノイズ系 (`knn` / `nlmeans` / `hqdn3d` / `sbmorph` / `deband` /
  `smooth` / `unsharp` / `delogo`) で変化せず、トーンカーブが平坦なままレベルだけ
  動かすこと
* `--vpp-colorspace` の既知値 (limited 16 -> full 0、235 -> 255、full 0 -> limited 16、
  255 -> 235、中性クロマは 128 のまま)
* `--vpp-hqdn3d` の時間フィルタが実際に 2 フレーム目を変えること、同じフレームを
  再要求しても結果が変わらないこと

### AviSynth 上での検証

```bat
scripts\test-avisynth.bat
```

`tools/avshost` で実際の AviSynth+ プロセスを起動し、`tests/avs/*.avs` の各ケースを
レンダリングします。CUDA 版と OpenCL 版で同じチェーンを組んで AviSynth の `Compare()`
に渡し、ログの最大偏差が 0 であることを確認する仕組みです。

* 25 ケース: 8bit 4:2:0 / 10bit 4:2:0 / 16bit 4:4:4、8bit Y8、4:2:2 (奇数サイズ)、
  奇数サイズ (641x361)、`Crop` 後の非アラインなフレーム、`--vpp-*` 文字列のチェーン、
  `.avsi` のラッパー、`--vpp-colorspace` の恒等変換
* `chroma_neutral` は彩度 0 の結果が U/V とも 128 になることを実行時アサートで確認
  (V プレーンが処理されているかを見るため)
* `level_chroma` は luma 専用フィルタが U/V を変更しないことを実行時アサートで確認
* `ScriptClip` で包んだクリップを `Compare()` に渡すと、AviSynth 側の都合で 1 LSB 強の
  差が出るため、数値比較と実行時アサートは別ケースに分けてあります

検証済み環境: AviSynth+ 3.7.6 (interface v11) で 25/25 PASS。両バックエンドは全ケースで
1 LSB の差もなく一致します。

## フィルタ

v1 で実装しているのは以下の 17 種類です。

| 関数 | オプション文字列 | 主な引数 |
| --- | --- | --- |
| `VppResize` | `--vpp-resize` | `width`, `height`, `cubic`(bool), `b`, `c` |
| `VppDeband` | `--vpp-deband` | `range`(1-63), `thre`, `dither`, `seed` |
| `VppSmooth` | `--vpp-smooth` | `strength`(0-100) |
| `VppTweak` | `--vpp-tweak` | `bright`, `cont`, `gamma`, `sat` |
| `VppUnsharp` | `--vpp-unsharp` | `strength`, `threshold`, `radius`(1-4) |
| `VppEdgelevel` | `--vpp-edgelevel` | `strength`, `threshold` |
| `VppLevel` | `--vpp-level` | `level`, `black`, `white`, `gamma` |
| `VppContrast` | `--vpp-contrast` | `contrast`, `adaptive` |
| `VppShadow` | `--vpp-shadow` | `depth`, `threshold` |
| `VppRotate` | `--vpp-rotate` | `angle`(0/90/180/270, 時計回り) |
| `VppKnn` | `--vpp-knn` | `radius`(1-4), `strength`, `lerp`, `thre`, `dither` |
| `VppNlmeans` | `--vpp-nlmeans` | `radius`(1-4), `strength`, `lerp`, `thre`, `dither` |
| `VppColorspace` | `--vpp-colorspace` | `matrix`(bt601/bt709/bt2020), `range`(limited/full), `srcmatrix`, `srcrange` |
| `VppCurves` | `--vpp-curves` | `preset`(contrast/lighter/darker/negative/...), `all`(0-1) |
| `VppSbmorph` | `--vpp-sbmorph` | `radius`(1-3), `thresh` |
| `VppDelogo` | `--vpp-delogo` | `x`, `y`, `w`, `h` |
| `VppHqdn3d` | `--vpp-hqdn3d` | `spatial`(0-10), `temporal`(0-10) |

すべての関数に最後の引数として `device` (既定 -1 = 自動) があります。
`--vpp-resize` は `bilinear`/`bicubic`/`mitchell`/`sharpbicubic` に対応します。

色調系の 3 つ (`--vpp-level` / `--vpp-contrast` / `--vpp-shadow`) は **luma のみ**を
処理し、U/V はそのまま通過します (レベル調整を色差に掛けると色がシフトするため)。
`--vpp-contrast` の `adaptive=1` は 3x3 近傍平均を基準にした局所コントラストで、
`--vpp-shadow` は 3x3 平均が暗いほど `depth`%/2 だけ残りのレンジを持ち上げます。

デノイズ系の 2 つも **luma のみ**を処理し、U/V はそのまま通過します。

* `--vpp-knn` … 半径 `radius` の窓の中で、画素値の差が小さい順に k 個の近傍を平均
  します。`strength` (0-1) は「近傍のうち何割を平均に使うか」で、
  `k = round(strength * 近傍数)` になります。`thre` (0-255, 8bit 単位) を超える差の
  近傍は捨てるので、エッジを跨いだ平滑化を防げます (`0` で無効)。`lerp` は結果の
  ブレンド率、`dither` は ±0.5 LSB の決定論的ディザです
* `--vpp-nlmeans` … 近傍との差に対するガウシアン重み (`strength` = σ) で平均する
  簡易ノンローカルミーンズです。本来の NL-means はパッチ距離を使いますが、ここでは
  1 画素の差で代用しています (`strength` が大きいほど滑らか)。`thre` は重みを 0 に
  する差の上限です

どちらも k 個の近傍を選ぶ処理を、画素ごとの作業用配列ではなく整数レンジの二分探索で
行うため、3 経路 (CPU 参照 / CUDA / OpenCL) で完全に同じ結果になります。

`--vpp-deband` の `dither` (既定 15) は、実際に平滑化した画素にだけ加えます。
平坦な画素はそのままなので、一様な背景にノイズが乗ることはありません。

* `--vpp-colorspace` … 3x3 行列とオフセットによる BT.601 / BT.709 / BT.2020 と
  limited/full の相互変換です。`srcmatrix`/`srcrange` を省くと入力は BT.709 /
  limited とみなすので、同じ matrix/range を並べれば恒等変換になります
* `--vpp-curves` … コントラスト / リニア / ネガティブなどのプリセット曲線を
  `all` (0-1) で元画像とブレンドします。luma のみ処理します
* `--vpp-sbmorph` … 半径 `radius` の窓の最大値と最小値の差が `thresh` 未満の平坦部
  だけを窓の平均で置き換え、ディテールを残したままバンディングを潰します (luma のみ)。
  `radius` は 1-3
* `--vpp-delogo` … 矩形 (`x`,`y`,`w`,`h`) の内側を周辺画素から内挿して埋めます
  (luma のみ)。矩形はフレーム内に収まっている必要があります (はみ出すとエラー)

`--vpp-hqdn3d` は時間方向のノイズ除去です。3x3 平均による空間プリフィルタ
(`spatial`) の後、前フレームの出力との差が `temporal` (8bit 単位) 以内なら半分だけ
前フレームに寄せます。フレーム番号が連続していないとき (シーク後など) は時間フィルタを
自動的に無効化するので、ランダムアクセスでも破綻しません。本家 hqdn3d のように
luma/chroma x 空間/時間の 4 係数へは分かれておらず、色差はそのまま通過する簡易実装です。
同じフレームが続けて要求された場合は前回の結果をそのまま返すので、AviSynth がフレームを
再評価しても出力は変わりません。

`--vpp-rotate` の 90/270 は出力の幅・高さが入れ替わります。4:2:0 と 4:4:4 はそのまま
回転できますが、4:2:2 は回転後に色差の間引き方向が変わるためエラーになります
(`--vpp-rotate: 90/270 needs 4:2:0 or 4:4:4 input`)。回転後の幅・高さが色差
サブサンプリングの倍数でない場合も同様にエラーです。チェーン文字列では
`--vpp-rotate 90` のように単独の数値でも書けます (`angle=90` も可)。

ネイティブ関数 (`CLVppUnsharp` / `NVVppUnsharp` など) は**位置引数のみ**です。
名前付き引数 (`strength=0.8`) を使いたい場合は `.avsi` のラッパー (`VppUnsharp`) を
経由してください。`Vpp*` は値をそのままネイティブ関数へ転送するだけなので、意味は
完全に同じです。

補助関数:

* `VppInfo()` … 使用中のバックエンドとデバイス名を返す
* `VppListDevices()` … 利用可能なデバイス一覧を返す

## 設計

```
AviSynth frame (host)
        |  upload (1 回)
        v
  DevFrame -- IFilter::run --> DevFrame -- ... --> DevFrame
        |  download (1 回)
        v
AviSynth frame (host)
```

* `common/vpp_params.*` … `--vpp-xxx key=value` の解析と範囲チェック (全バックエンド共通)
* `common/vpp_backend.h` … `Backend` / `IFilter` / `Chain` の抽象
* `common/vpp_chain.cpp` … ステージごとに `DevFrame` を確保し、境界でだけ転送
* `common/vpp_cpu_ref.*` … CPU 参照実装 (自己テストの正解データ)
* `common/vpp_math.h` … CPU 参照 / nvcc / OpenCL C が共通で使う計算。3 経路で同じ式・
  同じ精度になるよう 1 つのヘッダにまとめてあります
* `opencl/` … 動的ロード (`LoadLibrary`/`dlopen`) + カーネル + バックエンド
* `cuda/` … テンプレートカーネル + バックエンド
* `avs/` … VideoInfo/フレーム変換とプラグイン登録。`VPP_FUNC_PREFIX` を変えて 2 回
  コンパイルします

数値の扱い:

* 8bit は `uchar`、10/12/16bit は `ushort` (AviSynth+ の LSB 詰め、シフト無し)
* 閾値・輝度系オプションは 8bit 単位で指定し、`maxv/255` でスケール
* 端の画素はクランプ (reflect ではなく edge clamp)
* フレームのプレーンは AviSynth+ のビットフラグ (`PLANAR_Y`/`PLANAR_U`/`PLANAR_V`) で
  引きます。0/1/2 の添字を渡すと `1` が Y を指し、V を読み書きしないまま U に
  上書きしてしまいます
* unsharp の「平坦なのでスキップ」判定は整数の窓和で行います。浮動小数で
  `|p - blur| < threshold` を比べると、`blur` の最下位ビット次第でバックエンドごとに
  判定が反転し、閾値ちょうどの画素で 4 LSB 程度の差が出ます

ビルド上の注意: OpenCL のカーネルは `configure` 時に `cl_source.h` へ埋め込まれます
(OpenCL には include が無いため)。MSVC は 1 つの文字列リテラルが 16380 文字を超えると
`C2026` を出して**残りを捨てる**ので、生文字列リテラルを 1500 文字ずつに分割して隣接
連結しています。カーネルを編集したら `cmake` を再実行してからビルドしてください
(`--build` だけでは反映されません)。

スレッド: デバイスコンテキストとカーネルを全インスタンスで共有するため、
`SetCacheHints` は `MT_SERIALIZED` を返します。

## 制限

* Windows x64 で検証。Linux 用の定義は入れてあるが未検証
* 入力は planar YUV (Y / YUV420 / YUV422 / YUV444, 8-16bit) のみ
* 1 プロセス内で `device` は固定 (最初に決まったものを使い回す)
* `VppChain` は 1 フレームずつ直列実行 (パイプライン化は今後の課題)
* 上流のカーネルとビット単位で一致する移植ではなく、オプションの意味を再実装したもの。
  `--vpp-hqdn3d` / `--vpp-nlmeans` / `--vpp-sbmorph` は簡易実装
* ネイティブ関数は位置引数のみ (名前付き引数は `.avsi` のラッパー経由)
* `--vpp-hqdn3d` の時間方向は「要求された順に並んだフレーム」を前提にします。
  `SelectEvery` などでフレームを飛ばしたクリップでは隣り合わないフレームを平均しうる
  (フレーム番号が連続していないと判断した場合は時間フィルタを切ります)
* AviSynth 上の検証は AviSynth+ が入っている環境が必要 (CI はビルドのみ)

## 今後

* nnedi3 / eedi2 系シェーダフィルタ、yadif / nnedi などのインターレース解除
* ONNX (`--vpp-ocr` 等)、NVFX、libplacebo 系
* 上流カーネルの忠実な移植 (`-DENABLE_GPL=ON`)
* CUDA / OpenCL の非同期パイプライン化

## ライセンス

MIT。[LICENSE](LICENSE) を参照してください。

同梱しているサードパーティのヘッダはそれぞれのライセンスに従います。
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) を参照してください。

## 謝辞

* [rigaya/NVEnc](https://github.com/rigaya/NVEnc) /
  [rigaya/QSVEnc](https://github.com/rigaya/QSVEnc) … VPP フィルタ群と、本プロジェクトが
  踏襲しているオプション名の出典
* [AviSynth+](https://github.com/AviSynth/AviSynthPlus) … プラグインインタフェース
* [Khronos Group](https://www.khronos.org/) … OpenCL ヘッダ
