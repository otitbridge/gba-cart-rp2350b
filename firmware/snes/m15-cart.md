# M15　SFCコアとカートリッジ機能の統合

## 構成

[ビルド設定](rp/CMakeLists.txt)の `SNES_CART=ON` で、[M14の受信側](receiver/README.md)をソースからビルドし、[M13の送信側](link/README.md)とSFCコアを同一のRP2350B用ELFにリンクする。通常版はOFF。M11・M12の計測用ビルドとは同じ領域を使うため併用を拒否する。

- [起動処理](rp/probe.c)は最初にGBA受信プログラムをコピーしてバス応答を開始し、その後SFCコアを初期化する。Core 0でエミュレーションと通知処理、Core 1で先読み、PIOとDMAでバス応答。クロックの引き上げなし。
- 実機用のステップ数は0（連続実行）。4回に1回描画し、前の画像が未確認なら描画だけを省略する。毎ステップの先頭で通知を調べる。画像は公開窓へ直接出力し、診断用と転送用の検査値を計算してから公開する。
- 0x2007A000に通知リング、0x2007B000は予備、0x2007C000に起動イメージ、0x2007CF00にヘッダ、0x2007D000に画像。Core 1の先読み関数はSRAM内。GPIO47は入力。内部ミキサーは動作し、外部音声、操作、永続セーブは無効。
- Flash先頭から使用する独立した構成で、既存カートリッジ用ファームと共存させない。試験結果をFlashに書く機能もBOOTSELへの自動復帰もない。M15ではボードに書き込んでいない。

## 再現方法

M10のSDK、Armツールチェーン、Mac候補版、Unicornを使用。ローカルROMと生成物はGit対象外に置く。リポジトリ直下から実行する。

```bash
set -eu
umask 077
W="$PWD/build/snes-core"
D="$W/m15"
P="$PWD/firmware/snes/rp"
export PYTHONPATH="$W/verify-lib"
ROM="$PWD/../snes-dumper-mega2560pro/output/sfc/super-mario-world.sfc"
for test in smoke game; do
    dir="$D/$test"
    input=""
    if [ "$test" = game ]; then input="$ROM"; fi
    cmake -S "$P" -B "$dir" -G Ninja -DSNES_SOURCE_DIR="$W/candidate" \
        -DCMAKE_BUILD_TYPE=MinSizeRel -DSNES_CART=ON -DSNES_ROM="$input"
    cmake --build "$dir" --target snes_core_probe
    python3 -B "$P/check_layout.py" "$dir/snes_core_probe.elf"
done
python3 -B "$P/check_run.py" "$D/smoke/snes_core_probe.elf" "$D/smoke/probe.sfc" 12 4
elf="$D/game/snes_core_probe.elf"
python3 -B "$P/check_run.py" "$elf" "$ROM" 7200 4
SNES_DELAY_ACK=1 python3 -B "$P/check_run.py" "$elf" "$ROM" 32 4
SNES_CAPTURE_FIRST=48 python3 -B "$P/check_run.py" "$elf" "$ROM" 200 4
```

最後の実行で表示された arm.* ディレクトリを RUN に指定し、以下を実行する。自作ROMでも同様に smoke の display.gba と自作ROM実行時の windows.bin を使う。

```bash
python3 -B firmware/snes/receiver/test_display.py "$D/game/display.gba" "$RUN/windows.bin" --cart
```

## 検証範囲

[Macの試験](rp/cart_model.py)は bus_start の入口で起動コードのコピーと未公開状態を確認する。周辺回路の初期化とCore 1起動を省き、DMA書込み位置とリング内容を模擬する。bus_poll、送信処理、コアはリンクしたArmコードを実行。実行上限だけはUnicorn側のコピーで設定する。GBA側の実行は取得した窓を使う別の試験で、両CPUのタイミングを同時に再現していない。

## 結果

| 項目 | 自作ROM | 対象ROM |
|---|---:|---:|
| Flash使用量（バイト） | 250,740 | 709,492 |
| SFC ROM（バイト） | 65,536 | 524,288 |
| GBA起動イメージ（バイト） | 808 | 808 |
| 主SRAM予約込み（バイト） | 506,300 | 506,300 |
| 両スタック込み（バイト） | 514,492 | 514,492 |
| 未配分（バイト） | 17,988 | 17,988 |

両版とも容量検査合格。対象ROMは0x1002C6DC〜0x100AC6DB、直後に受信プログラムを格納。転送領域の予約を保守的に維持した。通常版はM10、計測3版はM12のバイナリとそれぞれ全バイト一致。計測版と統合版を同時に有効にすると設定時に拒否されることも確認。

| Mac上の検証 | 結果 |
|---|---|
| 自作ROM | 12ステップ、3枚、内部音声8,820ステレオフレーム一致。Core 0スタック書込み観測520バイト |
| 対象ROM | 7,200ステップ、1,800枚、内部音声5,292,000ステレオフレーム一致。最終画像0xD3DCF5FD。Core 0スタック書込み観測624バイト、プール最大422,600バイト |
| 通知の重複・遅延 | 通常は同一通知を2件投入。遅延試験は初回に古い番号を送り、ステップ8の終了まで公開窓全体を保持。ステップ4と8の描画を省略し、12から再開。32ステップで6枚一致 |
| 実際の公開窓からGBA受信 | 自作ROMの1〜3枚目、対象ROMの48〜50枚目を使用。各試験で破損・途中の番号変更を検出。通知再送と模擬DMA計320行、正常な3枚の表示切替・全画素を確認。M14の連番折り返し試験も合格 |

毎ステップのCPU・APU位置、ポート、WRAM・VRAM・セーブ・APU RAM・DSP・パレット・OAMの検査値等はMac候補版と一致。画像と内部音声は全バイトを比較した。長時間試験後の比較スクリプトの変数整理については短い回帰試験で確認した。

**M15の判定はMac上で合格。** 実機のDMA競合、起動時の応答期限、Core 1の実使用スタック、統合後の速度、GBAの液晶表示は未検証。M16以降に残す。
