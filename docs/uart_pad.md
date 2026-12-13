# UART Pad

## Overview

外付けコントローラー（UART パッド）の設計です。M2b で作ります。CYD 側（`pad_proto`、`cyd_pad_uart`、host テスト）は実装しました（2026-12-08。実機の確認はこれから）。STM32 のファーム（`controller/stm32c011/`、アプリは `App/pad_app.c`）も実装しました（2026-12-08。実機の確認はこれから。状況は [Code Layout](#code-layout)）。

外付けのボタンを 2 m 程度のケーブルでつなぎたいので、コントローラー側に STM32C011F4P6（TSSOP20）を置き、ボタンの状態を UART で CYD に送ります。I2C エキスパンダーを 2 m の I2C で引き回すと不安定になりやすいためです（理由は [design.md](design.md#external-buttons-i2c-vs-uart)）。

**線は RS-485 の差動の 4 線（全二重）にします**（2026-12-13 に決定。[Physical Layer](#physical-layer)）。UART の信号はそのままで、各機器にトランシーバーを付けて差動にします。CYD から各機器への 1 組（下り）と、各機器から CYD への 1 組（上り）に分け、上りは返事をする機器が自分の番のときだけ DE で駆動します。これで、返事のできる機器を同じ線に何台もつなげます。CYD のピン、プロトコル、4 ms の周期は変わりません。**`.ioc` とパッドのファームは 4 線に対応しました（2026-12-13）。基板はまだ作っていません**（今の TTL の基板にこのファームを書かない。[STM32C011F4P6](#stm32c011f4p6)）。

```text
  CYD (ESP32)        MAX3485 x2              cable (~2 m)            MAX3485 x2      UART pad (STM32C011F4P6)
 +--------------+   +-------------+                                +-------------+  +------------------------+
 | GPIO27 TX    |-->| DI  [U1 tx] |== down pair A/B ==============>| RO  [U3 rx] |->| PB7  USART1 RX         |
 |              |   | DE=1 /RE=1  |                                | DE=0 /RE=0  |  |                        |
 | GPIO22 RX    |<--| RO  [U2 rx] |<= up pair A/B =================| DI  [U4 tx] |<-| PC14 USART1 TX         |
 |              |   | DE=0 /RE=0  |  + bias (+120R) at the CYD end | DE  /RE=1   |<-| PB6  USART1 DE (AF4)   |
 | GND          |---+-------------+----------- 3.3V, GND --------->+-------------+--| VDD, VSS               |
 +--------------+                                                                   +------------------------+
                 the CYD-side MAX3485s, the LDO and the USB-C 5 V input sit on one interface board
            (it also sends 5 V and the 4 wires to the sound board, sound.md)
```

CYD 側の MAX3485 は、電源を兼ねるインターフェイス基板に載せます。この基板は USB-C で 5V を受け、CYD とサウンドボードに 5V を、パッドに LDO で作った 3.3V を送ります（[CYD Interface Board](#cyd-interface-board)）。

プロトコルは JVS のフレーミングとコマンドの番号を借りた「JVS 風」です。JVS との違いは次のとおりです。

| | JVS | UART パッド |
| --- | --- | --- |
| 物理層 | RS-485 の 2 線（差動、半二重）、115200 bps | RS-485 の 4 線（差動、全二重）、115200 bps 8N1 |
| SENSE 線 | あり（アドレスの割り当てに使う） | なし |
| ノード | 複数をデイジーチェーン | 今は返事をする機器はパッド 1 台だけで、アドレスは 1 に固定。上りを DE で切り替えるので、将来は複数を同じ線につなげる |
| コマンド | 多数 | リセット、アドレス設定、ID、機能、スイッチ読み出しだけ（[Commands](#commands)） |

English supplement: "JVS-like" means JVS packet framing, escaping, checksum and command codes, but no SENSE line, a single replying node fixed at address 1 for now, a 4-wire full-duplex RS-485 link instead of JVS's 2-wire half-duplex RS-485, and only a subset of commands.

## Physical Layer

2026-12-13 に、3.3V の TTL の UART から、RS-485 の差動の 4 線（全二重）に変えると決めました。TTL では CYD の RX を駆動できる機器が 1 台だけで、返事のできる機器を足せないためです。

- UART の設定は変わらない: 115200 bps、8N1（1 byte = 10 bit で約 87 µs）。使い方は CYD からの問い合わせと、機器の応答だけ（機器から勝手に送ることはない）
- **下りの組（CYD → 各機器）**: CYD のトランシーバーは送信を常に有効にする（DE を固定で high）。パッドもシンセも、受信側だけをこの組につなぐ。CYD のピンは TX と RX の 2 本のままで、方向の切り替えは要らない
- **上りの組（各機器 → CYD）**: 返事のできる機器（パッド）は、送っている間だけ DE を high にして駆動し、それ以外は線を離す。パッドの DE は USART1 のハードウェアの DE（PB6、AF4）で、送信の始まりと終わりに USART が自動で切り替える。ファームが止まっても線をふさがない
- **全二重なので、4 ms の周期の設計は変わらない**: パッドの応答を上りで受けている間に、下りでシンセのパケットを送れる（[sound.md](sound.md#poll-cycle)）。2 線の半二重にしなかったのは、CYD に DE の空きピンがないことと、送信と受信を順番にすると 4 ms に収まらない（約 4.2 ms）ため
- **RS-422 ではなく RS-485**: 下りの組は送信器が CYD の 1 台だけなので RS-422 でも足りるが、上りの組は複数のパッドが DE で順番に駆動する。これは RS-485 の使い方で、RS-422 の送信器（切り離せず、ぶつかることを想定していない）は上りに使えない。そこで、全部の機器を RS-485 のトランシーバーにそろえる
- **トランシーバー: MAX3485 を送信用と受信用に 2 個ずつ使う**（2026-12-13 に決定。手持ちが多いため）。MAX3485 は 3.3V で動く半二重（A/B が 1 組）の RS-485 なので、1 個では 4 線にならない。下りの組と上りの組に 1 個ずつ、片方は送信だけ、もう片方は受信だけに使う

  | 機器 | 下りの組（CYD → 各機器） | 上りの組（各機器 → CYD） | 個数 |
  | --- | --- | --- | --- |
  | CYD | U1 送信用: DI ← GPIO27、DE = high 固定、/RE = high 固定（受信は止める） | U2 受信用: RO → GPIO22、DE = low 固定、/RE = low 固定 | 2 |
  | パッド | U3 受信用: RO → PB7、DE = low 固定、/RE = low 固定 | U4 送信用: DI ← PC14、DE ← PB6（外付けのプルダウン）、/RE = high 固定 | 2 |
  | シンセ | 受信用: RO → XIAO の D7（GPIO1）、DE = low 固定、/RE = low 固定 | 送信用（将来用）: DI ← XIAO の D6（GPIO0、UART0 TX）、DE ← D5（GPIO7、ジャンパー JP4 経由、10k のプルダウン）、/RE = high 固定。今のファームは送らず、JP4 は標準で開放 | 2 |

  - 送信だけに使う個は /RE を high にして RO を止める（RO はどこにもつながない）。受信だけに使う個は DE を low にして送信を止める
  - パッドが「受信用」を持つのは、CYD からの問い合わせ（スイッチの読み出し `20`、リセット、ID など）を受けるため。パッドは問い合わせに答えるだけで、自分から送らない。誰がいつ上りの組を駆動するかを CYD の問い合わせで決めているので、受信をなくすと、複数のパッドで上りを分け合えず、4 ms の周期も組めない
  - DE の線に LED（と抵抗）を足すと、パッドが返事をしている間だけ光る（[STM32C011F4P6](#stm32c011f4p6)）
  - 5V の MAX485 は使わない。RO が 5V になり、ESP32 と RP2040 の入力は 5V に耐えない
  - 全二重の 1 チップのもの（MAX3491、SP3491 など）でも同じ配線になる（DE、/RE の固定のしかたは同じ）。安い「TTL と RS-485 の変換モジュール」は、半二重で送信の向きを自動で切り替えるものがほとんどで、このままでは使えない
- **上りのフェイルセーフ**: 誰も駆動していない間（返事の合間、パッドが未接続のとき）、上りの組は浮く。MAX3485 の受信側は線が開放のときは出力が high になるが、終端されて誰も駆動していないときは守れない。終端を付けるなら、CYD の端（U2 の A/B）で A をプルアップ、B をプルダウンするバイアスの抵抗（各 470Ω。終端と合わせて約 374 mV。[CYD Interface Board](#cyd-interface-board)）を付ける
- **終端**: 2 m、115200 bps なら無くても動くことが多い。付けられるように、上りは CYD の端、下りは線の一番遠い機器の端に 120Ω の場所を用意しておく
- **ケーブル**: 下りの組、上りの組、電源（パッドは 3.3V、サウンドボードは 5V）、GND。より対線がよい（LAN ケーブルと RJ45 も候補）。長さの目安は 2 m まで
- パッドは、インターフェイス基板の LDO が作る 3.3V を線から受ける（[CYD Interface Board](#cyd-interface-board)）。STM32C011、MAX3485 2 個、プルアップだけなので、電流は数 mA
- サウンドボードは、インターフェイス基板から 5V と 4 線を受ける（[sound.md](sound.md#bus)）

English supplement: decided 2026-12-13: 4-wire full-duplex RS-485. The CYD transceiver always drives the down pair (no direction pin needed on the CYD); replying nodes drive the up pair only while sending, with the pad using USART1 hardware DE on PB6 (AF4). Full duplex keeps the 4 ms poll cycle unchanged (2-wire half duplex would need a CYD DE pin and would not fit 4 ms). It is RS-485, not RS-422: the down pair has a single driver, but several pads take turns driving the up pair via DE, which RS-422 drivers cannot do, so every node uses RS-485 parts. Transceivers (decided 2026-12-13): two 3.3 V half-duplex MAX3485 per node, one transmit-only (/RE high) and one receive-only (DE low); the sound board also has a transmit-only MAX3485 for future replies (DE on XIAO D5 via jumper JP4, open by default; the current firmware never sends). The pad keeps its receiver because it only answers the CYD's polls, which is also what lets several pads share the up pair. No 5 V MAX485 (its 5 V RO would hit 3.3 V-only inputs). The MAX3485 receiver is fail-safe only for open inputs, so if the up pair is terminated, add bias resistors at the CYD end. Termination is optional at 2 m / 115200 bps. .ioc and pad firmware support it (2026-12-13); the 4-wire boards are not built yet.

## Wiring

### CYD

| 信号 | GPIO | コネクタ | 注意 |
| --- | --- | --- | --- |
| UART1 TX（→ 下りの組） | 27 | CN1 | 送信用の MAX3485（U1）の DI へ。U1 は DE、/RE とも high に固定 |
| UART1 RX（← 上りの組） | 22 | CN1 | 受信用の MAX3485（U2）の RO から。U2 は DE、/RE とも low に固定。内部プルアップも有効にする |
| 3.3V | | CN1 | 使わない（インターフェイス基板は自分の LDO の 3.3V を使う） |
| GND | | CN1 | |

- TTL のころの直列 100Ω は、トランシーバーとの間では要らない
- CYD の起動中は GPIO27 が不定になるが、パッドとシンセは SYNC（`E0`）と SUM で捨てるので害はない。基板では GPIO27 にプルアップを付ける（[CYD Interface Board](#cyd-interface-board)）

#### CYD Interface Board

CYD の横に置く、電源と線のインターフェイスを兼ねた開発用の基板です（2026-12-13 に決定）。

- USB-C で 5V を受け、CYD とサウンドボードに 5V を送る
- 基板の LDO で 5V から 3.3V を作り、自分の MAX3485 とパッドに使う。CYD の CN1 の 3.3V は使わない（つながない。2 つのレギュレーターの出力どうしをつながないため）
- 4 線の RS-485 を、パッド用とサウンドボード用のコネクターに並列に出す（星形。2 m、115200 bps なら問題ない）
- 外とのつなぎはピンヘッダーで出し、コネクターとケーブル（RJ45、JST、丸型など）は、使うときに変換ケーブルで作る

```text
 J0 USB-C ── F0 PTC ──┬─ TVS, C 10µF+ ─────────────────────── 5V rail
   CC1, CC2: 5.1k each → GND                                    │
                                                                ├── (D1) ── J5 5V → CYD P1 VIN
                                                                ├── F2 PTC ─ J6 5V → sound board
                                                                └── U5 LDO 3.3V ── 3V3 rail
 J1 (from CYD CN1)            U1 MAX3485 (tx only)
  GPIO27 ──┬────────────────── DI          A ──────── J2/J6 DOWN_A
           R1 10k → 3V3        DE, /RE = 3V3   B ──── J2/J6 DOWN_B
                               RO: no connect
                              U2 MAX3485 (rx only)
  GPIO22 ───────────────────── RO          A ──┬───── J2/J6 UP_A
                               DE, /RE = GND    ├ R3 470Ω → 3V3
                               DI = GND    B ──┼───── J2/J6 UP_B
                                               ├ R4 470Ω → GND
                                               └ JP1 + R5 120Ω (A-B)
  3V3 rail ── C1, C2 0.1µF (U1, U2) ── F1 PTC ── J2 3V3 → pad
  GND: J0, J1, J2, J5, J6 common
```

| 記号 | 部品 | 役目 |
| --- | --- | --- |
| J0 | USB-C のレセプタクル（電源だけ） | 5V の受電。CC1 と CC2 に、それぞれ別の 5.1kΩ を付けて GND に落とす（これがないと、C-C ケーブルの充電器は 5V を出さない）。データの線は使わない |
| F0 | ポリスイッチ（PTC、保持 1.5 A 程度） | 5V の入口。全体の最大はサウンドボード 0.6 A ＋ CYD 約 0.2 A ＋ 3V3 側 数十 mA で、約 0.85 A |
| （入口） | TVS（5V 用）、10 µF 以上のコンデンサー | 5V の入口のサージと、挿したときの揺れの対策 |
| J5 | ピンヘッダー（5V、GND） | CYD へ 5V を送る。CYD の P1（VIN、TX、RX、GND）の VIN と GND へ、変換ケーブルでつなぐ。P1 の TX と RX（UART0、ログ用）はつながない |
| D1 | ショットキーダイオード（任意。ジャンパーで外せるように） | CYD の USB を書き込みのために挿したとき、CYD の USB の 5V とこの基板の 5V がぶつからないように |
| J6 | 1x8 ピンヘッダー（2.54 mm） | サウンドボードへ: 5V、5V、GND、GND、DOWN_A、DOWN_B、UP_A、UP_B。サウンドボードの J1（8 ピン）と同じ並びで、電流のために 5V と GND は 2 本ずつ。サウンドボードには上りの送信回路もある（将来用、今は送らない） |
| F2 | ポリスイッチ（PTC、保持 1 A 程度） | J6 の 5V へ。サウンドボードの最大は約 0.6 A（スピーカー 2 台をフル出力）で、サウンドボードの仕様書は 1 A 以上を見込むよう求めている |
| U5 | 3.3V の LDO（150〜300 mA。AP2112K-3.3、XC6220 など） | 5V から 3V3 を作る。U1、U2、パッドに使う。入力と出力にデータシートどおりのコンデンサー |
| J1 | 1x3 ピンヘッダー（2.54 mm） | CYD の CN1 から: GND、GPIO22、GPIO27。CN1 の 3.3V はつながない。CN1 側のケーブルの並びは CYD の基板の印字で確かめる |
| J2 | 1x7 ピンヘッダー（2.54 mm）、3 番のピンを抜く | パッドへ: 3V3、GND、キー（ピンなし）、DOWN_A、DOWN_B、UP_A、UP_B。組の 2 本を隣どうしに並べる。パッドの基板の J1、J2 と同じ並び。ケーブルのハウジングの 3 番の穴をふさぐと、J6（5V）には挿さらない |
| U1 | MAX3485 | 送信用。DI ← GPIO27、DE と /RE は 3V3 に固定（いつも下りの組を駆動）。RO はつながない |
| U2 | MAX3485 | 受信用。RO → GPIO22、DE と /RE は GND に固定。使わない DI は GND に落とす |
| R1 | 10kΩ | GPIO27 のプルアップ。CYD の起動中や、UART パッドを使わない設定のときに、下りをアイドル（high）に保つ |
| R3、R4 | 470Ω | 上りの組のバイアス（A を 3V3 へ、B を GND へ）。誰も駆動していないときに U2 の RO を high にする |
| R5、JP1 | 120Ω と 2 ピンのジャンパー | 上りの組の終端。ジャンパーで入れたり外したりする |
| F1 | ポリスイッチ（PTC、100〜200 mA 程度） | J2 の 3V3 へ。ケーブルの先で短絡しても、U5 が落ちないように |
| C1、C2 | 0.1 µF ×2 | U1、U2 のそばに 1 個ずつ |
| （任意） | RS-485 用の TVS（SM712 など） | ケーブルが箱の外に出るときのために、J2、J6 の A/B に場所だけ用意する |

- バイアスの値: 終端を入れると、差動の電圧は 3.3V × 120 / (470 + 470 + 120) ≒ 374 mV で、MAX3485 が high と判定する 200 mV を余裕を持って超える。終端を外すと、ほぼ 3.3V の差になる。どちらの場合も、パッドの MAX3485 は問題なく上書きして駆動できる
- 下りの組は、ここでは終端しない。U1 はいつも駆動しているので、120Ω を付けるとずっと 15〜20 mA 流れる。2 m、115200 bps なら、終端なしで足りる
- 3V3 の消費: MAX3485 2 個、プルアップ、パッド（STM32C011 と MAX3485 2 個）で十数 mA まで
- 電源の順番: CYD、この基板の 3V3、サウンドボードは同じ 5V から同時に上がる。CYD の GPIO と U1、U2 は同じ 3.3V の高さなので、レベル変換は要らない
- **実機で要確認**: CYD の P1 の VIN と USB の 5V が、基板の上でどうつながっているか（ダイオードの有無）。それによって D1 が要るかを決める。確かめるまでは、CYD の USB とこの基板の USB-C を同時に挿さない
- 挿し間違え: パッドのケーブル（3 番をふさいだ 7 ピン）は、J6 にはどの位置でも挿さらないので、パッドに 5V がかかることはない。逆にサウンドボードのケーブルを J2 に挿すと、3V3 と GND がサウンドボードの 5V の 2 本でつながって短絡するが、F1 が切れるだけで壊れない
- USB-C の電源: 5V で 2 A 以上（3 A がよい）を出せる充電器を使う。CC の 5.1kΩ だけでは、電源が何 A 出せるかを確かめないので、電源の側で足りるものを選ぶ
- 置き場所: サウンドボードへの 5V は、細い線で 2 m 引くと約 0.3 V 下がる（サウンドボードの仕様書）。インターフェイス基板とサウンドボードは近く（数十 cm 以内）に置くか、太めの線にする
- サウンドボードの仕様書: `i2s_sound_board/docs/board_spec.md`（サウンドボードの担当が管理）

English supplement: the interface board is also the power board (decided 2026-12-13). USB-C (5.1k Rd on CC1 and CC2 separately, power only) supplies 5 V to the CYD (P1 VIN, optional Schottky against back-feed from the CYD's own USB, to be checked on the board) and to the sound board (J6: 5 V, GND and the 4-wire RS-485). An on-board 3.3 V LDO (U5) powers U1/U2 and the pad (J2: 3V3, GND, 4 wires); the CYD CN1 3.3 V is left unconnected so two regulators are never tied. Pad and sound connectors are in parallel (star). J6 is 1x8: 5V, 5V, GND, GND, DOWN_A, DOWN_B, UP_A, UP_B (same as the sound board's 8-pin J1, whose up-pair transmitter is for future use). The pad line header is 1x7 with pin 3 removed as a key (3V3, GND, key, DOWN_A/B, UP_A/B), so a keyed pad cable cannot go onto J6. F0 ~1.5 A hold (total ~0.85 A peak), F2 ~1 A hold (sound board peak ~0.6 A); use a 5 V USB-C supply of 2 A or more; keep the sound board close or use thick wire (~0.3 V drop over 2 m of 26 AWG).

**実機の基板で要確認**です。GPIO27 と GPIO22 は、I2C エキスパンダーの SDA と SCL（[ge_input.md](ge_input.md#external-buttons-i2c-expander)）と同じピンなので、UART パッドと I2C ボタンは同時には使えません（Kconfig で片方だけを有効にする。同じピンで両方を有効にすると、ビルドが止まる。[Kconfig](#kconfig)）。

### STM32C011F4P6

TSSOP20 で、I/O のパッドは 18 本です。SWD（PA13、PA14）と NRST（PF2）を残し、ボタン 12 本、UART の 2 本、DE の 1 本に使います（余りはない）。

割り当ては `controller/stm32c011/stm32c011.ioc` のとおりです（ユーザーが STM32CubeMX で決めた。この表と食い違うときは `.ioc` が正）。

**4 線にするための変更（2026-12-13、`.ioc` とファームは対応済み）**: USART1 の DE をハードウェアで出せるのは PB6、PA12、PA14 だけです（CubeMX のピンのデータ）。PA14 は SWCLK と BOOT0 なので避け、**PB6 を USART1_DE（AF4）にし、START を PC15 に移し、状態 LED をなくしました**。

**今の TTL の基板にこのファームを書かないでください**。TTL の基板では START が PB6 につながっていて、PB6 はいま DE の出力です。送信のたびに high を出すので、START を押していると出力が GND とぶつかります。基板を 4 線用に作り直す（START を PC15 へ、DE をトランシーバーへ）まで、TTL の基板には変更前のファーム（コミット 42eb4c3 まで）を使います。

| ピン | 用途 | User Label | 設定 |
| --- | --- | --- | --- |
| PB7 | USART1 RX（← 受信用の MAX3485 U3 の RO） | | AF0、内部プルアップ（下を参照） |
| PC14 | USART1 TX（→ 送信用の MAX3485 U4 の DI） | | AF0 |
| PB6 | USART1 DE（→ U4 の DE） | | AF4。DE は high で送信。外付けのプルダウン（下を参照） |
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
| PC15 | START | `button_start` | 同上（変更前は PB6） |
| PA13 | SWDIO | | 残す |
| PA14 | SWCLK（BOOT0 と兼用） | | 残す |
| PF2 | NRST | | 残す |

- ボタンは押すと GND につながる（active low）。基板に外付けのプルアップ（10kΩ 程度）があり、内部プルアップも保険として有効にしている
- PA11 と PA12 は、PA9 と PA10 が同じパッドにつながっている（マルチボンド。CubeMX では `PA11 [PA9]` のように出る）。PA9 と PA10 は設定せず、使わないままにする
- PC14 と PC15 は LSE（32.768 kHz の水晶）の端子と兼用で、出力の駆動力が小さい。PC14 の TX はトランシーバーの DI（CMOS 入力）を駆動するだけなので足りる。PC15 はボタンの入力なので問題ない
- PB7（USART1 RX）は内部プルアップを有効にしてある。トランシーバーの RO が駆動するので、ふつうは要らないが保険として残す。TX（PC14）は自分で駆動するのでプルなし
- PB6（DE）には外付けのプルダウン（10kΩ 程度）を付ける。リセット中と起動中はピンが不定（アナログの入力）なので、その間は上りの組を離しておくため。ほかのパッドの返事をふさがない
- PB6 の内部プルは No pull（DE の線なので、外付けのプルダウンに任せる）
- DE の切り替えの時間（DEAT、DEDT）は両方 16（1/16 ビット単位なので 1 ビット、約 8.7 µs）。DE を上げてから開始ビットまで、最後のストップビットから DE を下げるまでに 1 ビットずつ余裕を置き、MAX3485 の送信が有効になる時間が開始ビットに食い込まないようにする。CubeMX では USART1 の Parameter Settings の Advanced Parameters にある Assertion Time と Deassertion Time（Mode が Hardware Flow Control (RS485) のときだけ出る。0〜31）。既定値の 0 のままだと `.ioc` には行が書かれない
- 受信用（U3）の /RE は low、DE は low に固定する（いつも受ける）。送信用（U4）の /RE は high に固定する。自分の送信を自分で受けないのは、送信と受信が別のチップと別の組だから
- 状態 LED はなくした。付けたいときは、DE の線に LED（と抵抗）を足す。返事をしている間だけ光るので、通信中は薄く光り、未接続では消える（電源が入っていることは表せない）。DE の線の駆動力とトランシーバーの入力で確かめる
- PA14-BOOT0 の起動条件（オプションバイトの設定によっては、起動時の PA14 の状態で起動先が変わる）は、書き込みのときにデータシートとオプションバイトで確かめる

English supplement: pins follow controller/stm32c011/stm32c011.ioc (source of truth). Changed 2026-12-13 (.ioc and firmware done): PB6 is USART1_DE (AF4) with an external pull-down, START is on PC15, and the status LED is gone (optionally an LED on the DE line). Do not flash this firmware onto the old TTL board, where START is wired to PB6. PB6 has no internal pull; DEAT/DEDT are 16 (one bit each). Buttons have external ~10k pull-ups plus internal pull-ups as insurance. Leave the multi-bonded PA9/PA10 unconfigured. PC14/PC15 are LSE pins with weak drive (fine for TX into a transceiver and a button input).

#### Pad Board

STM32C011F4P6 と MAX3485 を 2 個載せた開発用の基板です（2026-12-13 に決定）。線、ボタン、SWD を、すべてピンヘッダーで出します。コネクターやボタンへの配線は、変換ケーブルで作ります。

```text
 J1/J2 line (1x7 keyed, ||)        U3 MAX3485 (rx only)          STM32C011F4P6
  DOWN_A/B ──┬── JP1 + R5 120Ω ──── A/B          RO ──────────── PB7  USART1 RX
             │   (default open)    DE, /RE = GND, DI = GND
             │                     U4 MAX3485 (tx only)
  UP_A/B ────┼──────────────────── A/B          DI ──────────── PC14 USART1 TX
             │                     /RE = 3.3V   DE ──┬───────── PB6  USART1 DE
             │                                       ├ R6 10k → GND
             │                                       └ JP2 + R7 1k + LED1 → GND (optional)
  3V3, GND ──┴── C 0.1µF ×3, 10µF ─────────────────────────────── VDD, VSS
                                    J3 buttons (1x14) ─ R 10k ×12 → 3.3V ─ PA0..PA8, PA11, PA12, PC15
                                    J4 SWD (1x5) ───────────────── 3V3, SWCLK(PA14), GND, SWDIO(PA13), NRST(PF2)
```

| 記号 | 部品 | 役目 |
| --- | --- | --- |
| J1、J2 | 1x7 ピンヘッダー（2.54 mm）×2、3 番のピンを抜く | 線: 3V3、GND、キー（ピンなし）、DOWN_A、DOWN_B、UP_A、UP_B（インターフェイス基板の J2 と同じ並び）。2 つは並列につながっていて、片方をインターフェイス基板へ、もう片方を次のパッドへの渡りに使える（サウンドボードは 5V が要るので、インターフェイス基板の J6 からつなぐ） |
| J3 | 1x14 ピンヘッダー | ボタン: GND、UP、DOWN、LEFT、RIGHT、A、B、C、D、E、F、START、SELECT、GND。押すと GND につながる（active low） |
| J4 | 1x5 ピンヘッダー | SWD: 3V3、SWCLK（PA14）、GND、SWDIO（PA13）、NRST（PF2）。ST-LINK とジャンパー線でつなぐ |
| U1 | STM32C011F4P6（TSSOP20） | ピンは [STM32C011F4P6](#stm32c011f4p6) の表のとおり |
| U3 | MAX3485 | 受信用。RO → PB7、DE と /RE は GND に固定。使わない DI は GND に落とす |
| U4 | MAX3485 | 送信用。DI ← PC14、DE ← PB6、/RE は 3.3V に固定（RO はつながない） |
| R6 | 10kΩ | PB6（DE）のプルダウン。リセット中と起動中に上りの組を離しておく |
| R5、JP1 | 120Ω と 2 ピンのジャンパー | 下りの組の終端。ふだんは外しておく（入れると CYD の U1 から 15〜20 mA 流れ続ける）。線を長くして波形が乱れるときだけ、一番遠い機器で入れる |
| R7、LED1、JP2 | 1kΩ、LED、2 ピンのジャンパー（任意） | DE の線の LED。パッドが返事をしている間だけ光る。PB6 の負荷は約 1〜2 mA |
| R8〜R19 | 10kΩ ×12（抵抗アレイでもよい） | ボタンの外付けのプルアップ。ケーブルが長くなっても入力が浮かないように。内部プルアップも有効のまま |
| C | 0.1 µF ×3、10 µF | STM32、U3、U4 のそばに 0.1 µF ずつ、全体に 10 µF |
| （任意） | 0.1 µF | NRST と GND の間。リセットのノイズ対策 |

- 電源は線の 3V3 だけからとる（基板にレギュレーターは載せない）。消費は STM32C011、MAX3485 2 個、プルアップで数 mA
- 上りの組は、パッドでは終端しない（終端とバイアスは CYD の基板にある）
- ボタンの線を長く引くときは、静電気の対策（直列抵抗や TVS）を後で考える。開発用の今は付けない
- 今の TTL の基板とは別物。この基板には 4 線のファーム（3361a53 以降）を書く

English supplement: a dev board with STM32C011F4P6 and two MAX3485, all I/O on 2.54 mm headers (adapter cables are made separately). J1/J2: two parallel 1x7 line headers (pin 3 removed as a key) with the same pinout as the interface board's J2 (one to the interface board, one to pass through to another pad; the sound board hangs off the interface board J6 because it needs 5 V). J3: 1x14 button header (GND, 12 buttons, GND), active low with external 10k pull-ups. J4: 1x5 SWD header (3V3, SWCLK, GND, SWDIO, NRST). U3 rx-only (RO to PB7), U4 tx-only (DI from PC14, DE from PB6 with a 10k pull-down, /RE high). Optional down-pair termination (jumper, normally open) and an optional DE LED. Powered from the line's 3V3 only.

## Packet Format

JVS と同じ形です。

```text
E0 | DST | LEN | DATA ... | SUM
```

| 項目 | 内容 |
| --- | --- |
| `E0` | SYNC。パケットの始まり |
| `DST` | あて先のアドレス。ホスト（CYD）0x00、パッド 0x01、ブロードキャスト 0xFF（[Address Map](#address-map)） |
| `LEN` | DATA の byte 数 + 1（SUM の 1 byte を含む） |
| `DATA` | コマンド（要求）、または STATUS と REPORT（応答） |
| `SUM` | (`DST` + `LEN` + `DATA` の全 byte) & 0xFF。SYNC は含めない |

### Address Map

アドレスの使い方です。JVS と同じく、返事ができる機器のアドレスは「つないだ場所の番号」で、種類は機能の問い合わせ（`14`）で調べます。受けるだけの機器は問い合わせに答えられないので、種類ごとに決まったアドレスで待ちます。

| 範囲 | 使い方 | 決め方 |
| --- | --- | --- |
| 0x00 | ホスト（CYD） | 固定 |
| 0x01〜0x0F | 返事ができる機器（パッドなど）。アドレスは番号で、種類は `14` で調べる | 今はパッド 1 台で、0x01 に固定。将来は割り当てる（下を参照） |
| 0x10〜0x1F | 受けるだけの機器。アドレスが種類を表す | 固定。0x10 = シンセ（[sound.md](sound.md)）。ほかは空き |
| 0x20〜0xFE | 予約 | |
| 0xFF | ブロードキャスト | 固定。受けるだけの機器は受けない |

- 0xD0 と 0xE0 は、DST に使うといつもエスケープされるので、割り当てない（予約の範囲にある）
- 種類のアドレス（0x10〜0x1F）は、同じ種類の機器を何台つないでも、全部が同じパケットを受ける
- 返事ができる機器の種類で、JVS の機能コードにないもの（例 振動、LED の出力）は、`14` の答えに独自のコードを足して表す（今はない）
- 受けるだけの機器がブロードキャストを受けないのは、パッドが未接続の間、CYD が約 1 秒ごとにリセット（`F0 D9`）をブロードキャストで送るため（[Disconnect And Reconnect](#disconnect-and-reconnect)）

#### Future: Multiple Pads

**保留**です。今は作りません。2P 用のパッドなどを足すときのために、0x01〜0x0F を空けてあります。案:

- SENSE 線がないので、JVS のように `F1` のブロードキャストで順に割り当てることはできない（アドレスのないパッドが全部同時に答えてぶつかる）
- 案: START を押しているパッドだけが、参加の問い合わせのブロードキャストに、自分の UID（STM32 の 96 bit の固有 ID）を付けて答える。CYD はその UID に次のアドレスを割り当てる（先に押した方が 1P）。アドレスは RAM に持ち、電源が切れたら参加し直す
- 1 台だけのときの手間を省くため、今の「START を押していなくても 0x01 で答える」動きは残せる
- 配線: 4 線の上りの組を全部のパッドで分け合う。パッドは自分が答えるときだけ DE で駆動する（[Physical Layer](#physical-layer)）。2 人が同時に押して参加の答えがぶつかっても、RS-485 のトランシーバーは同時駆動に耐えるので壊れず、SUM の誤りからやり直して回復する
- 別の案として、1 台のパッドで 2 人分を読む（`20 02 02`）方法もある。プロトコルは数字が変わるだけだが、ピンの多いマイコンが要る

English supplement: 0x01-0x0F are positional addresses for nodes that can reply (type discovered with command 14, as in JVS); 0x10-0x1F are fixed type addresses for receive-only nodes (0x10 = synth), which never accept broadcast. Multiple pads are deferred; the sketch is press-START-to-join with the STM32 UID, with every pad sharing the 4-wire up pair and driving it via DE only while replying.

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

STATUS `03`（SUM エラー）と `04`（あふれ）も、DST が 0x01 か 0xFF のパケットにだけ返します。ほかのあて先（例 0x10 のシンセ。[sound.md](sound.md)）のパケットは、壊れていても応答せずに捨てます。同じ線に別のノードあてのパケットが流れても、CYD に頼んでいない応答が届かないようにするためです。

English supplement: STATUS 03/04 are sent only for broken packets whose DST is 0x01 or 0xFF; broken packets to other addresses (e.g. the synth at 0x10, docs/sound.md) are dropped silently.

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

- FreeRTOS のタスク `cyd_pad_uart` を core 0 に置く（[design.md](design.md#game-loop) で core 0 を入力と音のタスクに充てている。スタックは Memory Budget の「入力 4KB」）。優先度は 6（ゲームのタスクは core 1 の 5。core 0 にあるのは ESP-IDF のシステムのタスク（ipc、esp_timer。どちらも上）と idle だけ。入力タスクはほとんど寝ているので、上にしても他を邪魔しない）
- 決まった周期（既定 4 ms、約 250 Hz。Kconfig `CYD_PAD_UART_POLL_MS`）で、スイッチ読み出し（`20 01 02`）を送り、応答をタイムアウト付き（例 3 ms）で待つ。ESP-IDF の UART ドライバの読み出し（`uart_read_bytes()`）で待ってかまわない（ゲームのタスクではないため）。送る前に `uart_flush_input()` で古い受信を捨てる。DST が 0x00 以外のパケットは読み飛ばし、SUM の誤りや形の誤り（LEN）が来たら待たずにその回を失敗にする
- パッドは、DST が 0x01 か 0xFF のパケットで SUM の誤りやあふれを受けると、1 byte の DATA（STATUS `03` か `04`）で応答する（[Response](#response)、[Firmware Details](#firmware-details)）。スイッチ読み出しへの応答がこの形なら、`cyd_pad_uart_logic_switch_reply()` は STATUS が `01` でないので BAD_STATUS（エラーの数の「status」）にする。`F1` への応答なら、接続とはみなさない。要求に対応しない遅れた応答（例 SUM の壊れたブロードキャストのリセットへの STATUS `03`）は、次の要求を送る前の `uart_flush_input()` で捨てる
- 有効な応答なら、ボタンの状態を `GE_BTN_*` に直して、ゲームのタスクと共有する状態を更新する
- 周期は `vTaskDelayUntil()` で刻む（応答を待った時間の分だけ周期が延びないように）。ms 単位の周期にできるのは、`sdkconfig.defaults` で `CONFIG_FREERTOS_HZ=1000` にしてあるため（100 Hz だと 10 ms 単位になる）

1 回の問い合わせの時間（115200 bps 8N1 で 1 byte ≈ 87 µs）:

| 区間 | byte 数 | 時間 |
| --- | --- | --- |
| 要求 | 7 | 約 0.61 ms |
| 応答 | 9 | 約 0.78 ms |
| 合計（パッドの処理は数 µs） | 16 | 約 1.4 ms |

4 ms の周期に収まります。エスケープで byte が増えても（最悪で応答は 2 倍近く）、3 ms のタイムアウトの中に収まります。

- ドライバは、受信が止まってから決まった時間（RX timeout）たって、FIFO の byte をリングバッファに移す。既定の 10 symbol（約 0.87 ms）では待ちが長いので、2 symbol（約 0.17 ms）にしている
- ドライバのリングバッファは 256 byte（ハードウェアの FIFO の 128 byte より大きくする決まり）、送信のバッファはなし（7 byte の要求は FIFO にそのまま入る。M3 で要求の直後に音のパケットを足しても 39 byte 以下で、FIFO に収まる。[sound.md](sound.md#poll-cycle)）
- `CYD_PAD_UART_POLL_MS` を 2 にしたときは、タイムアウトした回だけ周期を超える（`vTaskDelayUntil()` は次の周期をすぐに始める）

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

- 接続とみなすのは `F1` に STATUS `01`、REPORT `01` の 2 byte が返ったとき。ID や機能の応答がおかしいときは、警告をログに出すだけで接続として続ける（スイッチ読み出しが使えれば足りるため）
- `cyd_pad_uart_init()` は UART のドライバを入れてタスクを作るだけで、すぐ戻る。ドライバやタスクを作れなかったときは、警告をログに出し、無効のまま `ESP_OK` を返す
- タスクの始めに、周期とピンを 1 回ログに出す（例 `polling every 4 ms (4 ticks), UART1 TX 27 RX 22, 115200 bps`）

### Disconnect And Reconnect

- 応答のない問い合わせが続けて N 回（例 25 回、4 ms 周期で約 100 ms）になったら、未接続とみなして `held` と `pressed_since_read` を 0 にする（押しっぱなしのまま残らないように）。それより短い抜けでは、前の `held` を使い続ける
- 未接続の間は、入力タスクが約 1 秒ごとに初期化（リセット 2 回、`F1 01`、ID、機能）をやり直す。未接続になった直後は 1 回すぐにやり直し、その後は前の試しの始まりから 1 秒ごと。未接続の間はスイッチ読み出しを送らない。応答が来たら接続に戻り、ログに出す（約 1 秒で復帰）
- SUM エラー、STATUS（または REPORT）が `01` 以外、形の合わない応答、タイムアウトの数を数え、取り出せるようにする（`cyd_pad_uart_error_count()` は 4 つの和。`cyd_buttons_i2c_error_count` と同じ考え方）。数えるのは接続中のスイッチ読み出しだけで、未接続の間の初期化の失敗は数えない（パッドをつないでいないだけで数が増えないように）
- 失敗の種類は問わず、続けて N 回で未接続になる。1 回でも有効な応答が来たら、続けての回数は 0 に戻る
- 接続と未接続の移り変わりを、その時点の数と一緒にログに出す。スイッチ読み出しの失敗は、最初の 1 回と、合計が 100 の倍数になったときにログに出す
- この状態機械と共有の状態は `cyd_pad_uart_logic.c`（純粋な C。時刻は引数で渡す）にあり、host テストで確かめる。ロックは持たず、`cyd_pad_uart.c` が portMUX のクリティカルセクションで包む

### Combining

今と同じ OR です。

```c
held = BOOT | cyd_buttons_i2c_read() | cyd_pad_uart_read();
```

`cyd_pad_uart_read()` は、無効のときと未接続のときに 0 を返します。

## Controller Firmware

STM32C011 のファームの方針です。

- クロックは HSI48 を 4 で割った 12 MHz（SYSCLK、AHB、APB、USART1 とも 12 MHz。外付けの水晶は使わない）。115200 bps の誤差は約 0.16% で、UART には十分。ボタンを 1 ms ごとに読み、1 byte ずつ割り込みで受けるだけなので、速さも足りる
- 1 ms ごと（SysTick）に 12 本の GPIO を読む
- チャタリングの除去は、最初の変化をすぐに確定し、そのピンのそれ以降の変化を 5 ms 無視する（lock-out、eager debounce）。除去のために遅れることはない。押した状態は少なくとも 5 ms 続いて見えるので、4 ms 周期の問い合わせで取りこぼさない
- USART1 の受信割り込みで 1 byte ずつ受け取り、状態機械でパケットを組み立てる（`pad_proto` の逐次解析）
- パケットがそろったら、確定済みのボタンの状態から応答をすぐに組み立てて送る
- ドライバは LL を使う（HAL は使わない）

English supplement: eager debounce: the first edge is reported at once and further changes on that pin are ignored for 5 ms, so debouncing adds no latency.

### Firmware Details

`controller/stm32c011/App/pad_app.c` の実装です（2026-12-08。実機の確認はこれから）。

| 文脈 | 優先度（NVIC） | 内容 |
| --- | --- | --- |
| SysTick（1 ms） | 3 | `pad_app_tick_1ms()`: ボタンの読み取り、チャタリング除去 |
| USART1 の受信割り込み | 0 | `pad_app_usart1_irq()`: 1 byte を `pad_proto` の逐次解析に入れ、そろった要求をメインループに渡す |
| メインループ | | `pad_app_poll()`: 要求があれば応答を作って送る。なければ `__WFI()` で寝る |

- SysTick: `LL_Init1msTick()`（CubeMX の生成コード）は SysTick を 1 ms で動かすが、割り込み（TICKINT）は有効にしない。`pad_app_init()` が `LL_SYSTICK_EnableIT()` で有効にし、`SysTick_Handler` の USER CODE の区画から `pad_app_tick_1ms()` を呼ぶ
- ボタン: tick ごとに GPIOA、GPIOB、GPIOC（START の PC15）の入力レジスタを 1 回ずつ読み（`LL_GPIO_ReadInputPort`）、`main.h` の User Label のマクロ（`button_up_Pin`、`button_up_GPIO_Port` など）の表で `GE_BTN_*` のビットに並べる（active low）
- チャタリング除去: ピンごとに lock-out の数（`uint8_t` × 12）を持つ。数が 0 のピンが変わったら、確定した状態をすぐに反転し、数を 5 にする。数は tick ごとに 1 ずつ減り、その間（5 ms）はそのピンの変化を無視する。確定した状態（`uint32_t`）は SysTick だけが書く
- 受信の割り込み: CubeMX は NVIC で USART1 の割り込みを有効にするが、USART の割り込み要因は有効にしない。`pad_app_init()` がエラーのフラグを消し、RDR を空にしてから RXNE（C0 では RXNE_RXFNE。FIFO は無効）の割り込みを有効にする
- 受信のエラー: ORE、FE、NE のどれかが立っていたら、3 つとも ICR で消し（ORE を残すと受信が止まる）、組み立て途中のパケットを捨て、その byte も捨てる
- 要求の受け渡し: あて先が 0x01 か 0xFF の正しいパケットは、1 つだけの「保留中の要求」の枠に写してフラグを立てる。枠がふさがっているときに来た要求は捨てて数える（CYD は応答を待ってから次を送るので、ふつうは起きない）。メインループは要求を手元に写してすぐに枠を空けるので、応答を送っている間も次の要求を受けられる
- 逐次解析のエラーへの応答: DST が 0x01 か 0xFF なら、SUM の誤りには STATUS `03`、あふれ（LEN - 1 > 32）には STATUS `04` を、1 byte の DATA で返す（CYD がタイムアウトを待たずに失敗を数えられるように）。ほかのあて先のときは応答しない（[Response](#response)）。どちらも DST にかかわらず `sum_errors`、`overflows` に数える。LEN = 0 は数えるだけで応答しない
- 応答: `pad_proto_pad_handle()` に確定したボタンの状態と ID `CYD-PAD;STM32C011;v1` を渡して DATA を作り、`pad_proto_encode()` でホスト（0x00）あてのパケットにして送る
- 送信: TXE（TXFNF）を待って 1 byte ずつ書く（ポーリング）。ふつうは 9 byte（約 0.8 ms）、最大 71 byte（約 6.2 ms）。DE は USART1 の DE モード（CubeMX が `MX_USART1_UART_Init` で `LL_USART_EnableDEMode`、極性 high を設定する）が、最初の開始ビットの前に上げ、最後のストップビットの後（と DEDT の後）に下げる。受信は別の組なので、TC は待たない。送っている間も SysTick と受信の割り込みは動く
- 状態 LED の処理はなくした（PC15 は START）
- 寝るとき: 割り込みを禁止してフラグを確かめ、禁止したまま `__WFI()` で寝て、起きてから許可する（確かめた直後に来た要求で、次の割り込みまで待たされないように）
- リセット（`F0 D9`）: 何も送らず、逐次解析もリセットしない。解析はパケットがそろうたびに「SYNC 待ち」に戻っており、リセットの要求そのものが保留中の要求だったため。メインループからリセットすると、すでに届き始めた次のパケット（2 回目の `F0 D9` など）を捨ててしまう。ボタンの読み取りは止めない
- 数: `pad_app_stats`（`requests`、`replies`、`uart_errors`、`sum_errors`、`overflows`、`format_errors`、`dropped`）。デバッガーで読む
- printf と malloc は使わない

English supplement: SysTick (1 ms) scans and debounces, the USART1 RX ISR decodes and hands one pending request to the main loop, which replies by polled TX and otherwise sleeps in WFI. Decoder SUM errors get STATUS 03 and overflows STATUS 04, only when DST is 0x01 or 0xFF (counted for any DST). A reset (F0 D9) sends nothing and does not touch the decoder, which is already idle after every complete packet.

## Code Layout

`pad_proto`、`cyd_pad_uart` とそれぞれの host テスト、STM32 のファームのアプリ（`controller/stm32c011/App/`）があります。

| 場所 | 内容 |
| --- | --- |
| `components/platform/pad_proto/` | パケットの組み立て、エスケープ、SUM、逐次解析（状態機械）。純粋な C で、ESP-IDF のヘッダーを使わない。CYD、STM32 のファーム、host テストで共有する |
| `components/platform/cyd_pad_uart/` | ESP-IDF の UART ドライバを使う CYD 側の部品。入力タスク `cyd_pad_uart` と `cyd_pad_uart_init()`、`cyd_pad_uart_read()`、`cyd_pad_uart_connected()`、`cyd_pad_uart_error_count()` を持つ（形は `cyd_buttons_i2c` にならう）。無効のときは何もしない関数だけになる |
| `components/platform/cyd_pad_uart/cyd_pad_uart_logic.c` | 純粋な C の部分: 共有の状態（`held`、`pressed_since_read`）、接続の状態機械（N = `CYD_PAD_UART_FAIL_LIMIT` = 25）、やり直しの時刻（`CYD_PAD_UART_RETRY_MS` = 1000）、エラーの数、スイッチ読み出しと `F1` の応答の判定 |
| `controller/stm32c011/` | STM32 のファーム。CubeMX のプロジェクトはユーザーが作った（下を参照） |
| `controller/stm32c011/App/pad_app.c`、`pad_app.h` | ファームのアプリ（[Firmware Details](#firmware-details)）。生成されたファイルからは USER CODE の区画で呼ぶだけ |
| `test/host/test_pad_proto.c` | `pad_proto` の host テスト（`test/host/run.sh`） |
| `test/host/test_cyd_pad_uart_logic.c` | `cyd_pad_uart_logic` の host テスト。[Shared State](#shared-state) の短い押下の例、押しっぱなし、読んだら 0 に戻ること、ちょうど N 回で未接続、成功で回数が 0 に戻ること、やり直しの時刻（32 bit の ms の一周も）、エラーの数、応答の判定 |

シミュレーターは変えません（キーボードがボタンのまま）。

### pad_proto API

`components/platform/pad_proto/include/pad_proto.h` の公開関数です。malloc も stdio も使わず、バッファは固定の大きさです（DATA は最大 `PAD_PROTO_MAX_DATA` = 32 byte。いちばん大きい ID の応答が、29 文字までの ID を入れられる大きさ）。ボタンのマスクは `GE_BTN_*` と同じビットです（`ge_core.h` は include しない）。

- `pad_proto_encode()`: DATA からパケット（SYNC、DST、LEN、DATA、SUM、エスケープ込み）を作る。収まらなければ 0
- `pad_proto_decoder_reset()`、`pad_proto_decoder_feed()`: 1 byte ずつの逐次解析。`PACKET` のときに `dst`、`data`、`data_len` が読める。SUM の誤り、あふれ（LEN - 1 > 32）、LEN = 0 を返し、次の `E0` で立ち直る
- `pad_proto_buttons_to_switch()`、`pad_proto_switch_to_buttons()`: `GE_BTN_*` と JVS のプレイヤーの 2 byte の変換（[Button Map](#button-map)）
- `pad_proto_req_reset()`、`_set_addr()`、`_id()`、`_features()`、`_switch()`: CYD が送る要求の DATA を作る
- `pad_proto_parse_switch_reply()`、`_id_reply()`、`_features_reply()`: 応答の DATA を確かめて取り出す（STATUS `01`、REPORT `01` で、形が合うときだけ true）
- `pad_proto_pad_accepts()`: パッドが受けるあて先か（0x01 と 0xFF）
- `pad_proto_pad_handle()`: パッド側。要求の DATA のコマンドを順に処理して応答の DATA を作る。リセットは 0 を返してイベントで知らせる。パラメーターが途中で切れたコマンドは REPORT `02` で処理を終える。応答が収まらなければ STATUS `04` だけを返す

### Kconfig

menuconfig の `CYD UART pad` で選びます。命名は `components/platform/cyd_buttons_i2c/Kconfig` にならいます。

| 項目 | 既定値 | 内容 |
| --- | --- | --- |
| `CYD_PAD_UART_ENABLED` | n | UART パッドを使う |
| `CYD_PAD_UART_PORT` | 1 | UART の番号（範囲 1..2。UART0 はコンソール） |
| `CYD_PAD_UART_TX_GPIO` | 27 | CYD の TX（範囲 0..33。34..39 は入力専用） |
| `CYD_PAD_UART_RX_GPIO` | 22 | CYD の RX（範囲 0..39）。内部プルアップを有効にする |
| `CYD_PAD_UART_BAUD` | 115200 | 範囲 9600..1000000。パッドのファームと合わせる |
| `CYD_PAD_UART_POLL_MS` | 4 | 入力タスクがパッドに問い合わせる周期（範囲 2..20 ms）。5 ms より長くすると、パッドの lock-out（5 ms）より短い押下を取りこぼすことがある |

I2C ボタンと同じピンなので、ビルドで止めます。`CYD_PAD_UART_ENABLED` で、I2C ボタンのチップが Off 以外で、パッドの TX か RX が I2C の SDA か SCL と同じ GPIO のとき、`cyd_pad_uart.c` の `#error` でビルドが失敗します。

```text
error: #error "CYD UART pad and CYD I2C buttons share a GPIO: set the I2C buttons chip to Off or move the pins (menuconfig)"
```

ピンが重ならなければ、両方を同時に使えます（ボタンは OR でまとまる）。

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
| PC15 | GPIO_Input、Pull-up、User Label `button_start` |
| PB6 | USART1 の Hardware Flow Control（RS485）で USART1_DE（AF4）。Driver Enable の極性は High。DEAT と DEDT は 16。内部プルは No pull。[STM32C011F4P6](#stm32c011f4p6) |
| PB7 のプル | Pull-up（ケーブルを抜いたときに RX が浮かないように。[Wiring](#stm32c011f4p6)） |

CMake なので、arm-none-eabi-gcc でのビルドと、STM32CubeIDE での利用を両立できる見込みです。LL と CMSIS は CubeMX が `Drivers/` に生成します。

### Adding pad_proto

CubeMX で生成したプロジェクトに、次のように足してあります。

- CubeMX が生成したコードは、`/* USER CODE BEGIN */` と `/* USER CODE END */` の区画の外を手で直さない（作り直したときに消えるため）。`stm32c011.ioc`、`cmake/stm32cubemx/`、`Drivers/`、スタートアップとリンカーのファイルも直さない
- アプリのコードは `App/pad_app.c` と `App/pad_app.h` に置き、生成されたファイルの次の区画から呼ぶ

  | ファイル | USER CODE の区画 | 中身 |
  | --- | --- | --- |
  | `Core/Src/main.c` | `Includes` | `#include "pad_app.h"` |
  | `Core/Src/main.c` | `2` | `pad_app_init();` |
  | `Core/Src/main.c` | `3`（`while (1)` の中） | `pad_app_poll();` |
  | `Core/Src/stm32c0xx_it.c` | `Includes` | `#include "pad_app.h"` |
  | `Core/Src/stm32c0xx_it.c` | `SysTick_IRQn 0` | `pad_app_tick_1ms();` |
  | `Core/Src/stm32c0xx_it.c` | `USART1_IRQn 0` | `pad_app_usart1_irq();` |

- トップの `CMakeLists.txt` には USER CODE の区画がなく、代わりにユーザー用に空けてある場所がある（ファイルの先頭のコメントのとおり、CubeMX はこのファイルを最初に 1 回だけ生成し、作り直さない）。次のように足した（パスは `${CMAKE_CURRENT_SOURCE_DIR}` から）
  - `# Add user sources here`: `App/pad_app.c`、`../../components/platform/pad_proto/pad_proto.c`
  - `# Add user defined include paths`: `App`、`../../components/platform/pad_proto/include`
- CubeMX が作り直す `cmake/stm32cubemx/CMakeLists.txt` は直さない
- `cmake/gcc-arm-none-eabi.cmake` にはもとから `-ffunction-sections -fdata-sections` と `-Wl,--gc-sections` があるので、`pad_proto` の使わない関数（CYD 側の関数）はリンクで落ちる。コンパイルとリンクのオプションは足していない

English supplement: never edit CubeMX-generated C code outside USER CODE blocks; app code lives in App/pad_app.c. The top-level CMakeLists.txt is generated once and has "# Add user sources here" style slots: pad_app.c, pad_proto.c and their include dirs are added there, not in cmake/stm32cubemx/. The toolchain file already uses -ffunction-sections and --gc-sections.

### Build

ファームのビルドです。arm-none-eabi-gcc を PATH に入れておく（例 STM32CubeIDE に入っている GNU tools。macOS では `/Applications/STM32CubeIDE.app/Contents/Eclipse/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.*/tools/bin`）。cmake と ninja も要ります。

```sh
cd controller/stm32c011
cmake --preset Release && cmake --build --preset Release   # build/Release/stm32c011.elf
cmake --preset Debug && cmake --build --preset Debug       # build/Debug/stm32c011.elf
```

大きさ（2026-12-08、GNU tools for STM32 14.3）:

| ビルド | FLASH（16 KB） | RAM（6 KB） |
| --- | --- | --- |
| Release（-Os） | 4204 B（26%） | 1696 B（28%） |
| Debug（-O0） | 8752 B（53%） | 1704 B（28%） |

- RAM のうち 1536 B は、リンカースクリプトが取っておくヒープ（0x200）とスタック（0x400）。アプリとドライバの静的な変数は 160 B 程度
- いちばん深いスタックの使い方は `pad_app_poll()` の 184 B（`-fstack-usage` の `.su`）
- `App/` は `-Wall -Wextra -Wconversion` で警告なし

## Bring-up Without The Controller

STM32 の基板ができる前に、CYD 側を確かめる案です。

- 3.3V の USB シリアル変換を、CYD の GPIO27（変換の RX へ）、GPIO22（変換の TX へ）、GND につなぐ。電源は CYD と変換の両方から入れない（3.3V はつながない）。CYD にトランシーバーを付けた後は、4 線（全二重）に対応した USB の RS-485 変換を使う
- PC 上の小さなスクリプト（例 Python と pyserial）でパッドのふりをする。要求を解析して、ID、機能、スイッチ読み出しに応答し、キーボードでボタンの状態を変える
- 同じスクリプトで、SUM の誤り、エスケープの入った応答、応答しない時間を作り、CYD のエラー数と未接続の扱いを確かめる

## Device Checklist

実機で確かめる項目です（M2b の実装の後）。

- [ ] パッドをつながずに起動しても、警告のログが出るだけで、デモが動く
- [ ] パッドをつないで起動すると、ID と機能（1 player、12 buttons）がログに出る
- [ ] 12 ボタンが全部、[Button Map](#button-map) のとおりに効く
- [ ] 方向キーと A などの同時押しが効く
- [ ] オシロスコープかロジックアナライザーで、PB6（DE）がパッドの応答の間だけ high になる。リセット中と起動中は low のまま
- [ ] パッドを抜いた状態でも、CYD の RX にでたらめなバイトが来ない（上りのフェイルセーフ。CYD のエラー数が増えない）
- [ ] PC15 に移した START が効く
- [ ] ファームが動いている間に SWD のデバッガーをつなぎ、`pad_app_stats` を読める（メインループは `__WFI()` で寝ている）
- [ ] 2 m のケーブルで数分動かしても、`pad_app_stats` の `uart_errors` と `dropped` が 0 のまま
- [ ] CYD とのケーブルを抜いたパッドが、RX のノイズで誤動作しない（下りのフェイルセーフ。`pad_app_stats` の `uart_errors` が増えない）
- [ ] パッドを挿し直したとき（3.3V も一緒につながる）に、CYD がリセットしない（突入電流で電圧が下がらない）
- [ ] インターフェイス基板: C-C ケーブルの USB 充電器で 5V が出る（CC の 5.1kΩ）。CYD、サウンドボード、パッドが同時に動く
- [ ] CYD の P1 の VIN と USB の 5V のつながりを確かめ、D1 が要るかを決める
- [ ] 動かしている途中でパッドを抜くと、押していたボタンが残らない（`held` が 0 になる）。挿し直すと、約 1 秒で復帰し、ログに出る
- [ ] 2 m のケーブルで、エラーの数が増えない（数分ボタンを押し続けて確かめる）
- [ ] パッドをつないでも、入力タスクで fps が落ちない（30 Hz と 60 Hz で `fps`、`dropped ticks` を見る）
- [ ] 1 フレームより短く、ボタンを軽くたたいても、ゲームで押したことになる（60 Hz で試す）
- [ ] 問い合わせの周期とエラーの数がログに出る（起動時に 1 回、またはデモの統計のログと同じく定期的に）
- [ ] I2C ボタンを有効にしていないことを確かめてから試す（同じピンのため）
