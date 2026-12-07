# M0 Benchmark

## Purpose

320x240 の画面を 320x16 の帯 15 本で合成して送るとき、実機で何 fps 出るかを測ります。結果は docs/design.md の Hardware Budget と Rendering の数値の根拠にします。

## What It Measures

`components/bench/m0_strip_bench` は、次の 4 つをそれぞれ 60 フレームずつ測ります。

| 名前 | 内容 | わかること |
| --- | --- | --- |
| push | 用意済みの帯を送るだけ | バスの速度の上限 |
| compose | 帯を合成するだけで、送らない | サンプルシーンの合成にかかる CPU 時間 |
| serial | 1 本合成して送り、終わるのを待つ、を繰り返す | 重ねない場合の fps |
| pingpong | 帯 N を送っている間に帯 N+1 を合成する | 本番の方式での fps |

サンプルシーンは、8bpp の BG 1 面（スクロールあり）と、16x16 の 8bpp スプライト 24 個（透明色あり）です。合成の内側のループは IRAM に置き、テクスチャは RAM に置いています。flash の rodata から読む場合の速さは M1 で測ります。

DMA が効いていれば、pingpong はおおよそ `max(push, compose)` に近づきます。DMA がないか効いていなければ、`push + compose` に近づきます。

English supplement: with working DMA overlap, pingpong ≈ max(push, compose); without it, ≈ push + compose.

計測が終わると、結果が画面とシリアルログに出ます。BOOT を押すとスクロールのデモになり、2 秒ごとに fps をログに出します。もう一度 BOOT を押すと計測をやり直します。

## How To Run

M1 からは、既定ではデモが起動します。ベンチマークを動かすときは、`./scripts/idf-menuconfig.sh` の `Game app` で `M0 strip benchmark` を選んでからビルドします。

```bash
./scripts/idf-build.sh
```

```bash
./scripts/idf-flash-monitor.sh /dev/cu.usbserial-XXXX
```

クロックと DMA の組み合わせを変えるときは、`./scripts/idf-menuconfig.sh` の `CYD LCD` で `LCD SPI write clock (MHz)` と `Send pixels to the LCD with SPI DMA` を変えてから、もう一度ビルドして書き込みます。

## Baseline Decision

2026-12-07 時点では実機がないため、計測する前に次の設定を基準にして M1 に進みます。

- **SPI 40MHz、DMA あり**（sdkconfig.defaults の既定値）
- 40MHz は esp32_project の実機で動いている値
- DMA は esp32_project では使っておらず（`SPI_DMA_DISABLED`）、実機ではまだ確かめていない。表示が崩れるなどの問題が出たら、menuconfig で DMA を切る。コードは DMA なしでもそのまま動く（転送が終わるまで待つだけ）
- 80MHz は試さない。計測できるようになってから判断する
- M1 の fps の目標は、全画面を描き直す場面で 30fps とする（40MHz の転送時間 約 31ms から見積もった値）

English supplement: baseline chosen before measuring. 40 MHz is device-proven; DMA is not yet. If DMA misbehaves, turn CYD_LCD_USE_DMA off; no code change is needed.

## Results

実機で測った値をここに記録します。

| パネル | SPI | DMA | push | compose | serial | pingpong | heap | 備考 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| ST7789 | 40MHz | on | 30.80 ms | 3.17 ms | 33.99 ms | 31.01 ms（32.3fps） | 337KB（DMA 可能な最大ブロック 152KB） | 2026-12-07、チップ v3.1、flash は BOYA（generic ドライバ） |
| | 40MHz | off | | | | | | |
| | 80MHz | on | | | | | | 表示が崩れないかも確認する |

### Reading (2026-12-07)

- 40MHz、DMA on の 1 台だけを測った結果です。DMA off と 80MHz はまだ測っていません。
- pingpong（31.01ms）は push（30.80ms）とほぼ同じで、serial（33.99ms）は push + compose とほぼ同じです。DMA で送っている間に合成できていて、合成の時間はほぼ隠れています。
- 合成は 1 フレームで 3.17ms（帯 1 本あたり約 0.21ms）で、帯 1 本を送る時間（約 2.05ms）の 1 割ほどです。fps の上限を決めているのは SPI の転送で、CPU には合成の余裕がまだ大きくあります。
- M1 デモも同じ設定で 30.0fps、`render` 31.37ms、`dropped ticks` 0 でした（[m1_demo.md](m1_demo.md#results)）。

English supplement: on this unit DMA overlap works (pingpong ≈ push). Full-frame redraw is bus-bound at ~31 ms; compose uses ~10% of the per-strip bus time.

## Device Checklist

- [x] 40MHz、DMA on で起動し、計測結果の画面が出る（文字が読める、色がおかしくない）
- [ ] 計測中のチェック模様とスプライトの画面が崩れていない（帯の継ぎ目にずれやちらつきがない）
- [ ] BOOT でスクロールのデモになり、ログに fps が出る。もう一度 BOOT で計測に戻る
- [ ] 40MHz、DMA off でも同じように動く
- [ ] 80MHz、DMA on で表示が崩れないか。崩れる場合は、どう崩れるかを記録する
- [ ] 上の Results の表を埋める
