# UART Pad

## Overview

外付けコントローラー（UART パッド）の設計です。M2b で作ります。**この文書の内容はまだ実装していません**（CYD 側のドライバ、STM32 のファームのアプリ部分、host テストは、これから作ります。STM32 の CubeMX のプロジェクトだけは `controller/stm32c011/` にあります）。

外付けのボタンを 2 m 程度のケーブルでつなぎたいので、コントローラー側に STM32C011F4P6（TSSOP20）を置き、ボタンの状態を UART で CYD に送ります。I2C エキスパンダーを 2 m の I2C で引き回すと不安定になりやすいためです（理由は [design.md](design.md#external-buttons-i2c-vs-uart)）。

```text
  CYD (ESP32)                       4-wire cable (~2 m)              UART pad (STM32C011F4P6)
 +--------------------+                                             +-----------------------+
 | 3.3V          (CN1)|-------------------- 3.3V ------------------>| VDD                   |
 | GND           (CN1)|-------------------- GND --------------------| VSS                   |
 | GPIO27 UART1 TX    |--[100R]------------------------------------>| PB7  USART1 RX        |
 | GPIO22 UART1 RX    |<------------------------------------[100R]--| PC14 USART1 TX        |
 +--------------------+                                             | PA0..PB6: 12 buttons  |
                                                                    | PC15: status LED      |
                                                                    +-----------------------+
```

プロトコルは JVS のフレーミングとコマンドの番号を借りた「JVS 風」です。JVS との違いは次のとおりです。

| | JVS | UART パッド |
| --- | --- | --- |
| 物理層 | RS-485（差動）、115200 bps | 3.3V の TTL UART、115200 bps 8N1 |
| SENSE 線 | あり（アドレスの割り当てに使う） | なし |
| ノード | 複数をデイジーチェーン | 1 台だけ。アドレスは 1 に固定 |
| コマンド | 多数 | リセット、アドレス設定、ID、機能、スイッチ読み出しだけ（[Commands](#commands)） |

English supplement: "JVS-like" means JVS packet framing, escaping, checksum and command codes, but no SENSE line, a single node fixed at address 1, 3.3 V TTL UART instead of RS-485, and only a subset of commands.

## Physical Layer

- 3.3V の TTL UART、115200 bps、8N1（1 byte = 10 bit で約 87 µs）。全二重の 2 線ですが、使い方は CYD からの問い合わせとパッドの応答だけです（パッドから勝手に送ることはない）
- ケーブルは 4 線: 3.3V、GND、CYD TX → パッド RX、パッド TX → CYD RX。長さの目安は 2 m まで
- 各 TX の出口に直列に 100Ω を入れる（反射と、つなぎ間違えたときの電流を抑える）
- 信号線は GND と対にする（より線、またはフラットケーブルで信号と GND を交互に並べる）
- パッドは CYD の CN1 の 3.3V から給電する。STM32C011、プルアップ、状態 LED だけなので、電流は数 mA

## Wiring

### CYD

| 信号 | GPIO | コネクタ | 注意 |
| --- | --- | --- | --- |
| UART1 TX（→ パッド RX） | 27 | CN1 | 直列 100Ω |
| UART1 RX（← パッド TX） | 22 | CN1 | 内部プルアップを有効にする（未接続のときにノイズを拾わないため） |
| 3.3V | | CN1 | パッドの電源 |
| GND | | CN1 | |

**実機の基板で要確認**です。GPIO27 と GPIO22 は、I2C エキスパンダーの SDA と SCL（[ge_input.md](ge_input.md#external-buttons-i2c-expander)）と同じピンなので、UART パッドと I2C ボタンは同時には使えません（Kconfig で片方だけを有効にする）。

### STM32C011F4P6

TSSOP20 で、I/O のパッドは 18 本です。SWD（PA13、PA14）と NRST（PF2）を残し、ボタン 12 本、UART の 2 本、状態 LED の 1 本に使います（余りはない）。

割り当ては `controller/stm32c011/stm32c011.ioc` のとおりです（ユーザーが STM32CubeMX で決めた。この表と食い違うときは `.ioc` が正）。

| ピン | 用途 | User Label | 設定 |
| --- | --- | --- | --- |
| PB7 | USART1 RX（← CYD TX） | | AF0、内部プルアップ（下を参照） |
| PC14 | USART1 TX（→ CYD RX） | | AF0、直列 100Ω |
| PA0 | UP | `button_up` | 入力、内部プルアップ |
| PA1 | DOWN | `button_down` | 同上 |
| PA2 | LEFT | `button_left` | 同上 |
| PA3 | RIGHT | `button_right` | 同上 |
| PA4 | A | `button_A` | 同上 |
| PA5 | B | `button_B` | 同上 |
| PA6 | C | `button_C` | 同上 |
| PA7 | D | `button_D` | 同上 |
| PA8 | E | `button_E` | 同上 |
| PA11（PA9 とマルチボンド） | F | `button_F` | 同上 |
| PA12（PA10 とマルチボンド） | SELECT | `button_select` | 同上 |
| PB6 | START | `button_start` | 同上 |
| PC15 | 状態 LED | `status_led` | 出力、初期値 low（[Status LED](#status-led)） |
| PA13 | SWDIO | | 残す |
| PA14 | SWCLK（BOOT0 と兼用） | | 残す |
| PF2 | NRST | | 残す |

- ボタンは押すと GND につながる（active low）。基板に外付けのプルアップ（10kΩ 程度）があり、内部プルアップも保険として有効にしている
- PA11 と PA12 は、PA9 と PA10 が同じパッドにつながっている（マルチボンド。CubeMX では `PA11 [PA9]` のように出る）。PA9 と PA10 は設定せず、使わないままにする
- PC14 と PC15 は LSE（32.768 kHz の水晶）の端子と兼用で、出力の駆動力が小さい。TX の 1 本と LED には足りる見込みだが、LED の電流は 1〜2 mA 程度に抑える（直列の抵抗で決める）。許される電流はデータシートで確かめる
- PB7（USART1 RX）は内部プルアップを有効にしてある。つながっている間は CYD の TX が駆動するので要らないが、ケーブルを抜いたときに RX が浮いて、ノイズをでたらめなバイトとして受けないようにするため。TX（PC14）は自分で駆動するのでプルなし
- PA14-BOOT0 の起動条件（オプションバイトの設定によっては、起動時の PA14 の状態で起動先が変わる）は、書き込みのときにデータシートとオプションバイトで確かめる

English supplement: pins follow controller/stm32c011/stm32c011.ioc (source of truth). Buttons have external ~10k pull-ups plus internal pull-ups as insurance. Leave the multi-bonded PA9/PA10 unconfigured. PC14/PC15 are LSE pins with weak drive. PB7 (RX) has the internal pull-up so the line does not float when the cable is unplugged.

### Status LED

PC15 の LED で、パッドの状態を表します。

| 状態 | LED |
| --- | --- |
| 電源が入っていて、まだ問い合わせが来ていない | 点灯 |
| 接続中（問い合わせが続けて来ている） | 速い点滅（問い合わせを受けるたびに数え、約 100 ms ごとに反転） |
| 問い合わせが途絶えた（例 200 ms より長く来ない） | 遅い点滅（例 約 500 ms ごとに反転） |

- LED はパッドが自分で決める。CYD から LED を操作するコマンド（JVS の汎用出力、コマンド `32`）は、今は作らない

English supplement: on = powered, no poll yet; fast blink (toggle about every 100 ms while polls arrive) = connected; slow blink = no poll for a while (e.g. >200 ms). The JVS general-purpose output command (32) is not planned now.

## Packet Format

JVS と同じ形です。

```text
E0 | DST | LEN | DATA ... | SUM
```

| 項目 | 内容 |
| --- | --- |
| `E0` | SYNC。パケットの始まり |
| `DST` | あて先のアドレス。ホスト（CYD）0x00、パッド 0x01、ブロードキャスト 0xFF |
| `LEN` | DATA の byte 数 + 1（SUM の 1 byte を含む） |
| `DATA` | コマンド（要求）、または STATUS と REPORT（応答） |
| `SUM` | (`DST` + `LEN` + `DATA` の全 byte) & 0xFF。SYNC は含めない |

### Escape

SYNC より後ろ（DST から SUM まで）に `E0` か `D0` が出てきたら、次のように 2 byte に置き換えて送ります。受け取る側は `D0` を見たら、次の byte に 1 を足して元に戻します。

| 元の byte | 送る byte |
| --- | --- |
| `E0` | `D0 DF` |
| `D0` | `D0 CF` |

- LEN と SUM は、エスケープする前（元の byte）で数え、計算する
- 受け取る側は、エスケープの途中でも `E0` を見たら、それまでを捨てて新しいパケットを始める

English supplement: LEN and SUM are computed on unescaped bytes; escaping is applied to everything after SYNC, including SUM.

### Response

パッドの応答の DATA は、STATUS で始まります。

| STATUS | 意味 |
| --- | --- |
| `01` | 正常 |
| `02` | 未知のコマンド |
| `03` | SUM エラー |
| `04` | あふれ（受信や応答のバッファに収まらない） |

STATUS が `01` のときは、続いてコマンドごとに REPORT（`01` 正常、`02` パラメーターの誤り）と、そのコマンドのデータが並びます。1 つのパケットに複数のコマンドを入れてもよい（JVS と同じ）ですが、CYD は 1 つのパケットに 1 つのコマンドだけを入れて送ります。パッドは、自分のアドレス（0x01）とブロードキャスト（0xFF）以外にあてたパケットを無視します。

### Example

スイッチ読み出し（`20 01 02`）の要求（CYD → パッド、7 byte）:

```text
E0 01 04 20 01 02 28
```

- LEN = 3（DATA）+ 1 = 0x04
- SUM = 0x01 + 0x04 + 0x20 + 0x01 + 0x02 = 0x28

UP と A を押しているときの応答（パッド → CYD、9 byte）:

```text
E0 00 06 01 01 00 22 00 2A
```

| byte | 値 | 意味 |
| --- | --- | --- |
| DST | `00` | ホスト |
| LEN | `06` | DATA 5 byte + 1 |
| STATUS | `01` | 正常 |
| REPORT | `01` | 正常 |
| システム | `00` | 使わない（常に 0） |
| プレイヤー 1 byte0 | `22` | bit 5（UP）と bit 1（B1 = A） |
| プレイヤー 1 byte1 | `00` | |
| SUM | `2A` | 0x00 + 0x06 + 0x01 + 0x01 + 0x00 + 0x22 + 0x00 = 0x2A |

どちらの例にも `E0` と `D0` は出てこないので、エスケープは要りません。

## Commands

JVS のコマンドの番号をそのまま使い、そのうちの次のものだけを持ちます。

| 要求の DATA | 名前 | DST | 応答（STATUS `01` の後） |
| --- | --- | --- | --- |
| `F0 D9` | リセット | 0xFF | なし（応答しない） |
| `F1 addr` | アドレス設定 | 0xFF | REPORT `01`。`addr` が 1 以外なら REPORT `02` |
| `10` | ID | 0x01 | REPORT `01`、NUL 終端の文字列（例 `CYD-PAD;STM32C011;v1`） |
| `14` | 機能の問い合わせ | 0x01 | REPORT `01`、機能の一覧（下を参照） |
| `20 01 02` | スイッチ読み出し（プレイヤー 1 人、1 人あたり 2 byte） | 0x01 | REPORT `01`、システム 1 byte、プレイヤー 1 の 2 byte |

- リセットを受けると、パッドは受信の状態を初めに戻す。ボタンの読み取りは止めない
- アドレスは 1 に固定です。SENSE 線がないので、`F1` はアドレスを決めるためではなく、JVS と同じ手順で「つながっている」ことを確かめるために送ります。パッドは `F1` の前でも、DST が 0x01 の要求に応答します
- `20` の引数がプレイヤー 1 人、2 byte 以外なら REPORT `02` を返す
- 機能の一覧は JVS と同じ 4 byte ずつの並びで、`00` で終わります。UART パッドが返すのはスイッチの 1 項目だけです

  ```text
  01 01 0C 00   switch input: 1 player, 12 buttons
  00            end of list
  ```

- ボタン数の 12 は START、方向 4、B1..B7 を数えたものです（SERVICE は含めない）。JVS の I/O ボードとの数え方の厳密な一致は目指さない

English supplement: the pad answers DST 0x01 even before F1, so a hot-plugged pad works as soon as the host sends a switch read. F1 is kept only to follow the JVS start-up sequence.

## Button Map

JVS のプレイヤーのビット配置（1 = 押している）と `GE_BTN_*`（`components/engine/ge_core/include/ge_core.h`）の対応です。

| byte | bit | JVS | `GE_BTN_*` | GE の bit | パッドのピン |
| --- | --- | --- | --- | --- | --- |
| 0 | 7 | START | `GE_BTN_START` | 10 | PB6 |
| 0 | 6 | SERVICE | なし（常に 0） | | |
| 0 | 5 | UP | `GE_BTN_UP` | 0 | PA0 |
| 0 | 4 | DOWN | `GE_BTN_DOWN` | 1 | PA1 |
| 0 | 3 | LEFT | `GE_BTN_LEFT` | 2 | PA2 |
| 0 | 2 | RIGHT | `GE_BTN_RIGHT` | 3 | PA3 |
| 0 | 1 | B1 | `GE_BTN_A` | 4 | PA4 |
| 0 | 0 | B2 | `GE_BTN_B` | 5 | PA5 |
| 1 | 7 | B3 | `GE_BTN_C` | 6 | PA6 |
| 1 | 6 | B4 | `GE_BTN_D` | 7 | PA7 |
| 1 | 5 | B5 | `GE_BTN_E` | 8 | PA8 |
| 1 | 4 | B6 | `GE_BTN_F` | 9 | PA11 |
| 1 | 3 | B7 | `GE_BTN_SELECT` | 11 | PA12 |
| 1 | 2..0 | B8..B10 | なし（常に 0） | | |

- ボタンの名前 A..F は、パッドの User Label（`button_A`..`button_F`）に合わせている（JVS の B1..B6 の順）
- SERVICE と B8..B10 は、パッドは常に 0 を送り、CYD は無視する（空いているピンはないので、SERVICE は付けない）
- システムの byte（JVS ではテストボタンなど）は常に 0
- パッドの中ではボタンを `GE_BTN_*` と同じ並びで持たず、送るときに JVS の配置に並べ替える。CYD は受け取った 2 byte をこの表で `GE_BTN_*` に戻す

## Host Behavior

CYD 側（`cyd_pad_uart`）の動きです。パッドは、ゲームのタスク（フレームの tick）とは別の入力タスクで、tick と非同期に読みます。ゲームのタスクは UART を待たず、1 フレームを止めません。

### Input Task

- FreeRTOS のタスク `cyd_pad_uart` を core 0 に置く（[design.md](design.md#game-loop) で core 0 を入力と音のタスクに充てている。スタックは Memory Budget の「入力 4KB」）。優先度は idle より上で、具体的な値は実装のときに決める
- 決まった周期（既定 4 ms、約 250 Hz。Kconfig `CYD_PAD_UART_POLL_MS`）で、スイッチ読み出し（`20 01 02`）を送り、応答をタイムアウト付き（例 3 ms）で待つ。ESP-IDF の UART ドライバの読み出し（`uart_read_bytes()`）で待ってかまわない（ゲームのタスクではないため）
- 有効な応答なら、ボタンの状態を `GE_BTN_*` に直して、ゲームのタスクと共有する状態を更新する
- 周期は `vTaskDelayUntil()` で刻む（応答を待った時間の分だけ周期が延びないように）。ms 単位の周期にできるのは、`sdkconfig.defaults` で `CONFIG_FREERTOS_HZ=1000` にしてあるため（100 Hz だと 10 ms 単位になる）

1 回の問い合わせの時間（115200 bps 8N1 で 1 byte ≈ 87 µs）:

| 区間 | byte 数 | 時間 |
| --- | --- | --- |
| 要求 | 7 | 約 0.61 ms |
| 応答 | 9 | 約 0.78 ms |
| 合計（パッドの処理は数 µs） | 16 | 約 1.4 ms |

4 ms の周期に収まります。エスケープで byte が増えても（最悪で応答は 2 倍近く）、3 ms のタイムアウトの中に収まります。

### Shared State

入力タスクとゲームのタスクは、次の 2 つを共有します。どちらも `uint32_t` で、portMUX のクリティカルセクション（またはアトミック操作）で守ります。

| 名前 | 内容 |
| --- | --- |
| `held` | 最後に受け取ったボタンの状態 |
| `pressed_since_read` | ゲームが前に読んでから、押された（0 → 1 になった）ビットを OR でためたもの |

`cyd_pad_uart_read()` は、`port_read_input()`（`components/platform/ge_port_cyd/ge_port_cyd.c`）から tick ごとに 1 回呼ばれ、`held | pressed_since_read` を返して、`pressed_since_read` を 0 に戻します。これで、1 tick より短い押下も、少なくとも 1 tick は押していたように見えます。

例（60 Hz、tick は 16.7 ms ごと。A を 8 ms だけ押した）:

```text
time (ms)   0        5     13     16.7      33.3
tick        T0                    T1        T2
pad A       0        1------0
held        0        1      0      0         0
pressed_since_read   A (set at 5 ms) -> cleared at T1
read()      0                     A         0
ge_input    -                     pressed   released
```

T0 と T1 の間に押して離したので、T1 の時点の `held` は 0 ですが、`pressed_since_read` に A が残っているので、T1 で `pressed`、T2 で `released` になります。

### Latency

- tick の始まりに読む状態は、最大で「問い合わせの周期 + 1 回の往復」（約 4 + 1.4 ms）古い
- パッド側のチャタリング除去は、最初の変化をすぐに送るので遅れを足さない（GPIO を読む 1 ms の粒度だけ。[Controller Firmware](#controller-firmware)）
- ゲームが反応するのは次の tick で、これはフレームの周期そのもの（30 Hz で 33.3 ms、60 Hz で 16.7 ms）です。パッドが足す遅れではありません
- CYD 側ではチャタリング除去をしない。非同期に読んでいて、パッドがすでに除去しているため

English supplement: a dedicated input task on core 0 polls the pad every CYD_PAD_UART_POLL_MS (default 4 ms) with a blocking read and timeout; the game tick only reads shared state. cyd_pad_uart_read() returns held | pressed_since_read and clears the latter, so a tap shorter than one frame is still seen for one tick. Pad-added latency is about one poll period plus a 1.4 ms round trip.

### Startup

初期化も入力タスクの中で行うので、アプリの起動は止まりません。

1. リセット（`F0 D9`）を 2 回送る（JVS の手順と同じ。応答はない）。少し（例 10 ms）待つ
2. アドレス設定（`F1 01`）を送り、応答を待つ（例 20 ms まで）
3. ID（`10`）と機能（`14`）を読み、ログに出す（例 `pad: id "CYD-PAD;STM32C011;v1", 1 player, 12 buttons`）
4. 応答がなければ、警告をログに出し、未接続として続ける（ゲームはパッドなしで動く。I2C ボタンと同じ考え方）。見つかったのが後でも、そのときに ID と機能をログに出す

### Disconnect And Reconnect

- 応答のない問い合わせが続けて N 回（例 25 回、4 ms 周期で約 100 ms）になったら、未接続とみなして `held` と `pressed_since_read` を 0 にする（押しっぱなしのまま残らないように）。それより短い抜けでは、前の `held` を使い続ける
- 未接続の間は、入力タスクが約 1 秒ごとに初期化（リセット 2 回、`F1 01`）をやり直す。応答が来たら接続に戻り、ログに出す
- SUM エラー、STATUS が `01` 以外、形の合わない応答、タイムアウトの数を数え、取り出せるようにする（`cyd_buttons_i2c_error_count` と同じ考え方）

### Combining

今と同じ OR です。

```c
held = BOOT | cyd_buttons_i2c_read() | cyd_pad_uart_read();
```

`cyd_pad_uart_read()` は、無効のときと未接続のときに 0 を返します。

## Controller Firmware

STM32C011 のファームの方針です。

- クロックは HSI48 を 4 で割った 12 MHz（SYSCLK、AHB、APB、USART1 とも 12 MHz。外付けの水晶は使わない）。115200 bps の誤差は約 0.16% で、UART には十分。ボタンを 1 ms ごとに読み、1 byte ずつ割り込みで受けるだけなので、速さも足りる
- 1 ms ごと（SysTick など）に 12 本の GPIO を読む
- チャタリングの除去は、最初の変化をすぐに確定し、そのピンのそれ以降の変化を 5 ms 無視する（lock-out、eager debounce）。除去のために遅れることはない。押した状態は少なくとも 5 ms 続いて見えるので、4 ms 周期の問い合わせで取りこぼさない
- USART1 の受信割り込みで 1 byte ずつ受け取り、状態機械でパケットを組み立てる（`pad_proto` の逐次解析）
- パケットがそろったら、確定済みのボタンの状態から応答をすぐに組み立てて送る
- ドライバは LL を使う（HAL は使わない）

English supplement: eager debounce: the first edge is reported at once and further changes on that pin are ignored for 5 ms, so debouncing adds no latency.

## Code Layout

実装するときの案です。`controller/stm32c011/` の CubeMX のプロジェクト以外は、まだありません。

| 場所 | 内容 |
| --- | --- |
| `components/platform/pad_proto/` | パケットの組み立て、エスケープ、SUM、逐次解析（状態機械）。純粋な C で、ESP-IDF のヘッダーを使わない。CYD、STM32 のファーム、host テストで共有する |
| `components/platform/cyd_pad_uart/` | ESP-IDF の UART ドライバを使う CYD 側の部品。入力タスク `cyd_pad_uart` と `cyd_pad_uart_read()` などを持つ |
| `controller/stm32c011/` | STM32 のファーム。CubeMX のプロジェクトはユーザーが作った（下を参照）。アプリのコードはこれから |
| `test/host/test_pad_proto.c` | `pad_proto` の host テスト。`test/host/run.sh` に `cyd_buttons_i2c_logic` と同じ形で加える |

シミュレーターは変えません（キーボードがボタンのまま）。

### Kconfig

menuconfig の `CYD UART pad` で選びます。命名は `components/platform/cyd_buttons_i2c/Kconfig` にならいます。

| 項目 | 既定値 | 内容 |
| --- | --- | --- |
| `CYD_PAD_UART_ENABLED` | n | UART パッドを使う |
| `CYD_PAD_UART_PORT` | 1 | UART の番号 |
| `CYD_PAD_UART_TX_GPIO` | 27 | CYD の TX |
| `CYD_PAD_UART_RX_GPIO` | 22 | CYD の RX |
| `CYD_PAD_UART_BAUD` | 115200 | |
| `CYD_PAD_UART_POLL_MS` | 4 | 入力タスクがパッドに問い合わせる周期（範囲 例 2..20 ms）。5 ms より長くすると、パッドの lock-out（5 ms）より短い押下を取りこぼすことがある |

I2C ボタンと同じピンなので、両方を有効にしたときは、ビルドか起動時に止める（どちらにするかは実装のときに決める）。

### STM32CubeMX Settings

`controller/stm32c011/` は、ユーザーが STM32CubeMX（6.19.0、STM32Cube FW_C0 V1.4.1）で作りました（エージェントは作らず、生成し直さない）。設定は `stm32c011.ioc` のとおりで、要点は次のとおりです。

| 項目 | 設定 |
| --- | --- |
| MCU | STM32C011F4P6（TSSOP20） |
| Project Manager の Toolchain / IDE | CMake（`cmake/gcc-arm-none-eabi.cmake` と `cmake/starm-clang.cmake` が生成される） |
| Code Generator のライブラリのコピー | 必要なファイルだけ |
| Advanced Settings のドライバ | LL（RCC、GPIO、USART1、CORTEX_M0+） |
| RCC / クロック | HSI48 / 4 = SYSCLK 12 MHz（AHB、APB も 12 MHz） |
| SYS | Debug: Serial Wire（PA13、PA14 を SWD に残す） |
| USART1 | Asynchronous、115200 bps、8 bit、パリティなし、ストップ 1 bit。TX = PC14、RX = PB7（どちらも AF0）。NVIC で USART1 の割り込みを有効 |
| GPIO（ボタン 12 本） | [Wiring](#stm32c011f4p6) の表のピンを GPIO_Input、Pull-up。User Label は `button_up` など |
| PC15 | GPIO_Output、初期値 low、User Label `status_led` |
| PB7 のプル | Pull-up（ケーブルを抜いたときに RX が浮かないように。[Wiring](#stm32c011f4p6)） |

CMake なので、arm-none-eabi-gcc でのビルドと、STM32CubeIDE での利用を両立できる見込みです。LL と CMSIS は CubeMX が `Drivers/` に生成します。

### Adding pad_proto

CubeMX で生成した後に、次のように足します。

- CubeMX が生成したコードは、`/* USER CODE BEGIN */` と `/* USER CODE END */` の区画の外を手で直さない（作り直したときに消えるため）
- アプリのコードは別のファイル（例 `App/pad_app.c`）に置き、`main.c` の USER CODE の区画から呼ぶ（初期化と、メインループ）
- `pad_proto` とアプリのファイルは、トップの `CMakeLists.txt` の、ユーザー用に空けてある場所に足す。生成された `CMakeLists.txt` には USER CODE の区画はなく、代わりに `target_sources` の `# Add user sources here`、`target_include_directories` の `# Add user defined include paths`、`target_compile_definitions` の `# Add user defined symbols` などのコメントがある（ファイルの先頭のコメントのとおり、CubeMX はこのファイルを最初に 1 回だけ生成し、作り直さない）。ここで `../../components/platform/pad_proto/` のソースとインクルードのパスを加える。CubeMX が作り直す `cmake/stm32cubemx/CMakeLists.txt` は直さない
- 割り込みのハンドラ（`stm32c0xx_it.c`）では、USER CODE の区画から `pad_app` の関数を呼ぶ

English supplement: never edit CubeMX-generated C code outside USER CODE blocks; put app code in separate files. The top-level CMakeLists.txt is generated once and has "# Add user sources here" style slots instead of USER CODE blocks: add pad_proto from ../../components/platform/pad_proto/ there, not in cmake/stm32cubemx/.

## Bring-up Without The Controller

STM32 の基板ができる前に、CYD 側を確かめる案です。

- 3.3V の USB シリアル変換を、CYD の GPIO27（変換の RX へ）、GPIO22（変換の TX へ）、GND につなぐ。電源は CYD と変換の両方から入れない（3.3V はつながない）
- PC 上の小さなスクリプト（例 Python と pyserial）でパッドのふりをする。要求を解析して、ID、機能、スイッチ読み出しに応答し、キーボードでボタンの状態を変える
- 同じスクリプトで、SUM の誤り、エスケープの入った応答、応答しない時間を作り、CYD のエラー数と未接続の扱いを確かめる

## Device Checklist

実機で確かめる項目です（M2b の実装の後）。

- [ ] パッドをつながずに起動しても、警告のログが出るだけで、デモが動く
- [ ] パッドをつないで起動すると、ID と機能（1 player、12 buttons）がログに出る
- [ ] 12 ボタンが全部、[Button Map](#button-map) のとおりに効く
- [ ] 方向キーと A などの同時押しが効く
- [ ] 状態 LED（PC15）が、電源だけで点灯、接続中は速い点滅、CYD を止めると遅い点滅になる（[Status LED](#status-led)）
- [ ] CYD とのケーブルを抜いたパッドが、RX のノイズで誤動作しない（LED が遅い点滅のまま）
- [ ] パッドを挿し直したとき（3.3V も一緒につながる）に、CYD がリセットしない（突入電流で電圧が下がらない）
- [ ] 動かしている途中でパッドを抜くと、押していたボタンが残らない（`held` が 0 になる）。挿し直すと、約 1 秒で復帰し、ログに出る
- [ ] 2 m のケーブルで、エラーの数が増えない（数分ボタンを押し続けて確かめる）
- [ ] パッドをつないでも、入力タスクで fps が落ちない（30 Hz と 60 Hz で `fps`、`dropped ticks` を見る）
- [ ] 1 フレームより短く、ボタンを軽くたたいても、ゲームで押したことになる（60 Hz で試す）
- [ ] 問い合わせの周期とエラーの数がログに出る（起動時に 1 回、またはデモの統計のログと同じく定期的に）
- [ ] I2C ボタンを有効にしていないことを確かめてから試す（同じピンのため）
