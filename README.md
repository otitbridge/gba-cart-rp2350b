# GBAカートリッジアダプタ（WeAct RP2350B）

WeAct RP2350B Core Boardと数個の外部部品を使い、自作GBA ROMを実機で起動する試作です。

初代DSのSlot-2で、増設フラッシュ（U7）に16 MiB、オンボードフラッシュ（U6）に14 MiBを分割配置した**30 MiBの自作試験ROM**が28周を完了し、全7項目で累積エラーは0件でした。[専用ファームと書き込み手順・実機結果](hardware/weact-second-board.md#30-mib自作試験romの分割配置)

U7単体に格納した**16 MiBの試験ROM**が15周を完了し、全7項目で累積エラーは0件でした。オンボードフラッシュでも約15 MiBの試験ROMと自作ゲームのSUNSET GLIDE（約14.5 MiB）の動作を確認済みです。GBA・GBA SPでの検証は今後の項目です。[ファームウェアと測定記録](firmware/README.md)・[残りの検証と機能追加](remaining-work.md)

## SFCエミュレーション試作（M23・M24）

現行基板とWeAct RP2350B（150 MHz、PSRAMなし）で手元のスーパーマリオワールドのROMを実行し、初代DSのGBAモードでステージに入って操作できることを確認しました。表示は120×80、音声出力なし、セーブは揮発性です。GBA本体とGBA SPは未検証です。

[300 MHzの追加実験（M24）](firmware/snes/m24-clock.md)では、初代DSのステージ内で18〜19 fps、毎秒53〜57ステップを観測しました。長時間安定性試験では600秒の試験を3回とも問題なく完走しました。300 MHzは定格外の実験設定で、既定は150 MHzです。

[M23の実機結果・操作表・ビルド手順](firmware/snes/m23-input.md) · [M0〜M24の実施記録](firmware/snes/progress.md) · [将来の検討候補](firmware/snes/roadmap.md)

対象のSFC ROMと、それを含むファームウェアは同梱していません。

2枚目のWeActでは、RP2350Bが島・帆船・水面の影をリアルタイムに描画し、初代DSで**240×160・実表示約60 fps**を確認しました。帆船一周の試験で転送エラー・未表示フレームは0件でした。[実機試験記録](hardware/weact-second-board.md)

- [基板・組み立て・給電の実装ガイド](hardware/README.md)
- [WeAct 2枚目の実機試験記録（U7の16 MiB試験ROM・水面・リアルタイム3D）](hardware/weact-second-board.md)
- [ファームウェアのビルドとROMの書き込み](firmware/README.md#ビルド)
- [ライセンスと適用範囲](LICENSE.md)
- [第三者の設計・依存コードの出典](THIRD_PARTY_NOTICES.md)

ビルドには、利用権限のあるGBA起動ヘッダ用データ（156バイト）を別途用意します。[ビルド時の指定方法](firmware/README.md#ビルド)
