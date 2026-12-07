# Simulator

## Overview

`tools/sim` は、エンジンとゲームを Mac 上で動かすシミュレーターです。

- `ge_gfx`、`ge_core`、ゲームのコードは、実機と同じソースをコンパイルする
- 違うのは `ge_platform_t`（時計、入力、帯の送り先）だけ
- 画面は LovyanGFX の SDL バックエンドで描く

English supplement: what the window shows is what the panel gets, minus LCD colour and timing differences.

## Build

SDL2 が必要です（`brew install sdl2`）。

```bash
cmake -S tools/sim -B tools/sim/build -G Ninja
```

```bash
ninja -C tools/sim/build
```

初回は LovyanGFX の内蔵フォントの表もコンパイルするので、時間がかかります。

## Window Mode

```bash
tools/sim/build/cyd_game_sim --scale 2
```

| キー | ボタン |
| --- | --- |
| 矢印キー | 上下左右 |
| Z | A |
| X | B |
| Enter | START |
| Backspace | SELECT |
| マウス | タッチ |

実時間で動き、ウィンドウのタイトルに fps を出します。tick の頻度は `--hz N` で変えられます（既定値は 30）。

## Export Mode

```bash
tools/sim/build/cyd_game_sim --export out --frames 1,30,100 --input 100=START --input 101=
```

ウィンドウも時計も使わずに tick を 1 つずつ進め、`--frames` に書いた tick の後の画面を `out/frame_NNNNN.png` に書き出します。

- `--input TICK=BUTTONS` は、その tick 以降に押しているボタンを指定する。ボタンは `START` や `LEFT+A` のように書き、`TICK=` だけなら何も押していない状態になる
- 同じ引数なら、毎回同じ PNG ができる。描画を変えていないことは、変更前と変更後の書き出しを byte 単位で比べて確かめる（`diff -r`）
- 時計がないので、デモの fps 表示は常に 0.0 になる
