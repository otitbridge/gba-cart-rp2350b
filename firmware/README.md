# WeAct RP2350B用 GBA起動テスト

**現状（v6.3、2026年12月9日）**：初代DSのSlot-2で、256 KiBのゲーム相当のテストROMが動く。BIOS既定（4/2）、市販ゲームで一般的な3/1＋プリフェッチ、2/1＋プリフェッチの3設定でROM全体を照合し、ROM上のThumbコードも実行する。4回の試験（計100万回以上の読み出し）で不一致は0件（v5.3）。300 MHz版の初期の試験では、5回中2回がGBAロゴの後にDSの電源が切れた。その後のv5系の試験約20回では起きていない（[既知の問題](#既知の問題)）。[v5.3のログ](../output/weact-ds-v5.3-hold-console.txt)

ROMスロットに書き込んだ自作ゲーム（homebrew、256 KiBまで）も動く。オリジナルの小さなゲームCATCHで、背景の転送、キー入力、VBlank割り込み、ROMからの描画がDS実機で正常に動いた（v5.4）。音声付きのオリジナルゲームCOMET RAINも、表示・音・ゲームの流れともDS実機で問題なく動いた。v5.5ではゲーム中の読み出しもログに残る（[ROMスロットとhomebrew](#romスロットとhomebrew)）。大容量モードでは、オリジナルのアニメーションSUNSET GLIDE（14.5 MiB、映像と音楽をフラッシュ側から読む）がDS実機で誤り0のまま動いた。

v6.3では約15 MiB（`0xEFF000` バイト）までのROMも扱える。先頭256 KiBを内蔵SRAMから、残りをオンボードのフラッシュから返す。DS実機では、1・4・8・14 MiBと上限 `0xEFF000` の試験ROMで、7種類の読み方すべてが誤り0だった。

- 1 MiBの試験ROM：56周（フラッシュ側の約4,760万語、SRAM側の約1,070万語）
- 4 MiBの試験ROM：50周（フラッシュ側の約2億語）
- 8 MiBの試験ROM：18周（フラッシュ側の約1.5億語）
- 14 MiBの試験ROM：8周、上限 `0xEFF000` の試験ROM：10周（v6.3）

ゲームはフラッシュ側をWS2 8/8の窓（`0x0C000000`）から読む必要がある（[大容量ROM](#大容量rom約15-mibまで)・[選択肢の比較](large-rom-options.md#4-フラッシュから直接返す)）。

残りの検証と機能追加は、[一覧](../remaining-work.md)にまとめた。

書き込み用ファイルは ビルドで生成する `build/gba_cart_test.uf2`。DSから外し、SW1をUSB側にしてWeActのUSBから書き込む。給電まわりの加工と初回起動は[実装ガイド](../hardware/README.md)の手順に従う。**UF2を書き込み直すとログ領域も初期化されるため、先にログを読み出す。** ROMスロットの内容は残る。

## 実機試験の手順

1. USBを抜き、SW1をGBA側にして、電源を切ったDSのSlot-2（またはGBA）に挿す。
2. 電源を入れてGBAモードを起動する。内蔵テストROMでは、GBAロゴの後に画面が縦に4列に分かれ、列ごとに試験の結果を表す（緑＝合格、赤＝不合格、灰色＝未実行）。[テストROM](#テストrom)。ROMスロットにゲームがあれば、そのゲームが起動する（`info` の `source=` で確認できる）。
3. 結果にかかわらず、電源異常がなければ**電源投入から70秒以上**待ってから電源を切る。ログは応答開始から1〜6・8・20・40・60秒後に保存される。
4. SW1をUSB側に戻してMacにつなぎ、[ログ](#ログ)を読む。

## テストROM

[pattern.S](pattern.S) から作る256 KiBのROM。先頭8 KiBがヘッダとコード、0x2000〜0x3FFFFがデータ領域。データ領域の各32ビット語は、語番号 i から h(i) = v ^ (v >> 16)、v = i × 0x9E3779B1 で決まる（[header.py](header.py) が書き込む）。GBA側で h(i) を計算し直して照合する。

| 列 | 内容 |
|---|---|
| 1 | WAITCNTをBIOS既定（WS0 4/2、プリフェッチなし）にし、データ領域全体をLDM（4語ずつ）で連続読み出し、4096か所をLDRHでランダム読み出しして照合する |
| 2 | 同じ照合を3/1＋プリフェッチ（市販ゲームで一般的）で行う |
| 3 | 同じ照合を2/1＋プリフェッチで行う |
| 4 | 3/1＋プリフェッチで、ROM上のThumbコードを実行し、データ領域全体を1語ずつ照合する |

照合はIWRAMにコピーしたコードで行い（4列目を除く）、不一致の件数と最初の不一致のアドレス・読めた値を残す。結果はバスの読み出しでもログに残す。

| ROMアドレス | 意味 |
|---|---|
| 0x1F10 + 2n | 列 n の試験の開始（n = 0〜3） |
| 0x1F40 + 2n の後の4回の読み出し | 列 n の最初の不一致アドレス（なければ0）、4 × 件数、2 × 読めた値の下位16ビット、2 × 上位16ビット |
| 0x1F80 | 1件でも不一致があった |
| 0x1F00（繰り返し） | 試験の終了。ログの記録はここで止まる |

`firmware/tools/check_rom.py` はUnicornでROMを実行する。正常なROMで4列とも緑になり不一致が0件であること、データを1語壊したROMで4列とも赤になり、壊したアドレスと値が報告されることを照合する。

## ROMスロットとhomebrew

フラッシュの `0x10200000` に書いた `.gba` ファイル（256 KiBまで。それより大きいROMは[大容量ROM](#大容量rom約15-mibまで)）は、起動時に内蔵テストROMの代わりに読み込まれる。ヘッダの0xB2が0x96で、補数チェックが合うときだけ使う。ファームを書き直してもスロットは残る。`info` の `source=slot` または `builtin` と `title=` で、どちらが動いているかを確認できる。スロットのROMでは0x1F00がただのデータの場合があるので、ログはマーカーで止めず、最新の1024組を記録し続ける。

```sh
python3 firmware/tools/write_rom.py game.gba    # ROMスロットへ書き込む（大きさに応じて配置を選ぶ）
python3 firmware/tools/write_rom.py --builtin   # 内蔵テストROMに戻す
```

`write_rom.py` はpicotoolで書き込み、各段階を照合して再起動する（必要ならBOOTSELモードへ切り替える）。v6.2までの手順（`picotool load game.gba -t bin -o 0x10200000`、`picotool erase -r 0x10200000 0x10240000`）は、8 MiBを超えるROMを書いたあとでは使わない。末尾セクタの記録が残り、v6.3は内蔵テストROMで起動する（[大容量ROM](#大容量rom約15-mibまで)）。

[homebrew/](homebrew/) は、試験用のオリジナルゲームCATCH（約78 KB）。落ちてくるブロックを、十字キーの左右で動かすパドルで受け止める。受け止めると左上の黄色の点が増え、取り逃すと消える。市販ゲームと同じく、ThumbコードをROM上で実行し、WAITCNTを0x4317（3/1、プリフェッチ）にし、VBlank割り込みでフレームを同期する。起動時にROM上の背景（240×160、約75 KB）をDMAでVRAMへ転送し、ROMとVRAMを照合する。不一致なら画面の外周を赤くする。動く物の跡は、ROMの背景から描き直す。

```sh
firmware/homebrew/build.sh build/homebrew    # build/homebrew/catch.gba ができる
```

ROMの出力先は `build/homebrew/catch.gba`。`firmware/tools/check_homebrew.py build/homebrew/catch.gba build/homebrew/art.bin` は、最初のVBlank待ちまでをUnicornで実行する。設定、背景の転送、背景データを1画素壊したときの赤枠を照合する（DMAは検証スクリプト側で再現する）。

[homebrew/comet/](homebrew/comet/) は、音声付きのオリジナルゲームCOMET RAIN（約8.6 KB）。上から降ってくる彗星を自機で撃ち落とす縦方向のシューティング。十字キーで移動、AかBで射撃、STARTで開始と一時停止。3機制で、茶色の彗星は1発で10点、青い彗星は2発で25点。300点ごとに彗星の数と速さが増す。

- 画面：モード0。BG0に流れる星空、BG1に文字（スコア・ハイスコア・残機）、スプライト（16×16の自機・彗星・爆発、8×8の弾）。タイルとパレットはROMからDMAでVRAMへ送る。
- 音声：PSG（DirectSoundは使わない）。矩形波2でメロディ、波形メモリ（三角波）でベース、矩形波1で射撃（下降スイープ）と被弾の音、ノイズで爆発音。曲は8フレームを1拍とする32拍のループ。
- 画像・5×7フォント・曲は、すべて [assets.py](homebrew/comet/assets.py) で生成したオリジナル。起動処理と配置は、CATCHの `crt0.s`・`gba.ld` を共用する。

```sh
firmware/homebrew/comet/build.sh build/comet  # build/comet/comet.gba ができる
```

ROMの出力先は `build/comet/comet.gba`。`firmware/tools/check_comet.py build/comet/comet.gba` は、Unicornでキー入力を台本どおりに与えて約2900フレーム動かす。タイトル → プレイ → ゲームオーバー → タイトルの流れ、自機のスプライト、得点、PSGのメロディ・ベース・効果音・ノイズの各レジスタへの書き込みを照合する。画面の見た目と実際の音は照合できない。

[homebrew/glide/](homebrew/glide/) は、大容量モードで動くオリジナルのアニメーションSUNSET GLIDE（約14.5 MiB）。夕暮れの山と湖の上を8の字に飛ぶ映像（240×120、512フレーム、約30フレーム/秒、約17秒で1周）と、同じ長さで繰り返す曲。上下の黒帯に、タイトル、周回数・フレーム番号（10進）、誤りの件数を出す。

- 配置：先頭256 KiBにコード、パレット、フォント、照合値。`0x40000` から音（8ビットPCM、13379 Hz、VBlankごとに224サンプル）、`0x78000` から映像（1フレーム28,800バイト、256色）。8 MiBを超える配置なので `write_rom.py` で書く。
- 読み方：WAITCNTは0x4314。映像はDMA3で `0x0C000000` の窓から裏の画面へ写し、2 VBlankごとに表示を切り替える。音はDMA1がROMから直接FIFO Aへ送る。2つのDMAの読み出しが入り混じる。
- 照合：毎フレーム、写した映像と、そのフレームの音（448バイト）をCPUが合計値で照合する。下の帯の右端は誤りがなければ緑の「ERR 0」、あれば赤で映像（V）と音（A）の件数、最初に誤ったフレーム。
- 映像と曲は [assets.py](homebrew/glide/assets.py) で生成したオリジナル（Pythonの標準ライブラリだけ。約50秒）。地形、カメラの経路、空、曲を、乱数の種と手で書いた音符から作る。
- 注意：DMAの送り元固定は、送り元がROMだと効かない（番地が進む）。塗りつぶしの元はRAMに置く。最初の版はROMに置いたため、上下の帯にROMの中身が写ってちらついた。

```sh
firmware/homebrew/glide/build.sh build/glide             # build/glide/glide.gba（約14.5 MiB）ができる
python3 firmware/tools/write_rom.py build/glide/glide.gba  # 書き込みと照合で約2分
```

ROMが大きいので、ビルド済みのROMは置いていない。`firmware/tools/check_glide.py build/glide/glide.gba` は、最初のVBlank待ちまでをUnicornで実行する。設定、フレーム0の転送、上下の帯（黒と文字だけ）、緑の状態表示を照合し、映像か音のデータを1バイト壊したROMで状態表示が赤になることを確かめる（DMAは検証スクリプト側で再現し、送り元がROMのときは送り元固定を無視する）。

## リアルタイム3Dデモ（ISLAND ORBIT）

低ポリゴンの島をカメラが周回する。RP2350Bのcore 0が頂点変換、透視投影、陰影、深度判定を行い、160×120・256色の画像を約30 fpsの間隔で描く。core 1とPIO・DMAがバス応答を続ける。GBA側はDMA3で画像を受け取り、Mode 4の裏ページへ転送し、VBlankで表示を切り替える。

- **DRAW** はRP2350Bが1枚を描画した時間。単位はms。
- **FPS** はタイマーで測った約1秒間に、GBA側で実際にページを切り替えた回数を毎秒値に換算したもの。
- **ERR** は、フレーム番号またはチェックサムが一致せず表示を見送った転送の累計。転送中にRP2350Bが次のフレームを公開した場合は、次の機会に取り直す。

ROMタイトル `WEACTISLAND` とゲームコード `ISLJ` で専用処理を有効にする。RP2350BはSRAMの2つのバッファを交互に使い、完成したフレームの番号を `0x3F000` に公開する。GBA側は照合に合格した画像だけを表示する。

```sh
export GBA_BOOT_LOGO_FILE=/path/to/gba-boot-header.bin
cmake -S firmware -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target gba_cart_test
firmware/homebrew/island/build.sh build/island
# DSから外し、SW1をUSB側にしてBOOTSELで接続
picotool load -v build/gba_cart_test.uf2
python3 firmware/tools/write_rom.py build/island/island.gba
python3 firmware/tools/console.py /dev/cu.usbmodem2101 island
```

USBの `island` コマンドで生成フレーム数・描画時間・チェックサムを確認できる。実表示fpsと転送エラー数はDS側の画面で確認する。

## 水面デモ（WEACTWATER）

夕暮れの湖で、WeActのRP2350Bが約60回/秒、160走査線分の横スクロール値を生成する。
GBA側はVBlank中にDMA3で値を取り込み、HBlankごとにDMA0で背景のスクロールを変える。
Aボタンで波の表示を切り替えられる。左上の点は緑が波の表示中、黄色が停止中、赤がデータの更新待ち。

ROMのタイトルとゲームコードで専用処理を有効にする。共有領域はROM空間のオフセット
`0x3F000`。書き込み中は連番を奇数にし、GBA側は連番とチェックサムが一致した表を使う。
通信はGBAからのROM読み出しだけなので、現行基板の配線で試せる。

```sh
export GBA_BOOT_LOGO_FILE=/path/to/gba-boot-header.bin
cmake -S firmware -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target gba_cart_test
firmware/homebrew/water/build.sh build/water
# DSから外し、SW1をUSB側にしてBOOTSELで接続
picotool load -v -x build/gba_cart_test.uf2
python3 firmware/tools/write_rom.py build/water/water.gba
python3 firmware/tools/console.py /dev/cu.usbmodem2101 water
```

コンソールで `frames` と `checksum` の変化を確認できる。USB自己試験 `test` は波形の共有領域も照合する。
以前の試験ROMに戻す場合は、その `.gba` を同じ `write_rom.py` で書き込む。

## 大容量ROM（約15 MiBまで）

256 KiBより大きいROMは、大容量モードで動く。ROMの先頭256 KiB（A17〜A23がすべて0の読み出し）は、これまでどおり内蔵SRAMから返す。残りは、PIO2と2組目のDMAが、フラッシュのキャッシュを通さない窓から直接返す。

```sh
python3 firmware/tools/write_rom.py game.gba   # 512 KiB〜8 MiB（2のべき乗）、または8 MiBを超え0xEFF000バイト以下の偶数長
```

起動するROMは、次の順で決まる（v6.3）。

1. フラッシュの最後のセクタ（`0x10FFF000`）に記録（"GBAX"）があれば、それだけで決める。有効なら、8 MiBを超えるROM（`0x10100000` から）で動く。書き込み中、壊れている、またはROMと合わなければ、内蔵テストROMで動く。
2. 最後のセクタが消去済みなら、v6.2までの規則：`0x101FF000` の記述子（"GBAL"、大きさ、ヘッダ（0xA0〜0xBF）の写し）がROMと合えば512 KiB〜8 MiBの大容量モード、なければスロット、それもなければ内蔵テストROM。

`write_rom.py` はどの大きさでも、最後のセクタを「書き込み中」の記録にする → データを書いて全体を照合する → 最後のセクタを確定する（8 MiBを超えるROMは有効な記録、それ以外は消去）の順で書く。途中で止まっても、内蔵テストROMで起動するだけになる。512 KiB〜8 MiBのROMは、`make_slot.py` で作るUF2を `picotool load slot.uf2` で書いてもよい（記述子・ROM・最後のセクタの消去を1回で書く。途中で止まった場合の扱いは `write_rom.py` より弱い）。

ROMの置き場所は大きさで決まる。PIO2はROMの2倍の範囲としてフラッシュを読み、その番地は範囲の先頭に読み出し位置を重ねて（OR）作る。そのため、範囲はその大きさの境界にそろえる必要がある。

| ROMの大きさ | 置き場所 | 2倍の範囲の後半 |
|---|---|---|
| 512 KiB・1 MiB | `0x10200000`（ROMスロット） | ROMをもう1回書く（ROMの繰り返しになる） |
| 2 MiB | `0x10400000` | フラッシュのそのままの内容 |
| 4 MiB | `0x10800000`（フラッシュの後半） | フラッシュのそのままの内容 |
| 8 MiB | `0x10400000`〜`0x10BFFFFF` | 番地変換で、ROMの直後（`0xC00000`〜）とROMの先頭を並べる |
| 8 MiB超〜`0xEFF000` バイト | `0x10100000`〜（記録は `0x10FFF000`） | 番地変換で、ROMの続き（物理の `0x100000` から連続）を並べる |

8 MiBでは、2倍の範囲がフラッシュ全体（16 MiB）になる。そこで、QMIの番地変換（ATRANS）で、仮想の16 MiBにROMを並べる。PIO2の範囲は仮想の `0x14000000` から16 MiBで、4 MiBずつ物理の `0x400000`・`0x800000`・`0xC00000`・`0x400000` に割り当てる。番地変換のあとはフラッシュの先頭（ファーム）が仮想番地から見えなくなるので、v6.2からファーム全体をRAMで動かす（[8 MiBのROMへの対応方針](large-rom-8mib-plan.md)）。8 MiBを超えるROMは、ファームの直後の `0x100000` から置き、同じ16 MiBの範囲を物理の `0x100000`・`0x500000`・`0x900000`・`0xD00000` に割り当てる（[オンボードのフラッシュを限界まで使う案](large-rom-15mib-plan.md)）。ROMより後ろの仮想番地は、ROMの直後の物理番地を読み、16 MiBを越える分はフラッシュの先頭（ファームの像）へ折り返す。DSのメニューがカート空間の末尾付近を読むと、その値が見える。`info` は `rom=14680064 offset=100000 window=000000 atrans=100/500/900/d00 pick=record` のように、大きさ、物理の置き場所、PIO2の範囲の先頭（仮想）、番地変換の設定、選んだ理由（`record`、`record-updating`、`record-invalid`、`record-slot-overwritten`、`old-rules`）を表示する。8 MiBを超えるROMでは、記録の照合（旧スロットに当たる256 KiBのCRC）のため、起動から応答までが約17 ms延びて約32 msになる。ゲーム側の条件：

- 起動処理とROM上で実行するコードは、先頭256 KiBに置く。BIOSは4/2で読み始め、フラッシュ側は4/2に間に合わない。
- 256 KiBより後ろのデータは、WAITCNTでWS2を8/8にして `0x0C000000` の窓から読む。`0x08000000`（WS0）の窓からは読まない。3/1や4/2ではフラッシュが間に合わない。
- 市販ゲームは多くが3/1を使うので、そのままでは動かない（[選択肢の比較](large-rom-options.md#4-フラッシュから直接返す)）。

大容量モードでの違い：

- ゲーム中はフラッシュに書き込めない（書き込み中は読み出しが止まる）ので、ログを取らない。PIO2が応答に回るため、バーストの観測とUSB自己試験（`t`）もない。
- USBが接続されていない起動では、2秒後にcore0がRAM上で停止する。core0のコードがフラッシュを読んで、DMAの読み出しと取り合うのを防ぐ。
- フラッシュは、EBh連続読み出し・75 MHz・COOLDOWN 3・ページ区切りなしで読む（`qmi_timing=c0007304 qmi_rfmt=000482a8 qmi_rcmd=0000a0eb`）。
- フラッシュ側をROMの2倍の範囲として読むのは、ROMの最後の語の次も、フラッシュの続きの読み出しにするため（[測定の経緯](#測定の経緯)のv6.0の2回目）。範囲の後半の中身は、DSのメニューが末尾付近を読むときの値になるだけで、4 MiBではフラッシュの空き（消去済み）のままでもDSは正常に起動した。

[large.S](large.S) は大容量モードの試験ROM（1・4・8・14 MiBと上限 `0xEFF000` を作る）。先頭8 KiBがヘッダとコード、0x2000から末尾までがデータ（[テストROM](#テストrom)と同じ式）。WAITCNTを0x4314（WS0 3/1＋プリフェッチ、WS2 8/8）にして、7種類の読み方を何周も繰り返す。

| 帯 | 内容 |
|---|---|
| 1 | SRAM側を `0x08000000` から、IWRAMのコードでLDMとLDRHで読む |
| 2 | フラッシュ側を `0x0C000000` から、IWRAMのコードでLDMとLDRHで読む |
| 3 | フラッシュ側を、DMA3で4 KiBずつEWRAMへ写して照合する |
| 4 | ROM上のThumbコード（SRAM側）から、フラッシュ側を1語ずつ読む。コードとデータの読み出しが交互に続く |
| 5 | 帯4と同じコードで、SRAM側を読む |
| 6 | IWRAMのコードで、SRAM側とフラッシュ側を1語ずつ交互に読む |
| 7 | 帯4をプリフェッチなし（0x0314）で行う |

各帯は、実行中は黄色（DSでは白っぽく見える）、誤りがなければ緑、あれば赤になる。左から、誤りの件数（全周の合計）、最初に誤ったROMのオフセット、読めた値、同じ位置を後で読み直した値を16進で表示する。下の黒い帯は周回数（16進、1周は1 MiBで約2秒、4 MiBで約9秒、8 MiBで約18秒、14 MiBと上限で約30秒（8 MiBからの見積もり））。

```sh
cmake --build build --target large_rom       # large・large4m・large8m（1・4・8 MiB、-slot.uf2も）、large14m・largemax（14 MiB・0xEFF000）
python3 firmware/tools/check_large.py build/large.gba
python3 firmware/tools/check_slot.py          # write_rom.py・make_slot.py の配置と書き込み順をホストで確かめる
```

`check_large.py` はUnicornで1周動かす。7本とも緑で結果が0であることと、データを1語壊すと（フラッシュ側、SRAM側、末尾近くの3か所）、その語を読む帯だけが赤になり、位置・値・読み直しの値が出ることを照合する（DMA3は検証スクリプト側で再現する）。

## 仕組み

- WeActは300 MHz（コア電圧1.20 V）で動き、256 KiBのROMを内蔵SRAMの `0x20040000` に展開する。アドレスは256 KiB内で折り返す。ROMバッファは256 KiB境界に置く必要があるため、.bssの後ろのヒープ用セクションに置き、ヒープは確保しない（`PICO_HEAP_SIZE=0`、mallocは使わない）。
- /CSがHighの間は、core1がAD端子上のアドレスに対応する語を先にPIO0へ送る。これで各バーストの1語目が早く出る。
- PIO1は/CSの立ち下がりで開始アドレスを取得し、連続読み出しのたびにアドレスを更新する。高優先度のDMAが各16ビット値をPIO0へ送る。DMAの書き込みはcore1より後に届くため、最終値はDMAで決まる。
- PIO0は、/CS内の最初の読み出し（/CS・/RDがLow、/WRがHigh）でAD0～15の駆動を始め、/CSが上がるまで続ける。連続読み出しの半語の間もバスを浮かせない（`CART_HOLD_BUS`、既定で有効）。AD0〜15は4 mA・遅い立ち上がり（端子の初期値）。
- DMAはバスの調停で最優先（BUSCTRLのDMA_R・DMA_W）。
- PIO2は独立に各 /CS 区間の開始アドレスを観測し、終了マーカー（0x1F00）の読み出しを検出する。
- フラッシュの読み出しは、ブートROMが設定する4線のEBh命令（毎回命令から送る）で、クロックは75 MHzに抑える。ログ書き込み後に毎回設定し直す。設定値は `info` の `qmi_timing`・`qmi_rfmt`・`qmi_rcmd` で確認できる。ログ保存中もバス応答はPIO・DMA・SRAM上のcore1だけで続く。
- v6.2からファーム全体をRAMで動かす（copy_to_ram）。フラッシュに残るのは、起動の入口、内蔵テストROM、ログ領域だけ。フラッシュのデータは、番地変換を通らない窓（`0x1C000000`）から物理番地で読む。
- 大容量モード（[大容量ROM](#大容量rom約15-mibまで)）では、PIO1は開始アドレスのA17〜A23が0のバーストだけに応答する。PIO2がそれ以外のバーストに応答し、2組目のDMAがフラッシュから読む。2組のDMAは同じPIO0のFIFOへ書く。フラッシュの読み出し中はDMAの読み出しがふさがり、SRAM側の応答もその後になる。そのため、カートが /RD の立ち上がりごとに出す先読みは、フラッシュの続きの短い転送で済むようにしている。

## ログ

PIO2が観測した各 /CS 区間の開始アドレスと、そのときのタイマー値（µs）を、連鎖した2つのDMAがSRAMの1024組のリングへ書き込む。PIO2は最初のマーカーで記録を止めるため、マーカー直前までの最大1024組が残る。v5のテストROMでは試験中の読み出しが多く、残るのは試験の終盤と結果の報告になる（[テストROM](#テストrom)）。USBホストが列挙されていない起動では、応答開始から1〜6・8・20・40・60秒後と、マーカーの初回検出時に、最大1020組をフラッシュへ保存する。1回の保存は組数に応じて256バイト単位で、最大8 KiB。領域は256 KiB。v5のテストROMでは1回の起動で約52 KiBを使い、4回分入る。5回以上続けて試験する場合は、途中でログを読み出してからUF2を書き直す。満杯になると既存記録を保持する。保存前の電源断では記録は残らない。

`ls /dev/cu.usbmodem*` でWeActのポート名を確認し、次の例の末尾番号を置き換える。

```sh
python3 firmware/tools/console.py /dev/cu.usbmodemXXXX info
python3 firmware/tools/console.py /dev/cu.usbmodemXXXX logs
```

| ログの項目 | 読み方 |
|---|---|
| slot | 領域内の記録の通し番号 |
| source | standaloneはUSBホストを検出しなかった起動。usb-testはホストから実行した内部自己試験 |
| ready_us / snapshot_us | WeActの起動タイマーで測ったバス応答準備完了時刻・記録時刻（µs） |
| pairs | 保存した記録の組数 |
| first_read | 読み出しを観測したか |
| marker | 1なら、テストROMの終了マーカー（0x1F00）の読み出しを観測した |
| bursts | 各 /CS 区間の「開始バイトオフセット@タイマー値（µs）」（古い順）。連続バースト内の各半ワード、/RDの回数、返した値は含まない |

USBホストに接続しただけでは記録を追加しない。`console.py ポート名 test` はGBAを外した状態で使う内部自己試験。データ出力を端子側で無効にし、チップ内部の入力を切り替えて、連続・飛び先・折り返し読み出し、出力方向、マーカー検出を確認する。成功するとusb-testの記録を1件保存する。外部の信号波形や応答の余裕は測れない。

### 通常モードでポートが出ない場合

DSから外しSW1をUSB側にして、BOOTを押したままMacへ接続すると「RP2350」として認識される。v6.2以降のビルドの `cart_log` は `0x10001000` から256 KiB（v5〜v6.1は `0x10049000` から256 KiB、v4・v4.1は `0x1000b000` から256 KiB、v3は同じ位置から64 KiB、v2までは `0x1000a000` から16 KiB）。保存先には毎回新しいファイル名を指定する。別ビルドではリンクマップの `cart_log` を確認する。

```sh
picotool save -r 0x10001000 0x10041000 weact-log-next.bin -t bin
```

## ビルド

GBAの起動ヘッダ用データを、利用できる権利のある156バイトのバイナリファイルとして手元に用意する。この範囲はROM先頭から `0x04`〜`0x9F` の圧縮ロゴ領域で、タイトルやメーカーコードは後続の別フィールドにある。GBAのBIOSは起動時にこのデータを照合する。[GBATEKのカートリッジヘッダ仕様](https://www.akkit.org/info/gbatek.htm#gbacartridgeheader)ファイルをリポジトリの外に置き、ビルド前に絶対パスを環境変数で指定する。CMakeには同名の `-D` 引数でも渡せる。CATCH・COMET RAIN・SUNSET GLIDEのシェルスクリプトは環境変数を使う。

```sh
export GBA_BOOT_LOGO_FILE=/absolute/path/to/gba-boot-logo.bin
```

Pico SDK 2.2.0（tinyusbサブモジュールを含む）、Arm GNU Toolchain、CMake、Ninja、Python 3、picotoolを使う。`PICO_SDK_PATH` をSDKのパスに設定し、ツール類をPATHに追加してリポジトリ直下から実行する。

```sh
cmake -S firmware -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

生成物は `build/gba_cart_test.uf2` と内蔵ROMの `build/pattern.gba`。大容量モードの試験ROMは `--target large_rom` で作る（[大容量ROM](#大容量rom約15-mibまで)）。ROMヘッダのタイトル・ゲームコード・メーカーコード・バージョンは `-DCART_HEADER_ARGS="--title;NAME;--code;ABCD;--maker;01;--version;0x01"` で変えられる（ロゴと0xB2の固定値は変えない。既定は `WEACTROMTEST`・`TSTJ`・`00`・0）。Unicorn 2.1.4を入れたPythonで `python3 firmware/tools/check_rom.py build/pattern.gba` を実行すると、[テストROM](#テストrom)の動作を照合できる。

| ビルドオプション | 既定 | 内容 |
|---|---|---|
| `CART_AD_DRIVE` | `GPIO_DRIVE_STRENGTH_4MA` | AD0〜15の駆動電流（2/4/8/12 mA） |
| `CART_AD_SLEW_FAST` | OFF | AD0〜15の速い立ち上がり |
| `CART_HOLD_BUS` | ON | /CSが上がるまでADを駆動し続ける。OFFで/RDごとに出力を止める |

## 単体試験（cart_timing）

DSから外し、SW1をUSB側にして使うSRAM専用ターゲット。フラッシュ上のファームとログは変更しない。電源を入れ直すとフラッシュ上のファームが起動する。イメージにはROMの先頭8 KiBだけを入れ、データ領域は起動時に同じ式で生成する。

```sh
cmake --build build --target cart_timing
picotool load -v -x build/cart_timing.uf2
python3 firmware/tools/console.py /dev/cu.usbmodemXXXX seq
```

通常ファームと同じアドレス生成・DMA・core1・データ出力を使い、PIO2がGPIO20・21に /CS と /RD を生成する。ADと出力有効は /RD を戻す1クロック前にサンプルする。出力有効の観測にはGP23を使う（Lowで有効。USERボタンは押さない）。起動時は150 MHzで、PIO2の観測は無効、DMAのバス優先度は有効。

| コマンド | 内容 |
|---|---|
| `timing` | ADをプルダウンしてアドレス0を読む。/CSから最初の /RD までを2・8・16・32クロック、/RDのLow幅を4・8・16・32クロックとし、2語（期待値0x002E、0xEA00）を読む。語間のHigh期間は9クロック |
| `replay` | DSのslot 11で記録した48件の開始アドレスを、プル抵抗で順に設定して各1語目を読む。条件は `timing` と同じ16通り |
| `seq` | セットアップ2・8クロック、Low幅12〜32クロック、語間のHigh期間3・4・5・9クロックで2語を読む |
| `clk150` / `clk250` / `clk300` | 動作クロックを切り替える（コア電圧1.20 V） |
| `obs_on` / `obs_off` / `pairs` | PIO2の観測と時刻記録のDMAを有効・無効にする。`pairs` は記録した組数と最新の組を表示する |
| `prio_on` / `prio_off` | DMAのバス優先度を有効・無効にする |
| `stress` | 8語のバーストを各2000回読み、誤った語の数を数える。セットアップ8クロック、Low幅14〜27クロック、語間のHigh期間3〜9クロックの9条件 |
| `xip` | 300 MHzで、読み出し元を内蔵SRAMからフラッシュの先頭256 KiBに切り替える。読み出しの設定（1線の03h、4線のEBh、EBh連続読み出し、75・100 MHz、COOLDOWN、1 KiBの区切り、キャッシュの有無）ごとに、最初の語の時間と、WS2 8/8・WS0 4/2・WS0 3/1の時間で読んだ8192語の誤り数を表示する。WS2 8/8とWS0 4/2は、1語のバーストの50 ns後に続けて読む場合も測る。フラッシュは読むだけ。約7秒。止まった場合は5秒後にウォッチドッグでフラッシュ上のファームが起動し直し、次の実行の最初に止まった段階を表示する |
| `large` | スロットの大容量ROM（記述子付き）で、DSと同じ大容量モードの経路を組み、各部分をGBAの時間で読んで照合する。信号の生成はPIO0 SM2に移す。SRAM側は3/1・4/2・続けて読む場合、フラッシュ側はWS2 8/8・続けて読む場合・WS0 8/2・WS0 4/2。境界（SRAM側の末尾、フラッシュ側の先頭、8 MiBでは4 MiBの番地変換の境目、ROMの末尾）では、直前の半語を読んだ直後のバーストの最初の語の最悪値と、誤り数を測る。ROMの末尾の直後には、SRAM側のバースト（3/1）も試す（1つ目のバーストの途中でA17〜A23の入力を0に強制する）。8 MiBを超えるROMでは、刺激と正解値の幅を23ビットにし、最後の端数の区画も選ぶ。正解値は試験ROMの式から取るので、[large.S](large.S) の試験ROMが要る。実行後は他のコマンドの前に再起動する |
| `large_narrow` | `large` と同じだが、フラッシュの範囲をROMの1倍にする（最後の半語の次がROMの先頭へ折り返す）。2倍の範囲が何を防いでいるかを示すための比較用。512 KiB〜8 MiBのROMで使う |

## 測定の経緯

| 段階 | 変更・試験 | 結果 | データ |
|---|---|---|---|
| v1 | PIO1＋DMAで応答、150 MHz | `timing` で両語が一致したのは16条件中6条件 | [timing-bench](../output/weact-timing-bench.csv) |
| v1改 | 初回DMA要求の前倒し、DMA高優先度 | 一致回数は18/48から21/48。DS試験は白画面（slot 9） | [timing-early-dma](../output/weact-timing-early-dma.csv) |
| v2 | 先頭48件の開始アドレスを記録 | DS試験は白画面。48件はすべてDSメニューの読み出しで、8秒時点の保存ではGBAモードに届かなかった（slot 11） | [slot 11](../output/weact-ds-slot11-console.txt)・[slot 0〜9](../output/weact-log-slots-0-9.bin)・[slot 0〜11](../output/weact-log-slots-0-11.bin) |
| 再生試験 | slot 11の48件を `replay` | セットアップ2・Low幅16で72/144。直前のアドレスの語が残った | [replay](../output/weact-slot11-replay.csv) |
| core1単独 | core1が要求に応答 | 1語目は144/144に改善。2語目はLow幅16で前の語が残る | [replay-core1](../output/weact-slot11-replay-core1.csv) |
| 併用 | core1の先出し＋DMA | 150 MHzでLow幅16以上の全条件が `replay` 144/144、`timing` 3/3 | [replay-hybrid](../output/weact-slot11-replay-hybrid.csv)・[timing-hybrid](../output/weact-timing-hybrid.csv) |
| クロック | `seq` を150・250・300 MHzで各3回 | /RDの立ち上がりから次の語まで約23〜24クロック。150 MHzでは約160 nsで、GBAの既定ウェイトの連続読み出し（約180 ns）に対する余裕は約20 ns。300 MHzでは90 nsで合格 | [seq-clock-sweep](../output/weact-seq-clock-sweep.csv) |
| v3 | 併用＋300 MHz、リング記録と複数回保存 | USB自己試験2回合格。**DSで縦帯を表示**。6.8秒でマーカー検出（427件）、60秒まで0x1F00を毎秒約168万回読み出し | [DS成功ログ](../output/weact-ds-v3-success-console.txt)・[ログ領域](../output/weact-log-v3-slots-0-6.bin) |
| v4 | 各バーストに時刻を付け、マーカーで記録を停止 | DS試験はGBAロゴの前に電源断。保存は8秒後からで記録なし。300 MHzの `seq` は記録用DMAの有無で結果が同じ | [ログ領域](../output/weact-log-v4-ds-fail.bin) |
| v4.1 | 1〜6秒にも保存、可変長の記録 | **DSで縦帯を表示**。起動からマーカーまでの全423件を時刻付きで記録 | [DS成功ログ](../output/weact-ds-v4.1-success-console.txt)・[ログ領域](../output/weact-log-v4.1-slots-0-12.bin) |
| ヘッダ変更 | v4.1のROMヘッダだけ変更 | 2回中1回はGBAロゴの後に電源断、1回は縦帯を表示 | [DSログ](../output/weact-ds-header-variant-console.txt)・[ログ領域](../output/weact-log-header-variant.bin) |
| v5 | 256 KiBのゲーム相当テストROM | 1回目は緑・緑・赤・赤、2回目は緑・赤・赤・緑。2回目の不一致は2列目3件、3列目3件 | [1回目](../output/weact-ds-v5-romtest1-console.txt)・[2回目](../output/weact-ds-v5-romtest2-console.txt) |
| v5（改） | 不一致の値を報告、DMAのバス優先度 | 3回中1回で2列目と4列目に1件ずつ。どちらも奇数の半語でビット8が0→1 | [ログ](../output/weact-ds-v5-romtest3-console.txt) |
| `stress` | 300 MHz、8語バースト×2000回 | 語間（High＋Low）27クロック以上で誤り0、25クロック以下で2語目以降がすべて誤り。DMAのバス優先度の有無で差なし | — |
| v5.1 | AD 12 mA・速い立ち上がり | 3回とも緑・赤・赤・赤。1回あたり約21件 | [ログ](../output/weact-ds-v5.1-console.txt) |
| v5.2 | AD 4 mA・遅い立ち上がり | 4回とも赤あり。1回あたり約2.5件 | [ログ](../output/weact-ds-v5.2-4mA-console.txt) |
| v5.2 | AD 2 mA・遅い立ち上がり | 4回とも緑・赤・赤・赤。1回あたり約145件 | [ログ](../output/weact-ds-v5.2-2mA-console.txt) |
| v5.3 | 4 mA、/CSが上がるまでADを駆動 | **4回とも緑・緑・緑・緑、不一致0件** | [ログ](../output/weact-ds-v5.3-hold-console.txt)・[ログ領域](../output/weact-log-v5.3-hold.bin) |
| v5.4 | ROMスロット、homebrewのCATCH | **背景表示、赤枠なし、操作・得点表示とも正常、乱れや停止なし**。ログは0x1F00（背景データ）の読み出しで6.8秒に停止 | [ログ](../output/weact-ds-homebrew-catch-console.txt) |
| v5.5 | スロットのROMではログをマーカーで止めない | 書き込み後も `source=slot title=CATCHDEMO`。USB自己試験は2回合格（自己試験だけはマーカーを使う）。DS実機でCATCHを遊び、8・20・40・60秒時点の記録はそれぞれ直前約17 ms（約1フレーム）のゲーム中の読み出しになった | [ログ](../output/weact-ds-v5.5-catch-console.txt)・[v5.4のログ領域](../output/weact-log-homebrew-catch.bin) |
| COMET RAIN | ROMスロットに音声付きのオリジナルゲーム | **タイトル画面と曲、射撃音・爆発音、全表示、ゲームオーバーからの復帰とも問題なし**（DS実機、製作者の確認） | [v5.5のCATCH時のログ領域](../output/weact-log-v5.5-catch.bin) |
| v5.6 | `info` にフラッシュの読み出し設定を追加 | DS用ファームのフラッシュ読み出しは4線のEBh、75 MHz、毎回命令から（`qmi_rfmt=000492a8`、`qmi_rcmd=000000eb`）。フラッシュのJEDEC IDは `20 40 18`（Winbond製ではない） | — |
| `xip` | 読み出し元をフラッシュに切り替え（RP2350単体） | 単発のバーストでは、WS2 8/8は4線の全設定で誤り0、WS0 4/2はEBh連続読み出し・COOLDOWNあり・区切りなしで誤り0（最初の語は75 MHzで293 ns、100 MHzで243 ns）。WS0 3/1は全設定で間に合わない。本体のように読み出しを続けると、4/2は最初の語が最短326 nsで間に合わず、WS2 8/8はCOOLDOWNを長くすると誤り0 | [xip-bench](../output/weact-xip-bench.txt) |
| `large` | 大容量モードの経路（RP2350単体、1 MiBの試験ROM） | SRAM側は最初の語90 ns（領域の判定で約15 ns増）、3/1・4/2とも誤り0。フラッシュ側は最初の語306 ns、4/2の1語の直後で386 ns。WS2 8/8は続けて読んでも誤り0、WS0 8/2も誤り0、WS0 4/2は続けて読むと2048/8192 | [large-bench](../output/weact-large-bench.txt) |
| v6.0 | 大容量モードで1 MiBの試験ROM（4列版）をDS実機で | 起動し、約60周の間、SRAM側・フラッシュ側（IWRAMのコード）・DMAは誤り0。ROM上のコードからフラッシュ側を読む4列目だけが途中で赤。数値は残らなかった（大容量モードはログなし） | — |
| v6.0 | 試験ROMを7帯にし、読み直した値も表示 | 帯4（ROM上のコード→フラッシュ側）が1件、帯7（同、プリフェッチなし）が2件。どちらも位置0xFFFFC（ROMの最後の語）で、読めた値・読み直した値とも正しい値（0x488CCEC3）。データは正しく、直後のコードの読み出しが遅れていた。最後の語の後の先読みがROMの先頭へ折り返し、フラッシュの新しい転送（約300 ns）でDMAがふさがって、直後のSRAM側のコードの読み出しが3/1に間に合わなかった | [写真](../output/weact-ds-large-v6.0-lastword.jpg) |
| v6.0 | フラッシュ側をROMの2倍の範囲で読み、スロットにROMを2回並べる | **56周（0x38）、7帯とも誤り0**。フラッシュ側約4,760万語、SRAM側約1,070万語 | — |
| v6.1 | ROMの大きさで置き場所を決め、4 MiBまで扱う（4 MiBは `0x800000`）。単体で4 MiBの試験ROM | 1 MiBと同じ時間・誤り0。ROMの最後の半語の直後のバーストの最初の語は386 ns（ほかと同じ）。範囲を1倍にすると580 nsで、WS2 8/8の枠（536 ns）も超える | [large4m-bench](../output/weact-large4m-bench.txt) |
| v6.1 | 4 MiBの試験ROMをDS実機で（範囲の後半はフラッシュの空きのまま） | **50周（0x32）、7帯とも誤り0**。フラッシュ側約2億語、SRAM側約950万語。DSの起動も正常 | — |
| v6.2 | 8 MiB（番地変換）。単体で8 MiBの試験ROM | 番地変換は `400/800/c00/400`。各境界の直後は386 ns以下で誤り0（4 MiBの番地変換の境目でも転送は途切れない）。範囲1倍の比較ではROMの末尾の直後が580 nsで、続けて読んだ1024回すべてで最初の語が誤り | [large8m-bench](../output/weact-large8m-bench.txt) |
| v6.2 | ファーム全体をRAMで動かす（Mac上） | 8 MiBのモードでUSBのコンソールとBOOTSELへの切り替えが使える。通常モードでUSB自己試験とログの保存・読み出しが合格。v6.1へ戻すと8 MiBを受け付けず通常モードで起動 | — |
| v6.2 | 8 MiBの試験ROMをDS実機で | **18周（0x12）、7帯とも誤り0**。フラッシュ側約1.5億語 | — |
| v6.2 | 通常モード（内蔵の256 KiBテストROM）をDS実機で | **4列とも緑**。単独起動のログは10件（1〜6・8・20・40秒と、7.2秒のマーカー検出）が新しいログ領域に保存され、読み出しも正常 | [ログ](../output/weact-ds-v6.2-normal-console.txt)・[ログ領域](../output/weact-log-v6.2-normal.bin) |
| v6.3 | ROMの末尾の直後にSRAM側のバーストを試す単体試験（8 MiB、v6.2の配置） | 範囲2倍で誤り0/8192、範囲1倍（比較）で2048/8192。v6.0のDSで起きた失敗を単体で再現し、2倍の範囲で起きないことを確認 | [v6.3-bench](../output/weact-large-v6.3-bench.txt) |
| v6.3 | 8 MiBを超えるROM（`0x100000` から、記録は `0xFFF000`）。単体で14 MiBの試験ROM | 番地変換の境目3つ（4・8・12 MiB）とROMの末尾の直後は386 ns。末尾の直後のSRAM側のバーストを含めて誤り0。14 MiBの書き込みと照合は109秒。ファームは `pick=record` で選び、起動から応答までは32 ms | [v6.3-bench](../output/weact-large-v6.3-bench.txt) |
| v6.3 | 単体で上限 `0xEFF000` の試験ROM | ROMの末尾（物理 `0xFFEFFE`）の先読みは記録の先頭に当たるが、386 nsで、末尾の直後のSRAM側のバーストを含めて誤り0 | [v6.3-bench](../output/weact-large-v6.3-bench.txt) |
| v6.3 | 記録による選択と、`write_rom.py` での切り替え（Mac上） | 偽の旧記述子を含むROMでも記録が優先。旧スロットへの上書き・書き込み中断・記録の破損は、それぞれ `record-slot-overwritten`・`record-updating`・`record-invalid` で内蔵ROM。旧8 MiB（71秒）→ COMET RAIN → 内蔵ROM → 14 MiB（123秒）→ COMET RAINの切り替えで、毎回狙ったROMが選ばれた | [記録の試験](../output/weact-v6.3-record-tests.txt) |
| v6.3 | 上限 `0xEFF000` の試験ROMをDS実機で | **10周（0xA）、7帯とも誤り0**。起動も正常（起動から応答まで約32 ms） | — |
| v6.3 | 14 MiBの試験ROMをDS実機で | **8周、7帯とも誤り0** | — |
| v6.3 | 14 MiBの後、通常スロットにCOMET RAINを書き戻してDS実機で | 起動した（`pick=old-rules source=slot title=COMETRAIN`） | [記録の試験](../output/weact-v6.3-record-tests.txt) |
| v6.3 | 8 MiBの試験ROM（v6.2の配置）を `write_rom.py` で書いてDS実機で | `pick=old-rules` で選ばれ、**22周（0x16）、7帯とも誤り0** | — |
| v6.3 | SUNSET GLIDE（14.5 MiBのアニメーション）をDS実機で（1回目） | 映像・音楽とも動き、6周で `ERR 0`。上下の帯がモザイク状にちらついた。帯を塗りつぶすDMAの送り元（0）をROMに置いていたため、送り元固定が効かず、ROMの中身が写っていた | — |
| v6.3 | SUNSET GLIDE、塗りつぶしの元をIWRAMに移して | **10周、`ERR 0`**（映像約1.5億バイト）。帯は黒でちらつかず、映像は滑らか、音楽に途切れ・雑音・1周の切れ目での跳ねなし | — |

v5〜v5.2の不一致は、すべて0→1の化けで、すべて奇数の半語アドレス（32ビット語の上位半分）だった。化けるビットは一定しない。駆動が弱いほど増えた。/RDごとに出力を止めていたため、連続読み出しの半語の間でADが浮いていた。その間に線が1の側に寄り、次の半語で0に下がりきる前に読まれたと判断した。/CSが上がるまで駆動を続けると不一致はなくなった。12 mAで増えた理由は確かめていない（速い変化による揺れと推定）。

Low幅4・8クロックでは、値ではなく出力有効が一度も立たない。/RDの検出から出力切替までの遅れ（約8クロック）によるもので、GBAの既定ウェイトのLow幅より短い条件である。DS端子での実際の波形は未測定（[残りの検証と機能追加](../remaining-work.md)）。

## DSでの読み出しの流れ

v4.1の時刻付きログ（マーカーまでの全423件）。[ログ全文](../output/weact-ds-v4.1-success-console.txt)

| 時刻（最初の読み出しから） | 読み出し | 解釈 |
|---|---|---|
| 0〜0.17 ms | 0xB4、0x1FFFFE0〜0x1FFFFF2、0x9C〜0xB6（各2回）、0x04〜0xDE、0x80。1件あたり約0.5〜1 µs | DSメニューによる1回目のヘッダ確認 |
| 16.3・33.0・49.7 ms | 0xB2・0xBE・0xACの組を約20 µs間隔で2回 | 1フレーム（約16.7 ms）ごとの抜き差し確認 |
| 131.9 ms | 1回目と同じ並び。1件あたり約1〜3 µs | 2回目のヘッダ確認 |
| 4.64 s | 0x000000、0xC0、0xCC・0xD8・0xDCのループ | GBAモードの開始。GBAモードではヘッダもロゴも読まずに先頭へ飛ぶ |
| 4.65 s | 0x1F00 | 描画完了（先頭から約14 ms） |

最初の読み出しは応答準備から2.172秒、GBAモードの開始は6.807秒。v4.1とヘッダ変更版の成功時で同じだった。

## 既知の問題

### ヘッダ確認中の連続しないアドレス

DSモードのヘッダ確認では、0x52から20バイトごとに6件、連続しないアドレスが混じる。既定のヘッダでは0x00FFB2・0x0059CE・0x00BB4A・0x00237A・0x008C20・0x00BB48。2回の確認の両方で同じ位置に同じ値で現れ、v3のログとも一致する。前後の正規の読み出しとは1〜2 µs離れていて、2回目の確認では直後まで約5 µs空く。毎回再現する実際のアクセスで、グリッチや取りこぼしではない。GBAモードには現れず、起動にも影響しない。

ヘッダだけを変えた版（タイトル `HDRVARIANT99`、コード `ZQXK`、メーカー `7F`、バージョン0x5A）では、位置は同じで、値が0x009D20・0x00C2E6・0x005508・0x009D22・0x0020D4・0x00EBFCに変わった。値はヘッダの中身から決まる。ヘッダの各範囲のCRC16・16ビット和・XORとは一貫して一致しなかった。どちらのヘッダでも、6件のうち2件は半ワードアドレスが隣り合う（0x5DA5/0x5DA4、0x4E90/0x4E91）。DSメニューが何を計算しているかと、市販カートリッジでも同じかは未確認。調査はここで終えた。

### GBAロゴの後の電源断

300 MHz版のDS試験5回のうち2回（v4の1回目、ヘッダ変更版の1回目）、GBAロゴの後にDSの電源が切れた。ヘッダ変更版では、DSモードの329件が成功時と同じで、5.0秒の保存の後、6.0秒の保存の前に給電が止まった。GBAモードの最初の読み出し（成功時は6.807秒）は来ていない。

最有力の候補は、未接続のカートリッジ31番（/REQ、Game Pak割り込み）。市販GBAカートリッジでは31番とGND（32番）の間が0.7 Ωで、直結されている。GBATEKによれば、Game Pak割り込みはカートリッジを抜いたときに起きる。試作1台目はスロットとの干渉で接地加工ができず、次版の基板で対応する（[経緯](../hardware/README.md#31番reqの接地)）。消費電流など電源側の可能性は確かめていない。検証は製作者の判断でここまでとした。その後のv5系の試験（約20回）では起きていない（製作者の報告）。今後の扱いは[残りの検証と機能追加](../remaining-work.md)。
