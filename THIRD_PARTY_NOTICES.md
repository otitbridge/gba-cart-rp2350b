# 第三者の設計・依存コード

## KiCadのカートリッジ外形とエッジコネクタ

本プロジェクトのAGB-002挿入部とJ1フットプリントは、djeddittの `kicad-gamepaks` を基にしています。アダプタ用に外形の上側を延長し、ネット名と部品配置を変更しました。派生した設計データは `hardware/` にあります。[元テンプレート（使用リビジョン）](https://github.com/djedditt/kicad-gamepaks/tree/ba995b446bdf1a3b268e6c797d920f84a87509d3)・[CC BY 4.0](https://creativecommons.org/licenses/by/4.0/)・[設計の出典](hardware/README.md#外形と端子の出典)

## ビルド時の依存コード

ファームウェアはRaspberry Pi Pico SDK 2.2.0と、そのビルドで使用するTinyUSBに依存します。依存コードのライセンス本文はそれぞれのソースに付属します。完成バイナリを別途配布する場合は、そのビルドで実際に組み込んだ依存コードの著作権・許諾・免責表示を確認して同梱します。[Pico SDK 2.2.0](https://github.com/raspberrypi/pico-sdk/blob/2.2.0/LICENSE.TXT)・[TinyUSB](https://github.com/hathach/tinyusb/blob/master/LICENSE)

## SFCエミュレーション試作（M23）

[検証に使用したpico-snesPlus](https://github.com/PicoPlus-devel/pico-snesPlus/tree/359b4d1ba12aaa0519aec9fe3ce1be48c1cbd179) のSnes9x派生コードに対する変更を [パッチ](firmware/snes/patches/) として収録しています。上流由来の部分には各ファイルの著作権表示と利用条件が適用されます。[上流のLICENSE](https://github.com/PicoPlus-devel/pico-snesPlus/blob/359b4d1ba12aaa0519aec9fe3ce1be48c1cbd179/LICENSE)・[snes9xのLICENSE](https://github.com/PicoPlus-devel/pico-snesPlus/blob/359b4d1ba12aaa0519aec9fe3ce1be48c1cbd179/snes9x/LICENSE)

対象ゲームのROM、起動ロゴデータ、これらを組み込んだファームウェアは同梱していません。
