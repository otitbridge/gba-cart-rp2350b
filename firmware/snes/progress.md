# PSRAMなしのSFCコア試作　M0〜M24の実施記録

[手順書](../snes-core-memory-plan.md)のM0〜M8を自作ROMで、M9〜M12を手元の対象ROMで実施した。M13とM14は自作テストデータで、M15とM16は自作ROMと対象ROMで検証した。基準は `research/smw-gba-rp2350` の `856c0df`。環境はmacOS arm64、Apple Clang 21.0.0（/usr/bin/gcc）、Python 3.9.6、SDL2なし。

| 工程 | 変更と実行 | 容量の前後 | 結果・残課題 | 次の作業 |
|---|---|---|---|---|
| M0 | 固定版の取得、作業ツリー分離、[Mac用差分](patches/01-macos.patch)、[自作ROM生成](tests/make_probe.py) | 試験ROM 65,536 B、RP用SRAM未測定 | 合格。両方のHEADが一致し、両方で6構成のビルドに成功 | M1の無入力比較 |
| M1 | [ホスト観測差分](patches/02-host-trace.patch)、[比較試験](tests/check_m1.py) | コアの確保量変更なし。RP用SRAM未測定 | 合格。画像30枚と全600行が一致。実ゲーム・実機は未確認 | M2の確保一覧を作る |
| M2 | [読取専用マッピングと計測](patches/03-host-memory.patch)、[計測用ヘッダ](tests/m2_host.h)、[境界試験](tests/check_m2.py) | ROM読込用ヒープ66,048 → 0 B。コア動的領域は下表 | 自作ROMで合格。実ゲーム・RPは未確認 | M3のタイル都度展開 |
| M3 | [タイル都度展開](patches/04-tile.patch)、[画素試験](tests/check_tiles.c)、[回帰試験](tests/check_m3.sh) | 1,200,512 → 676,288 B | ホスト合格。速度・RP未確認 | M4のセーブRAM境界試験 |

## 公開基準のM23と追加実験

[入力ON版の実機結果と操作表](m23-input.md)。初代DSのGBAモードで通常ステージに入り、各操作を確認した。同じブランチで[M24の300 MHz実験](m24-clock.md)をM24fまで完了。USB単体で毎秒84.388ステップ、速度制御付きの初代DSでステージ内18〜19 fps、毎秒53〜57ステップを観測。操作感は良好。製作者によるM24fの長時間安定性試験は600秒×3回とも問題なく完走し、合格した。

[M16　WeAct統合版の単体試験](m16-board.md)。実機で7,200ステップ完走。画像1,800枚のハッシュが一致し、模擬通知5,400件を処理。 [M17の初代DS試験](m17-ds.md)では、150 MHzで出力保持を有効にした診断版でマリオワールドが起動。タイトルとデモの進行を確認。M18簡易試験は600秒×3回とも問題なく完走。[M19の改善候補](m19-performance.md)はMacで検証済み。M19gは初代DSでfast版が正常起動。画面の乱れはなく、体感速度が向上しコマ送り感が解消。balanced版は画質が改善し、滑らかさも維持。wide版はさらに滑らかに動作。600秒×3回の安定性試験も合格。作業ブランチは `research/smw-gba-rp2350`。

## M0　入力と環境

- [pico-snesPlus](https://github.com/PicoPlus-devel/pico-snesPlus/tree/359b4d1ba12aaa0519aec9fe3ce1be48c1cbd179) の `359b4d1ba12aaa0519aec9fe3ce1be48c1cbd179` を `build/snes-core/reference` に取得し、同一コミットの別作業ツリーを `build/snes-core/candidate` に作成。いずれもdetached HEAD。生成物と上流側の作業先はGitの追跡対象から除外した。
- 最初のビルドではMach-OがELF用セクション名を受け付けなかった。Apple環境だけ `S9X_COLD_INIT` を空にして解消。両コピーに同じ2差分を適用済み。固定版から取り出した対象ファイルに差分を再適用し、両コピーとバイト単位で一致した。
- WEACT VIDEO PROBE は外部ヘッダなしの通常LoROM、NTSC、追加チップなし。内部ヘッダは0x7FC0、マップ0x20、種別0x02、地域0x01、リセット先0x8000。8,192 BのセーブRAMをゼロで初期化。無入力のままVBlankごとにWRAMの0x10を増やし、背景タイルの先頭行、スクロール、色を更新する。初期タイルマップはコアのVRAMゼロ初期化を利用する。
- 入力はこの生成物だけ。任意の外部ROMの適合判定と対象タイトルの検証は未実施。次に別のROMを使うときは手順書M0の形式確認を先に行う。

## M1　結果

1. Mac用差分のみの基準版で `fb1_nolut` を実行。ステップ0〜599を毎回描画し、20ステップごとに0〜580の30枚を保存。記録と再生のPPMを `diff -rq` で照合し差分0。入力ログのイベントは `600 end` だけ。
2. 観測差分を追加して両方を再ビルド。基準版での記録と再生、候補版での再生の3試行で画像と状態CSVが一致。観測前のPPMとも全30枚が一致し、30枚は互いに異なった。初回の自動比較の保存先は `build/snes-core/m1.qcohotad/`。
3. CSVは内部ミキシング直後のステップ番号、PB・PC、WRAM・VRAM・有効セーブRAMのCRC32、APU入出力各4バイト、描画要求、320×240のRGB555画像のCRC32、WRAMカウンタ、累積ミキシング数。カウンタは1から始まり、2回折り返して88で終了。毎回735組、計441,000組を処理した。音声出力なし。試験ROMは独自の音源ドライバを送らないため、ゲーム固有のAPU通信の検証は残る。

| 照合対象 | SHA-256 |
|---|---|
| probe.sfc | `78466279fe5e0cb4a877dc08c2454a2898dfc8f912ac1915545c19b8fa699ff0` |
| ファイル名順に連結した30枚のPPM（ヘッダ込み） | `07c8198928803c0e982f66b887e562d1967ed8c0e0025e824fba22b4a4d8e8d7` |
| 状態CSV（ヘッダ込み） | `841642422a4bb39df09f96bdfa45d11e3bc365201cbf52e244cf1eae5ddb8e76` |

## M0・M1の再現方法

既存環境ではリポジトリ直下から次を実行する。各試行を新しいフォルダに保存し、失敗時は基準値を変更せずに差を確認する。上記の照合値はこの環境と自作ROM専用。

```bash
python3 firmware/snes/tests/check_m1.py
```

新規環境でのみ、手順書M0のコマンドで2コピーを準備してから次を実行する。観測前も比較する場合は01のみ適用した段階で手順書M1の実行例を使う。既存環境に差分を重ねない。

```bash
set -eu
P="$PWD/firmware/snes/patches"
for tree in reference candidate; do
    d="$PWD/build/snes-core/$tree"
    git -C "$d" apply "$P/01-macos.patch" "$P/02-host-trace.patch"
    bash "$d/tools/host-harness/build.sh"
done
python3 firmware/snes/tests/check_m1.py
```

M2以降はreferenceを固定し、candidateだけを変更・再ビルドする。観測前の画像と記録ログを含む試験生成物はローカル限り。上流のホスト版はPSRAM用の確保もホストのmallocで代用しており、この結果からRP2350Bの容量・速度は判定できない。

## M2　読取専用ROMと動的領域の実測

M1のコミットは `15fdfc3`。referenceは固定し、candidateだけに03を追加。候補のビルドは試験用の帯描画1構成に限定した。M2の実測はタイル・セーブRAM・音源・描画領域を縮小する前の値。

- `malloc(romsize + 0x200)` と全体コピーを廃止。ファイルを `O_RDONLY` で開いて `mmap(PROT_READ, MAP_PRIVATE)` し、`ROMReadOnly` を設定して `LoadROM(NULL)` に渡す。自動パッチは適用しない。先頭512バイトの処理は上流だけで行い、ロード後の先頭アドレスを照合。終了時はコアの解放後に元のアドレスで `munmap` する。マップしたファイルのページはホストOSが管理する。
- 試験範囲は64 KiB〜4 MiBの2のべき乗サイズで、通常のLoROM、追加チップなし、セーブRAM 8 KiB以下。HiROM候補も読む上流処理を考慮して下限を設けた。並べ替えや書き換えを必要とするROMは未対応。外部ファイル全般を検証できるローダーではない。
- 通常版とAddressSanitizer版それぞれで、ヘッダなしと512バイト付きの2件がM1の状態CSVと一致。短いファイル、不正な端数、HiROM、追加チップ、容量不一致、セーブ容量超過、リセットベクタ異常の7件はコア確保前に拒否。全入力の内容は試験前後で一致。通常版でM1の30枚・600ステップの比較も再合格。今回の保存先は `build/snes-core/m2._kazexnm/`。

### 計測結果

`*.mem.csv` に工程、確保・解放、要求先、呼出位置または名前、要求バイト数、保証する境界（このホストで8バイト）、同時使用量を記録。全18件を初期化時に確保し、実行中の増減なし。終了時に18件解放。両端の監視値は各ステップと解放時に照合した。

| 内訳 | ホストの要求量（バイト） |
|---|---:|
| SPC700 RAM | 65,536 |
| WRAM・VRAM・セーブRAM | 131,072 + 65,536 + 131,072 |
| Map・MapInfo・FillRAM | 32,768 + 4,096 + 32,768 |
| 色テーブル・未割当領域 | 4,608 + 8,192 |
| タイル展開・管理 | 524,288 + 4,096 |
| 音源作業領域 | 116,804 |
| 主・副画面とZの帯 | 8,704 × 2 + 4,352 × 2 |
| スプライト一時表・描画状態 | 30,592 + 22,972 |
| **初期化ピーク・実行ピーク** | **各1,200,512** |
| **終了時** | **0** |

これはコアの確保関数と描画用の直接確保の合計。ホストの比較画像153,600 B、ミキサー出力用配列6,400 B、ROMマップ、監視値、ログ、アロケータ管理費、静的変数、スタック、コードは含めない。Mapは4,096ポインタで、Armの4バイト幅だけを補正すると合計1,184,128 Bとなる。RPの実使用量はM7〜M8で確認する。M2の結果を520 KiBに収まるという判定には使わない。

### M2の再現方法

M1の2コピーを用意した新規環境だけ、ルートで次を実行する。既存のcandidateには適用済み。

```bash
git -C build/snes-core/candidate apply "$PWD/firmware/snes/patches/03-host-memory.patch"
```

再ビルドと比較は以下のとおり。`check_m2.py` の確保数・ピーク値はM2のMac用固定値。M3以降はM2の結果を保持し、工程別の期待値を別途検証する。

```bash
set -eu
export M2_TESTS="$PWD/firmware/snes/tests"
BUILD=build/snes-core/candidate/tools/host-harness/build.sh
M2_BIN=fb1_asan M2_FLAGS="-O1 -fsanitize=address -fno-omit-frame-pointer" bash "$BUILD"
bash "$BUILD"
python3 -B firmware/snes/tests/check_m2.py
python3 firmware/snes/tests/check_m1.py
```

## M3　描画時にタイルを展開する

M2のコミットは `6afb058`。candidateだけに04を適用した。各描画呼び出しで `ConvertTile` が1枚分を展開し、空なら描画せず戻る。描画は単一の実行経路で次の変換より先に画素を消費する。将来並列化する場合は作業領域を共有しない。キャッシュ用の旧添字を除去し、確保量とクリア長を同一にした。解放経路は維持し、PPUが無効化時に参照する4,096バイトのフラグも残した。

| ホスト計測（バイト） | M2 | M3 |
|---|---:|---:|
| タイルの展開先 | 524,288 | 64 |
| 管理込み | 528,384 | 4,160 |
| 動的領域のピーク（初期化・実行とも） | 1,200,512 | 676,288 |
| 終了時 | 0 | 0 |

削減は524,224バイト。作業領域はホストで8バイト境界を保証し、管理込みで目標5 KiB以内。RP向けにも最低4バイト境界を確保する。Mapのポインタ幅だけを補正すると659,904バイト。静的領域やコードを含まないため、内蔵SRAMへの収容は未達。都度変換の実機速度は未測定。

- AddressSanitizer付きの単体試験で、基準版と候補版それぞれ474ケース×64画素の色と深度を独立に生成した期待値と比較。2・4・8 bpp、透明、水平・垂直・両反転、全横切り抜き区間、VRAM末尾、A→B→A、同じ番号の再書き込みを確認。候補側は再書き込み時のフラグ消去に依存しない。
- M1の自作ROMで600ステップの状態と30枚の画像が一致。通常版とAddressSanitizer版で外部ヘッダ有無の両方が一致し、各7件の異常入力を拒否した。記録先は `build/snes-core/m3.qu1zi0fi/`。M2の期待値を既定値として残し、M3から計測の期待値を指定できるようにした。

新規環境ではM2の再現後、candidateにだけ次を1回適用する。現在の作業先には適用済み。

```bash
git -C build/snes-core/candidate apply "$PWD/firmware/snes/patches/04-tile.patch"
```

再ビルドと試験はリポジトリ直下で行う。

```bash
set -eu
export M2_TESTS="$PWD/firmware/snes/tests"
BUILD=build/snes-core/candidate/tools/host-harness/build.sh
M2_BIN=fb1_asan M2_FLAGS="-O1 -fsanitize=address -fno-omit-frame-pointer" bash "$BUILD"
bash "$BUILD"
bash firmware/snes/tests/check_m3.sh
```

## M4　セーブRAMを最大8 KiBに限定（ホスト合格）

M3の候補版に [05-save-ram.patch](patches/05-save-ram.patch) を追加。M3の変更済みファイルに再適用し、ビルドしたソースとバイト単位で一致することを確認した。

| ホスト計測（バイト） | M3 | M4 |
|---|---:|---:|
| セーブRAM確保量 | 131,072 | 8,192 |
| 動的領域のピーク | 676,288 | 553,408 |
| 解放後 | 0 | 0 |

- 122,880バイト削減。ホストで追跡した18件の動的確保の集計。RP2350の静的領域やスタックを含む実機使用量は未測定。
- 通常LoROMに限定し、タイトル別の特殊マップを使わない。事前検査で16 KiB要求を理由付きで拒否し、ロード時にも容量とマスクを照合。初回確保時にゼロクリアし、0 KiBは未マップとする。フラッシュ保存は行わない。
- セーブ領域の直接ポインタ取得はNULLを返し、そこからの命令実行は診断して終了する。対象バンクからのDMAは転送分のサイクルを二重計上しないよう1バイトずつ通常読出し。逆方向は既存の通常書込みを利用。HDMAは各行最大4バイトを一時配列に読む。
- 通常版・AddressSanitizer版で0・2・4・8 KiBを確認。非ゼロ容量で16ビット境界、バンクミラー、DMAの増加・減少・固定・逆方向、直接・間接HDMA、リセット保持、ファイル入出力が期待値と一致。0 KiBでは保存ファイルなし。未使用領域と確保前後の監視値に変化なし。
- M1の自作ROMで600ステップ、画像30枚、音声441,000ステレオフレームが一致。両ビルドで外部ヘッダ有無の比較と不正入力7件の拒否に合格。市販ROMと実機での検証は未実施。

M3まで適用済みの候補版に対し、リポジトリ直下から実行する。

```bash
set -eu
git -C build/snes-core/candidate apply "$PWD/firmware/snes/patches/05-save-ram.patch"
export M2_TESTS="$PWD/firmware/snes/tests"
BUILD=build/snes-core/candidate/tools/host-harness/build.sh
M2_BIN=fb1_asan M2_FLAGS="-O1 -fsanitize=address -fno-omit-frame-pointer" bash "$BUILD"
bash "$BUILD"
python3 -B firmware/snes/tests/check_m1.py
python3 -B firmware/snes/tests/check_m4.py
```

## M5　エコー履歴の削除（ホスト合格）

M4に [06-disable-echo.patch](patches/06-disable-echo.patch) だけを適用し、APUを有効に保ったままエコーを無効化した。続いて [07-drop-echo-history.patch](patches/07-drop-echo-history.patch) を適用した。両段階ともM1の自作ROMで600ステップの状態（CPU位置、APU入出力ポート等）、画像30枚、累積441,000ステレオフレームが基準に一致した。PCM内容は比較対象外。2枚のパッチをM4のソースに順次再適用し、試験版とバイト単位で一致することも確認した。

| バイト数 | 設定変更のみ | 履歴削除後 |
|---|---:|---:|
| 音源 LocalState | 116,804 | 20,804 |
| ホスト動的確保ピーク | 553,408 | 457,408 |
| 解放後 | 0 | 0 |

- Echo[24000] と通常・ローパス両ミキサーの履歴参照を削除。EchoBufferとAPU RAMは維持。遅延変更から再度有効化を要求されても各チャンネルのエコー出力先はNULLに保つ。
- ClangのCortex-M33ターゲットで実ソースから抽出した構造体定義を静的検査し、20,804バイトを確認。上限20.5 KiB（20,992バイト）以内。
- 44,100 Hzで1回最大64組を処理。RP側は各ステップで S9xMixSilentFrame(Settings.PAL, NULL) を呼ぶ設計。共用関数の静的PCM出力256バイトを動的ピークに足すと457,664バイト。これはホストでの部分集計で、他の静的領域やスタック等を含む実機総量は未確定。RP側の呼出し統合と実機動作は未検証。
- 通常版とAddressSanitizer版で入力記録・再生なし、描画あり・なしを各20ステップ試験。NTSCは毎回735組、PALは882組で、PCMファイル長も一致。エコー再有効化、ローパス、PCM破棄、リセットを試験し、M4の境界試験とM2の読取専用ROM比較・不正入力7件も合格。自作ROMの範囲での結果であり、市販ROMでの音源通信は未確認。

M4適用済みの候補版から以下を実行する。

```bash
set -eu
export M2_TESTS="$PWD/firmware/snes/tests"
BUILD=build/snes-core/candidate/tools/host-harness/build.sh
for patch in 06-disable-echo 07-drop-echo-history; do
    git -C build/snes-core/candidate apply "$PWD/firmware/snes/patches/$patch.patch"
    bash "$BUILD"
    python3 -B firmware/snes/tests/check_m1.py
done
M2_BIN=fb1_asan M2_FLAGS="-O1 -fsanitize=address -fno-omit-frame-pointer" bash "$BUILD"
python3 -B firmware/snes/tests/check_m5.py
```

## M6　4行描画と96×64出力（ホスト合格）

M5からのパッチは番号順に適用する。3枚の再適用結果とビルドしたソースの一致を確認した。

| 段階 | 変更と試験結果 |
|---|---|
| [M6a](patches/08-four-rows.patch) | 16行から4行へ縮小。保護1行込みで主・副各2,560バイト、Z・副Z各1,280バイト。M1の30枚と追加試験の5枚が一致。最終構成の全描画でも基準版の600枚と追加12枚が一致。 |
| [M6b](patches/09-gba-output.patch) | 合成済みの帯から[共用変換処理](strip.h)で直接96×64へ縮小。基準PPMの余白を除いてPythonで独立に変換した結果と600枚＋12枚が全バイト一致。 |
| [M6c](patches/10-frame-skip.patch) | 通常・ASan版ともステップ0、4、…、596の150枚が全描画時の同じ番号と一致。追加試験も12回中3枚一致。省略回の画像出力なし。 |

- ホストと上流RP用の帯確保は同じ S9X_STRIP_ROWS + 1 を使用。色は512バイト、Zは256バイトの行幅。行位置の再設定で主副ポインタを同じ量ずらすので GFX.Delta は変化しない。
- 入力は256×224限定。高さの不一致や出力行の欠落はエラー。出力行番号を単調増加させ、各描画後に64行完了を検査。赤・青単色の全画素、最上位ビット除去、1〜4行の帯、異常高さを単体試験した。追加ROMは画面途中の明るさ変更と異なるパレットのスプライト重なりを含む。
- M6_ALL=1 は比較用の全描画、GBA_OUT は描画したフレームだけを連結するホスト用ファイル。1枚12,288バイト、赤が下位5ビットのリトルエンディアン。RP側は呼出側が16 KiBの公開領域内に出力先を指定する設計。実機への接続はM7以降。
- 各ステップで S9xMainLoop と音源処理を実行し、RenderLine の描画省略時のスプライト更新経路を保持。600回のCPU位置、WRAM・VRAM・セーブCRC、APUポート、累積ミキシング数（最終441,000組）が全描画時と一致。M1、セーブ境界、音源、ROM検査も再試験した。
- ホスト動的ピークは457,408から438,976バイトへ18,432バイト減少。解放後0。静的PCM 256バイトと公開領域16,384バイトを加えた部分集計は455,616バイト。ホスト専用の比較画面は除外。Armのリンク結果やスタックを含む実機の空き容量は未確定。

M5適用済み候補版とビルド済み基準版から再現する。

```bash
set -eu
export M2_TESTS="$PWD/firmware/snes/tests"
TREE=build/snes-core/candidate
BUILD="$TREE/tools/host-harness/build.sh"
for patch in 08-four-rows 09-gba-output 10-frame-skip; do
    git -C "$TREE" apply "$PWD/firmware/snes/patches/$patch.patch"
    bash "$BUILD"
    case "$patch" in
        08*) python3 -B "$M2_TESTS/check_m6.py" a ;;
        09*) python3 -B "$M2_TESTS/check_m6.py" b ;;
        10*) M2_BIN=fb1_asan M2_FLAGS="-O1 -fsanitize=address -fno-omit-frame-pointer" bash "$BUILD"
             python3 -B "$M2_TESTS/check_m1.py"
             python3 -B "$M2_TESTS/check_m6.py" ;;
    esac
done
```

## M7　RP2350B単体リンクとArm ELF試験（合格）

[独立ターゲット](rp/CMakeLists.txt)と[試験入口](rp/probe.c)を追加。Pico SDK 2.2.0、Arm GNU Toolchain 14.2.Rel1（GCC 14.2.1）、CMake 3.30.9、Ninja 1.11.1、weact_studio_rp2350b_core、rp2350-arm-s を使用。既存カートリッジのビルドと実機には変更なし。

- [差分11](patches/11-rp-probe.patch)は SNES_RP_PROBE 時にファイル読込とSuperFX経路を除外。初回リンクで fx_apfOpcodeTable が4,096バイトを占めたため、リセット、水平帰線、PPU書込み、特殊マップからの参照を外して再リンクした。ROMは自作64 KiBの通常LoROMのみ。ヘッダと容量をロード前に照合。入力は0、Core 1未起動。PSRAM初期化、SD、USB、外部音声なし。
- エンジンのフラグは -mcpu=cortex-m33 -mthumb -march=armv8-m.main+fp+dsp -mfloat-abi=softfp -mcmse -g -Os -DNDEBUG -fno-strict-aliasing -ffunction-sections -fdata-sections -fstack-usage。XIPの main（0x1002379c）から S9xMainLoop（0x10002b1c）、APUExecute（0x1001be0c）、S9xUpdateScreen（0x10010150）、帯出力（0x100234f0）、各ステップの S9xMixSamples（0x1001b970）を使用。probe_rom は0x1002bbb0。アドレスはこのビルドの値。
- 両確保APIを内部SRAMの8バイト整列プールに集約。18件、実使用422,600バイト、上限422,656バイト。上限超過時は呼出元に戻らず診断値を残す。全所有者の解放を確認した後にだけ再利用する。

| ELFの領域 | バイト |
|---|---:|
| .text / .rodata | 156,852 / 88,216 |
| .ram_vector_table / .data | 272 / 1,720 |
| .bss（プール、画像12,288、PCM 256を含む） | 443,620 |
| .heap（SDKの最小予約） | 2,048 |
| 主SRAM計 | 447,660 |
| 主SRAMの未割当分 | 76,628 |
| SCRATCH_YのCore 0スタック予約 | 2,048 |

[ELF試験](rp/check_elf.py)はUnicorn 2.1.4のCortex-M33でELFのロード領域を配置し、フラッシュを書込禁止にしてmainから実行した。SDK起動処理や実機の周辺回路、速度は未検証。初期化→終了2回→再初期化→12ステップ→終了を通過。probe_result（0x2006996c）の status=2、step=11、image_step=8、images=3、checksum=0x87d16dc5（ホストM6の同一画像のFNV-1aと一致）、mixed=8820、pool_peak=422600、counter=12。スタックの書込み観測範囲は528バイト。全経路の上限は未確定。二重初期化、確保数超過、解放済みポインタの再解放、容量超過の診断値も確認。通常版・ASan版のM6回帰試験に合格。

M8では画像を公開領域に移し、監視リング、両コアのスタック、SRAMコード予算を含めて再判定する。現段階の未割当分を統合後の余裕として扱わない。

### 再現手順

リポジトリ直下でM6適用済みの候補版から実行する。Pico SDKのパスとArm GNU、CMake、NinjaのPATHを設定する。Python環境に unicorn==2.1.4 と pyelftools==0.32 を用意する。

```bash
set -eu
WORK="$PWD/build/snes-core"
DEV="$WORK/candidate"
git -C "$DEV" apply "$PWD/firmware/snes/patches/11-rp-probe.patch"
git -C "$DEV" apply "$PWD/firmware/snes/patches/12-refresh-boundary.patch"
git -C "$DEV" apply "$PWD/firmware/snes/patches/13-bounds.patch"
cmake -S firmware/snes/rp -B "$WORK/rp" -G Ninja \
    -DSNES_SOURCE_DIR="$DEV" -DCMAKE_BUILD_TYPE=MinSizeRel
cmake --build "$WORK/rp" --target snes_core_probe --verbose
ELF="$WORK/rp/snes_core_probe.elf"
arm-none-eabi-size -A "$ELF"
arm-none-eabi-objdump -h "$ELF"
arm-none-eabi-nm -S --size-sort "$ELF" | tail -50
python3 firmware/snes/rp/check_elf.py "$ELF"
```

リンクマップは snes_core_probe.elf.map。ビルド生成物、SDK、ツールチェーン、自作ROMのバイナリはGit管理外。

## M8　予約込みの容量判定

**自作ROMの単体試験は合格。** 主SRAMは計画上限507,904バイトに対して506,212バイト。スタックを含む計画上限516,096バイトに対して514,404バイト（502.35 KiB）。物理容量532,480バイトに対する未配分は18,076バイト。目標の16 KiBを維持したまま追加できるのは1,692バイト。

### 領域別の収支（バイト）

| 領域 | 実配置 | 未実装部分の予約 | 合計 | 未配分 |
|---|---:|---:|---:|---:|
| 主SRAM | 447,660 | 58,552 | 506,212 | 18,076 |
| SCRATCH_X（Core 1） | 0 | 4,096 | 4,096 | 0 |
| SCRATCH_Y（Core 0） | 4,096 | 0 | 4,096 | 0 |
| 全体 | 451,756 | 62,648 | 514,404 | 18,076 |

| 主SRAMの内訳 | 実配置 | 予約 | 合計 | 計画上限 |
|---|---:|---:|---:|---:|
| コア可変データと試験入口 | 430,484 | 0 | 430,484 | 432,128 |
| 公開画像・ヘッダ・監視リング | 12,288 | 12,288 | 24,576 | 24,576 |
| RAM実行コード・定数 | 1,352 | 31,416 | 32,768 | 32,768 |
| SDK・配置の隙間・バス処理 | 3,536 | 14,848 | 18,384 | 18,432 |

- [リンカ設定](rp/CMakeLists.txt)はSDK 2.2.0の既定スクリプトをビルド先で加工する。主SRAM先頭からベクタ272、.data 1,720、.bss 431,332、SDK最小ヒープ2,048の合計435,372バイト。ヒープ上限を予約開始位置に制限した。実配置のうち画像12,288バイトをM7の.bssから公開領域へ移した。M7と同じく総実配置は447,660バイト。
- [容量検査](rp/check_layout.py)は実行時アドレスとGNU ldのマップを使う。エンジンの変数には固定プール422,656バイト、PCM出力256バイト、管理変数などを含めた。初期化を含むプールのピーク422,600バイトは再加算しない。.dataのうちRAM実行コード・定数はリンカ記号で区切り、フラッシュ側の初期値コピーは加算しない。SDK側には配置の隙間と最小ヒープも含めた。バス処理には18 KiB枠の残りから512バイト単位で14.5 KiBを予約した。実装後の枠内の余裕は見積もり上48バイト。
- 監視リングは 0x2007A000 と 0x2007B000 から各4 KiB、公開領域は 0x2007C000 から16 KiB。ヘッダの直後 0x2007D000 から 0x2007FFFF まで画像1枚。未配分はバス予約末尾の直後からリング直前まで連続する。Core 1は 0x20080000、Core 0は 0x20081000 から各4 KiB。
- [Arm実行検査](rp/check_elf.py)では両リング・公開ヘッダ・Core 1スタックを読取専用として12ステップ実行した。公開アドレスから読み戻した画像のFNV-1aは 0x87d16dc5。Core 0スタックの書込み観測は528バイト。SDK起動前後や割り込みを含む最大値、実バス処理の容量、実機速度、市販ROMの進行は未確認。次は実機統合時に両コアのスタックとバス処理の実測を優先する。

### 固定版からの再現

M7と同じツールとPython依存を用意し、リポジトリ直下で実行する。M0で取得した上流Gitオブジェクトを使用する。[再現スクリプト](tests/replay.sh)は上流作業ツリーの変更を取り込まず、固定コミットから新しい基準版と候補版を展開する。M1では同じ差分01・02の基準バイナリを複製し、記録済みのハッシュとも比較する。M2以降は候補版を各工程でビルドする。

```bash
set -eu
LOG=build/snes-core/replay.log
bash firmware/snes/tests/replay.sh >"$LOG" 2>&1
RUN=$(head -1 "$LOG")
ELF="$RUN/rp/snes_core_probe.elf"
python3 firmware/snes/rp/check_layout.py "$ELF"
python3 firmware/snes/rp/check_elf.py "$ELF"
```

固定版 359b4d1ba12aaa0519aec9fe3ce1be48c1cbd179 から差分01〜11を再適用した。M1〜M6合格、通常版・ASan版でM6cの150枚と追加3枚が一致。新規リンクしたELFも容量・Arm実行検査に合格した。既存候補版をM8設定でビルドしたものと、新しい作業コピーから作ったものは、以下のフラッシュ用バイナリ比較で全バイト一致した。SHA-256 は `e1a2f8a3a660c14aec226611246d65c0600455038889e83fa6f738cfacde1579`。デバッグ用パスを含むELF全体は比較対象外。

```bash
arm-none-eabi-objcopy -O binary "$ELF" "$RUN/rp/probe.bin"
arm-none-eabi-objcopy -O binary build/snes-core/rp/snes_core_probe.elf build/snes-core/rp/probe.bin
cmp "$RUN/rp/probe.bin" build/snes-core/rp/probe.bin
```

## 対象ROMのMac試験

[実施条件と結果](smw-mac-validation.md)。タイトルと無操作デモに到達。M8時点の停止2件を差分12で修正。通常・ASanの全描画と間引きが各7,200回完走し、間引き画像1,800枚は全描画版と一致した。基準版との画像差25回とCPU・RAMの差の原因はM9で特定した。RP用ELFは両スタック込み514,408バイト（M8比+4）、未配分18,072バイト。上記M7・M8の測定値とバイナリハッシュは修正前の記録。

## M9　対象ROMの差異の原因と是正

**合格。** 比較の詳細と判断根拠は[Mac検証記録](smw-mac-validation.md#m9基準版との差異の原因と判断)。基準版と比較項目は変えていない。

| 工程 | 対象差分とコマンド | 最初の不一致 | 根拠と判断 | 未確認事項 | 次の作業 |
|---|---|---|---|---|---|
| M9a | 03〜13の各段階、`check_m9.py` | 差分03。PC・WRAM 67、VRAM 72、PB 241、画像367 | 03〜13の状態は全行一致。差は全て03で入る | なし | 03の前後を追跡 |
| M9b | 02と13に観測処理を追加 | ステップ67、走査線140、374サイクル、`$00:806D` | 基準版だけがROMの `BEQ` を擬似命令42に書き換えて実行。1バイトを揃えると両方向で全行一致 | なし | RAM差の追跡 |
| M9c | 同上 | `$7E008A`、`$7E008D`、`$7EADBD` | メイン処理の先頭6,740回で、使用後のスタック以外の状態が全て一致。観測位置の差 | なし | 画像差の追跡 |
| M9d | 同上と、省略なしの対照 | 367の `$2126/$2127` | HDMAとウィンドウ表の書換えの競合。候補版は省略なしの実行と7,200枚一致 | 実際のSFCとの一致 | 是正の判断 |
| M9e | [差分13](patches/13-bounds.patch)、`check_smw.py`、`replay.sh` | 差分12のASan版がステップ473で範囲外を1バイト読む | 差分13で解消。画像と状態は不変 | ボタン操作後、実機、速度 | M10 |

- **差分13の内容。** `tile.c` の24か所で、画素が透明かを深度より先に調べる。`memmap.c` の2か所で、ROM容量の値をシフト量に使わない。基準版の高速化は移植しない。
- **検査の追加。** `GUARD_POISON=1` で確保領域の前後をASanの検出対象にする。`replay.sh` は差分13の適用後から使う。[描画端の単体試験](tests/check_tiles.c)は7種の描画関数、計392件で、差分12は範囲外読出しで停止し、差分13は合格。`check_smw.py` には、原因の1バイトを揃えた候補版が基準版と全項目で一致する検査を加えた。[観測処理](tests/m9_trace.h)は作業コピーだけに入れ、追加前後で状態が変わらないことも確認した。
- **回帰試験。** 固定版から差分01〜13を適用し直し、M1〜M6の各段階が合格。最終版は範囲外検出を有効にして、通常・ASanの全描画と間引き、画素試験474件、音源、セーブ境界、不正入力の拒否に合格。新しい作業コピーでも対象ROMの全構成が合格し、出力は既存候補版と一致した。
- **環境。** Mac側はM8と同じ。Pico SDK 2.2.0、Arm GNU 14.2.Rel1、Unicorn 2.1.4、pyelftools 0.32。

### 容量の再確認（バイト）

| 項目 | 差分12 | 差分13 |
|---|---:|---:|
| ホストの動的ピーク | 438,976 | 438,976 |
| 主SRAMの実配置 | 447,664 | 447,664 |
| 主SRAMの予約込み | 506,216 | 506,216 |
| 両スタック込み（上限516,096） | 514,408 | 514,408 |
| 未配分（目標16,384以上） | 18,072 | 18,072 |
| .text / .rodata（フラッシュ） | 156,900 / 88,208 | 156,884 / 88,208 |

[容量検査](rp/check_layout.py)と[Arm実行検査](rp/check_elf.py)に合格。自作ROMの12ステップで画像検査値 0x87d16dc5、プールのピーク422,600、Core 0スタックの書込み観測520バイト。既存候補版と新しい作業コピーのフラッシュ用バイナリは全バイト一致し、SHA-256は `d96211b96bdbcdcaeeaf8613b0ebf29b3f0fc9a7dd67c2e25843157d82a31f77`。

## M10　対象ROMのArm版への組み込み

**合格。** 対象ROMを入れたRP用ELFをMac上のCortex-M33（Unicorn）で7,200ステップ実行し、Mac候補版（差分13）と全ステップで一致した。ROMは元のまま読取専用で使い、上流のROM書換えによる高速化は使っていない。実機には書き込んでいない。

| 工程 | 変更とコマンド | 最初の不一致 | 結果と根拠 | 未確認事項 | 次の作業 |
|---|---|---|---|---|---|
| M10a | [ビルド設定](rp/CMakeLists.txt)の `SNES_ROM` でROMを指定。[試験入口](rp/probe.c)の自作ROM専用の判定を試験側へ移動。`check_elf.py` | なし | 自作ROM版は従来と同じ画像検査値 0x87d16dc5。ELF内のROMは両版とも元ファイルと全バイト一致 | なし | 段階実行 |
| M10b | [Mac版との比較試験](rp/check_run.py)を新設。12、100、400、1,800、7,200ステップ、間引き4 | なし | 全項目と画像1,800枚が一致 | 操作後の進行 | 全描画 |
| M10c | 同じ試験を間引きなしで実行 | なし | 全項目と画像7,200枚が一致。M9で基準版と差が出た25枚を含む | 同上 | 容量 |
| M10d | [容量検査](rp/check_layout.py)、`probe_result` の拡張 | なし | 下表のとおり予算内。スタックの書込み観測は最大624バイト（予約4,096） | 割り込みとSDK起動を含むスタック | 回帰試験 |
| M10e | `replay.sh`、`check_smw.py`、`check_m9.py` | なし | 新しい作業コピーでM1〜M9の検査に合格。両ELFのバイナリも全バイト一致 | 実機、実時間の速度 | M11 |

- **比較する項目。** 各ステップの末尾で、CPUとSPC700の位置、WRAM・VRAM・セーブ・音声RAM・DSPレジスタ・パレット・OAMのCRC、APU入出力ポート、描画の有無、ミキサーの出力波形、公開画像の全バイトを比べる。画像は描画しないステップでも比べる。差があれば最初のステップと項目を表示して止まる。
- **Unicornの範囲。** `main` と、その前に動く初期化関数を実行する。SDKの起動処理、割り込み、フラッシュの待ち時間、両コアの競合は再現しない。速度はM11で測る。
- **検出力。** ELF、途中の状態、実行回数などを1つずつ変えた11通りを、すべて検出した。上流と同じ1バイトを書き換えたELFは、最初のROM照合で止まる。照合を外して実行すると、M9の記録と同じステップ67で、PCがMac版 `B930`、Arm版 `B8D8` に分かれる。
- **検出できないもの。** 無入力のデモで使われない処理の誤りは見つからない。レビューで命令を無作為に壊した153通りのうち44通りは、480ステップの実行でも一致した。このうち33通りはSRAMに差がなく、差が残った11通りのうち5通りは音声だった。音声波形、パレット、OAMの比較はこの結果を受けて追加した。

### 容量（バイト）

自作ROM版と対象ROM版でSRAMの使用量は同じ。

| 項目 | M9 | M10 | 目標 |
|---|---:|---:|---:|
| 主SRAMの実配置 | 447,664 | 447,704 | ― |
| 主SRAMの予約込み | 506,216 | 506,256 | 507,904以下 |
| 両スタック込み | 514,408 | 514,448 | 516,096以下 |
| 未配分 | 18,072 | 18,032 | 16,384以上 |
| プールのピーク（上限422,656） | 422,600 | 422,600 | ― |
| フラッシュ（自作ROM版 / 対象ROM版） | 246,868 / ― | 247,020 / 705,772 | ― |

増えた40バイトは `probe_result` の追加項目。PSRAMを使う処理はない。検査はシンボル名と、実行した範囲で内蔵SRAMとフラッシュ以外に触れないことによる。

フラッシュ用バイナリのSHA-256は、自作ROM版が `e1ebf1c107ebab826e2f0dbfb72b444e8f7e92993b8c919e06fa1c270140b210`、対象ROM版が `2e7da7be7879c5259da46a9775315296ee66605f96ce23d9d2aff3a96403b9e1`。

### フラッシュ上のROM配置

対象ROMは `0x1002bc60`〜`0x100abc5f`（524,288バイト、4バイト境界）。リンクで決まるため、コードを変えると動く。`check_layout.py` が毎回表示する。

GBAカートリッジ機能と統合するときは、[現在のファームウェア](../main.c)の配置と重なる点に注意する。

| 現在の用途 | フラッシュ内の位置 |
|---|---|
| ログ | `0x1000` から |
| 内蔵の試験用GBA ROM（256 KiB） | `0x41000` から |
| 8 MiBを超えるGBA ROM | `0x100000` から |
| 大容量ROMの記述子 | `0x1ff000` |
| GBA ROMスロット | `0x200000` から |
| 末尾の記録 | `0xfff000` |

単体の対象ROM版は `0x100000` の手前で収まる。現在のファームウェア595,624バイトと単純に足すと約1.30 MBで、この境界を越える。統合時は内蔵の試験用ROMを外すか、SFCのROMに固定の領域を割り当てる。どちらにするかは未決定。

### M11での観測

`probe_result`（このビルドでは `0x2006996c`）は実行中いつでも読める32ビット値の並び。pool_peak以外の値が各ステップの実際の状態と一致することを、`check_run.py` で確認している。pool_peakは終了時に表示する。

| オフセット | 項目 | 内容 |
|---|---|---|
| 0x00 | status | 1 実行中、2 完了、10以上はエラーコード。90はコアの異常終了、91はHardFault |
| 0x04 | step | 最後に完了したステップ。mixedが0なら、まだ1ステップも完了していない |
| 0x08、0x0c、0x10 | image_step、images、checksum | 最後に完成した画像のステップ、枚数、FNV-1a。実行中のステップの画像の場合がある |
| 0x14、0x18、0x1c | mixed、pool_peak、counter | 累積ミキシング数、プールのピーク、WRAMの0x10番地 |
| 0x20 | magic | 0x53464331。これ以外なら `main` に達していない |
| 0x24 | phase | 1〜8は初期化の段階、9 実行中、10 解放済み |
| 0x28、0x2c | cpu_pc、apu_pc | CPU（PBを含む）とSPC700の位置 |
| 0x30、0x34 | apu_in、apu_out | APUの入出力ポート各4バイト |
| 0x38〜0x44 | fault_pc、fault_lr、fault_cfsr、fault_address | status 91のときだけ有効 |

段階とエラーコードの一覧は [probe.c](rp/probe.c) にある。HardFaultの記録は、例外の発生を模した呼出しで確認した。実際の例外からの記録と、実機で値を読む方法（このELFはUSBを使わない）はM11で確かめる。

### レビューと是正

変更を3つの観点で独立に点検し、出た13件を別の担当が再現した。是正後のコードと文書も点検し直し、6件を直した。どれも比較結果や容量を覆すものではなかった。

| 指摘 | 対応 |
|---|---|
| HardFaultが起きても `probe_result` は実行中のまま | 原因と番地を記録するハンドラを追加。コードは既存の90（コアの異常終了）と分けて91にし、両方を `check_elf.py` で検査 |
| 描画しないステップの画像の破損、指定を超えた実行、音声波形の誤りを見逃す | 比較試験に追加 |
| ELFに書かれたステップ数と間引き率を確認していない | 表示し、間引き4を必須にした |
| `main` より前のPSRAMアクセスを見逃す | 初期化関数もUnicornで実行 |
| 統合時に既存のフラッシュ配置と重なる | 上記に記録。M10では配置を変えない |
| ROMや生成物がGitに入る経路が残る | ROMとビルド先を、それぞれを管理するリポジトリに照会。`.gitignore` に `*.sfc`、`*.smc`、`__pycache__/` を追加 |
| 512バイトの外部ヘッダ付きROMが実行時まで拒否されない、ROMパスの誤りに最後まで気づかない | ビルド設定時と `replay.sh` の開始時に停止 |
| `probe_result` の説明の誤り | 修正 |

### 再現手順

ツールとPython依存はM8と同じ。`PYTHONPATH` に unicorn と pyelftools を含める。[再現スクリプト](tests/replay.sh)はROMの指定を省くと自作ROM版だけを作る。どちらの場合も、容量検査、Arm実行検査、短い比較まで行う。

```bash
set -eu
ROM="$PWD/../snes-dumper-mega2560pro/output/sfc/super-mario-world.sfc"
LOG=build/snes-core/replay.log
bash firmware/snes/tests/replay.sh "$ROM" >"$LOG" 2>&1     # 約3分
export SNES_WORK=$(head -1 "$LOG")
ELF="$SNES_WORK/rp-game/snes_core_probe.elf"
for steps in 12 100 400 1800 7200; do
    python3 -B firmware/snes/rp/check_run.py "$ELF" "$ROM" $steps 4   # 間引き。7,200で約3分
    python3 -B firmware/snes/rp/check_run.py "$ELF" "$ROM" $steps 1   # 全描画。7,200で約5分
done
python3 -B firmware/snes/tests/check_smw.py "$ROM"
# 上流のGit履歴が必要なので、M0で取得した側を指定する
SNES_WORK="$PWD/build/snes-core" python3 -B firmware/snes/tests/check_m9.py "$ROM"
```

既存の候補版から対象ROM版だけを作る場合は、M7のCMakeの行に `-DSNES_ROM="$ROM"` を加え、ビルド先を `build/snes-core/rp-game` にする。

## M11　WeAct RP2350B単体試験

[実行手順・測定結果](m11-board.md)。自作ROMの12ステップと対象ROMの7,200ステップが合格。対象ROMで画像1,800枚のハッシュ、最終画像全バイト、CPU・APUの集約値がMac候補版と一致。150 MHzで36.527ステップ/秒、画像生成9.132枚/秒。GBAへの転送・表示は未実施。

## M12　RP2350Bの処理時間測定

[M12　RP2350Bの処理時間測定](m12-profile.md)。3条件で各7,200ステップを完走。4回に1回の描画で計測込み8.782枚/秒。

## M13　映像転送窓の単体試験

[M13　映像転送窓の単体試験](link/README.md)。送信処理4,098枚とPIO1の16,384開始位置を模擬検証。

## M14　GBA受信プログラムの単体試験

[M14　GBA受信プログラムの単体試験](receiver/README.md)。テスト画像で模擬DMA計320行、正常な3枚の表示ページ切替を確認。

## M15　SFCコアとカートリッジ機能の統合

[M15　SFCコアとカートリッジ機能の統合](m15-cart.md)。Mac上で対象ROMの7,200ステップ、画像1,800枚が一致。模擬転送とGBA受信も合格。

## M16　WeAct統合版の単体試験

[M16　WeAct統合版の単体試験](m16-board.md)。実機で7,200ステップ完走。画像1,800枚のハッシュが一致し、模擬通知5,400件を処理。

## M17　初代DSのGBAモードでの表示

[出力保持版の実機記録](m17-ds.md)。タイトル・デモの進行、乱れ・色化けなし、体感速度は許容範囲。粗さとコマ送り感は改善課題。GBA本体・GBA SPでは未検証。

## M18　初代DSでの連続動作（簡易試験）

**合格。** 製作者の報告で、[M17の出力保持版](m17-ds.md)を使った初代DSのGBAモードで、1回目・2回目・3回目とも各600秒を問題なく完走した。合計1,800秒（30分）。試験中にWeActの書き換えは行っていない。

目視による連続動作の確認。冷起動の成功率、内部の転送エラー件数、実表示fpsは個別に計測していない。M19の改善版は別途実機で評価する。

## M19a〜M19f　画質と処理速度の改善候補

[実装、比較条件、再現手順](m19-performance.md)。120×80・3ステップごとの描画で7,200ステップ、2,400枚がMac基準版と一致。未配分SRAMは17,988バイトを維持。M17の成功版を再現可能。Mac上で実表示速度は測定していない。

## M19g　初代DSのGBAモードでの比較結果

[3構成の試験結果](m19-performance.md#m19g初代dsでの比較)。96×64・描画間隔4で体感速度が向上し、コマ送り感が解消した。balanced版は120×80で正常起動。画質が改善し、滑らかさも維持。乱れ・色化けなし。wide版は同じ解像度で描画間隔3。正常に起動し、さらに滑らかに動いた。体感上の速度低下、乱れ、色化けなし。

[wide版の長時間安定性試験](wide-stability.md)は3回とも600秒間、異常なし。

## M20　性能計測

[M20a〜M20eの実装・Mac検証](m20-metrics.md)を完了。計測なしの再ビルドはM19 wide版と全バイト一致。計測版は表示fpsとゲーム進行速度を独立して算出し、受信エラー・再試行・ACK再送を表示する。M20fでは初代DSのタイトル画面内の自動デモで10〜12 fps、31〜40ステップ/秒（約52〜67%速）を観測。E・R・Aはすべて0。初回のS0304は原因未特定のため集計範囲から除外した。

## M21　起動計測の修正と処理時間

[M21a〜M21g](m21-profile.md)で初回ACK後の画像を計測起点とし、Mac上で5構成を照合した。WeAct単体の6条件は各7,200ステップ。間隔3の詳細計測なしは35.55ステップ/秒、画像生成11.85枚/秒。試験後はM20f計測版に復帰。M21の起動計測修正は実機の搭載版には含まない。

## M22　描画とCPU処理の高速化

[7条件の比較](m22-performance.md)。8行化、出力に使うタイル行の選択、CPUと内部ミキサーのコンパイル設定を組み合わせ、150 MHzのまま単体で44.87ステップ/秒、画像生成14.96枚/秒。M21の対照版から約26.2%向上した。初代DSの動画でF12〜15、S37〜46、E・R・Aは0。初回S44。

## M23　ボタン入力

[設計・操作表・Mac検証](m23-input.md)。入力付き7,200ステップ、2,400画像と内部音声が一致。入力OFFはM22構成12と同一。ON版は初代DSで各操作を確認。動画観測でF12〜18、S35〜67。M23で開発を一旦終了した。
