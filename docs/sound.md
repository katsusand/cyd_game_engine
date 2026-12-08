# Sound

## Overview

音の設計です。M3 で作ります。**この文書の内容はまだ実装していません**（エンジンの `ge_audio`、CYD 側の送信、シンセのファームは、これから作ります）。

CYD の外に自作のマイコンで 8 音の MIDI シンセを置き、CYD から UART で MIDI のメッセージを送って鳴らします。CYD の空きピンは CN1 の GPIO27 と GPIO22 だけで、UART パッド（[uart_pad.md](uart_pad.md)）が使っています。そこで **CYD の TX（GPIO27）1 本を、パッドとシンセの両方の RX に分けてつなぎ**、パッドの JVS 風のパケットに、シンセあて（アドレス 0x10）のパケットを混ぜて送ります。シンセは受けるだけで、何も送り返しません。

```text
  CYD (ESP32)                                                   UART pad (STM32C011)
 +--------------------+                                        +--------------------+
 | GPIO27 UART1 TX    |--[100R]--+---------------------------->| RX  (DST 0x01)     |
 | GPIO22 UART1 RX    |<---------|----------------------[100R]-| TX                 |
 | GND                |----------|----+----------------------->| GND                |
 +--------------------+          |    |                        +--------------------+
                                 |    |                         self-made synth (MCU)
                                 |    |                        +--------------------+
                                 +----|----------------------->| RX  (DST 0x10)     |
                                      +----------------------->| GND                |
                                                               | own power, amp, SP |
                                                               +--------------------+
```

音の時間は、画面の tick ではなく、UART を持つ入力タスクの問い合わせの周期（既定 4 ms）で進めます。BGM と効果音のシーケンサーは入力タスクで動き、処理落ちでフレームが遅れても BGM のテンポは崩れません。ゲームは update の中で命令（曲を鳴らす、効果音など）を出し、エンジンが tick の終わりにまとめて入力タスクに渡します。

決めたこと:

| 項目 | 内容 |
| --- | --- |
| 音源 | 外付けの自作シンセ（マイコン）。同時に 8 音 |
| 線 | パッドと同じ UART1（115200 bps 8N1）の TX を共有する。シンセへの帰りの線はない |
| 形式 | JVS 風のパケット（[uart_pad.md](uart_pad.md#packet-format)）。DST 0x10、中身は MIDI のバイト列 |
| タイミング | 入力タスクの問い合わせの周期（4 ms）で進める。BGM のテンポはフレームと無関係。効果音は tick の終わりから最大 4 ms と送信の時間 |
| シミュレーター | 音は鳴らさない。送るはずのバイト列をログに出し、`--export` でファイルに書く |
| CYD のスピーカー | 使わない（GPIO26 と基板のアンプ） |

English supplement: a self-made 8-voice MIDI synth (an MCU) listens on the same CYD UART1 TX line as the UART pad. The synth is node 0x10 in the JVS-like framing, receives only, and never transmits. Sound runs on the input task's 4 ms poll clock: the sequencer lives in the input task, and the game only sends commands, flushed once per tick.

### Why Not The CYD Speaker

- CYD の基板のスピーカー（GPIO26、内蔵 DAC の出力ピンでもある）で多チャンネルを鳴らすには、DAC を I2S 経由で連続出力し、ミキサーを ESP32 で回すことになる。core 0 の時間と DMA のバッファを取られ、音質も 8bit になる
- 外付けの I2S DAC は、空いているピンが足りない
- 外のシンセなら、ESP32 の仕事は 4 ms ごとに数十 byte 以下を送るだけで、音質と音色はシンセ側で自由に決められる

以前の案（LEDC の 1 音、後で DAC のミキサー）はやめます。必要になれば戻せるように、この節に理由を残します。

## Bus

- UART1、115200 bps、8N1、3.3V の TTL。パッドと同じ線、同じ設定です（[uart_pad.md](uart_pad.md#physical-layer)）
- CYD の TX の出口の 100Ω の先で、パッドの RX とシンセの RX に分ける。2 つの入力をつないでも、駆動の力は足りる
- シンセは送らない（TX をつながない）。CYD の RX はパッドだけのものです
- シンセの電源は自前にする（アンプとスピーカーで電流が大きいため、CN1 の 3.3V から取らない）。GND は CYD と共通にする
- シンセの RX は内部プルアップを有効にする（CYD の電源が切れたときやケーブルを抜いたときに、線が浮いてノイズを受けないように）
- シンセは、パッドの箱に入れても、CYD の近くに置いてもよい。どちらでも TX の線が分かれるだけです
- 帰りの線がないので、CYD はシンセがつながっているかを知りません。知る必要もありません（つながっていなければ音が出ないだけ）

English supplement: the TX line fans out after the 100 Ω series resistor to two receivers. The synth has its own power supply and a common GND, enables an internal pull-up on RX, and has no TX connection.

## Packet

パケットの形、エスケープ、LEN、SUM は UART パッドと同じです（[uart_pad.md](uart_pad.md#packet-format)）。

```text
E0 | 10 | LEN | CMD | ... | SUM
```

| アドレス | 相手 |
| --- | --- |
| 0x00 | ホスト（CYD） |
| 0x01 | パッド |
| 0x10 | シンセ |
| 0xFF | ブロードキャスト。**シンセは受けない** |

アドレスの範囲の決まり（返事ができる機器は 0x01〜0x0F、受けるだけの機器は種類ごとに 0x10〜0x1F）は [uart_pad.md](uart_pad.md#address-map) にあります。

- シンセは DST が 0x10 のパケットだけを受け、ほかは捨てる。ブロードキャストを受けないのは、パッドが未接続の間、CYD が約 1 秒ごとにリセット（`F0 D9`）をブロードキャストで送るためです（[uart_pad.md](uart_pad.md#disconnect-and-reconnect)）。これで音が切れないようにします
- パッドは DST が 0x01 と 0xFF のパケットだけを受ける（`pad_proto_pad_accepts()`）ので、シンセあてのパケットは無視します。パッドのファームは、自分あてでないパケットの受信エラー（SUM、あふれ）にも応答しない（STATUS `03`、`04` を返すと、CYD の RX に頼んでいない応答が来るため。[uart_pad.md](uart_pad.md#response)、`controller/stm32c011/App/pad_app.c`）
- 1 つのパケットの DATA（CMD を含む）は 32 byte 以下にする（`PAD_PROTO_MAX_DATA`）。パッドの受信の状態機械があふれないように、シンセあてでもこの大きさを守ります
- MIDI の `E0`（Pitch Bend）と `D0`（Channel Pressure）は、パケットの中ではエスケープされて `D0 DF`、`D0 CF` になる。シンセは元に戻してから MIDI として解釈する
- シンセのファームは、パケットの解析に `pad_proto` の decoder（`pad_proto_decoder_feed()`）を使える

English supplement: same framing as the pad. The synth accepts DST 0x10 only and ignores broadcast, because the host broadcasts F0 D9 about once a second while the pad is disconnected. DATA stays within PAD_PROTO_MAX_DATA (32) so the pad's decoder never overflows on synth packets.

### Example

ch 1 で C4（ノート 0x3C）をベロシティ 100 で鳴らす（`90 3C 64`）:

```text
E0 10 05 70 90 3C 64 B5
```

- LEN = 4（DATA: `70 90 3C 64`）+ 1 = 0x05
- SUM = 0x10 + 0x05 + 0x70 + 0x90 + 0x3C + 0x64 = 0x1B5 → 0xB5

## Commands

シンセあてのコマンドは次の 2 つです。番号は、JVS で使われていない範囲から選びました。

| DATA | 名前 | 内容 |
| --- | --- | --- |
| `70 midi...` | MIDI | MIDI のバイト列（1〜31 byte）。メッセージをパケットの境目で分けない |
| `71` | 初期化 | 全部の音を止め、シンセの状態（音色、音量、ピッチベンド、ランニングステータス）を起動時に戻す |

- 知らないコマンドのパケットは、まるごと捨てる（応答はしない）
- ランニングステータスは、1 つのパケットの中でだけ使える。シンセはパケットの始まりでランニングステータスを消す（パケットを取りこぼしても、次のパケットが正しく読めるように）。CYD は使わなくてもよい

### MIDI Messages

エンジンが送るのは次のメッセージだけです。シンセはこれらを受けられるようにします。

| メッセージ | バイト | 使い方 |
| --- | --- | --- |
| Note Off | `8n kk vv` | 音を止める |
| Note On | `9n kk vv` | 音を鳴らす。`vv` = 0 は Note Off と同じ |
| Control Change | `Bn cc vv` | 7 音量、11 エクスプレッション、120 All Sound Off、123 All Notes Off |
| Program Change | `Cn pp` | 音色を選ぶ |
| Pitch Bend | `En ll mm` | |

- SysEx（`F0`..`F7`）とリアルタイム（`F8`..`FF`）は送らない
- 音色の一覧、ドラムのチャンネル、8 音が足りないときにどの音を止めるか（ボイススチール）は、シンセの設計で決める。エンジンから見える約束はこの表だけです

## Timing

### Time Axis

音の時間は、画面の tick ではなく、**入力タスクの問い合わせの周期**（既定 4 ms、`CYD_PAD_UART_POLL_MS`）で進めます。UART を持つ入力タスクが、周期ごとにパッドへの問い合わせと音の送信を 1 回ずつ行います。

- BGM と効果音のシーケンサー（`ge_audio_player`）は入力タスクの中で動き、周期ごとに経過時間（ms）だけ進む。処理落ちでフレームが遅れても、BGM のテンポは崩れない
- 音を鳴らす時刻の粒度は 1 周期（4 ms）。tick の中の時刻を付けたコマンドは要らない
- ゲームは update の中で `ge_audio` を呼んで、命令（曲を鳴らす、止める、効果音、音量など）をためる。tick の終わりに、エンジンがその tick の命令をまとめて port に渡す（`ge_platform_t` の `sound_write`）。CYD では入力タスクとの共有のキューに入れるだけで、ゲームのタスクは待たない
- 効果音は、ゲームの出来事（画面）に付いて鳴るので、命令は tick ごとに届く。鳴り始めは次の周期で、遅れは最大 1 周期（4 ms）。効果音も短いシーケンス（複数の音、音程の変化）にでき、その中の時刻は周期で進む

English supplement: sound runs on the input task's poll clock, not on the frame tick. The game queues commands (play BGM, stop, play SE, volume) during update; the engine flushes them once per tick. The input task drains them and steps the sequencer by the poll period, so BGM tempo does not depend on the frame rate and timing resolution is one poll period (4 ms by default).

### Poll Cycle

```text
core 1: game task                     core 0: input task (cyd_pad_uart), every 4 ms
  tick N: update()                      1. take queued commands -> ge_audio_player
    ge_audio_play_se() ...              2. step the player by 4 ms -> MIDI bytes
  end of tick N:                        3. TX: switch read to 0x01 (7 B)
    sound_write(commands) -> queue      4. TX: one packet to 0x10 (<= 32 B)  | RX: pad reply
                                        5. wait for the pad reply (timeout 3 ms)
```

TX と RX は別の線なので、音のパケットを送っている間にパッドの応答を受けられます。問い合わせの要求を先に出し、パッドが応答を返している間に TX で音を送るので、1 周期の中で両方の向きが同時に働きます。

```text
time (ms)   0         1         2         3         4
TX          |req 0.61|---- synth packet <= 2.8 ----|   (idle)
RX                  |reply 0.78|                       (idle)
```

1 周期の TX（115200 bps、1 byte ≈ 87 µs）:

| 区間 | byte 数 | 時間 |
| --- | --- | --- |
| スイッチ読み出しの要求 | 7 | 約 0.61 ms |
| 音のパケット（エスケープした後で最大） | 32 | 約 2.8 ms |
| 合計 | 39 | 約 3.4 ms（4 ms に収まる） |

- パッドは、応答を送っている間も RX の割り込みで受け続けるので、音のパケットと重なっても取りこぼさない（`controller/stm32c011/App/pad_app.c`。送信はメインループ、受信は割り込み）
- 39 byte は UART のハードウェアの送信 FIFO（128 byte）に収まるので、送信のバッファがなくても `uart_write_bytes()` はすぐに戻る（[uart_pad.md](uart_pad.md#input-task)）。その後は応答を待つだけで、送信は FIFO が勝手に進める
- 応答の待ち（タイムアウト 3 ms）は、音のパケットを送り終える前に終わることがある。次の周期の要求は、前の周期の送信が終わってから FIFO に入るので、パケットが混ざることはない
- 音のパケットは、エスケープした後の大きさで 32 byte 以下にする。ヘッダーと SUM の 5 byte を除くと、MIDI は 1 パケットに 27 byte まで入る
- 容量は、MIDI で約 6.7 KB/s（標準の MIDI の 31250 bps = 3.1 KB/s の 2 倍強）。1 周期に Note On で 9 個。8 音のシンセには十分です
- パッドを無効にしても（音だけを使う）、入力タスクは同じ周期で 1 から 4 だけを行う
- パッドが未接続の間の初期化のやり直し（[uart_pad.md](uart_pad.md#disconnect-and-reconnect)）でも、音を止めない。応答を待つ間（`F1` で最大 20 ms など）も周期ごとに音を進めて送れるように、やり直しを周期ごとの 1 手順に分ける（M3 で `cyd_pad_uart` を直す）

English supplement: each poll cycle sends the 7-byte switch read first, then at most one 32-byte synth packet while the pad's reply comes back on RX, so TX and RX overlap. 39 bytes fit the 128-byte hardware TX FIFO, so the write returns at once and the task only waits for the reply.

### Packing And Overflow

1 周期に送れる MIDI は 27 byte です。和音の頭などで入りきらない分は、次の周期に回します（4 ms ずつ遅れる）。

- パケットに詰める順: `71`（初期化）、Note Off と Control Change、Program Change、Note On。止める音が遅れて鳴りっぱなしにならないように、止める方を先にする
- 送れていない MIDI が多くなったら（例 64 byte を超えたら、約 10 ms 分）、新しい Note On を捨てて数える。Note Off と CC は捨てない
- ゲームから入力タスクへの命令のキューは 256 byte 程度。入らない命令は捨てて数える
- 捨てた数はデモの統計のログに出す（`sound drop`）
- 起動したとき、シーンを切り替えたとき（任意）、ゲームが望むときに `71` を送り、シンセを止まった状態に戻す

### Latency

| 経路 | 遅れ |
| --- | --- |
| 効果音（ゲームの出来事から） | tick の終わりまで + 最大 1 周期（4 ms）+ 送信（最大 2.8 ms） |
| BGM | テンポはフレームと無関係。音符の時刻の揺れは最大 1 周期（4 ms）。和音が 27 byte を超えると、残りは 4 ms ずつ遅れる |

## Engine API

`components/engine/ge_audio/` に置きます。純粋な C で、ESP-IDF のヘッダーを使いません（host テストとシミュレーターで動かすため）。ゲームのタスクで使う側（`ge_audio`）と、入力タスクで動く側（`ge_audio_player`）に分けます。2 つの間は命令のバイト列だけでつながり、状態を共有しません。名前と形は実装のときに決めます。案:

```c
/* game side (core 1): records commands for the current tick */
void ge_audio_play_bgm(ge_audio_t *a, uint16_t bgm_id, bool loop);
void ge_audio_stop_bgm(ge_audio_t *a);
void ge_audio_pause_bgm(ge_audio_t *a, bool paused);
void ge_audio_play_se(ge_audio_t *a, uint16_t se_id);
void ge_audio_volume(ge_audio_t *a, uint8_t bgm, uint8_t se);
void ge_audio_midi(ge_audio_t *a, const uint8_t *msg, size_t len); /* raw, sent as is */
void ge_audio_reset(ge_audio_t *a);                                /* sends command 71 */

/* player side (input task, or the simulator) */
void   ge_audio_player_init(ge_audio_player_t *p, const ge_audio_bank_t *bank);
void   ge_audio_player_command(ge_audio_player_t *p, const uint8_t *cmd, size_t len);
size_t ge_audio_player_step(ge_audio_player_t *p, uint32_t elapsed_ms,
                            uint8_t *midi, size_t cap); /* MIDI bytes for this step */
```

- `ge_platform_t` に `sound_write(ctx, commands, len)` を足す（NULL なら音なし）。エンジンは tick の終わりに 1 回呼ぶ
- BGM と効果音のデータ（`ge_audio_bank_t`）は、ビルドのときに `tools/asset_conv` で SMF（標準 MIDI ファイル）から変換する（C の配列で rodata に置く）。時刻は ms 単位の差分で持つ。周期（`CYD_PAD_UART_POLL_MS`）を変えても作り直さなくてよいように、周期の単位にはしない
- `ge_audio_player_step()` は、経過時間だけ進めて、その間に来たイベントの MIDI を返す。時刻の端数は次の step に持ち越す
- BGM と効果音はチャンネルを分ける（例 BGM は ch 1..8、効果音は ch 9..16）。どのチャンネルに何を割り当てるかはゲームごとに決める。効果音を同じ ID で続けて鳴らしたときは、前のものを止めてから鳴らす
- BGM を止める、一時停止するときは、BGM のチャンネルの鳴っている音に Note Off を送る（プレイヤーが鳴らしている音を覚えている）

English supplement: ge_audio (game task) only records commands and is flushed once per tick through ge_platform_t.sound_write. ge_audio_player (input task on the device, main loop in the simulator) owns all sequencer state and is stepped by elapsed milliseconds. BGM and SE data are converted from SMF at build time with millisecond delta times.

## Kconfig

UART1 と入力タスクの持ち主は `cyd_pad_uart` のままにし、その中でパッドと音を別々に有効にします（[uart_pad.md](uart_pad.md#kconfig)）。

| 項目 | 既定値 | 内容 |
| --- | --- | --- |
| `CYD_PAD_UART_ENABLED` | n | UART1 と入力タスクを使う（パッドと音の共通の線） |
| `CYD_PAD_UART_PAD` | y | パッドに問い合わせる |
| `CYD_PAD_UART_SOUND` | n | シンセに音を送る |
| `CYD_PAD_UART_SOUND_QUEUE` | 256 | ゲームから入力タスクへの命令のキューの byte 数 |

- 音も GPIO27 を使うので、I2C ボタンとは同時に使えません（パッドと同じ）

## Simulator

- 音は鳴らさない。`sound_write` に来たバイト列をログに出す（`--verbose` などで切り替える。形は実装のときに決める）
- シミュレーターでも `ge_audio_player` を動かす。実時間ではなく仮想時間で進める: 1 フレームごとに、フレームの時間（60 Hz なら 16.67 ms）を周期（4 ms）の step に分けて進め、端数は次のフレームに持ち越す。これで書き出しが毎回同じになる
- `--export DIR` では、フレームの PNG と一緒に、step ごとの MIDI のバイト列を時刻（ms）付きのテキストで書く（例 `DIR/sound.txt`）。`diff -r` で音の回帰も比べられる

  ```text
  t 48: 90 3C 64
  t 300: 80 3C 00 C1 05
  ```

- 後で鳴らしたくなったら、シンセと同じ音源を純粋な C で書いて SDL のオーディオで鳴らす（シンセのファームと共有できる）。今は作らない

## Synth Requirements

自作のシンセのファームに求めることです。シンセのハードウェアとファームは、このリポジトリでは別の段階で決めます（[design.md](design.md#open-questions)）。

- UART 115200 bps 8N1、3.3V の TTL で受ける。RX の内部プルアップを有効にする
- [Packet](#packet) の形で受け、DST 0x10 だけを処理する。ブロードキャストは無視する
- SUM が合わないパケット、知らないコマンドは捨てる
- `E0` を見たら、受けている途中のパケットを捨てて新しく始める（パッドと同じ）
- `70` の中身を [MIDI Messages](#midi-messages) として解釈する。ランニングステータスはパケットの中だけ
- `71` で全部の音を止め、状態を起動時に戻す
- 同時に 8 音。足りないときに止める音はシンセが決める
- パケットが 4 ms おきに続けて来ても、取りこぼさない（1 byte ずつ割り込みか DMA で受ける）
- 届いたらすぐに鳴らす。時刻の管理は CYD 側で行う

## Code Layout

| 場所 | 内容 |
| --- | --- |
| `components/engine/ge_audio/` | ゲーム側の命令（`ge_audio`）と、BGM と効果音のシーケンサー（`ge_audio_player`）（予定、M3） |
| `components/platform/pad_proto/` | シンセあてのパケットを作る関数とアドレス 0x10 を足す（予定、M3） |
| `components/platform/cyd_pad_uart/` | 命令のキュー、問い合わせの周期で `ge_audio_player` を進めて送る（予定、M3） |
| `tools/asset_conv/` | SMF から BGM と効果音のイベント表（ms 単位）への変換（予定、M3） |
| `tools/sim/` | 仮想時間で `ge_audio_player` を進め、ログと `--export` の `sound.txt` に書く（予定、M3） |
| `test/host/` | 命令のバイト列、シーケンサーの時刻、パケットへの詰め方とあふれ方、シンセあてのパケット（予定、M3） |

## Device Checklist

実機で確かめる項目です（M3 の実装の後）。

- [ ] シンセをつながずに起動しても、デモが動く（音が出ないだけ）
- [ ] 効果音が、画面の動きと合って聞こえる（30 Hz と 60 Hz）
- [ ] BGM と効果音を同時に鳴らしても、パッドのボタンの読み取りが遅れない、エラーの数が増えない
- [ ] パッドを抜いている間（CYD が 1 秒ごとにリセットをブロードキャストする）も、音が途切れない
- [ ] パッドを抜き差ししても、シンセに雑音や鳴りっぱなしの音が出ない
- [ ] 8 音を超えて鳴らしても、鳴りっぱなしの音が残らない
- [ ] 処理落ちの場面でも、BGM のテンポが変わらない、音が鳴りっぱなしにならない
- [ ] `CYD_PAD_UART_POLL_MS` を変えても、BGM のテンポが変わらない
- [ ] `sound drop` の数が、ふつうの場面では 0 のまま
- [ ] I2C ボタンを有効にしていないことを確かめてから試す（同じピンのため）
