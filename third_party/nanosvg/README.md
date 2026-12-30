# NanoSVG (同梱)

- 取得元: https://github.com/memononen/nanosvg
- コミット: 239e102ec2c691f2902e20ace2ed36ee4a35cfe6 (2026-07-10。タグが無いのでコミットで固定)
- ライセンス: zlib (`LICENSE.txt`)
- 同梱範囲: `src/nanosvg.h`, `LICENSE.txt` のみ。改変なし
  (yumditto/AviUtl2_Element3D `9531310` の `third_party/nanosvg` を写した。`nanosvg.c` は実装を 1 か所でコンパイルするために足したもの)

SVG の図形 (path・rect・circle・polygon など) を 3 次ベジェの線にするために使っています (`core/src/svg.cpp`)。
