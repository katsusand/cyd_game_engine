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

実時間で動き、ウィンドウのタイトルに fps を出します。tick の頻度は `--hz N` で変えられます（既定値は 30）。`--calibrate` を付けると、デモの前にタッチ補正の画面から始まります。

マウスで、左下のタッチパッド（方向パッドと右上の START の領域）と補正の画面を操作できます。

## Touch

マウスの位置（画面の座標）は、次のようにタッチとして渡します。

1. 実機の CYD の幾何（`ge_touch_geom_cyd()`）の既定の範囲の変換を逆にして、画面の座標から XPT2046 の生の値を作る（`touch_raw_x`、`touch_raw_y`）
2. その生の値を、今の変換（始めは既定。補正の画面で SAVE すると、新しい値）に通して `touch_x`、`touch_y` にする

そのため、補正の画面で作った補正が、シミュレーターでも実際に効きます。補正の保存はメモリの中だけで、終了すると消えます（NVS はありません）。

English supplement: screen point -> raw via the inverse of the default map -> CURRENT map -> touch_x/y, so calibration takes effect; saved in memory only.

## Export Mode

```bash
tools/sim/build/cyd_game_sim --export out --frames 1,30,100 --input 100=START --input 101=
```

ウィンドウも時計も使わずに tick を 1 つずつ進め、`--frames` に書いた tick の後の画面を `out/frame_NNNNN.png` に書き出します。

- `--input TICK=BUTTONS` は、その tick 以降に押しているボタンを指定する。ボタンは `START` や `LEFT+A` のように書き（名前は `UP` `DOWN` `LEFT` `RIGHT` `A`..`F` `START` `SELECT`）、`TICK=` だけなら何も押していない状態になる
- `--touch TICK=X,Y` は、その tick 以降、画面の (X, Y)（0..319、0..239）に触れ続けている状態にする。`--touch TICK=up` で離す。座標は上の Touch の手順で生の値を通るので、補正の結果が反映される
- `--calibrate` は、デモの前に補正の画面から始める。SAVE を押すとデモに移る
- 同じ引数なら、毎回同じ PNG ができる。描画を変えていないことは、変更前と変更後の書き出しを byte 単位で比べて確かめる（`diff -r`）
- 時計がないので、デモの fps 表示は常に 0.0 になる

### Calibration Export Example

補正の画面を、4 隅を 2 回押して SAVE まで進める例です。各タップは 4 tick 触れて離し、押す順は画面の左上、右上、左下、右下です（目印が出る順番）。SAVE のボタンは画面の (88, 136) あたりです。

```bash
T=""
P=("0,0" "319,0" "0,239" "319,239")
for k in 0 1 2 3 4 5 6 7; do T="$T --touch $((2+6*k))=${P[$((k%4))]} --touch $((6+6*k))=up"; done
tools/sim/build/cyd_game_sim --export out --calibrate --frames 1,14,48,62 $T --touch 50=88,136 --touch 54=up
```

デモの方向パッドと START の領域は、`--touch 10=24,176 --touch 50=up --touch 60=260,10` のように押します。
