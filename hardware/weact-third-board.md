# WeAct 3枚目で温度・湿度・気圧を表示する

初代DSのSlot-2でGBAモードを起動し、BME280の測定値が約1秒ごとに更新されることを実機で確認した。画面左上は **[GBA-CART-RP2350] BME280**。DSのメニューで使われるROMタイトルは `WEACTBME280`。

## 配線

USBとDSを外して作業する。WeAct RP2350Bの部品面を手前にしてUSB-Cを上に向けると、H1は左側。USB側を1段目として数える。

| BME280 | WeAct | 位置 |
|---|---|---|
| SDA | GP16 | H1-22、上から11段目の内側 |
| SCL | GP17 | H1-23、上から12段目の外側 |
| VCC | 3V3 | H4の3V3 |
| GND | GND | H4のGND |

I²C0を100 kHzで使用する。ドライバはアドレス `0x76`、`0x77` の順に調べ、IDが `0x60` のセンサーを選ぶ。3枚目では `0x76` で応答した。[給電回路と組み立て](README.md)・[センサードライバ](../firmware/bme280.c)

## ビルドと書き込み

[ビルド環境](../firmware/README.md#ビルド)を用意し、リポジトリ直下で実行する。GBA_BOOT_LOGO_FILEには、利用権限のある156バイトの起動ヘッダデータのパスを指定する。実機試験時はPico SDK 2.2.0、カートリッジ側は300 MHz（定格外）で動作させた。

```sh
export GBA_BOOT_LOGO_FILE=/path/to/gba-boot-logo.bin
cmake -S firmware -B build/bme280/cart -G Ninja -DCMAKE_BUILD_TYPE=Release -DBME280_CART=ON
cmake --build build/bme280/cart --target gba_cart_test bme280_usb
```

1. DSからカートリッジを外し、SW1をUSB側にする。対象のWeActだけをBOOTボタンを押しながらMacに接続し、接続後にボタンを離す。
2. UF2を書き込むとログ領域も初期化される。必要な場合は先に未使用のファイル名でフラッシュを保存する。

   ```sh
   picotool save -a -v build/bme280/backup-before-weather.bin
   ```

3. 次のコマンドで書き込み、照合結果が `OK` になることを確認する。

   ```sh
   picotool load -v -x build/bme280/cart/gba_cart_test.uf2
   ```

4. USBを抜いてSW1をGBA側に切り替え、電源を切った初代DSのSlot-2に挿してGBAモードを起動する。

このUF2は表示用ROMを内蔵し、常にそれを起動する。通常のROMスロット選択に戻す場合は、別のビルド先で `BME280_CART=OFF` として作った通常版のUF2を書き込む。

## 画面の見方

| 表示 | 意味 |
|---|---|
| TEMP / RH / PRESS | 温度（℃）、相対湿度（%）、現地気圧（hPa） |
| LIVE | 測定中。新しい値を受け取るごとに右端の点が明滅する |
| WAIT | 初回受信待ち、または約3秒間更新がない状態 |
| I2C ERR | センサーの識別、補正値の読み込み、測定のいずれかに失敗。配線と電源を確認する |

WeActは測定値を[共通のデータ形式](../firmware/weather.h)でROM先頭から `0x3F000` の位置に公開する。[GBA側](../firmware/homebrew/weather/main.c)は連番とチェックサムを確認してから表示を切り替える。待機中とエラー時は数値を隠す。

## USB単体試験と実測ログ

USBだけでセンサーを調べるときは、BOOTSELモードで次のコマンドを実行する。RAM実行のため、電源を入れ直すとフラッシュ上のファームに戻る。シリアルモニタでWeActのUSBポートを開くと、約1秒ごとに測定値が出る。

```sh
picotool load -v -x build/bme280/cart/bme280_usb.elf
```

- [初回のUSB測定](../output/weact-3-bme280-usb.txt)ではSDAとSCLが逆だったため、一時的にソフトウェアI²Cを使った。
- [配線修正後のI²C0測定](../output/weact-3-bme280-i2c0.txt)では11回連続で受信した。最後の値は26.77 ℃、35.79 %、1007.79 hPa。
- [DS表示用ファームのUSB試験](../output/weact-3-bme280-ds-usb.txt)では測定データ領域を含むバス自己試験が合格した。`centiC`、`centiRH` は100で、`deciHpa` は10で割ると画面の単位になる。DSの画面更新は別途実機で確認した。
