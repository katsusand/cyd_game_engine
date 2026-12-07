# cyd_game_engine

CYD (ESP32-2432S028R 系) 向けの、スプライトとタイルマップによる 2D ゲームエンジンです。

設計は [docs/design.md](docs/design.md) にまとめています。今は M0 の段階で、`main/` は帯の転送速度を測るベンチマークです（[docs/m0_benchmark.md](docs/m0_benchmark.md)）。

```bash
./scripts/idf-build.sh
```

```bash
./scripts/idf-flash-monitor.sh /dev/cu.usbserial-XXXX
```

English supplement: early stage (M0). Targets ESP-IDF v5.5.6 and an ESP32 CYD-class board with 4 MB flash and no PSRAM.

## License

Apache-2.0。CYD の基盤コードの一部は esp32_project からコピーしたものです（出典は docs/design.md を参照）。
