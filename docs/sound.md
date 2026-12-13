# Sound

## Overview

音の設計です。M3 で作ります。**シンセ側は実装済みです**（pico_synthesizer の `main`。2026-12-11 に取り込み済み）。**CYD 側（エンジンの `ge_audio`、`cyd_pad_uart` の送信、`asset_conv`、シミュレーター）は、M3 でこれから作ります**。

CYD の外に自作のシンセ（pico_synthesizer、XIAO RP2040。旋律用 8 音と PCM 8 音）を置き、CYD から UART で MIDI のメッセージを送って鳴らします。CYD の空きピンは CN1 の GPIO27 と GPIO22 だけで、UART パッド（[uart_pad.md](uart_pad.md)）が使っています。そこで **CYD の TX（GPIO27）1 本を、パッドとシンセの両方の RX に分けてつなぎ**、パッドの JVS 風のパケットに、シンセあて（アドレス 0x10）のパケットを混ぜて送ります。シンセは受けるだけで、何も送り返しません。

```text
  CYD (ESP32)                                                   UART pad (STM32C011)
 +--------------------+                                        +--------------------+
 | GPIO27 UART1 TX    |--[100R]--+---------------------------->| RX  (DST 0x01)     |
 | GPIO22 UART1 RX    |<---------|----------------------[100R]-| TX                 |
 | GND                |----------|----+----------------------->| GND                |
 +--------------------+          |    |                        +--------------------+
                                 |    |                         synth (pico_synthesizer)
                                 |    |                        +--------------------+
                                 +----|----------------------->| RX  (DST 0x10)     |
                                      +----------------------->| GND                |
                                                               | own power, amp, SP |
                                                               +--------------------+
```

この図は今の TTL の配線です。線は RS-485 の 4 線に変えると決めました（2026-12-13）。そのときは、CYD の TX が下りの組を駆動し、パッドとシンセのトランシーバーがそれを受けます（[Bus](#bus)、[uart_pad.md](uart_pad.md#physical-layer)）。

音の時間は、画面の tick ではなく、UART を持つ入力タスクの問い合わせの周期（既定 4 ms）で進めます。BGM のシーケンサーは入力タスクで動き、処理落ちでフレームが遅れても BGM のテンポは崩れません。ゲームは update の中で命令（曲を鳴らす、効果音など）を出し、エンジンが tick の終わりにまとめて入力タスクに渡します。

効果音は、シンセに定義を登録しておき、Note On 1 つで鳴らします（[Sound Effects](#sound-effects)）。効果音が鳴るときに BGM の音を奪い、終わったら戻す処理は、シンセが行います。

決めたこと:

| 項目 | 内容 |
| --- | --- |
| 音源 | 外付けの自作シンセ（pico_synthesizer、XIAO RP2040）を使う（実装済み）。旋律用 8 音と PCM（IMA ADPCM）8 音 |
| 効果音 | 合成の層を最大 2 つと PCM を最大 1 つ重ねた定義を、シンセに登録しておく。旋律用は最大 2 音を BGM から奪い、PCM は専用の 1 音を使う |
| 線 | パッドと同じ UART1（115200 bps 8N1）の TX を共有する。シンセへの帰りの線はない |
| 形式 | JVS 風のパケット（[uart_pad.md](uart_pad.md#packet-format)）。DST 0x10、中身は MIDI のバイト列 |
| タイミング | 入力タスクの問い合わせの周期（4 ms）で進める。BGM のテンポはフレームと無関係。効果音は tick の終わりから最大 4 ms と送信の時間 |
| シミュレーター | 音は鳴らさない。送るはずのバイト列をログに出し、`--export` でファイルに書く |
| CYD のスピーカー | 使わない（GPIO26 と基板のアンプ） |
| 譲ってよいチャンネル | CC 80（値 64 以上で、効果音に音を譲ってよい。既定は譲らない）。曲の始めに 1 回送る |
| 制御の周期 | 2 ms（効果音の変調の 1 ステップ。DMA のバッファ 64 フレームごと） |
| シンセの RX のピン | XIAO の D7（GPIO1、UART0 の RX） |

English supplement: the synth side is implemented (pico_synthesizer main, merged 2026-12-11); the CYD side (ge_audio, sending in cyd_pad_uart, asset_conv, the simulator) is still to be built in M3. Decided: yieldable channels use CC 80, the synth control period is 2 ms, and the synth RX pin is XIAO D7 (GPIO1, UART0 RX). The synth (pico_synthesizer on an XIAO RP2040: 8 melodic voices plus 8 ADPCM PCM voices) listens on the same CYD UART1 TX line as the UART pad. The synth is node 0x10 in the JVS-like framing, receives only, and never transmits. Sound runs on the input task's 4 ms poll clock: the BGM sequencer lives in the input task, and the game only sends commands, flushed once per tick. Sound effects are predefined in the synth and fired by a single Note On; the synth steals and restores BGM voices for them.

### Why Not The CYD Speaker

- CYD の基板のスピーカー（GPIO26、内蔵 DAC の出力ピンでもある）で多チャンネルを鳴らすには、DAC を I2S 経由で連続出力し、ミキサーを ESP32 で回すことになる。core 0 の時間と DMA のバッファを取られ、音質も 8bit になる
- 外付けの I2S DAC は、空いているピンが足りない
- 外のシンセなら、ESP32 の仕事は 4 ms ごとに数十 byte 以下を送るだけで、音質と音色はシンセ側で自由に決められる

以前の案（LEDC の 1 音、後で DAC のミキサー）はやめます。必要になれば戻せるように、この節に理由を残します。

## Bus

- UART1、115200 bps、8N1。パッドと同じ線、同じ設定です。線は RS-485 の差動の 4 線（全二重）にする（2026-12-13 に決定。[uart_pad.md](uart_pad.md#physical-layer)）
- サウンドボードは MAX3485 を 2 個載せる（[uart_pad.md](uart_pad.md#physical-layer)）。受信用は下りの組につなぎ（DE と /RE を low に固定）、RO を XIAO の D7（GPIO1、UART0 の RX）へ。差動の受信器は何台つないでも、CYD の送信用の MAX3485 で駆動できる
- 送信用（将来用）は上りの組につなぐ。DI は XIAO の D6（GPIO0、UART0 の TX）、DE は D5（GPIO7）からジャンパー JP4 を通す（10k のプルダウン付き）。**送信回路はあるが、今は送らない**。JP4 は標準で開放で、送信器を線から切り離しておく
- RP2040 の UART には DE を自動で切り替える機能がないので、将来送るときは、ファームが送る前に D5 を上げ、最後のストップビットの後に下げる。D5 が上がったままになると、上りの組がふさがってパッドの返事も届かなくなる。また、シンセのアドレス 0x10 は「返事をしない機器」の範囲（0x10〜0x1F）なので、送るようにするときはアドレスの決まりも見直す
- 4 線の基板ができるまでの TTL の配線では、これまでどおり、CYD の TX をパッドの RX とシンセの RX に分けてつなぐ
- サウンドボードは、インターフェイス基板（CYD の横に置く、電源を兼ねる基板。[uart_pad.md](uart_pad.md#cyd-interface-board)）から、5V と 4 線の RS-485 を 1 本のケーブルで受ける（2026-12-13 に決定）。インターフェイス基板は USB-C で 5V を受け、CYD とサウンドボードに配る。GND は共通。アンプの電流が大きいので、サウンドボードの入口に大きめのコンデンサーを置く
- サウンドボードのコネクター（サウンドボードの J1 と、インターフェイス基板の J6）は 1x8: 5V、5V、GND、GND、DOWN_A、DOWN_B、UP_A、UP_B（2026-12-13 に決定）。サウンドボードの仕様は `i2s_sound_board/docs/board_spec.md`
- サウンドボードの最大の電流は約 0.6 A（スピーカー 2 台をフル出力）。インターフェイス基板は J6 に保持 1 A 程度のポリスイッチを入れる
- シンセの RX は内部プルアップを有効にする。MAX3485 の受信側は、下りの組が開放のとき（ケーブルを抜いたとき）は RO が high になる。CYD の電源が切れて線が終端だけでつながっているときは守れないので、下りの組を終端するならバイアスの抵抗も付ける
- シンセは、パッドの箱に入れても、CYD の近くに置いてもよい。どちらでも下りの組に受信器がつながるだけです
- 帰りの線がないので、CYD はシンセがつながっているかを知りません。知る必要もありません（つながっていなければ音が出ないだけ）

English supplement: the link becomes 4-wire full-duplex RS-485 (decided 2026-12-13). The sound board has two MAX3485: a receive-only one on the down pair (RO to XIAO D7 / GPIO1) and a transmit-only one on the up pair for future replies (DI from D6 / GPIO0, DE from D5 / GPIO7 through jumper JP4, open by default). The transmitter exists but the current firmware never sends; the RP2040 UART has no hardware DE, and 0x10 is in the non-replying address range, so replies would need both handled. The sound board J1 and the interface board J6 are 1x8 (5V, 5V, GND, GND, DOWN_A/B, UP_A/B). Peak current about 0.6 A. Until the 4-wire boards exist, the CYD TX fans out to the pad and synth RX as before. The sound board gets 5 V and the 4 wires over one cable from the interface board next to the CYD (decided 2026-12-13; USB-C 5 V in, shared GND), enables an internal pull-up on RX, and relies on the MAX3485 open-line fail-safe (add bias resistors if the down pair is terminated).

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
- シンセは、パケットの解析に自前の decoder（`cyd_packet`）を使う。パケットの形（エスケープ、LEN、SUM）は `pad_proto` と同じ

English supplement: same framing as the pad; the synth parses it with its own decoder (cyd_packet) using the same framing. The synth accepts DST 0x10 only and ignores broadcast, because the host broadcasts F0 D9 about once a second while the pad is disconnected. DATA stays within PAD_PROTO_MAX_DATA (32) so the pad's decoder never overflows on synth packets.

### Example

ch 1 で C4（ノート 0x3C）をベロシティ 100 で鳴らす（`90 3C 64`）:

```text
E0 10 05 70 90 3C 64 B5
```

- LEN = 4（DATA: `70 90 3C 64`）+ 1 = 0x05
- SUM = 0x10 + 0x05 + 0x70 + 0x90 + 0x3C + 0x64 = 0x1B5 → 0xB5

## Commands

シンセあてのコマンドは次のとおりです。番号は、JVS で使われていない範囲から選びました。

| DATA | 名前 | 内容 |
| --- | --- | --- |
| `70 midi...` | MIDI | MIDI のバイト列（1〜31 byte）。メッセージをパケットの境目で分けない |
| `71` | 初期化 | 全部の音を止め、シンセの状態（音色、音量、ピッチベンド、ランニングステータス）を起動時に戻す。鳴っている効果音（PCM を含む）も止める。ch 15、16 の CC 7、11 を 127 に戻し、全チャンネルを譲らない（CC 80 = 0）に戻す。効果音の定義は消さない |
| `72 slot offset bytes...` | 効果音の定義 | 効果音 `slot` の定義の `offset` byte 目から書き込む（[SE Definition](#se-definition)）。slot が 63 を超える、`offset + bytes` が 48 を超える、bytes が空のときは、パケットをまるごと捨てる |
| `73` | （予約） | 後で PCM のデータを CYD から送るときに使う。今は作らない（[PCM](#pcm)） |

- 同じデータを 2 回書いても害はない。だから `72` は「2 回送る」のままにする
- 知らないコマンドのパケットは、まるごと捨てる（応答はしない）
- ランニングステータスは、1 つのパケットの中でだけ使える。シンセはパケットの始まりでランニングステータスを消す（パケットを取りこぼしても、次のパケットが正しく読めるように）。CYD は使わなくてもよい

### MIDI Messages

エンジンが送るのは次のメッセージだけです。シンセはこれらを受けられるようにします。

| メッセージ | バイト | 使い方 |
| --- | --- | --- |
| Note Off | `8n kk vv` | 音を止める |
| Note On | `9n kk vv` | 音を鳴らす。`vv` = 0 は Note Off と同じ |
| Control Change | `Bn cc vv` | 7 音量、11 エクスプレッション、80 譲ってよいチャンネル（[Channels](#channels)）、120 All Sound Off、123 All Notes Off |
| Program Change | `Cn pp` | 音色を選ぶ（下の表） |
| Pitch Bend | `En ll mm` | |

- SysEx（`F0`..`F7`）とリアルタイム（`F8`..`FF`）は送らない
- 音色の一覧は下のとおり。細部は pico_synthesizer の `docs/midi.md` にある

#### Program

| Program | 波形 | エンベロープ |
| ---: | --- | --- |
| 0〜9 | 波形 0〜9 | 持続音（A 20 ms、D 180 ms、S 70%、R 300 ms） |
| 10〜19 | 波形 0〜9 | はじく音（A 2 ms、D 250 ms、S 0、R 80 ms） |
| 20、21 | 波形 10（デューティ比を変えられるパルス。BGM では 50% で固定） | 20 持続音、21 はじく音 |
| 22〜31 | 波形 11〜15 | 偶数が持続音、奇数がはじく音（22 と 23 が波形 11、…、30 と 31 が波形 15） |
| 32 以上 | Program 0 と同じ | |

- Program の番号は曲のデータが使うので、0〜19 は動かさない。新しい音色は末尾に足す
- 波形の番号は [SE Definition](#se-definition) の `wave` と同じ

#### Drum Notes

ch 10 のノート番号です（pico_synthesizer の `docs/midi.md`、`docs/pcm.md`）。

| ノート | 音 |
| ---: | --- |
| 36 | BASS_DRUM |
| 37 | RIMSHOT |
| 38 | SNARE |
| 42 | HIHAT_CLOSE |
| 45 | TOM_L |
| 46 | HIHAT_OPEN |
| 47 | TOM_M |
| 50 | TOM_H |

English supplement: the engine sends Note Off/On, CC 7, 11, 80, 120, 123, Program Change and Pitch Bend. Programs 0-9 are waves 0-9 sustained, 10-19 are waves 0-9 plucked, 20/21 are the variable-duty pulse (fixed 50% in BGM), 22-31 are waves 11-15 (even = sustained, odd = plucked), 32+ falls back to Program 0. Programs 0-19 never move; new ones are appended. Drum notes on ch 10: 36 bass drum, 37 rimshot, 38 snare, 42 closed hat, 45 low tom, 46 open hat, 47 mid tom, 50 high tom.

### Channels

チャンネルの役割です。ch 15 と ch 16 の番号は確定しています。

| チャンネル | 役割 |
| --- | --- |
| ch 1〜9、11〜14 | BGM の旋律。Program Change で音色を選ぶ |
| ch 10 | BGM のドラム。ノート番号で PCM のサンプルを鳴らす（GM のドラムの一部） |
| ch 15 | 音程を変える効果音。Program Change で slot を選び、ノート番号で音程をずらす（ノート 60 なら定義のまま） |
| ch 16 | 効果音。ノート番号 = slot、ベロシティ = 音量 |

- ch 15 と ch 16 の Note Off（ベロシティ 0 の Note On も）は要らない（効果音は定義の長さで終わる）。送っても無視される
- ch 15 と ch 16 の Note On は、旋律の音としては鳴らさない
- ch 15 の Program Change は、次の Note On の slot になる（既定は 0）。63 を超える値や、定義のない slot は、何も鳴らさない
- ch 15 と ch 16 の CC 7（音量）と CC 11（エクスプレッション）は、効果音の音量になる。`ge_audio_volume` の効果音の音量は、これで送る。値は、その後に鳴らす効果音から効く（鳴っている効果音は変わらない）。既定は 127。`71` で戻る
- BGM のチャンネルのうち、効果音に音を譲ってよいもの（ディレイ、ハモり、伴奏）は、**CC 80** で曲ごとに伝える。値が 64 以上なら効果音に奪われてよく、既定は譲らない。曲の始めに 1 回送る。`71` で全チャンネルが譲らないに戻り、CC 121（Reset All Controllers）では戻らない（[Voice Allocation](#voice-allocation)）

English supplement: ch 15/16 numbers are final. Their Note Off is ignored and their Note On never plays a melodic note. ch 15 Program Change selects the slot for the next Note On (default 0); a value above 63 or an undefined slot plays nothing. CC 7/11 on ch 15/16 set the SE volume (this is how ge_audio_volume's SE level is sent) and apply to SEs started afterwards. Yielding is CC 80 (value >= 64 = may yield to SEs, default not), sent once at song start; command 71 resets it, CC 121 does not.

## Sound Effects

効果音（ジャンプ、爆発、コインなど）は、シンセに定義を登録しておき、ch 16 の Note On 1 つで鳴らします。音程のスイープやエンベロープはシンセの中で進むので、CYD が 4 ms ごとに送る必要はありません。送る量は 3 byte で、BGM の送信を圧迫しません。

メロディのある短い曲（レベルアップのファンファーレなど）は効果音にせず、BGM と同じシーケンサーで鳴らします。

English supplement: sound effects are parameter-defined patches stored in the synth and fired by one Note On on ch 16 (note = slot). Sweeps and envelopes run inside the synth. Short melodic jingles stay on the BGM sequencer.

### SE Definition

1 つの効果音は、**合成の層を最大 2 つと PCM を最大 1 つ**重ねたものです。例えば大きな爆発は、低い音で「ドン」（層 1）、ノイズで「ザー」（層 2）、破裂音のサンプル（PCM）を重ねます。

- slot は 64 個（0〜63）。定義はシンセの RAM に置き、電源を切ると消える
- CYD は起動時とシーンの切り替えのときに `72` で定義を送る。帰りの線がなく届いたかを確かめられないので、同じ定義を 2 回送る
- 1 つの定義は 48 byte。`72` の 1 パケットには入らないので、`offset` で分けて送る（エスケープした後でパケットが 32 byte 以下になるように分ける）
- 定義は `tools/asset_conv` でゲームのアセットから作る。bank の出力は、1 slot 48 byte のバイナリを slot 順に並べたもの（slot i は `i * 48` byte 目）。pico_synthesizer の `render_wav --se-bank` が読む形と同じです

定義の形は確定しています。48 byte、リトルエンディアンで、次のように並びます（シンセの実装は pico_synthesizer の `docs/game-sound.md` の 5 章）。

| offset | 大きさ | 内容 |
| ---: | ---: | --- |
| 0 | 8 | ヘッダー |
| 8 | 20 | 層 1（合成） |
| 28 | 20 | 層 2（合成） |

ヘッダー（8 byte）:

| byte | 名前 | 内容 |
| --- | --- | --- |
| 0 | `flags` | bit 0 層 1 を使う、bit 1 層 2 を使う、bit 2 PCM を使う。下位 3 bit がすべて 0 の slot は「定義なし」で、鳴らさない |
| 1 | `priority` | 効果音どうしで音を取り合うときの優先度（大きいほど強い） |
| 2 | `volume` | 全体の音量（0〜255、255 が 1.0） |
| 3 | `layer2_delay` | 層 2 を鳴らし始めるまでの時間（2 ms 単位、0 = 同時）。層 2 のボイスは、効果音を鳴らし始めるときに取っておく |
| 4 | `pcm_id` | PCM のサンプルの番号（[PCM](#pcm)） |
| 5 | `pcm_volume` | PCM の音量（0〜255） |
| 6-7 | 予約 | 0 |

合成の層（20 byte、2 つ）:

| byte | 名前 | 型 | 内容 |
| --- | --- | --- | --- |
| 0 | `wave` | u8 | 波形（下の表）。範囲外は 0（サイン）として鳴らす |
| 1 | `volume` | u8 | 層の音量（0〜255、255 が 1.0） |
| 2-3 | `pitch` | u16 | 鳴り始めの音程（MIDI のノート × 256、1/256 半音）。周波数にするときはノート 0〜127 に収める。ch 15 では `(ノート - 60) × 256` を足す。PSG 風ノイズではノイズの細かさ、ホワイトノイズでは使わない |
| 4-5 | `slide` | s16 | 音程の変化（1/256 半音 / ms）。2 ms ごとに `pitch += slide × 2` |
| 6 | `slide_accel` | s8 | 2 ms ごとに `slide` に足す（`pitch` を進めた後）。`slide` は -32768〜32767 に収める |
| 7 | `vib_depth` | u8 | ビブラートの深さ（ピークの値、1/16 半音） |
| 8 | `vib_rate` | u8 | ビブラートの速さ（0.25 Hz 単位、サイン波） |
| 9 | `arp_step` | s8 | アルペジオの飛び幅（半音）。1 回だけ飛ぶ |
| 10 | `arp_time` | u8 | 鳴らし始めてから飛ぶまでの時間（4 ms 単位、0 = 飛ばない） |
| 11 | `duty` | u8 | `wave` 10 のデューティ比（128 = 50%） |
| 12 | `duty_sweep` | s8 | 2 ms ごとに `duty` に足す。1〜255 に収める |
| 13 | `attack` | u8 | アタック（1 ms 単位）。0 から最大まで直線で上がる |
| 14 | `hold` | u8 | 最大の音量を保つ時間（4 ms 単位） |
| 15 | `decay` | u8 | 最大から 0 まで直線で下がる時間（8 ms 単位） |
| 16 | `punch` | u8 | ホールドの始めに `punch / 256` を足した音量から始め、ホールドの終わりまでに 0 へ戻る |
| 17 | `repeat` | u8 | `pitch`、`slide`、アルペジオだけを最初に戻す間隔（4 ms 単位、0 = 戻さない） |
| 18 | `lpf` | u8 | 1 ポールのローパスフィルター。1 が約 60 Hz から 255 が約 16 kHz まで指数的（0 = なし） |
| 19 | `lpf_sweep` | s8 | 2 ms ごとに `lpf` に足す。1〜255 に収める |

波形の番号:

| wave | 内容 |
| ---: | --- |
| 0 | サイン |
| 1〜3 | パルス（1/2、1/4、1/8） |
| 4 | 三角 |
| 5〜6 | ノコギリ |
| 7 | ホワイトノイズ |
| 8 | PSG 風ノイズ（長周期） |
| 9 | PSG 風ノイズ（短周期） |
| 10 | デューティ比を変えられるパルス |
| 11 | organ（オルガン風） |
| 12 | bright（高調波を抑えたノコギリ） |
| 13 | hollow（奇数次だけの、こもった矩形） |
| 14 | bell（金属的） |
| 15 | pulse25（帯域を制限した 1/4 パルス） |

- 11 以上はシンセの波形テーブルです。波形は pico_synthesizer の `tools/wavetables.spec` で足す（手順は `docs/wavetables.md`）。足したら、この表（と asset_conv の波形の一覧）にも同じ番号を足す
- 音量は、ヘッダー `volume` × 層 `volume` × ベロシティ × CC 7 × CC 11（それぞれ 255、127 を 1.0 とする）。鳴らし始めるときに 1 回だけ決め、その後の CC 7、11 は届かない
- エンベロープ（AHD）の長さは `attack × 1 ms + hold × 4 ms + decay × 8 ms`。終わるとボイスが空く。Note Off では変わらない。`punch` は `hold` が 0 だと効かない
- シンセの中の制御の周期は 2 ms（DMA のバッファ 64 フレームごと）で確定。スイープの段差が聞こえるようになったら、1 ms にする道を残す
- ch 15 では、ノート番号と 60 の差を `pitch` に足す。PCM には掛けない

English supplement: the definition is final: 48 bytes little endian (header at 0, layer 1 at 8, layer 2 at 28). flags low 3 bits all 0 means an undefined slot. wave 10 is a variable-duty pulse; 11-15 are wavetables (organ, bright, hollow, bell, pulse25); out-of-range plays as 0 (sine). New waves are added in pico_synthesizer's tools/wavetables.spec and their numbers must be added here. Modulation runs every 2 ms (pitch += slide*2, slide += slide_accel, duty/lpf sweeps clamped to 1..255); vibrato is a sine of peak 1/16 semitone per depth step at 0.25 Hz per rate step; the arpeggio jumps once; repeat resets only pitch, slide and arpeggio; the AHD envelope is linear and frees the voice at its end; gain = header volume x layer volume x velocity x CC7 x CC11 (255 / 127 = 1.0). The 2 ms control period is final (1 ms stays an option if steps become audible). asset_conv writes the SE bank as 48 bytes x slot (slot i at i*48), the same file render_wav --se-bank reads.

### Voice Allocation

旋律用 8 音と PCM 8 音を、BGM と効果音で次のように分けます。この動きはシンセに実装済みです（pico_synthesizer の `docs/game-sound.md` の 4 章）。

| 種類 | BGM | 効果音 |
| --- | --- | --- |
| 旋律用 8 音 | 効果音が鳴っていない間は 8 音すべて。鳴っている間も 6 音以上は残る | 最大 2 音。BGM の譲ってよいチャンネルの音から奪い、終わったら返す |
| PCM 8 音 | 7 音（ch 10 のドラム） | 専用の 1 音 |

- 効果音が音を取る順: 空いている音、BGM の譲ってよいチャンネル（CC 80）の音。メロディなど譲らないチャンネルの音は奪わない
- 効果音用の枠（旋律用 2 音、PCM 1 音）が埋まっているときは、`priority` の高い方が勝つ。同じなら新しい方が勝つ
- 効果音どうしで負けた方は、層ごとではなく、効果音をまるごと止める
- 同じ slot を続けて鳴らしたら、前の音を止めて、前の音のボイスをそのまま使って鳴らし直す
- 2 層の効果音で 1 音しか取れないときは、層 1 だけを鳴らす。層 2 のボイスは、効果音を鳴らし始めるときに取っておく（`layer2_delay` で待つ間に BGM の音が戻らないように）
- PCM の専用ボイスを `priority` で取れなかったときは、PCM の部分だけ鳴らさない（合成の層は鳴らす）
- PCM だけの定義（合成の層がない）も鳴る。旋律用のボイスは取らない
- 効果音は同時に最大 3 つ（旋律用のボイスを持つもの 2 つと、PCM だけのもの 1 つ）

奪われた BGM の音の扱い:

- シンセは、Note On から Note Off までの音（論理的な音）を最大 24 個持ち、優先度の高いものから実際の 8 音に割り当てる。24 個を超えたら、最も古い解放中の音を捨てる。解放中の音がなければ最も古い音を捨てる
- BGM の優先度は、押下中が解放中より高く、同じなら新しい方が高い。優先度の低い音に割り当てたボイスを、後から高い音のために取り戻すことはしない（解放中の音を途中で切ると、プチッと鳴るため）
- 奪われた音は鳴らさずに時間だけ進める（エンベロープも進める）。効果音が終わって音が空き、まだ Note Off が来ていなければ、その時点のエンベロープの位置から 4 ms で音量を上げて戻す（フェードイン）。アタックからはやり直さない。減衰してもう消えているはずの音は戻さない
- Note Off は「チャンネルとノート」で論理的な音を探して、その音だけを終わらせる。同じ実際の音で鳴っている効果音は止めない
- ピッチベンドと音量はチャンネルごとに持つので、戻した音は今の値で鳴る
- パケットを取りこぼして Note Off が届かないと、戻す処理で鳴りっぱなしの音が戻ることがある。BGM を止めるとき、曲を変えるときは CC 123 を、シーンを切り替えるときは `71` を送って片づける

English supplement: implemented in the synth. It keeps up to 24 logical notes (overflow drops the oldest released note, else the oldest) on 8 voices; BGM priority is held over released, then newer, and a voice already given to a lower-priority note is never taken back. A BGM note stolen by a sound effect keeps running silently (envelope included) and is faded back in over 4 ms at its current envelope position when a voice frees up, if its Note Off has not arrived. Note Off matches logical notes by channel and note, never the effect now on that voice. SE vs SE: the weaker SE is stopped as a whole, not per layer; a same-slot retrigger reuses its voices; if the SE PCM voice is lost on priority, only the PCM part is skipped; PCM-only definitions play; at most 3 SE instances run (2 with melodic voices plus 1 PCM-only).

### PCM

- PCM（16 kHz、4 bit の IMA ADPCM）の領域は全体で 64 KB。ドラムと効果音で分け合う。今は約 23 KB を使っている。長さの上限（200 ms）はなくした。64 KB の中なら、サンプルは自由な長さにできる
- 今は、シンセのファームに焼いたプリセットだけを使う。効果音の定義は `pcm_id` で番号を指す
- PCM はワンショットで、ループしない。ch 15 のノート番号は PCM の音程を変えない
- 足したサンプルは、シンセの生成ツールが短い窓の RMS で音量をそろえる（[Volume](#volume)）

| pcm_id | 名前 | 長さ |
| ---: | --- | ---: |
| 0〜7 | ドラム（BASS_DRUM、SNARE、RIMSHOT、TOM_L、TOM_M、TOM_H、HIHAT_CLOSE、HIHAT_OPEN。ch 10 のノートは [Drum Notes](#drum-notes)） | 70〜200 ms |
| 8 | EXPLOSION | 600 ms |
| 9 | HIT | 120 ms |
| 10 | COIN | 300 ms |
| 11 | ZAP | 200 ms |
| 12 | POWERUP | 500 ms |

- サンプルの表の細部と足し方は、pico_synthesizer の `docs/pcm.md`
- 後で、PCM のデータを送り込む仕組みを足すかもしれない。案は 2 つ: USB で Mac からシンセの flash に書く（開発とインストール用）、CYD から `73` で RAM の 64 KB に送る（約 6.7 KB/s。範囲の記録、CRC、2 回送る）。今は作らない

## Timing

### Time Axis

音の時間は、画面の tick ではなく、**入力タスクの問い合わせの周期**（既定 4 ms、`CYD_PAD_UART_POLL_MS`）で進めます。UART を持つ入力タスクが、周期ごとにパッドへの問い合わせと音の送信を 1 回ずつ行います。

- BGM とジングルのシーケンサー（`ge_audio_player`）は入力タスクの中で動き、周期ごとに経過時間（ms）だけ進む。処理落ちでフレームが遅れても、BGM のテンポは崩れない
- 音を鳴らす時刻の粒度は 1 周期（4 ms）。tick の中の時刻を付けたコマンドは要らない
- ゲームは update の中で `ge_audio` を呼んで、命令（曲を鳴らす、止める、効果音、音量など）をためる。tick の終わりに、エンジンがその tick の命令をまとめて port に渡す（`ge_platform_t` の `sound_write`）。CYD では入力タスクとの共有のキューに入れるだけで、ゲームのタスクは待たない
- 効果音は、ゲームの出来事（画面）に付いて鳴るので、命令は tick ごとに届く。鳴り始めは次の周期で、遅れは最大 1 周期（4 ms）。CYD が送るのは Note On 1 つで、音程の変化やエンベロープはシンセの中で進む（[Sound Effects](#sound-effects)）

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

- パケットに詰める順: `71`（初期化）、Note Off と Control Change、Program Change、Note On、`72`（効果音の定義）。止める音が遅れて鳴りっぱなしにならないように、止める方を先にする。`72` は MIDI を送らない周期に 1 パケットずつ送る（64 slot を 2 回送ると約 6 KB、約 1 秒）
- `72` で定義を送り終える前に、その slot を鳴らさない（`ge_audio_player` は、まだ送っていない slot の Note On を後に回す）
- 送れていない MIDI が多くなったら（例 64 byte を超えたら、約 10 ms 分）、新しい Note On を捨てて数える。Note Off と CC は捨てない
- ゲームから入力タスクへの命令のキューは 256 byte 程度。入らない命令は捨てて数える
- 捨てた数はデモの統計のログに出す（`sound drop`）
- 起動したとき、シーンを切り替えたとき（任意）、ゲームが望むときに `71` を送り、シンセを止まった状態に戻す

### Latency

| 経路 | 遅れ |
| --- | --- |
| 効果音（ゲームの出来事から） | tick の終わりまで + 最大 1 周期（4 ms）+ 送信（最大 2.8 ms）+ シンセの制御の周期（2 ms） |
| BGM | テンポはフレームと無関係。音符の時刻の揺れは最大 1 周期（4 ms）。和音が 27 byte を超えると、残りは 4 ms ずつ遅れる |

## Volume

どの種類の音も、同じ音量の設定で同じくらいの大きさに聞こえるように、シンセ側で基準のレベルを決めてあります（pico_synthesizer の `docs/game-sound.md` の 10 章）。

- 基準: サイン波の旋律のボイス 1 つ、ベロシティ 127、CC 7 と CC 11 が 127 で、約 -19 dBFS
- ドラム、PCM、効果音は、基準の約 ±3 dB 以内にそろえてある
- 出力にはシンセのソフトリミッターがあり、音が重なって大きくなりすぎても守る。CYD 側でクリップを気にして音量を下げなくてよい
- ただし、旋律 8 音をベロシティ最大で同時に鳴らすとリミッターが働く（音が少し潰れる）。BGM を作るときは、ベロシティと同時に鳴らす音の数を控えめにする

English supplement: the synth fixes a reference level (one sine voice, velocity 127, CC 7/11 = 127, about -19 dBFS) and keeps drums, PCM and SEs within about +-3 dB of it. A soft limiter protects the output, so the CYD need not worry about clipping; 8 melodic voices at full velocity will engage the limiter, so keep BGM velocities moderate.

## Engine API

`components/engine/ge_audio/` に置きます。純粋な C で、ESP-IDF のヘッダーを使いません（host テストとシミュレーターで動かすため）。ゲームのタスクで使う側（`ge_audio`）と、入力タスクで動く側（`ge_audio_player`）に分けます。2 つの間は命令のバイト列だけでつながり、状態を共有しません。名前と形は実装のときに決めます。案:

```c
/* game side (core 1): records commands for the current tick */
void ge_audio_play_bgm(ge_audio_t *a, uint16_t bgm_id, bool loop);
void ge_audio_stop_bgm(ge_audio_t *a);
void ge_audio_pause_bgm(ge_audio_t *a, bool paused);
void ge_audio_play_se(ge_audio_t *a, uint8_t slot, uint8_t velocity);   /* ch 16 Note On */
void ge_audio_play_se_note(ge_audio_t *a, uint8_t slot, uint8_t note);  /* ch 15 */
void ge_audio_load_se(ge_audio_t *a, const ge_audio_se_bank_t *bank); /* sends 72, twice */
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
- BGM とジングルのデータ（`ge_audio_bank_t`）は、ビルドのときに `tools/asset_conv` で SMF（標準 MIDI ファイル）から変換する（C の配列で rodata に置く）。時刻は ms 単位の差分で持つ。周期（`CYD_PAD_UART_POLL_MS`）を変えても作り直さなくてよいように、周期の単位にはしない
- 効果音の定義（`ge_audio_se_bank_t`、slot ごとに 48 byte）も `tools/asset_conv` で作る。`ge_audio_load_se()` は bank を指すだけで、`ge_audio_player` が周期ごとに `72` に分けて送る（命令のキューには入らない大きさのため）
- `ge_audio_player_step()` は、経過時間だけ進めて、その間に来たイベントの MIDI を返す。時刻の端数は次の step に持ち越す
- チャンネルの役割は [Channels](#channels) のとおり。BGM は ch 1〜14（ch 10 はドラム）、効果音は ch 15 と ch 16。同じ slot を続けて鳴らしたときの扱いや、BGM の音を奪う処理はシンセが行う
- BGM を止める、一時停止するときは、BGM のチャンネルの鳴っている音に Note Off を送る（プレイヤーが鳴らしている音を覚えている）

English supplement: ge_audio (game task) only records commands and is flushed once per tick through ge_platform_t.sound_write. ge_audio_player (input task on the device, main loop in the simulator) owns all sequencer state and is stepped by elapsed milliseconds. BGM and jingle data are converted from SMF at build time with millisecond delta times. SE definitions are a separate build-time bank streamed to the synth with command 72.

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

- 音を聞く道具は、一部できている。pico_synthesizer の `tools/render_wav` が、`sound.txt` を 32 kHz、16 bit の WAV にする（pico_synthesizer の `docs/render-wav.md`）。効果音の定義の bank は `--se-bank` で別に渡すこともできる
- `sound.txt` の形（`render_wav` との約束）:
  - 時刻（ms）は減らない（同じ時刻は続けてよい）
  - 最初のバイトが `0x80` 以上の行は MIDI。ランニングステータスは、その行の中だけで有効
  - 最初のバイトが `0x70`〜`0x72` の行は、パケットの DATA そのもの。`71` と `72` の行も書いてよい
  - それ以外の最初のバイトは、エラー
- SDL のオーディオで実時間に鳴らすのは、後で作る。そのときは、pico_synthesizer の `src/synth/` と `src/input/`（Pico SDK に依存しない C）を組み込み、パケットの処理は `cyd_dispatch.c` を使う。どう共有するか（submodule かコピーか）は、そのときに決める

English supplement: pico_synthesizer's tools/render_wav already turns sound.txt into a WAV (an SE bank can also be passed with --se-bank). sound.txt contract: times in ms are non-decreasing; a line whose first byte is >= 0x80 is MIDI (running status only within the line); a line whose first byte is 0x70..0x72 is packet DATA, and 71/72 lines may be written. Real-time SDL playback comes later: embed src/synth/ and src/input/ and use cyd_dispatch.c for packet handling.

## Synth Requirements

シンセのファームに求めることです。シンセは pico_synthesizer（XIAO RP2040、32 kHz、PCM5102A）で、**下の項目はすべて実装済みです**（pico_synthesizer の `main`）。ファームの設計はそちらのリポジトリの文書（`docs/game-sound.md`）にあります。

- UART 115200 bps 8N1 で受ける（4 線では RS-485 のトランシーバーの受信側、それまでは 3.3V の TTL）。RX の内部プルアップを有効にする
- [Packet](#packet) の形で受け、DST 0x10 だけを処理する。ブロードキャストは無視する
- SUM が合わないパケット、知らないコマンドは捨てる
- `E0` を見たら、受けている途中のパケットを捨てて新しく始める（パッドと同じ）
- `70` の中身を [MIDI Messages](#midi-messages) として解釈する。ランニングステータスはパケットの中だけ
- `71` で全部の音を止め、状態を起動時に戻す（効果音の定義は残す）
- `72` で効果音の定義を受け、ch 15 と ch 16 で鳴らす（[Sound Effects](#sound-effects)）
- 旋律用 8 音と PCM 8 音を [Voice Allocation](#voice-allocation) のとおりに割り当てる。効果音に奪われた BGM の音を時間だけ進め、Note Off がまだなら戻す。Note Off は論理的な音にだけ効かせる
- PCM は全体で 64 KB。ドラムと効果音のサンプルをファームに焼いておく。1 つのサンプルの長さに 200 ms の上限を置かない（[PCM](#pcm)）
- パケットが 4 ms おきに続けて来ても、取りこぼさない（1 byte ずつ割り込みか DMA で受ける）
- 届いたらすぐに鳴らす。時刻の管理は CYD 側で行う

## Code Layout

| 場所 | 内容 |
| --- | --- |
| `components/engine/ge_audio/` | ゲーム側の命令（`ge_audio`）と、BGM とジングルのシーケンサー、効果音の定義の送信（`ge_audio_player`）（予定、M3） |
| `components/platform/pad_proto/` | シンセあてのパケットを作る関数とアドレス 0x10 を足す（予定、M3） |
| `components/platform/cyd_pad_uart/` | 命令のキュー、問い合わせの周期で `ge_audio_player` を進めて送る（予定、M3） |
| `tools/asset_conv/` | SMF から BGM とジングルのイベント表（ms 単位）への変換、効果音の定義の bank（予定、M3） |
| pico_synthesizer（別のリポジトリ） | 効果音、音の割り当て、`72`、PCM の 64 KB、音量、WAV の書き出し（済） |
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
- [ ] 起動時に `72` で送った効果音が、どの slot も定義どおりに鳴る
- [ ] BGM を 8 音で鳴らしながら効果音を鳴らすと、譲ってよいチャンネルだけが欠け、効果音の後に伸ばしている音が戻る（プチッという音がしない）
- [ ] 効果音を 3 つ以上同時に鳴らしても、メロディが止まらない
- [ ] PCM の効果音が、ドラムを止めずに鳴る
- [ ] 処理落ちの場面でも、BGM のテンポが変わらない、音が鳴りっぱなしにならない
- [ ] `CYD_PAD_UART_POLL_MS` を変えても、BGM のテンポが変わらない
- [ ] `sound drop` の数が、ふつうの場面では 0 のまま
- [ ] I2C ボタンを有効にしていないことを確かめてから試す（同じピンのため）
- [ ] シンセの USB コンソールの `render_us` の `max` が、2000 us（`budget`）より十分に小さい
- [ ] `underrun` が 0 のまま
- [ ] `limited` と `clipped` が、ふつうの場面では 0
- [ ] CYD をつながなくても、シンセの USB コンソールから `SE <slot>` と `PKT` で音が鳴る
