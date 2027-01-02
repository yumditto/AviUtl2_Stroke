# AviUtl2_Stroke

AviUtl2 で、太さ・色・書き順のアニメなどを付けられる線を描くプラグインです。製品名は未定です (仮称 LuminousStroke)。

今は開発の途中 (S8) です。パス・図形 10 種・テキスト・SVG・ほかのオブジェクトの軌跡を線にでき、フィルタ効果「輪郭ストローク」で、標準のテキストや画像の輪郭にも線を付けられます。先を細くする・線に沿って色を変える・1 文字ずつの書き順のアニメにする・破線や点線にする・線を何本も並べる・立体の線にしてカメラ制御で回り込む・縁をぼかして光の筋のように描く・曲げやねじれや波やノイズで変形する・閉じた線の中を塗る・端に矢印や SVG を付ける・画像を線に沿って曲げて貼る・線の動きだけをぶれさせる、までできます。

- 何を作るか・段階: [docs/PROJECT.md](docs/PROJECT.md)
- 今どこまで進んだか: [docs/STATUS.md](docs/STATUS.md)

## 構成

| 場所 | 中身 |
|---|---|
| `core/` | 計算 (C++20)。Windows と SDK に依存しない (CI で検査) |
| `tests/` | core の単体テスト (doctest) |
| `plugin/host/` | `stroke.aux2` の入口。AviUtl2 の SDK を呼ぶ所は全部ここ |
| `plugin/render/` | D3D11 の描画とシェーダ。SDK は使わない |
| `plugin/host_test/` | 仮の本体。`stroke.aux2` を読み込んで動かすテスト |
| `third_party/` | [同梱しているもの](third_party/README.md) |

## ビルド

```sh
git clone --recursive https://github.com/yumditto/AviUtl2_Stroke.git
# Windows (MSVC): プラグインとテスト
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
# Linux: core とテスト
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build && ctest --test-dir build --output-on-failure
```

必要な本体は AviUtl2 2.1.22 以降です。
