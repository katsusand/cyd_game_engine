# cyd_game_engine

CYD (ESP32-2432S028R 系) 向けの、スプライトとタイルマップによる 2D ゲームエンジンです。

設計は [docs/design.md](docs/design.md) にまとめています。今は M2（入力）まで実装した段階で、実機での確認はこれからです。既定ではエンジンのデモ（[docs/m1_demo.md](docs/m1_demo.md)）が起動します。入力（タッチパッド、タッチ補正、BOOT、I2C エキスパンダー）は [docs/ge_input.md](docs/ge_input.md) にまとめています。M0 の転送ベンチマーク（[docs/m0_benchmark.md](docs/m0_benchmark.md)）は menuconfig の `Game app` で選べます。

Mac 上のシミュレーターは [docs/sim.md](docs/sim.md)、host テストは `bash test/host/run.sh` です。

```bash
./scripts/idf-build.sh
```

```bash
./scripts/idf-flash-monitor.sh /dev/cu.usbserial-XXXX
```

English supplement: early stage (M2 implemented, device run pending). Targets ESP-IDF v5.5.6 and an ESP32 CYD-class board with 4 MB flash and no PSRAM.

## License

Apache-2.0。CYD の基盤コードの一部は esp32_project からコピーしたものです（出典は docs/design.md を参照）。
