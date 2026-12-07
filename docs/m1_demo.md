# M1 Demo

## Overview

`games/m1_demo` は、M1 のエンジンを一通り使うサンプルです。素材（タイル、スプライト、フォント）は起動時にコードで生成するので、実機とシミュレーターでまったく同じものが動きます。

| 要素 | 使っている機能 |
| --- | --- |
| 遠景の山（BG0、1 px/tick） | 4bpp の 16x16 タイル、左右反転、wrap スクロール |
| 地面と足場（BG1、3 px/tick） | 視差スクロール、透明なセル |
| ボール 24 個 | 4bpp スプライト。3 個に 1 個は `GE_SPRITE_BEHIND_BG1` で足場の後ろを通る |
| プレイヤー | 8bpp スプライト。上下左右で動き、左に動くと左右反転する |
| 左上の FPS、右上の案内 | TEXT レイヤー（3x5 の仮フォント） |
| START で一時停止 | シーンの push/pop と、パレットの書き換え（画面が暗くなる） |

仮フォントは数字と一部の英字だけです。本番のフォントは、アセット変換ツールで作る予定です（design.md の Assets）。

M1 の実機では、入力は BOOT ボタン（START）だけです。上下左右の移動はシミュレーターでだけ試せます（実機の入力は M2 で追加）。

## Device Checklist

- [ ] 既定の設定（Game app = M1 demo、40MHz、DMA あり）で起動し、山、地面、ボール、プレイヤー、文字が出る
- [ ] スクロールとボールの動きが止まらずに続く。帯の継ぎ目にずれや欠けがない
- [ ] 足場の後ろを通るボールが、足場に隠れる
- [x] 左上の FPS が 30.0 前後になる。シリアルログの `fps`、`render`、`dropped ticks` も記録する
- [ ] BOOT を押すと画面が暗くなり「PAUSE」が出て止まる。もう一度押すと元に戻って動き出す
- [ ] 表示がおかしいときは、menuconfig の `CYD LCD` で DMA を切って同じ確認をする

## Results

| 日付 | パネル | SPI | DMA | fps | render | dropped ticks | 備考 |
| --- | --- | --- | --- | --- | --- | --- | --- |
| 2026-12-07 | ST7789 | 40MHz | on | 30.0 | 31.37 ms | 0 | `APP_TICK_HZ` 30。動きはなめらか。帯の継ぎ目、足場の後ろのボール、一時停止はまだ結果を記録していない |
| 2026-12-07 | ST7789 | 80MHz | on | 59.3 | 16.75〜16.81 ms | 0 | `APP_TICK_HZ` 60。約 2 分間、表示の崩れなし。長時間の試験はまだ |
| 2026-12-07 | ST7789 | 80MHz | on | 59.2 | 16.82〜16.84 ms | 0 | `APP_TICK_HZ` 60。約 78 分間（4700 秒、約 27.9 万フレーム）連続で動かし、再起動なし、`dropped ticks` 0 のまま |

`render` は 40MHz で全画面を送る時間（約 31ms、[m0_benchmark.md](m0_benchmark.md#results) の push）とほぼ同じです。全画面を描き直す場面では、30fps の 1 フレーム（33.3ms）のうち、残りは約 2ms です。

80MHz、60Hz では `render` が 1 フレーム（16.67ms）をわずかに超え、fps は 59.3 になります。更新は 60Hz のまま進み（ときどき 1 フレームで 2 回更新する）、`dropped ticks` は 0 です。ベンチマークの pingpong（15.64ms）より約 1.1ms 遅いのは、デモの合成（BG 2 面、テキスト、8bpp のプレイヤー）がベンチマークのサンプルシーンより重く、一部の帯で合成が送る時間（約 1.03ms）を超えているためと考えられます。60fps ちょうどにするには合成の高速化が要ります（未着手）。

English supplement: at 80 MHz / 60 Hz the demo renders in ~16.8 ms, just over the 16.67 ms frame, so it shows 59.3 fps with occasional double ticks; likely compose-bound on some strips.
