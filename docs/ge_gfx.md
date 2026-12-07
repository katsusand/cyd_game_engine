# ge_gfx

## Overview

`ge_gfx` は、画面の状態（パレット、タイルマップのレイヤー 3 面、スプライト 64 個）と、その状態から 320x16 の帯を合成する処理です。ESP-IDF に依存しない C なので、実機、シミュレーター、host テストで同じコードが動きます。

English supplement: games write `ge_gfx_t` fields directly; the engine composes and sends strips. No drawing calls, no frame buffer.

## Draw Order

奥から順に、次のように重ねます。

1. backdrop（`palette[0]` の色で塗りつぶす）
2. `GE_LAYER_BG0`
3. `GE_SPRITE_BEHIND_BG1` が付いたスプライト
4. `GE_LAYER_BG1`
5. ほかのスプライト
6. `GE_LAYER_TEXT`

スプライト同士では、番号（slot）の大きいものが手前になります。

タイルとスプライトの画素で、色番号 0 はどのレイヤーでも透明です。

## Data Formats

- `ge_pixel_t`: バイトを入れ替えた RGB565。`ge_rgb(r, g, b)` で作る（`cyd_lcd_pixel_t` と同じ形）
- `ge_tileset_t`: 8x8 または 16x16 の正方形のタイルを並べたもの。4bpp では 1 byte に 2 画素を入れ、上位 4 bit が左の画素
- `ge_image_t`: スプライトの画像。1 行は `(w * bpp + 7) / 8` byte
- マップのセル（`uint16_t`）: `GE_TILE(index, bank, flags)` で作る
  - index は 10 bit
  - flags は `GE_TILE_HFLIP` と `GE_TILE_VFLIP`
  - bank は 4 bit。4bpp のタイルは `palette[bank * 16 + c]` の色になる。8bpp のタイルは bank を無視して `palette[c]` を使う
  - index がタイル数を超えるセルは透明（空のセルには `GE_TILE_INDEX_MASK` を使う）

## Layers

`ge_layer_t` の `scroll_x` と `scroll_y` を変えるとスクロールします。画面の (x, y) には、マップの (x + scroll_x, y + scroll_y) が表示されます。

- `wrap` が true のとき、マップは縦横に繰り返す
- `wrap` が false のとき、マップの外側は透明になる

TEXT レイヤーも同じ仕組みです。スクロールさせずに、RAM に置いたマップへ文字のタイルを書き込んで使います。

## Dirty Strips

`ge_gfx_begin_frame()` は、前のフレームに表示した状態と今の状態を比べて、描き直す帯のビットマスクを返します。

| 変化 | 描き直す帯 |
| --- | --- |
| パレットのどれかの色 | 全部 |
| レイヤーの設定（スクロール量、マップやタイルの差し替え、有効/無効など） | 全部 |
| スプライトの位置、画像、bank、flags | 前のフレームの矩形と今のフレームの矩形が掛かる帯 |
| `ge_gfx_invalidate_*()` で指定した範囲 | その範囲が掛かる帯 |

ポインタの先の中身（マップのセル、タイルや画像の画素）の変化は検出しません。マップのセルを書き換えたら `ge_gfx_invalidate_cell()` を呼んでください。

English supplement: only the struct fields are compared. Edits behind pointers need an explicit invalidate.

## Performance Notes

- 合成のループ（`draw_layer`、`draw_sprite`）は、実機では IRAM に置く（`ESP_PLATFORM` のときだけ `IRAM_ATTR` が付く）
- 実機での速度はまだ測っていない。M0 のベンチマークと同じ考え方で、実機が使えるようになったら測る
