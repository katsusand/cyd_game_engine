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

音は画面に付いてくるものなので、鳴らすタイミングはゲームの tick（フレーム）に合わせます。ゲームが update の中で鳴らした音は、tick の終わりにまとめて送ります。

決めたこと:

| 項目 | 内容 |
| --- | --- |
| 音源 | 外付けの自作シンセ（マイコン）。同時に 8 音 |
| 線 | パッドと同じ UART1（115200 bps 8N1）の TX を共有する。シンセへの帰りの線はない |
| 形式 | JVS 風のパケット（[uart_pad.md](uart_pad.md#packet-format)）。DST 0x10、中身は MIDI のバイト列 |
| タイミング | tick と同期。遅れは最大で 1 tick と数 ms |
| シミュレーター | 音は鳴らさない。送るはずのバイト列をログに出し、`--export` でファイルに書く |
| CYD のスピーカー | 使わない（GPIO26 と基板のアンプ） |

English supplement: a self-made 8-voice MIDI synth (an MCU) listens on the same CYD UART1 TX line as the UART pad. The synth is node 0x10 in the JVS-like framing, receives only, and never transmits. Sound events from a tick are flushed at the end of that tick.

### Why Not The CYD Speaker

- CYD の基板のスピーカー（GPIO26、内蔵 DAC の出力ピンでもある）で多チャンネルを鳴らすには、DAC を I2S 経由で連続出力し、ミキサーを ESP32 で回すことになる。core 0 の時間と DMA のバッファを取られ、音質も 8bit になる
- 外付けの I2S DAC は、空いているピンが足りない
- 外のシンセなら、ESP32 の仕事は 1 tick に数十 byte を送るだけで、音質と音色はシンセ側で自由に決められる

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

- `72` は将来のために空けておく（tick の中の時刻を付けた MIDI。[Timing](#timing) の粒度が足りなくなったとき）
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

### From Game To Wire

```text
core 1: game task                          core 0: input task (cyd_pad_uart)
  tick N: update()                           every 4 ms:
    ge_audio_note_on() ... -> tick buffer      send switch read (7 B) to 0x01
  end of tick N:                               send one 0x10 packet (<= 32 B) if queued
    port sound_write(bytes) -> queue           wait for the pad reply on RX
```

- ゲームは update の中で `ge_audio` を呼ぶ。`ge_audio` はその tick の MIDI のバイト列をためる
- tick の終わりに、エンジンがその tick の分をまとめて 1 回 port に渡す（`ge_platform_t` の `sound_write`）。CYD では、入力タスクとの共有のキューに入れるだけで、ゲームのタスクは待たない
- UART に書くのは入力タスクだけです（パケットの途中に別の送信が割り込まないように）。入力タスクは、4 ms の周期ごとに、スイッチ読み出しの要求の直後に、音のパケットを 1 つ送る
- TX と RX は別の線なので、音のパケットを送っている間にパッドの応答が来てもぶつからない

1 周期の TX（115200 bps、1 byte ≈ 87 µs）:

| 区間 | byte 数 | 時間 |
| --- | --- | --- |
| スイッチ読み出しの要求 | 7 | 約 0.61 ms |
| 音のパケット（エスケープした後で最大） | 32 | 約 2.8 ms |
| 合計 | 39 | 約 3.4 ms（4 ms に収まる） |

- 音のパケットは、エスケープした後の大きさで 32 byte 以下にする（CYD がパケットを作るときに、メッセージを足して超えるなら、次のパケットに回す）。ヘッダーと SUM の 5 byte を除くと、MIDI は 1 パケットに 27 byte まで入る
- 容量は、MIDI で約 6.7 KB/s（標準の MIDI の 31250 bps = 3.1 KB/s の 2 倍強）。60 Hz なら 1 tick に約 110 byte、Note On で約 36 個。8 音のシンセには十分です
- パッドを無効にしても（音だけを使う）、入力タスクは同じ周期で音のパケットだけを送る
- パッドが未接続の間の初期化のやり直し（[uart_pad.md](uart_pad.md#disconnect-and-reconnect)）でも、音を止めない。応答を待つ間（`F1` で最大 20 ms など）も 4 ms ごとに音のパケットを送れるように、やり直しを周期ごとの 1 手順に分けるか、待ちの間に送る（M3 で `cyd_pad_uart` を直す）

### Latency And Granularity

- tick の終わりから送り始めるまで、最大 4 ms（周期）。1 tick の分が 1 パケットに入らなければ、残りは次の周期になる（1 パケットあたり 4 ms ずつ遅れる）
- 音を鳴らす時刻の粒度は tick（30 Hz で 33 ms、60 Hz で 16.7 ms）です。効果音には十分です。BGM で細かい音符（例 BPM 150 の 32 分音符 = 50 ms）が揺れて聞こえるなら、60 Hz にするか、将来の `72`（tick の中の時刻付き）を使う

English supplement: one synth packet (at most 32 bytes after escaping) goes out right after each 4 ms switch read, so a poll cycle uses about 3.4 ms of TX. Effective MIDI bandwidth is about 6.7 KB/s. Timing granularity is one tick; command 72 is reserved for sub-tick timestamps if that proves too coarse.

### Queue Overflow

- CYD の送信キューは 1 KB 程度（MIDI のメッセージ単位）
- キューが残り少なく（例 128 byte 未満）なったら、新しい Note On と Program Change を捨てて数える。Note Off と Control Change は残りを使って入れる（音が鳴りっぱなしにならないように）
- それでも入らないときは捨てて数える。数はデモの統計のログに出す（`sound drop`）
- 起動したとき、シーンを切り替えたとき（任意）、ゲームが望むときに `71` を送り、シンセを止まった状態に戻す

## Engine API

`components/engine/ge_audio/` に置きます。純粋な C で、ESP-IDF のヘッダーを使いません（host テストとシミュレーターで動かすため）。名前と形は実装のときに決めます。案:

```c
/* low level: appends MIDI bytes to the current tick */
void ge_audio_note_on(ge_audio_t *a, uint8_t ch, uint8_t note, uint8_t vel);
void ge_audio_note_off(ge_audio_t *a, uint8_t ch, uint8_t note);
void ge_audio_program(ge_audio_t *a, uint8_t ch, uint8_t program);
void ge_audio_cc(ge_audio_t *a, uint8_t ch, uint8_t cc, uint8_t value);
void ge_audio_pitch_bend(ge_audio_t *a, uint8_t ch, int16_t bend);
void ge_audio_reset(ge_audio_t *a); /* sends command 71 */

/* sequencer: advanced once per tick by the engine */
void ge_audio_play_se(ge_audio_t *a, uint16_t se_id);
void ge_audio_play_bgm(ge_audio_t *a, const ge_bgm_t *bgm, bool loop);
void ge_audio_stop_bgm(ge_audio_t *a); /* note-offs for the BGM channels */
```

- 効果音は ID で鳴らす。効果音と BGM はチャンネルを分ける（例 BGM は ch 1..8、効果音は ch 9..16）。どのチャンネルに何を割り当てるかはゲームごとに決める
- BGM は、ビルドのときに `tools/asset_conv` で SMF（標準 MIDI ファイル）から tick 単位のイベント表に変換する（C の配列で rodata に置く）。tick の周期（30 Hz、60 Hz）は変換のときに指定する
- シーケンサーは tick ごとに進み、その tick のイベントを送る。処理落ちで update を追いかける tick（`GE_MAX_TICKS_PER_FRAME`）でも、tick ごとに進む。捨てた tick（`dropped_ticks`）の分は、BGM を止めないように、イベントをまとめて送る（Note On を省き、Note Off と CC だけ送る、などは実装のときに決める）
- `ge_platform_t` に `sound_write(ctx, bytes, len)` を足す（NULL なら音なし）。エンジンは tick の終わりに 1 回呼ぶ。中身は MIDI のバイト列（`71` は特別な値で表す。形は実装のときに決める）

English supplement: ge_audio is pure C. Game code calls it during update; the engine flushes each tick's bytes through an optional ge_platform_t.sound_write callback. BGM comes from SMF converted at build time into per-tick event tables.

## Kconfig

UART1 と入力タスクの持ち主は `cyd_pad_uart` のままにし、その中でパッドと音を別々に有効にします（[uart_pad.md](uart_pad.md#kconfig)）。

| 項目 | 既定値 | 内容 |
| --- | --- | --- |
| `CYD_PAD_UART_ENABLED` | n | UART1 と入力タスクを使う（パッドと音の共通の線） |
| `CYD_PAD_UART_PAD` | y | パッドに問い合わせる |
| `CYD_PAD_UART_SOUND` | n | シンセに音を送る |
| `CYD_PAD_UART_SOUND_QUEUE` | 1024 | 音の送信キューの byte 数 |

- 音も GPIO27 を使うので、I2C ボタンとは同時に使えません（パッドと同じ）

## Simulator

- 音は鳴らさない。`sound_write` に来たバイト列をログに出す（`--verbose` などで切り替える。形は実装のときに決める）
- `--export DIR` では、フレームの PNG と一緒に、tick ごとの MIDI のバイト列をテキストで書く（例 `DIR/sound.txt`）。`diff -r` で音の回帰も比べられる

  ```text
  tick 12: 90 3C 64
  tick 20: 80 3C 00 C1 05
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
- 1 tick 分のパケットが 4 ms おきに続けて来ても、取りこぼさない（1 byte ずつ割り込みか DMA で受ける）

## Code Layout

| 場所 | 内容 |
| --- | --- |
| `components/engine/ge_audio/` | 低レベルの API、効果音と BGM のシーケンサー（予定、M3） |
| `components/platform/pad_proto/` | シンセあてのパケットを作る関数とアドレス 0x10 を足す（予定、M3） |
| `components/platform/cyd_pad_uart/` | 音の送信キューと、問い合わせの周期での送信（予定、M3） |
| `tools/asset_conv/` | SMF から BGM のイベント表への変換（予定、M3） |
| `tools/sim/` | `sound_write` のログと `--export` の `sound.txt`（予定、M3） |
| `test/host/` | `ge_audio` のバイト列、シーケンサー、キューのあふれ方、シンセあてのパケット（予定、M3） |

## Device Checklist

実機で確かめる項目です（M3 の実装の後）。

- [ ] シンセをつながずに起動しても、デモが動く（音が出ないだけ）
- [ ] 効果音が、画面の動きと合って聞こえる（30 Hz と 60 Hz）
- [ ] BGM と効果音を同時に鳴らしても、パッドのボタンの読み取りが遅れない、エラーの数が増えない
- [ ] パッドを抜いている間（CYD が 1 秒ごとにリセットをブロードキャストする）も、音が途切れない
- [ ] パッドを抜き差ししても、シンセに雑音や鳴りっぱなしの音が出ない
- [ ] 8 音を超えて鳴らしても、鳴りっぱなしの音が残らない
- [ ] 処理落ちの場面で、BGM のテンポが大きく崩れない、音が鳴りっぱなしにならない
- [ ] `sound drop` の数が、ふつうの場面では 0 のまま
- [ ] I2C ボタンを有効にしていないことを確かめてから試す（同じピンのため）
