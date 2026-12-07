# ge_core

## Overview

`ge_core` は、固定タイムステップのゲームループとシーンスタックです。時計、入力、LCD への送信は `ge_platform_t` を通して受け取るので、実機、シミュレーター、host テストで同じループが動きます。

- 実機の `ge_platform_t`: `components/platform/ge_port_cyd`
- シミュレーターの `ge_platform_t`: `tools/sim/sim_main.cpp`

## Loop

`ge_engine_step()` を、ゲームタスクから繰り返し呼びます。1 回の呼び出しでは、次のことをします。

1. 前回からの経過時間を「たまっている時間」に足す
2. たまっている時間が 1 tick に満たなければ、`idle_us()` で次の tick まで待って戻る
3. 1 tick 以上たまっていれば、tick を最大 `GE_MAX_TICKS_PER_FRAME`（2）回実行する。1 tick の中身は、入力の読み取り、一番上のシーンの `update()`、シーンの切り替えの順
4. それでも 1 tick 以上残っていれば、その分は捨てて `stats.dropped_ticks` に数える（処理落ちがたまり続けないようにするため）
5. 変化した帯を合成して送る

tick の頻度は `ge_engine_init()` で指定します。デモでは menuconfig の `Game ticks per second` で、既定値は 30 です。

シミュレーターの書き出しとテストでは、時計を使わない `ge_engine_tick()` と `ge_engine_render()` を直接呼びます。

## Scenes

`ge_scene_t` は、`enter`、`update`、`leave` の 3 つの関数を持ちます。シーンは `update()` の中で `engine->gfx` を書き換えて絵を作ります。描画用の関数はありません。

`ge_engine_push()`、`ge_engine_pop()`、`ge_engine_replace()` は予約するだけで、切り替えは `update()` から戻った後に行われます。

- push のとき: 今のシーンの `leave()` を呼び、次に新しいシーンの `enter()` を呼ぶ
- pop のとき: 上のシーンの `leave()` を呼び、次に下のシーンの `enter()` をもう一度呼ぶ
- 1 tick に予約できるのは 1 回だけ。最後の 1 つは pop できない

English supplement: enter() runs again when a scene is uncovered by a pop. A scene that must build its picture once should guard that itself (see m1_demo's play scene).

## Input

`ge_input_t` には、今押されているボタン（`held`）、この tick で押されたボタン（`pressed`）、この tick で離されたボタン（`released`）、タッチの状態が入ります。ボタンの名前は `GE_BTN_*` です。

M1 の時点で実機が読む入力は、BOOT ボタン（`GE_BTN_START` に割り当て）だけです。タッチと外付けボタンは M2 で追加します。

## Stats

`engine->stats`（`ge_stats_t`）に、ループと描画の数字が入ります。時計のない書き出しとテストでは、時間の項目は 0 です。

| 項目 | 内容 |
| --- | --- |
| `fps_x10` | 1 秒あたりのフレーム数の 10 倍（`ge_engine_step()` だけが更新） |
| `last_render_us` | 直前のフレームの描画時間。合成と、送り終わるのを待つ時間を含む |
| `last_strips` | 直前のフレームで送った帯の数 |
| `last_compose_us` | 直前のフレームの合成時間の合計（`ge_gfx_render_strip()` だけ。送る時間と待ち時間は含まない） |
| `last_compose_strip_max_us` | 直前のフレームで、合成にいちばん時間がかかった帯の時間 |
| `compose_strip_peak_us` | これまでで、合成にいちばん時間がかかった帯の時間。呼び出し側が 0 に戻してよい |
| `strips_sent`、`frames`、`ticks`、`dropped_ticks` | 起動からの累計 |

DMA があると、帯 N を送っている間に帯 N+1 を合成します。帯 1 本の合成が帯 1 本を送る時間（40MHz で約 2.05ms、80MHz で約 1.03ms）より短ければ、描画時間はほぼ送る時間で決まります。長い帯があると、その分だけフレームが遅くなります。

English supplement: with DMA, frame time ≈ bus time as long as each strip composes faster than one strip transfer; compare `last_compose_strip_max_us` with that figure.

デモ（`main/main.c`）は 5 秒ごとに 2 行のログを出し、2 行目に合成時間を出します。`peak` はその 5 秒間の最大で、ログを出した後に 0 に戻します。

```text
I (...) main: fps 59.2, render 16828 us, strips 4179225, dropped ticks 0
I (...) main: compose ... us / 15 strips, per strip avg ... max ... peak ... us
```
