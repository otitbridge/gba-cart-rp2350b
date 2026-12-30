# M11　WeAct RP2350Bの単体動作試験

## 前提と検証範囲

M10の `eaeaf31` を確認。対象ROMを含むELFのフラッシュ用バイナリは705,772バイト、SHA-256はM10記録の `2e7da7be7879c5259da46a9775315296ee66605f96ce23d9d2aff3a96403b9e1` と一致した。Mac上の全描画・間引きのログはそれぞれ7,200ステップ、7,200枚・1,800枚、5,292,000ステレオフレームで一致。M11のオプションを外して再ビルドしたバイナリもM10と全バイト一致した。

実機はWeAct RP2350B、RP2350 A4、Flash 16 MiB、GBA・DSから外してUSB単独給電。元のプログラムは gba_cart_test。試験前に picotool 2.3.1 の save -a -v で全16,777,216バイトを読み取り照合済み。測定ファームウェアの配置はカートリッジ用コードやログと重なる。書込み前に必ず同一個体のバックアップと照合を済ませ、今回は依頼者の指定により試験後も測定版を残し、元のファームウェアへの復元は行わない。バックアップ、ボード識別子、ROM、ELF、画像、読出しデータはGit管理外の build/snes-core/m11/ に置く。

## 測定方法

- [測定用コード](rp/board_test.c)はオプション `SNES_BOARD_TEST=ON` の場合だけ有効。Core 0で実行し、PSRAM、外部音声、ボタン、GBAバス、アプリ内USBは使わない。4秒のウォッチドッグをステップごとに更新する。正常終了、検出した異常、ウォッチドッグ再起動の際にBOOTSELに戻す。
- 予約済みの監視リング2本に最大1,800個の画像FNV-1a、公開ヘッダに経過時間とCPU・APU位置、入出力ポートを順に集約した検査値などを置く。計測中はSRAMに記録し、計測終了後にFlashに1回だけ保存する。通常の probe_result と公開画像も読む。M10の全RAM・全画像の直接比較と区別し、実機では全描画回の画像ハッシュ、最後の画像全バイト、全ステップのCPU・APUの集約値、終了状態を照合する。
- ループ時間は再初期化後から最終ステップの測定点まで。タイマー読取りやハッシュ等の測定負荷を含む。描画・省略の平均は各ステップ全体。最も遅いステップも記録する。スタックはmain冒頭で未使用部分に監視値を書き、終了時に調べる。SDKの起動処理とBOOTSEL復帰処理の最大使用量は含まない。

### ビルド

M10の環境でリポジトリ直下から実行。各ビルド後に check_layout.py を実行する。

```bash
set -eu
W="$PWD/build/snes-core"
M="$W/m11"
P="$PWD/firmware/snes/rp"
ROM="$PWD/../snes-dumper-mega2560pro/output/sfc/super-mario-world.sfc"
for test in smoke game; do
    image=""
    if [ "$test" = game ]; then image="$ROM"; fi
    cmake -S "$P" -B "$M/$test" -G Ninja -DSNES_SOURCE_DIR="$W/candidate" \
        -DCMAKE_BUILD_TYPE=MinSizeRel -DSNES_BOARD_TEST=ON -DSNES_ROM="$image"
    cmake --build "$M/$test" --target snes_core_probe
    ELF="$M/$test/snes_core_probe.elf"
    arm-none-eabi-objcopy -O binary "$ELF" "$M/$test/test.bin"
    python3 -B "$P/check_layout.py" "$ELF"
done
```

### 実行・結果の照合

初回は自作ROM版からBOOTSELに復帰後、MacのUSB登録が保留された。ロック解除後に同じボードを確認し、SRAMの0x20069000〜0x2007FFFFを読み出すと全バイトが0だった。初回の実行結果は判定から除外した。

以後はFlashの0x100B0000〜0x100B5FFF（24 KiB）を結果専用に使用。事前に全バイトが0xFFであることを確認した。測定版はプログラムがこの領域に重なる場合や、結果領域が空でない場合は書き込まない。再起動だけでは前回の結果が残るため、新しい計測結果と混同しないこと。書込み時はCore 1を使用せず、割り込みを一時停止してSDKの flash_range_program を呼ぶ。

1. GBA・DSから外しUSB単独給電でBOOTSELにする。picotool info -a で対象個体、Flash容量と元のプログラムを確認する。初回の退避先は build/snes-core/m11/original.bin。バックアップを上書きしない。
2. test=smoke（自作ROM）または test=game（対象ROM）を選ぶ。前回記録がある場合、同一個体で保存済みの result.bin と picotool verify で一致を確認した上で、その試験記録の24 KiBだけを消去する。無関係のデータがあれば中止する。
3. Mac版の照合先 MAC_RUN にはM10と同じ条件の mac.csv、arm.csv、mac.raw を使う。自作ROMは12ステップ、対象ROMは7,200ステップ、どちらも4回に1回描画。試験中にUSB機器が一時的に消える。BOOTSELで同一個体が再認識されてから読み出す。

```bash
test -s "$M/device"
test "$(picotool info -a | awk '/chipid:/{print $2}')" = "$(cat "$M/device")"
picotool save -r 0x100b0000 0x100b6000 "$M/$test/before.bin"
python3 -c 'import sys,pathlib; sys.exit(pathlib.Path(sys.argv[1]).read_bytes()!=bytes([255])*24576)' "$M/$test/before.bin"
test "$(wc -c < "$M/$test/test.bin")" -lt 720896
picotool load -v "$M/$test/test.bin" -t bin -o 0x10000000
picotool reboot
```

```bash
test "$(picotool info -a | awk '/chipid:/{print $2}')" = "$(cat "$M/device")"
picotool save -r 0x100b0000 0x100b6000 "$M/$test/result.bin"
python3 -B "$P/check_board.py" "$M/$test/snes_core_probe.elf" "$M/$test/result.bin" "$MAC_RUN"
```

### 容量

Flash書込みのSDKが boot2 のコピーに必要とする256バイトを、動的確保を使わない測定版のSDK最小ヒープから振り替えた（2,048 → 1,792バイト）。通常版は変更なし。RAM実行コード等は1,824バイト、将来予約を含め32 KiBを維持。測定版の主SRAM実配置448,180バイト、予約込み506,260バイト、両スタック込み514,452バイト、未配分18,028バイト。両ROM版とも容量検査に合格。Flashのプログラム本体は各248,268、707,020バイト。対象ROMは0x1002BF68から524,288バイトで、組込み後に元ファイルとの一致を確認した。

### 実測

自作ROM版は150 MHzで12ステップを87,213 µsで完走。3枚の画像検査値、最終画像全バイト、CPU・APUの集約値と終了時の位置・ポートがMac版と一致。最終画像は 0x87d16dc5、スタック書込み観測は536バイト。

対象ROM版も150 MHz、無入力、96×64、4ステップごとに1枚の条件で7,200ステップを完走。[照合スクリプト](rp/check_board.py)で画像1,800枚のハッシュ、最終画像の全バイト、CPU・APUの集約値と終了時の位置・ポートがMac候補版と一致した。集約値は 0x4951949f、最後の描画はステップ7196で 0xd3dcf5fd、終了は7199（0起算）。内部音声処理は5,292,000ステレオフレーム、プール最大422,600バイト。終了後にBOOTSELで再認識し、記録24 KiBを読み出した。測定版と結果はFlashに残した。

| 項目 | 対象ROMの実測 |
|---|---:|
| 初期化 | 17,244 µs |
| ループ全体 | 197,116,639 µs |
| 毎秒の進行 | 36.527ステップ |
| 毎秒の画像生成 | 9.132枚 |
| 描画ありの平均 | 58,827.5 µs |
| 描画省略時の平均 | 16,893.9 µs |
| 最長ステップ | 102,658 µs |
| Core 0スタック書込み観測 | 640 / 4,096バイト |

1,200ステップごとの累積時間（µs）は28,997,999、62,205,577、95,913,540、130,657,398、163,365,686、197,116,639。単一走行の値で、Flash保存、USB読出し、GBAへの転送時間は含まない。

### 判定と次の検討

M11の単体試験は合格。PSRAMなしで対象ROMの無入力区間を処理できた。毎秒60ステップを目安にすると進行速度は約61%。描画省略時でも平均16.89 msと1ステップの目安16.67 msをわずかに超える。描画の間引きだけで等速に届く見通しは立っていない。描画ありと省略時では処理する場面も異なるため、平均の差を描画単独のコストとはみなせない。

M12案はCPU・APU・描画・検査処理の時間を分けて測り、低速でもGBA表示を優先する場合の転送予算を決めること。GBAバスとの同時動作、実画面表示、入力後の進行、音声出力は未検証。測定版はGBA用カートリッジとして使用できない。
