# cyd_lcd

## Overview

`cyd_lcd` は、CYD の TFT パネルを「用意済みの画素を送る先」として扱うコンポーネントです。パネルの初期化（LovyanGFX の `LGFX_CYD`）とバスの転送だけを持ち、合成はエンジン側で行います。

`LGFX_CYD` クラスは esp32_project の `components/platform/cyd_display/cyd_display.cpp`（e8bb9a5）からコピーしました。変更点は次の 3 つです。

- Kconfig の接頭辞を `CYD_LCD_` にした
- 書き込みクロックを Kconfig で選べるようにした
- SPI DMA を使えるようにした

English supplement: all functions must be called from one task (the game task). The component has no internal task or queue.

## Pixel Format

`cyd_lcd_pixel_t` は、バイトを入れ替えた（big-endian の）RGB565 です。バスにそのまま送れる形なので、送るときに画素ごとの変換が要りません。

- 値は `cyd_lcd_rgb565(r, g, b)` で作る
- エンジンのパレットは、この形で持つ。合成はパレットから値をコピーするだけになる

## Frame Transfer

```c
cyd_lcd_begin();
for (int i = 0; i < 15; ++i) {
    cyd_lcd_pixel_t *buf = strip[i & 1];
    compose(buf, i * 16);                     /* 2 本前の帯の転送は終わっている */
    cyd_lcd_push(0, i * 16, 320, 16, buf);   /* 前の転送を待ってから開始して戻る */
}
cyd_lcd_end();                                /* 最後の転送を待つ */
```

`cyd_lcd_push()` は、前の push の転送が終わるのを待ってから、この push の転送を始めて戻ります。DMA を使っているときは、戻った時点でまだ転送中です。そのバッファには、次の `cyd_lcd_push()`、`cyd_lcd_wait()`、`cyd_lcd_end()` のどれかが戻るまで書き込まないでください。

この約束があるので、バッファ 2 本を交互に使うだけで、合成と転送を重ねられます。

English supplement: a pushed buffer is owned by the bus until the next push/wait/end returns. Two buffers alternating is therefore always safe.

バッファは `cyd_lcd_alloc_buffer()` で確保します。DMA が読める内部 RAM から確保されます。

## Kconfig

| 項目 | 既定値 | 内容 |
| --- | --- | --- |
| `CYD_LCD_PANEL_*` | ST7789（sdkconfig.defaults） | パネルの種類 |
| `CYD_LCD_SPI_WRITE_80M` / `40M` / `26M` / `20M` | 40M | 書き込みクロック。ESP32 の SPI は 80MHz を整数で割った値しか出せないので、出せる値だけから選ぶ。80M は個体ごとに確かめてから使う |
| `CYD_LCD_USE_DMA` | y | 無効にすると、`cyd_lcd_push()` は送り終わるまで戻らない |
| `CYD_LCD_ROTATION` | 1 | 320x240 の横向きになる値（1 か 3）だけが使える |

ピン、offset、色順、反転、readback の設定は、esp32_project と同じです。

## Debug Text

`cyd_lcd_debug_print_lines()` は、LovyanGFX の内蔵フォントで画面に文字を出します。計測結果の表示など、デバッグ用途だけに使います。`cyd_lcd_begin()` と `cyd_lcd_end()` の間では呼ばないでください。
