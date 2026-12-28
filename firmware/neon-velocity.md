# NEON VELOCITY — Sunset Circuit

WeAct RP2350Bと初代DSのSlot-2向けの試作版。300 MHzで240×160、毎リフレッシュ更新を目標にする。専用ファームウェアと専用ROMを組み合わせて使う。

## 公開ROMと実機起動

公開用の [neon-velocity.gba](dist/neon-velocity.gba) は、2枚目のWeActと初代DSで動作確認したROMを基に、起動ロゴの領域（オフセット `0x04`〜`0x9F` の156バイト）をゼロで埋めたもの。ファイルサイズと残りのバイトは実機試験版と同じ。初代DSで起動する版を作るには、利用権限のある156バイトのGBA起動ロゴデータを用意し、そのファイルを環境変数 `GBA_BOOT_LOGO_FILE` で指定して下記の手順でビルドする。

## 操作せずに撮影する

電源投入後、GBAモードで起動するとタイトルを重ねたまま自動走行を開始する。240フレーム（約4秒）後に文字が消える。放置すると海上の高架道路、ネオントンネル、ジャンプ台を通過して周回し続ける。自動走行中にSTARTでタイトルを再表示・消去できる。撮影時に計測表示は不要。SELECTでオン・オフできる。

## 遊び方

| 場面 | 操作 |
|---|---|
| タイトル・自動走行 | Aでライバル3台とのレース、Bで単独タイムアタック。どちらも3周 |
| 走行中 | Aで加速、Bで減速、左右で操舵、L・Rで横移動 |
| 加速 | 上を押すとゲージ40消費でブースト。路面の水色の矢印でも加速する |
| 一時停止 | STARTで停止・再開。停止中にBでタイトルへ |
| 完走後 | Aで再挑戦、STARTでタイトルへ |
| どの画面でも | SELECTで実表示FPS、DRAW、XFER、CHK、ERR、MISSなどを切り替え |

計時は1ステップ16.743 ms換算のゲーム内時間。実時間と一致するのは毎リフレッシュ更新できた場合に限る。現版は無音で、記録の永続保存は行わない。

## 構成とビルド

RP側はコースの方向と標高からカメラ座標系で4 mごとに断面を求め、手前256 m分を透視投影する。路面は走査線ごとに描画し、機体は距離に応じて拡縮する後方視点の図形で描く。GBA側は10ビットのキー状態を読み出しアドレスに符号化し、描画要求と一緒に送る。RP側はPIOのアドレス記録から入力を得る。GBAは非表示VRAMページにDMAし、照合に通ったフレームをVBlankで表示する。

[通常のビルド環境](README.md)を準備し、リポジトリ直下から実行する。通常版とビルド先を分ける。

```sh
cmake -S firmware -B build/neon-fw -G Ninja -DCMAKE_BUILD_TYPE=Release -DNEON_VELOCITY=ON -DCART_SYS_KHZ=300000
cmake --build build/neon-fw --target gba_cart_test
sh firmware/homebrew/island/build.sh build/neon --neon
python3 firmware/tools/write_rom.py --dry-run build/neon/neon-velocity.gba
cc -std=c11 -O2 firmware/tools/check_neon.c -o build/neon/check-neon
build/neon/check-neon
```

生成物は `build/neon-fw/gba_cart_test.uf2` と `build/neon/neon-velocity.gba`。専用UF2では島描画をレース描画に置き換える。島デモへ戻すときは通常版UF2も書き戻す。

## 試験

- ホスト試験で自動走行2周、タイトル切替、ポーズ、操舵・加減速、ブースト、レースとタイムアタック各3周、再挑戦を確認する。
- USB単体で `python3 firmware/tools/console.py PORT test` を実行する。入力アドレスと全画面のバースト読み出しを含む。続けて `neon-bench` を指定すると自動走行を3,000フレーム処理し、描画最大、公開までの平均・最大、12 ms超過件数を返す。DSの転送・表示時間は含まない。
- 初代DSでは自動走行が2周目に入ってもタイトルが再表示されないこと、SELECTで実表示約60 fps、ERR・MISSとも0を目安に確認する。続いてA・Bで各モードの起動と操作を確認する。

### 2枚目のWeActでの初回USB試験

16 MiBのRP2350搭載ボードで専用UF2と `neon-velocity.gba` の読み戻し照合に合格。再起動後にスロットからの `NEONVELOCITY` 起動と300 MHzを確認し、USBバス自己試験に合格した。

| 自動走行フレーム数 | 描画最大 | 公開までの平均 | 公開までの最大 | 公開まで12 ms超 |
|---:|---:|---:|---:|---:|
| 3,000 | 3.747 ms | 2.658 ms | 3.978 ms | 0件 |

RP単体の連続処理での結果。その後、初代DSのSlot-2で問題なく動作したとの実機報告を得た。実表示FPS、ERR、MISSの個別の値は記録していない。
