# cyd_game_engine Design

この文書は、CYD (ESP32-2432S028R 系) 向けのスプライト型 2D ゲームエンジンの設計メモです。実装前の方針を決めるためのもので、数値のうち「要計測」と書いたものは M0 で実機の値に置き換えます。

English supplement: this is a pre-implementation design note. Figures marked 要計測 (to be measured) are estimates until milestone M0 replaces them with device measurements.

## Goals

- CYD 1 枚（追加の RAM なし）で動く、スプライトとタイルマップの 2D ゲームエンジンを作る
- 次の 4 種類のゲームを同じエンジンで作れるようにする
  - 固定画面アクション（シューティング、ブロック崩し、パズル）
  - スクロールアクション（横または縦スクロール）
  - RPG / ADV（タイルマップと日本語の会話テキスト）
  - タッチ主体のカジュアルゲーム
- Mac 上のシミュレーターで、実機と同じ合成コードを動かして開発できるようにする

## Non-goals

- ポリゴン、3D、回転拡大縮小（アフィン変換）は扱わない
- Wi-Fi、設定アプリ、アプリランチャーなど、esp32_project の製品向けの仕組みは持ち込まない
- 汎用 UI フレームワークは作らない。メニューやダイアログはゲーム側でスプライトとテキストレイヤーを使って描く

## Relationship to esp32_project

このリポジトリは esp32_project から独立しています。CYD の基盤コードは必要なものだけをコピーし、コピーした後は esp32_project と同期しません。esp32_project 側にゲーム用の変更を入れることもしません。

English supplement: one-time copy, no ongoing sync in either direction. Fixes found here may be ported back by hand only if they are general CYD fixes.

コピー元と方針は [Reused from esp32_project](#reused-from-esp32_project) にまとめます。

## Hardware Budget

| 項目 | 値 | 備考 |
| --- | --- | --- |
| SoC | ESP32 (Xtensa LX6 デュアルコア) | esp32_project は 160MHz。ゲームでは 240MHz にする |
| 内部 SRAM | 520KB | PSRAM なし。Wi-Fi を使わない構成の空きヒープは 250-300KB 程度の見込み（要計測） |
| Flash | 4MB, DIO 40MHz | esp32_project の設定。QIO や 80MHz にできるかは基板次第（要計測） |
| LCD | 320x240 RGB565、SPI2、書き込み 40MHz | パネルは ST7789 または ILI9341。TE（tearing effect）ピンはつながっていない |
| タッチ | XPT2046、ソフトウェア SPI | シングルタッチのみ |
| ボタン | BOOT (GPIO0) のみ | 追加のボタンは [Input](#input) を参照 |
| 音 | GPIO26 からアンプ経由でスピーカー | 使わない。音は外付けのシンセで鳴らす（[Audio](#audio)） |
| SD | SPI3（LCD とは別のバス） | 任意 |

### LCD Transfer Limit

全画面の転送量は 320 x 240 x 2 byte = 153,600 byte（1,228,800 bit）です。

- 40MHz では約 31ms かかるので、全画面を毎フレーム描き直すと **約 30fps が上限** になる
- 80MHz で書き込めれば約 15ms になる。ST7789 は 80MHz で動く個体が多いが、ILI9341 は仕様上 40MHz 前後が目安（要計測）
- esp32_project の `LGFX_CYD` は `dma_channel = SPI_DMA_DISABLED`。ゲームでは DMA を有効にして、転送中に CPU が次の帯を合成できるようにする

TE ピンがないので、パネルの走査と同期（VSync）が取れません。速いスクロールではティアリングが見えることがありますが、これは許容します。目立つ場合は帯を送る順序と速度で調整します。

English supplement: no TE line, so tearing is accepted rather than solved.

### Safety Margin

CYD は同じ型番でも、パネルの種類や部品の品質に個体差があります。そのため、ハードウェアの限界を狙った設定は既定値にしません。

- SPI の書き込みクロックは、esp32_project の実機で動いている 40MHz を既定値にする。80MHz などは、計測して問題がない個体で各自が選ぶ設定にとどめる
- DMA が問題を起こす個体では、menuconfig で切れるようにしておく。コードは DMA なしでも動く
- fps の目標は余裕を持たせる。全画面を描き直す場面は 30fps、1 フレームの処理時間は 33ms の枠を使い切らない前提で設計する
- 80MHz を選んだ個体では、全画面を描き直す場面で 50fps を目安にする。全画面の 60fps は目標にしない（2026-12-07 に決定。80MHz でも合成と転送の余裕が約 1ms しかないため。[m1_demo.md](m1_demo.md#compose-time)）
- ゲームは処理落ちしても壊れないようにする。ループは遅れた tick を最大 2 回まで追いかけ、残りは捨てる（[ge_core.md](ge_core.md)）

English supplement: defaults stay at device-proven values. Faster settings are opt-in per unit after measuring.

## Rendering

### Strip Compositing

全画面のフレームバッファ（150KB）は持ちません。画面を横長の帯（strip）に分け、帯ごとに合成して LCD に送ります。

- 帯のサイズは 320x16 の RGB565（10KB）にし、2 本でピンポンする（合計 20KB、DMA 可能な内部 RAM に置く）
- 帯 A を DMA で送っている間に、CPU が帯 B を合成する
- 1 フレームは 15 帯。各帯について、そこにかかる BG とスプライトだけを描く

English supplement: two DMA-capable 320x16 RGB565 line buffers, ping-pong. Compose strip N+1 while strip N is on the bus.

この方式はレトロゲーム機のライン単位の合成に近いです。合成の結果はフレームバッファ方式と同じですが、「前のフレームの画素を読み戻す」描き方（加算合成で積み重ねる描き方など）はできません。毎フレーム、全レイヤーをシーンの状態から描き直す前提です。

### Layers

下から順に、次の 3 種類のレイヤーを重ねます。

1. **BG（タイルマップ）**: 最大 2 面。タイルは 8x8 または 16x16 で、面ごとにスクロール量 (x, y) を持つ。2 面あれば遠景と近景で視差スクロールができる
2. **Sprite**: OAM 風のテーブルで管理する。1 エントリは位置、サイズ、画像 ID、パレット、左右上下の反転、優先度（BG のどの面より前に出すか）
3. **Text / UI**: 固定位置のテキストとウィンドウ。RPG の会話やスコア表示に使う。スクロールしない

上限の初期値は、スプライト 64 個、1 帯あたりスプライト 32 個です（M1 で計測して見直す）。

### Pixel Formats

- タイルとスプライトは **4bpp か 8bpp のインデックスカラー** で持ち、RGB565 のパレットで色を引く
  - flash の使用量が RGB565 の 1/4 から 1/2 で済む
  - パレットを差し替えるだけで、色違いの敵や点滅、フェードを作れる
- インデックス 0 は透明にする
- 画像データは flash の rodata に置く（メモリマップで読める）
- RGB565 の直接カラー画像は、タイトル画面の一枚絵など例外的な用途だけに許す

### Dirty Strips

フレームごとに、変化した帯だけを送ります。

- BG のスクロール量、パレット、タイルの書き換え、テキストの変更があれば、影響する帯を dirty にする
- スプライトは、前のフレームと今のフレームの矩形の両方が掛かる帯を dirty にする
- スクロール中は全帯が dirty になるので 30fps 前後、固定画面でスプライトが少しだけ動く場面は 60fps を狙える

English supplement: dirty tracking is per strip, not per pixel. A strip is either fully recomposed and sent, or skipped.

### LovyanGFX Usage

LovyanGFX はパネルドライバとしてだけ使います（初期化、`setWindow`、`pushImageDMA`、バックライト）。合成は自前のコードで行い、`LGFX_Sprite` は使いません。

理由:

- 合成コードを LovyanGFX から切り離しておけば、host テストとシミュレーターで同じコードをそのまま動かせる
- インデックスカラー、パレット、帯単位の dirty 管理を、ゲーム向けの形で最適化できる

### Performance Notes

- 1 フレームの画素数は 76,800 です。30fps で 2.3M 画素/秒になり、240MHz なら 1 画素あたり約 100 サイクルが使える。レイヤーの重なりを考えても足りる見込み（要計測）
- 合成の内側のループは IRAM に置く
- flash の rodata はキャッシュ経由で読むので、DIO 40MHz ではキャッシュミスが高くつく。よく使うタイルを RAM にコピーする仕組みは、計測して必要なら M1 以降に入れる

### Optional: Hardware Scroll

ST7789 と ILI9341 には、パネルの長辺（320 ライン）方向のハードウェアスクロール（VSCRDEF / VSCSAD）があります。横向きで使う CYD では、これが **横スクロール** になります。

これを使えば、横スクロールのときに新しく見える列だけを送ればよくなります。ただしスプライトや固定のテキストと組み合わせるのが難しいので、基本設計には含めません。横スクロールの性能が足りないときの選択肢として残します。

## Game Loop

- ゲームタスクは 1 つで、core 1 に固定する。Wi-Fi を使わないので、core 0 は入力と音のタスクに使う
- 固定タイムステップで回す。初期値は 30Hz、ゲームごとに 60Hz も選べる
- 1 ティックの流れ: `input poll -> update(dt) -> render`
  - `update` はゲームの状態だけを変え、描画しない
  - `render` は状態からレイヤー（スプライトテーブル、BG のスクロール量など）を組み立て、エンジンが帯を合成して送る
- 処理が間に合わないフレームは、update を最大 2 回まで追いかけて実行し、render は 1 回だけにする（処理落ちをスローモーションにしないため）
- シーン（タイトル、ゲーム本体、メニューなど）はスタックで管理する。`enter`、`update`、`render`、`leave` を持つ

English supplement: single game task pinned to core 1; fixed-step update decoupled from render; scene stack with enter/update/render/leave.

## Input

`ge_input` は（独立したコンポーネントではなく、`ge_core` の入力処理と各入力元の部品をまとめた呼び名です。[ge_input.md](ge_input.md)）、ゲームに対して次の 2 つだけを見せる抽象にします。

- ボタンのビットマスク（上下左右、A、B、Start、Select など）。「今押されている」「今フレームで押された」「今フレームで離された」の 3 つ
- タッチの状態（押されているか、補正済みの座標）

入力元（backend）は差し替えられるようにし、複数を同時に有効にしてビットマスクを OR で合成します。

| backend | 内容 | 時期 |
| --- | --- | --- |
| touch pad | 画面上の領域を方向キーやボタンとみなす仮想パッド | M2 |
| boot | BOOT ボタンを 1 つのボタン（Start など）に割り当てる | M2 |
| i2c expander | 外付けボタンを I2C の GPIO エキスパンダー（PCF8574、TCA9555、MCP23017）経由で読む | M2 |
| uart | STM32C011 のパッドから JVS 風のプロトコルで受け取る（[uart_pad.md](uart_pad.md)） | M2b |
| sim keyboard | シミュレーターでキーボードをボタンにする | M1 |

### Touch Pad Constraint

XPT2046 はシングルタッチです。「方向キーを押しながら A ボタン」のような同時押しはできません。2 点を押すと、2 点の中間あたりの座標が返ることがあります。アクションゲームでタッチパッドだけを使う場合は、この制約を前提に設計してください（例: 移動はタッチ、攻撃は自動）。

### External Buttons: I2C vs UART

外付けボタンは、置き場所で方式を分けます。

- **外付けコントローラー（ケーブル 2 m 程度）**: UART パッド。コントローラー側に STM32C011F4P6 を置き、JVS 風のプロトコルで CYD に送る（[uart_pad.md](uart_pad.md)）。M2b。線は RS-485 の差動の 4 線（全二重）にする（2026-12-13 に決定。下を参照）
- **本体の近く（筐体の中、数十 cm）**: I2C の GPIO エキスパンダー。M2 で実装済み（[ge_input.md](ge_input.md#external-buttons-i2c-expander)）

外付けコントローラーに UART を選ぶ理由:

- I2C はもともと基板の上の短い配線のための方式で、2 m のケーブルでは配線の容量で立ち上がりが鈍り、ノイズも拾いやすい。プルアップを強くしたりクロックを下げたりしても、安定するかは配線しだいになる
- I2C は、通信の途中でケーブルを抜き差しするとバスが固まることがある（SDA が Low のまま残る）。直すにはバスの回復処理が要る。UART は抜けても受信が止まるだけで、挿し直せばそのまま続く
- UART なら CYD 側は 2 本（TX、RX）で済み、全二重なのでバスの取り合いもない。ボタンの数は相手側のマイコンで決まり、CYD のピンは増えない
- 代わりに相手側にマイコンとファームが要る。STM32C011F4P6 は安く、ファームは小さい（GPIO を読んで応答を返すだけ）

UART の線を RS-485 の 4 線にする理由（2026-12-13 に決定。[uart_pad.md](uart_pad.md#physical-layer)）:

- 3.3V の TTL の UART では、送る側（CYD の TX）は何台にも分けられるが、返事の線（CYD の RX）を駆動できるのは 1 台だけ。2P のパッドなど、返事のできる機器を足せない
- 4 線の全二重なら、CYD → 各機器の組（下り）は CYD が常に駆動し、各機器 → CYD の組（上り）は返事をする機器が DE で自分の番だけ駆動する。CYD のピンは TX と RX の 2 本のままで、方向の切り替えも要らない
- 全二重のままなので、パッドの応答を受けながらシンセの音を送る 4 ms の周期の設計（[sound.md](sound.md#poll-cycle)）が変わらない。2 線の半二重は、CYD に DE の空きピンがなく、4 ms にも収まらないのでやめた
- 差動なので 2 m のケーブルでノイズに強い。各機器にトランシーバーが要る（3.3V の MAX3485 を、送信用と受信用に 2 個ずつ。シンセは受信用の 1 個。2026-12-13 に決定）。上りの組は誰も駆動していない間に浮くので、フェイルセーフのトランシーバーかバイアスの抵抗が要る
- パッドの DE は STM32C011 の USART1 のハードウェアの DE（PB6）。そのために START を PC15 に移し、状態 LED をなくした（`.ioc` とファームは 2026-12-13 に対応済み、基板はこれから）

電源とインターフェイスの基板（2026-12-13 に決定。[uart_pad.md](uart_pad.md#cyd-interface-board)）:

- CYD の横に、CYD 側の MAX3485 と電源を兼ねるインターフェイス基板を置く。USB-C で 5V を受け、CYD（P1 の VIN）とサウンドボードに 5V を送る
- 基板の LDO で 5V から 3.3V を作り、自分の MAX3485 とパッドに使う。CYD の CN1 からは GPIO27、GPIO22、GND だけをとり、CN1 の 3.3V は使わない
- サウンドボードには 5V と 4 線を、パッドには 3.3V と 4 線を送る（星形）。外とのつなぎはピンヘッダーで、コネクターは変換ケーブルで作る
- サウンドボード用の J6 は 1x8（5V、5V、GND、GND、DOWN_A、DOWN_B、UP_A、UP_B）。先頭の 6 ピンはサウンドボードの J1 と同じで、サウンドボードの J1 は上りも受ける 8 ピンにしてもらう
- パッド用の線のヘッダーは 1x7 で 3 番のピンを抜いたキー付き（3V3、GND、キー、DOWN_A、DOWN_B、UP_A、UP_B）。パッドのケーブルが 5V の J6 に挿さらないように
- サウンドボードの最大は約 0.6 A。5V の入口のポリスイッチは保持 1.5 A、J6 は 1 A。USB-C の電源は 5V で 2 A 以上

本体の近くにボタンを置くなら、I2C エキスパンダーの方が簡単です。

- I2C なら 2 本（SDA、SCL）で 8 から 16 個のボタンを読める。相手側にファームは要らず、ESP32 側は IDF 標準の I2C ドライバだけで済む
- 候補の IC は TCA9555（16 ビット）、MCP23017（16 ビット）、PCF8574（8 ビット）。M2 では 3 つとも Kconfig で選べる
- 400kHz なら、16 ビットを 1 回読むのは 0.1ms 程度。毎フレームのポーリングで十分速い

English supplement: use the UART pad (STM32C011, JVS-like protocol) for an external controller on a ~2 m cable; I2C over a long cable suffers from capacitance and noise and the bus can hang on hot-plug. Keep the I2C expander for buttons inside or right next to the case (tens of cm). The UART runs over 4-wire full-duplex RS-485 (decided 2026-12-13): the CYD always drives the down pair, replying nodes drive the shared up pair via DE, so more replying nodes can join without CYD pins or changes to the 4 ms poll cycle.

ピン割り当ての案（**実機の基板で要確認**）:

| 信号 | GPIO | コネクタ | 注意 |
| --- | --- | --- | --- |
| I2C SDA | 27 | CN1 | 外付けのプルアップ（4.7kΩ 程度）が要る。モジュールに付いていることが多い |
| I2C SCL | 22 | CN1 / P3 | 同上 |
| I2C INT（任意） | 35 | P3 | 入力専用ピンで内部プルアップがないので、外付けのプルアップが要る |
| UART1 TX（→ 下りの組） | 27 | CN1 | 送信用の MAX3485 の DI へ。DE と /RE は high に固定（[uart_pad.md](uart_pad.md#wiring)） |
| UART1 RX（← 上りの組） | 22 | CN1 / P3 | 受信用の MAX3485 の RO から。DE と /RE は low に固定。上りを終端するならバイアスの抵抗 |

UART パッドと I2C エキスパンダーは、CN1 の GPIO27 と GPIO22 を取り合うので、同時には使えません（Kconfig で片方だけを有効にします）。

GPIO21 は P3 に出ていますが、LCD のバックライトに使っているので使いません。

## Audio

詳細は [sound.md](sound.md) です。

- 外付けの自作シンセ（pico_synthesizer、XIAO RP2040。旋律用 8 音と PCM 8 音）に MIDI のメッセージを送って鳴らす。CYD の基板のスピーカー（GPIO26）は使わない。シンセ側は実装済み（2026-12-11）で、CYD 側は M3 でこれから作る
- 線は UART パッドの TX（GPIO27）を共有する。シンセは JVS 風のパケットのアドレス 0x10 だけを受け、送り返さない
- 音の時間は、画面の tick ではなく入力タスクの問い合わせの周期（4 ms）で進める。BGM のシーケンサーは入力タスクで動くので、処理落ちしても BGM のテンポは崩れない
- ゲームは update の中で `ge_audio` に命令（曲、効果音、音量）を出し、エンジンが tick の終わりにまとめて入力タスクに渡す。UART に書くのは入力タスクだけで、周期ごとにパッドへの問い合わせと 1 つの音のパケットを送る（パッドの応答を受ける間に TX で音を送る）
- 効果音は、シンセに定義（48 byte。合成 2 層と PCM 1 つ）を `72` で登録しておき、ch 16 の Note On 1 つで鳴らす（ch 15 は音程を変えて鳴らす）。旋律用は最大 2 音を BGM の譲ってよいチャンネル（CC 80 で曲ごとに指定）から奪い、終わったら戻す。PCM は効果音専用の 1 音を使う。この割り込みの処理はシンセが行う
- 音量の基準とソフトリミッターはシンセにある。Mac では、シミュレーターの `sound.txt` を pico_synthesizer の `render_wav` で WAV にして聞ける
- BGM はビルドのときに SMF から ms 単位のイベント表に変換する
- 以前の案（LEDC の 1 音、後で DAC のミキサー）はやめた（理由は [sound.md](sound.md#why-not-the-cyd-speaker)）

English supplement: sound is the self-made pico_synthesizer (RP2040, 8 melodic + 8 PCM voices) on the shared UART pad TX line (node 0x10). The BGM sequencer runs in the input task on the 4 ms poll clock; the game sends commands once per tick. Sound effects are 48-byte definitions loaded with command 72 and fired by one Note On on ch 16; the synth steals up to 2 voices from channels marked yieldable with CC 80 and restores the notes afterwards. The synth side is implemented; render_wav turns the simulator's sound.txt into a WAV on the Mac. The LEDC speaker and DAC mixer plans are dropped.

## Assets

ビルド時に変換します。ゲームの実行中に画像やマップを解析することはしません。

- `tools/asset_conv`（Python）を用意する
  - PNG（インデックスカラー）からタイル、スプライト、パレットに変換する
  - Tiled の JSON からタイルマップに変換する
  - 出力は C の配列（`const` で rodata に置く）
- アセットが大きくなって、コードの変更のたびの再ビルドや書き込みが重くなったら、アセットを専用の flash パーティションに置き、`esp_partition_mmap` で読む方式に移る
- 日本語フォントは、ゲームで使う文字だけを抜き出したビットマップフォントをビルド時に生成する
  - esp32_project の UI フォント（約 1.4MB）は持ち込まない
  - フォントのライセンス（OFL など）は、使うフォントを決めるときに確認する

## Storage

- セーブデータ、ハイスコア、タッチ補正の値は NVS に置く
- NVS の namespace とキーの一覧は、このリポジトリで新しく決める（esp32_project の `nvs_schema` は持ち込まない）

  | namespace | キー | 内容 |
  | --- | --- | --- |
  | `ge_input` | `touch_cal` | タッチ補正。`uint16_t[8]` の blob（[ge_input.md](ge_input.md#touch-calibration)） |

- SD カードは任意。ゲームのアセットやリプレイを SD から読む使い方は、必要になったら検討する

## Simulator

`tools/sim` で、Mac 上でゲームを動かします。

- SDL2 と LovyanGFX の `LGFX_SDL` を使う（esp32_project の `tools/cyd_sim` と同じ構成）
- エンジンの合成コードとゲームのコードは実機と同じものをコンパイルする。違うのは、帯を LCD に送る部分と入力元だけにする
- キーボードをボタンの入力元にし、マウスをタッチにする
- `--export DIR` で指定したフレームを PNG に書き出す。PNG を byte 単位で比較して、描画が変わっていないことを確かめる（回帰テスト）
- 入力を記録して再生する機能があれば、同じ入力から同じフレームを再現できる。M1 以降で検討する

## Repository Layout

```text
cyd_game_engine/
  components/
    platform/      CYD のハードウェア層（esp32_project からコピーしたもの）
      cyd_lcd/          LGFX_CYD クラス、パネル選択の Kconfig、帯の DMA 転送
      ge_port_cyd/      ge_core の ge_platform_t を CYD で実装したもの
      xpt2046_softspi/  タッチの読み取り
      cyd_buttons_i2c/  I2C エキスパンダーの外付けボタン（PCF8574、TCA9555、MCP23017）
      cyd_pad_uart/     UART パッドの CYD 側（入力タスク、M2b）。シンセへの音の送信も持つ（予定、M3）
      pad_proto/        UART パッドのパケット処理。純粋な C で、STM32 のファームと共有する（M2b）
      cyd_status_led/   RGB LED
      lovyangfx_wrapper/
    engine/        ゲームエンジン本体（ge_ で始まる）
      ge_core/     ゲームループ、シーンスタック、時間
      ge_gfx/      レイヤー、帯合成、dirty 管理（ハードウェアに依存しない）
      ge_font/     TEXT レイヤー用の内蔵ビットマップフォント
      ge_touch_cal/ タッチの生の値から画面座標への変換と、補正の画面（シーン）。補正の計算は touch_calibration_logic
      ge_audio/    MIDI の送信、効果音と BGM のシーケンサー（sound.md）
      ge_assets/   アセットの形式の定義と読み出し
    bench/
      m0_strip_bench/   M0 のベンチマーク（menuconfig で選んで起動する）
  games/
    <name>/        ゲームごとのコードとアセット
  controller/
    stm32c011/     UART パッドのファーム。CubeMX のプロジェクトはユーザーが作った。アプリは App/pad_app.c（M2b。uart_pad.md）
  main/            どのゲームを起動するかを選ぶ（menuconfig の Game app）
  third_party/
    lovyangfx_upstream/  git submodule
  tools/
    asset_conv/
    sim/
  test/host/
  docs/
```

`ge_gfx` はハードウェアに依存しないようにして、host テストとシミュレーターでそのまま動かします。ハードウェアに触るのは `components/platform/` だけです。

English supplement: engine/ must not include ESP-IDF driver headers; only platform/ touches hardware. This keeps ge_gfx host-testable.

## Reused from esp32_project

コピー元は esp32_project の main ブランチ（e8bb9a5 時点）です。ライセンスは両方とも Apache-2.0 です。

| コピー元 | 方針 |
| --- | --- |
| `components/support/lovyangfx_wrapper/` | そのままコピー |
| `components/platform/xpt2046_softspi/` | ほぼそのままコピー（依存は GPIO と ROM だけ）。違いは Kconfig `CYD_TOUCH_OFFSET_ROTATION` の既定値が 4 であること |
| `components/platform/cyd_status_led/` | そのままコピー。`app_diagnostics` への依存は外す |
| `components/platform/cyd_display/cyd_display.cpp` の `LGFX_CYD` クラス | 約 60 行だけ取り出して `cyd_lcd` にする。DMA を有効にする |
| `components/platform/cyd_display/Kconfig` | パネルの種類、ピン、offset、色順、反転の設定だけを残す |
| `components/platform/cyd_input/` の `touch_calibration_logic.c` | 補正の計算部分だけをコピー（host テストも一緒に）。`components/engine/ge_touch_cal/` に置いた |
| `sdkconfig.defaults`、`partitions.csv` | 雛形にする。Wi-Fi と UI フォントの設定は消し、パーティションは app と assets の配分を見直す |
| `scripts/idf-*.sh`、`test/host/run.sh` | 雛形にする |
| `third_party/lovyangfx_upstream` | 同じ URL を submodule として追加する |

持ち込まないもの: `cyd_display` 本体（画面モデル、キュー、widget の描画）、`cyd_input` 本体（イベントキューのタスク）、`cyd_ui`、`cyd_ui_fonts`、`app_shell`、`app_launcher`、Wi-Fi、時刻同期、設定アプリ、`nvs_schema`、`nvs_health`。

## Memory Budget

初期の見積もりです。M0 と M1 で実測値に置き換えます。

| 用途 | 見積もり | 備考 |
| --- | --- | --- |
| 帯バッファ x2 | 20KB | DMA 可能な内部 RAM |
| スプライトテーブル | 1KB | 64 エントリ x 16 byte |
| BG タイルマップ x2 | 16KB | 64x64 タイル x 2 byte x 2 面。大きいマップは flash に置き、表示範囲だけ RAM に持つ |
| パレット | 1KB | 16 色 x 16 本 x 2 byte |
| テキストレイヤー | 2KB | 40x15 文字 + 属性 |
| 音 | 2KB | 命令のキュー 256B と tick のバッファ、送れていない MIDI、シーケンサーの状態 |
| タスクのスタック | 16KB | ゲーム 12KB、入力 4KB（音の送信も入力タスクが行う） |
| 合計 | 約 58KB | 残りの約 200KB をゲームの状態に使える見込み |

## Milestones

| 段階 | 内容 | 終わりの条件 |
| --- | --- | --- |
| M0 | リポジトリの骨組み、`cyd_lcd`、帯の DMA 転送 | 実機で全画面を何 fps で送れるか測る（40MHz、80MHz、DMA の有無）。空きヒープを測る。手順と結果は [m0_benchmark.md](m0_benchmark.md) |
| M1 | `ge_gfx`（BG、スプライト、テキスト）、`ge_core`、シミュレーター | シミュレーターと実機で同じデモが動く。host テストで合成結果を確かめる。詳細は [ge_gfx.md](ge_gfx.md)、[ge_core.md](ge_core.md)、[sim.md](sim.md) |
| M2 | `ge_input`（タッチパッド、BOOT、I2C エキスパンダー、タッチ補正） | 実機で外付けボタンを読める。コードは完了（2026-12-07）、実機の確認はこれから。手順は [ge_input.md](ge_input.md#device-checklist)。I2C エキスパンダーの実機確認は M2b の後に回す |
| M2b | UART パッド（`pad_proto`、`cyd_pad_uart`、STM32C011 のファーム） | 実機で UART パッドのボタンを読める。CYD 側（`pad_proto`、`cyd_pad_uart`）と STM32 のファーム（`controller/stm32c011/App/pad_app.c`）のコードは完了（2026-12-08）、実機の確認はこれから。手順は [uart_pad.md](uart_pad.md#device-checklist) |
| M3 | `ge_audio`、シンセへの MIDI の送信 | 外付けのシンセで効果音と BGM を鳴らせる。シンセ側（pico_synthesizer）は実装済み（2026-12-11）、CYD 側はこれから。手順は [sound.md](sound.md#device-checklist) |
| M4 | サンプルゲーム | 固定画面シューター、横スクロール、RPG の会話デモがそれぞれ動く |

## Open Questions

- LCD の書き込みクロックの上限。ユーザーの ST7789 の 1 台では 80MHz で約 78 分間、表示の崩れも再起動もなく動いた（他の個体はまだ）。既定値は 40MHz、DMA ありのまま（[m0_benchmark.md](m0_benchmark.md#results)）
- DMA を有効にしたとき、空きヒープと転送速度がどう変わるか（1 台で確認済み: DMA on では転送と合成が重なる。空きヒープは DMA の有無で変わらず 337KB。[m0_benchmark.md](m0_benchmark.md#results)）
- flash を QIO や 80MHz にできるか（rodata の読み出し速度に効く）
- I2C エキスパンダーのどの型番を使うか。I2C は近距離用（本体の近くのボタン）になったので、優先度は下げる。手に入りやすい MCP23017 が有力（M2 では PCF8574、TCA9555、MCP23017 を選べる）
- STM32C011F4P6 のピン割り当ては、ユーザーが作った `controller/stm32c011/stm32c011.ioc` で決まった（USART1 は PC14 TX、PB7 RX。ボタンは PA0..PA8、PA11、PA12、PB6。PC15 は状態 LED）。残るのは PA14-BOOT0 の起動条件の確認（[uart_pad.md](uart_pad.md#stm32c011f4p6)）
- 効果音の定義を人が書く形式（`tools/asset_conv` が 48 byte の bank に変える元のファイル。YAML、JSON など）。シンセとの約束（定義の形、CC 80、ch 15 と 16、2 ms の制御の周期）は 2026-12-11 に確定した（[sound.md](sound.md#se-definition)）
- 日本語フォントに何を使うか（ライセンスと文字数）
