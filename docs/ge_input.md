# ge_input

## Overview

M2 の入力です。`ge_input` という 1 つのコンポーネントがあるわけではなく、入力元ごとの部品と `ge_core` の入力処理を合わせたものを、この名前で呼びます。ゲームが見るのは `ge_input_t`（ボタンのビットマスクとタッチの座標）だけです（[ge_core.md](ge_core.md#input)）。

| 部品 | 場所 | 役割 |
| --- | --- | --- |
| `ge_port_cyd` | `components/platform/ge_port_cyd` | BOOT、I2C エキスパンダー、タッチを読んで `ge_raw_input_t` にする。タッチ補正の保存と読み込み（NVS） |
| `xpt2046_softspi` | `components/platform/xpt2046_softspi` | タッチコントローラーの生の値（0..4095）を読む（esp32_project からコピー） |
| `cyd_buttons_i2c` | `components/platform/cyd_buttons_i2c` | I2C のエキスパンダーから外付けボタンを読む |
| `ge_touch_cal` | `components/engine/ge_touch_cal` | 生の値から画面座標への変換（`ge_touch_map_t`）と、補正の画面（シーン） |
| `ge_core` の touch pad | `components/engine/ge_core` | 画面上の長方形をボタンとして扱う（[ge_core.md](ge_core.md#touch-pad)） |

English supplement: there is no single ge_input component; this page describes the input path as a whole.

## Input Flow

```text
platform (ge_port_cyd)                      ge_core                         scene
  BOOT  -> GE_BTN_START          held (OR)
  I2C expander -> GE_BTN_*   ---------------+
  XPT2046 raw -> map -> touch_x/y           |
                                            v
                             touch pad: touch_x/y in a zone -> OR into held
                                            |
                                            v
                             edges: pressed / released from the previous tick
                                            |
                                            v
                                    update(ctx, engine, &ge_input_t)
```

1. プラットフォームの `read_input()` が、tick ごとに 1 回呼ばれる。BOOT（`GE_BTN_START`）と I2C エキスパンダーのボタンを OR した `held` と、タッチの状態を返す
2. エンジンが、タッチパッドの領域に入っているボタンを `held` に OR する
3. その結果と前の tick の `held` から、`pressed` と `released` を計算する
4. シーンの `update()` に `ge_input_t` を渡す

パッドのボタンも、本物のボタンと同じ `pressed` と `released` を持ちます。シーンは入力元を区別しません。

English supplement: all sources are OR-ed into one mask before edge detection, so a scene cannot tell a touch-pad press from a hardware button.

## Sources

| 入力元 | ボタン | いつ読むか |
| --- | --- | --- |
| BOOT (GPIO0) | `GE_BTN_START` | 毎 tick |
| タッチ | `touching`、`touch_x`、`touch_y`（補正済みの画面座標）、`touch_raw_x`、`touch_raw_y` | 毎 tick |
| タッチパッド | ゲームが登録した領域のボタン | エンジンが毎 tick |
| I2C エキスパンダー | `GE_BTN_UP` から `GE_BTN_SELECT` | 毎 tick（Kconfig で選んだときだけ） |
| UART パッド（M2b。コードは完了、実機の確認はこれから） | `GE_BTN_UP` から `GE_BTN_SELECT` | 入力タスクが tick と非同期に読み（既定 4 ms ごと）、毎 tick その結果を読む（Kconfig `CYD_PAD_UART_ENABLED` のときだけ）。[uart_pad.md](uart_pad.md) |

- タッチは `xpt2046_softspi_get_raw()` を毎 tick 1 回呼びます。ソフトウェア SPI なので、1 回の読み取りに何 µs かかるかを、起動時に 1 回だけ計ってログに出します（`touch read takes ... us`）
- 生の値を `ge_touch_map_t`（保存した補正、なければ既定の範囲）で画面座標に変え、画面の内側に切り詰めます
- タッチを無効にした設定（`CYD_TOUCH_ENABLED` なし）では、タッチは常に `touching = false` で、補正の画面も出ません
- UART パッドは、2 m 程度のケーブルでつなぐ外付けコントローラー用です（STM32C011、JVS 風のプロトコル）。I2C エキスパンダーと同じ GPIO27 と GPIO22 を使うので、同時には使えません（同じピンで両方を有効にすると、ビルドが `#error` で止まる）

## Touch Calibration

### When It Runs

補正の画面は、ゲームの前に次の場合だけ出ます（`ge_port_cyd_touch_cal_needed()`）。

- NVS に有効な補正がない（初回の起動、NVS を消した後、保存した値が使えないとき）
- 起動直後の「ブートウィンドウ」の間に BOOT を押し続けた（下の Rerun を参照）

保存した値が使える条件は、blob の大きさが 16 byte で、`touch_cal_params_valid()` と `ge_touch_map_init()` の両方を通ることです。通らなければ既定の範囲（Kconfig の `CYD_TOUCH_X/Y_MIN/MAX`）を使い、補正の画面を出します。どちらを使ったかは、起動ログの `touch calibration:` に出ます。

### Rerun

補正をやり直すには、次の順に操作します。

1. リセットボタンを押す（または電源を入れ直す）
2. 画面に「Hold BOOT: touch calibration」と出ている 1 秒の間に、BOOT を押し続ける（0.2 秒以上）。押した時点で補正の画面に進む

**リセットや電源投入のときに BOOT を押していてはいけません。** GPIO0 が Low のままリセットがかかると、ESP32 は書き込みモード（download mode）で起動し、アプリは動きません。必ずリセットの後に押します。

ブートウィンドウは `ge_port_cyd` の `GE_PORT_CAL_WINDOW_MS`（1000 ms）と `GE_PORT_CAL_HOLD_MS`（200 ms）で決まります。タッチが使えないとき（無効、または初期化に失敗）は、ウィンドウは出ません。補正を始めた後は、BOOT を離すまで待ってからシーンを始めるので、押しっぱなしの BOOT が START として数えられることはありません。

### Skip

タッチパネルが壊れている、または向きが合っていなくて補正を終えられないときのために、補正の画面では START（BOOT ボタン、または外付けボタンの START）を押すと、保存せずにゲームへ進みます（`START: SKIP` と画面の下に出ます）。動いているタッチの変換（保存した値、なければ既定の範囲）は変わりません。次の起動でも補正の画面が出ます（保存していないため）。補正の画面を始めたときにすでに押されている START は数えません。

English supplement: to rerun, press reset, then hold BOOT within the 1 s hint window (never hold BOOT during reset: that enters download mode). START in the calibration scene skips to the next scene without saving.

English supplement: calibration runs on first boot (no valid saved set) or when BOOT is held in the boot window; the saved set must be 16 bytes and pass touch_cal_params_valid() and ge_touch_map_init().

### Flow

補正の画面は `ge_touch_cal` のシーンです（`ge_touch_cal_scene.h`）。esp32_project の補正の流れをもとにしています。

1. 4 隅の目印を順に押す。これを 2 回（round 1 と round 2）繰り返す。短すぎる接触（3 tick 未満）は押したことにしない
2. 2 回分の値を `touch_cal_check_pair()` で調べる。失敗したら理由を短く出して、round 1 からやり直す

   | 表示 | 意味 |
   | --- | --- |
   | `INVALID` | 値の範囲、広がり、面積が足りない。または計算できない |
   | `ORIENTATION` | 向きが期待と違う（左右や上下が逆、押した順番が違う） |
   | `MISMATCH` | 2 回の結果が 16 px 以上ずれている（雑に押した） |

3. 通れば、2 回の平均から作った新しい補正で `SAVE` と `RETRY` のボタンを出す。ボタンの当たり判定は新しい補正を通して行うので、そのままではボタンを押せない補正は保存できない
4. `SAVE` を押すと、保存の関数（`ge_port_cyd_touch_cal_save`）が呼ばれ、続いて `ge_engine_replace()` でゲームのシーンに移る。`RETRY` を押すか、確認画面で 20 秒操作がなければ（`TIMEOUT`）、round 1 からやり直す

目印は画面の隅に出ます。位置はジオメトリ（`ge_touch_geom_t`）から決まるので、画面の向きの設定が変わっても、押す場所を画面で示します。

### Storage

| 項目 | 値 |
| --- | --- |
| NVS の namespace | `ge_input` |
| キー | `touch_cal` |
| 内容 | `uint16_t[8]` の blob（4 点の生の x, y。esp32_project と同じ並び） |

`ge_port_cyd_touch_cal_save()` は blob を書いて commit し、そのあと動いている補正に反映します。書き込みに失敗したときはエラーをログに出し、再起動するまでは新しい補正で動きます（次の起動でまた補正の画面になります）。

### Geometry From Kconfig

タッチの幾何は Kconfig から作ります（`ge_port_cyd_touch_geom()`）。

| 項目 | Kconfig |
| --- | --- |
| 画面の向き | `CYD_LCD_ROTATION`、`CYD_LCD_OFFSET_ROTATION` |
| タッチの向きの補正 | `CYD_TOUCH_OFFSET_ROTATION`（既定値 4） |
| 既定の生の範囲 | `CYD_TOUCH_X_MIN`、`X_MAX`、`Y_MIN`、`Y_MAX`（300、3900、400、3900） |

`CYD_TOUCH_OFFSET_ROTATION` の既定値は、esp32_project の実機に合わせて 4 にしています（コピー元の既定値は 0 です）。既存の `sdkconfig` は Kconfig の既定値から新しい項目を拾うので、`sdkconfig.defaults` だけでなく Kconfig 側の既定値も変えてあります。

## External Buttons: I2C Expander

### Kconfig

menuconfig の `CYD I2C buttons` で選びます。

| 項目 | 既定値 | 内容 |
| --- | --- | --- |
| chip | Off | Off / PCF8574 / TCA9555 / MCP23017 |
| I2C address | 0x20 | 7 bit |
| SDA GPIO | 27 | |
| SCL GPIO | 22 | |
| Bus clock | 400000 Hz | |
| I2C port | 0 | |

Off のときは何もしません。選んだのに、起動時に相手が応答しなければ、警告をログに出して無効のまま続けます（ゲームは外付けボタンなしで動きます）。読み取りに失敗した tick は 0（何も押していない）を返し、短いタイムアウト（5 ms）なので 1 フレームを止めません。

### Wiring

ピン割り当ては、design.md の案のとおりです。**実機の基板で要確認**です（[design.md](design.md#external-buttons-i2c-vs-uart)）。

| エキスパンダー | CYD | 注意 |
| --- | --- | --- |
| SDA | GPIO27（CN1） | 外付けの 4.7kΩ のプルアップが要る。モジュールに付いていることが多い |
| SCL | GPIO22 | 同上 |
| VCC | 3.3V | 5V にしない |
| GND | GND | |
| INT | GPIO35 | M2 では使わない（毎 tick 読む） |
| 各ボタン | エキスパンダーの入力ピンと GND の間 | 押すと GND につながる（active low） |

ESP32 側の内部プルアップも有効にしていますが、外付けがないときの代わりです。外付けのプルアップを付けてください。

English supplement: SDA/SCL need external ~4.7k pull-ups (usually on the module); the internal pull-ups are only a fallback. INT (GPIO35) is unused in M2.

### Button Map

エキスパンダーのビット番号は `GE_BTN_*` のビット番号と同じです。

| bit | ボタン |
| --- | --- |
| 0 | UP |
| 1 | DOWN |
| 2 | LEFT |
| 3 | RIGHT |
| 4 | A |
| 5 | B |
| 6 | C |
| 7 | D |
| 8 | E |
| 9 | F |
| 10 | START |
| 11 | SELECT |

- 8 ビットの PCF8574 は bit 0..7 だけ（UP から D まで）。E、F、START、SELECT は使えない（START は BOOT とタッチパッドで足りる）
- 16 ビットの TCA9555 と MCP23017 は、bit 0..11 を使う。bit 12..15 は無視する
- 1 ポート目（PCF8574 は唯一のポート、TCA9555 は port 0、MCP23017 は GPIOA）が bit 0..7、2 ポート目が bit 8..15

### Chips

| | PCF8574 | TCA9555 | MCP23017 |
| --- | --- | --- | --- |
| 入力の数 | 8 | 16（12 使う） | 16（12 使う） |
| 既定のアドレス | 0x20（A0..A2 で 0x20..0x27。PCF8574A は 0x38..） | 0x20（0x20..0x27） | 0x20（0x20..0x27） |
| 内部プルアップ | 弱い電流源（準双方向）。ボタンには足りるが、外付けを付けると安定する | あり（約 100kΩ） | あり。起動時に有効にする（GPPU） |
| 初期化 | 全ピンに 1 を書く | 設定レジスタを入力に、極性を 0 に | IODIR を入力に、極性を 0 に、プルアップを有効に（IOCON.BANK = 0 の既定の並び） |
| 読み方 | 1 byte | 入力レジスタ 0x00 から 2 byte | GPIOA（0x12）から 2 byte |

どのチップでも、モジュールのアドレス設定ピンを変えて 0x20 以外にしたときは、`CYD I2C buttons` の address を合わせます。

## Device Checklist

実機で確かめる項目です。外付けボタンの項目は、モジュールが届いてからです。

- [ ] NVS を消した後の最初の起動（`idf.py erase-flash` の後など）で、補正の画面が出る。ログに `touch calibration: default range` が出る
- [x] 4 点を 2 回押すと、確認の画面（SAVE と RETRY）が出る。目印を押した場所が、画面の位置と合っている
- [ ] 2 回目をわざと雑に押すと `MISMATCH` が出て、round 1 からやり直しになる
- [x] `SAVE` を押すとデモが始まる。再起動しても補正の画面が出ず、ログに `touch calibration: saved` が出る。タッチした場所と、デモの動きが合っている
- [ ] リセットを押した後、起動時の画面の「Hold BOOT: touch calibration」が出ている間（1 秒）に BOOT を押し続けると、補正の画面が出る。押さなければそのままデモが始まり、ヒントの文字が画面に残らない
- [ ] 補正の画面で BOOT（START）を押すと、保存せずにデモに進む。そのあと再起動すると、補正の画面がもう一度出る（保存していない場合）
- [ ] 補正を始めるために BOOT を押し続けたあとも、デモが勝手に一時停止にならない
- [ ] `RETRY` で round 1 からやり直せる
- [ ] デモの左下の方向パッドで、プレイヤーが動く。角のマスを押すと斜めに動く
- [ ] 右上の START の領域を押すと一時停止し、もう一度押すと再開する。一時停止の画面でも矢印の目印が見える
- [ ] BOOT でも、今までどおり一時停止と再開ができる
- [ ] ログの `touch read takes ... us` を記録する（毎 tick の読み取りの時間。30fps の 33ms の中でどれだけ使うかを見る）
- [ ] 80MHz、60Hz でも、タッチを読む分で fps が落ちない（`fps`、`dropped ticks` を見る）

外付けボタン（モジュールが届いてから。チップごとに 1 回ずつ）:

- [ ] モジュールをつながない状態で起動しても、警告のログが出るだけで、デモが動く
- [ ] PCF8574: ボタンを押すと、ビット番号の表のとおりに動く（bit 0..7）
- [ ] TCA9555: 同じく bit 0..11 が表のとおりに動く
- [ ] MCP23017: 同じく bit 0..11 が表のとおりに動く
- [ ] ボタンを押している間もフレームが止まらない（`dropped ticks` が増えない）

## Results

| 日付 | 項目 | 結果 |
| --- | --- | --- |
| 2026-12-08 | タッチ補正 | 実機で補正の画面を最後まで操作でき、保存できた |
| 2026-12-08 | タッチ | 補正の後、タッチの動きは良好 |

- 上の 2 つ以外の項目（MISMATCH、RETRY、BOOT でのやり直しと抜け方、方向パッドの斜め、`touch read takes`、80MHz での fps）は、まだ結果を記録していません
- 外付けボタンは、チップが届いてから確かめます
