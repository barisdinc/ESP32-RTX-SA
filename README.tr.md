# ESP32-RTX-SA: Bağımsız (Stand-Alone) 13 cm Çok Modlu Telsiz

[English](README.md) | **Türkçe**

Bir ESP32-S3 geliştirme kartı, küçük bir OLED ekran, bir döner enkoder, birkaç buton ve bir mikrofonla 13 cm bandı
(2320–2450 MHz) için bir alıcı-verici kurulabiliyor. Bilgisayara ihtiyaç duymaz: flash'tan açılır ve almaya başlar.
PTT basılı tutulduğunda **USB, LSB, AM veya FM** ses gönderir ya da **CW** anahtarlar; paneldeki **SEND CQ** bir CW çağrısı gönderir. Frekans, mod ve CW hızı ön
panelden ayarlanır; ayarlar reset sonrasında da korunur. PTT bırakıldığında aynı imaj seçili modda alır ve sesi GPIO 18'den PWM olarak verir
(USB modunda havada denendi, bkz. Ölçümler).

> **Bu proje Jochen Hammes'in ([@jochenhammes](https://github.com/jochenhammes)) araştırmasına dayanmaktadır.**
> ESP32-S3'ün kendi Wi-Fi radyosunu vericiye çevirmenin yolunu
> **[esp32-sdr-trx](https://github.com/jochenhammes/esp32-sdr-trx)** projesinde o buldu ve ölçtü. Yöntem, çipin PHY test tonunu
> saniyede 40 000 kez frekans ve seviye olarak yönlendirir (polar modülasyon). Kazanç eğrisini de o ölçtü; SSB modülatörünü ve
> termal kayma modelini de o yazdı. Hepsini 0BSD lisansıyla yayımladı. esp32-sdr-trx de radyonun başlatılmasını ve LO ayarını çözen
> **h0m3us3r'ın [eSpDR](https://github.com/h0m3us3r/eSpDR)** projesinin üzerine kurulu.
> ESP32-RTX-SA bu çalışmayı bağımsız bir telsiz olarak paketler. Bu projenin kendi katkıları şunlar:
> - ön panel, ekran ve ayarların saklanması
> - CQ çağrısı ve PTT
> - LSB, AM ve FM modları ile CW anahtarı.
>
> Hangi dosyanın nereden geldiği [NOTICE](NOTICE) dosyasında yazılı.

## yATOLYE QO-100 çalışmalarının bir parçası

ESP32-RTX-SA, **yATOLYE** grubunun uzun zamandır yürüttüğü QO-100 (Es'hail-2) çalışmalarına bir ektir. Uyduya kolay erişim için
geliştirilen projelerin yenisidir:

- [QO-100_UpConverter](https://github.com/barisdinc/QO-100_UpConverter): HF / VHF telsizler için up-converter
- [N3B](https://github.com/barisdinc/N3B_SDR_Transceiver_HW) ([firmware](https://github.com/barisdinc/N3B_SDR_Transceiver_FW)): QO-100 için açık kaynak SDR telsiz
- [ESP32-DATV-SA](https://github.com/barisdinc/ESP32-DATV-SA): ESP32-C3 üzerinde bağımsız DVB-S2 (DATV) verici

Yaklaşım aynıdır: ucuz, kolay bulunan ve PC'siz kendi başına çalışan bir kart. Varsayılan frekans olan 2400.277 MHz, QO-100 dar bant
transponderinin uplink aralığındadır (2400.050–2400.300 MHz). Uyduya ulaşmak için kartın mikrowatt seviyesindeki çıkışının yine de bir
amplifikatör ve çanak antenle güçlendirilmesi gerekir (aşağıdaki notlara bakın).

> [!IMPORTANT]
> **Yayın yapmak için amatör telsiz lisansı gerekir.** Lisans frekansı, modu ve çağrı işaretinizi kapsamalıdır. Yayına çıkmadan önce
> `firmware/src/main.c` içindeki `CW_MESSAGE`'ı kendi çağrı işaretinizle değiştirin; `TANET-777` bu depodaki örnektir.
>
> **Alıcı bir Wi-Fi ön ucudur.** Yakındaki güçlü sinyalleri iyi duyar, ama hassasiyeti Wi-Fi düzeyindedir, bir PlutoSDR'ınkinin çok
> altındadır (esp32-sdr-trx'in alıcı kılavuzu).
>
> **Çıkış gücü çok düşüktür:** esp32-sdr-trx'in ölçümlerine göre modülün PCB anteninden birkaç mikrowatt. Bunu kısa mesafeli bir
> beacon ya da test kaynağı olarak düşünün, ya da arkasına filtreli bir amplifikatör koyun.

<p align="center">
  <img src="docs/images/esp32-s3-devkitc.svg" alt="Kullanılan pinlerle ESP32-S3-DevKitC-1" height="420">
  &nbsp;&nbsp;
  <img src="docs/images/oled-module.svg" alt="ESP32-RTX-SA ekranını gösteren SH1106 / SSD1306 OLED modül" height="260">
</p>
<p align="center"><img src="docs/images/modules.svg" alt="EC11 enkoder, MAX9814 mikrofon modülü, K1 K2 K3 ve PTT butonları"></p>
<p align="center"><sub>Fotoğraf değil, çizimdir: ESP32-S3-DevKitC-1, 1.3" SH1106 / 0.96" SSD1306 OLED modül, EC11 enkoder,
MAX9814 mikrofon modülü, butonlar.</sub></p>

## Özellikler

| | |
|---|---|
| Bant | 2320.000–2450.000 MHz, 10 Hz adım: 13 cm bandının (2300–2450 MHz) vericinin ulaşabildiği kısmı |
| Modlar | CW (panelden CQ çağrısı, ayrıca PTT ile düz anahtar), USB, LSB, AM, FM (dar, ±2.5 kHz) |
| Güç | her zaman çipin tam seviyesi; gücü bir zayıflatıcı ya da amfi ayarlar (bkz. Bilinen sınırlamalar) |
| CW | 5–40 WPM, 5 ms yükselme/düşme; mesaj derleme sırasında belirlenir |
| Ekran | 128×64 OLED, **SH1106 (1.3") veya SSD1306 (0.96")**, derlemede seçilir (`OLED_SH1106`); I2C adresi 0x3C veya 0x3D otomatik bulunur |
| Kontroller | butonlu EC11 enkoder, K1 K2 K3, PTT; kullanım [ESP32-DATV-SA](https://github.com/barisdinc/ESP32-DATV-SA) ile aynı |
| Ayarlar | frekans, mod, WPM, QO-100 modu ve ofsetleri flash'ta saklanır |
| QO-100 ayarı | ekranda downlink görünür (frekans + 8089.5 MHz); ±999.99 kHz RX ve TX ofsetleri; PTT 200 ms taşıyıcı gönderir, 800 ms dinler, tekrar eder |
| Frekans kararlılığı | esp32-sdr-trx'in termal kayma düzeltmesi (çip üstü sıcaklık sensörü ve kristal modeli); kristal hatası derleme sırasında girilir |
| Alıcı | USB, LSB, CW, AM, FM (havada yalnızca USB denendi); 250 ksps IQ, LO frekansın 50 kHz altında, AGC, GPIO 18'den PWM ses |
| Bilgisayar | gerekmez. İmaj flash'tan açılır; USB sadece imajı yazmak için kullanılır |

## Blok diyagram

![Blok diyagram](docs/images/block-diagram.svg)

Firmware, işletim sistemi olmadan çekirdek 0 üzerinde her 25 µs'de (40 kHz) bir dönen tek bir döngü olarak çalışır. Her turda:
- enkoder ve butonlar okunur, ekrana birkaç I2C biti gönderilir;
- her beşinci turda (8 kHz) bant geçiren filtreden (300–2700 Hz) ve AGC'den geçen bir mikrofon örneği alınır;
- taşıyıcının bir sonraki güncellemesi hesaplanır: bir kazanç kodu ve RF PLL'in sigma-delta kelimesinin düşük baytına yazılan bir
  frekans kayması.

SSB'de bu polar modülasyon 31 katsayılı Hilbert dönüştürücüsünün analitik sinyalini kullanır. AM sadece seviyeyi, FM sadece
frekansı değiştirir; CW taşıyıcıyı rampalarla açıp kapatır. Ölçüm yapılan derlemede bir tur, ekran dahil, 25 µs'lik bütçenin en çok
21 µs'sini kullandı.

## Malzemeler

| Parça | Not |
|---|---|
| ESP32-S3 geliştirme kartı | ESP32-S3-DevKitC-1 veya uyumlu, WROOM-1 modüllü (PCB anten) ya da WROOM-1U (u.FL) |
| OLED 128×64, I2C | 1.3" **SH1106** veya 0.96" **SSD1306**, 4 pinli (GND VCC SCL SDA); modüllerin kendi pull-up dirençleri var |
| Döner enkoder | EC11 veya KY-040 modülü (CLK DT SW); tık başına 4 geçiş (farklıysa `panel.c` içinde `ENC_TRANSITIONS`) |
| 4 buton | K1, K2, K3, PTT; hepsi GND'ye |
| Mikrofon modülü | **MAX9814** (AGC'li) veya MAX4466, 3.3 V ile; çıplak bir elektret ADC için çok zayıf kalır |

## Bağlantılar

![Bağlantı şeması](docs/images/wiring.svg)

| ESP32-S3 GPIO | Bağlantı | |
|---|---|---|
| 3V3 / GND | OLED, enkoder ve mikrofonun VCC / GND'si | her butonun diğer ucu GND'ye |
| **8** | OLED **SDA** | yazılımla (bit-bang) I2C |
| **9** | OLED **SCL** | |
| **5** | enkoder **CLK** (A) | ters dönüyorsa 5 ile 6'yı değiştirin |
| **6** | enkoder **DT** (B) | |
| **7** | enkoder **SW** (basma) | = K3 |
| **15** | **K1** | sonraki alan / imleç sağa |
| **16** | **K2** | önceki alan / imleç sola; basılı tutunca: iptal |
| **17** | **K3** | düzenle / onayla (kaydeder) |
| **4** | **PTT** | basılı tutulduğu sürece yayın |
| **1** | mikrofon **OUT** | ADC1 kanal 0, 0–3.1 V |
| **18** | ses **çıkışı** | PWM, 78 kHz taşıyıcı: bir RC alçak geçiren (örneğin 1 kΩ + 100 nF) ve küçük bir yükselteçle hoparlöre veya kulaklığa |

Bütün girişlerde dahili pull-up açıktır ve hepsi low'da aktiftir. GPIO 0, 3, 45, 46 (strapping), 19, 20 (USB) ve 26–37 (flash,
PSRAM) kullanılmaz. Pinler `firmware/src/panel.h` ve `main.c` içinde `#define` olarak tanımlı.

## Kullanım

![Ekranlar](docs/images/screens.svg)

Açılışta telsiz PTT'ye basılana kadar alır (**RX**). **SEND CQ** kayıtlı hızda `CQ CQ CQ DE TANET-777 TANET-777 KN` gönderir;
sağ üstte **CQ** yazar. PTT çağrıyı keser.

| | Gezinme (alanın altı çizili) | Düzenleme (alan ters renkli) |
|---|---|---|
| Enkoder | sonraki / önceki alanı seçer | değeri değiştirir |
| K1 | sonraki alan | frekans: imleç bir hane sağa (daha küçük adım) |
| K2 | önceki alan | frekans: imleç bir hane sola; diğer alanlarda: iptal |
| K2 0.8 s basılı | – | iptal, eski değere döner |
| K3 veya enkoder basma | alanı düzenlemeye açar; **SEND CQ** üzerinde: CW çağrısını gönderir | onaylar; ayarlar flash'a yazılır |

- **Frekans.** İmleç 10 MHz, 1 MHz, 100 kHz, 10 kHz, 1 kHz, 100 Hz ve 10 Hz haneleri arasında gezer. Enkoder çevrildikçe telsiz
  hemen yeni frekansa geçer; iptal edilirse eski frekansa döner.
- **Mod.** CW → USB → LSB → AM → FM. CW'de PTT düz taşıyıcıyı anahtarlar (düz anahtar gibi).
- **WPM.** 5–40.
- **SEND CQ.** CW mesajını tekrar gönderir.
- **QO OFF / QO-100.** QO-100 ayar modu, aşağıya bakın.
- **RX, TX** (yalnızca QO-100'de). kHz cinsinden alma ve gönderme ofsetleri. K1 ve K2 imleci 100 kHz ile 10 Hz haneleri arasında
  gezdirir.

### QO-100 ayar modu

Uydudan dönen kendi sinyalinizi duymak için downlink'in (10489.5–10490 MHz) karta 2.4 GHz'de ulaşması gerekir; örneğin yerel
osilatörü 8089.5 MHz'e değiştirilmiş bir LNB ile. **QO-100** seçiliyken:

- Ekrandaki frekans downlink'tir: ayarlı frekans artı 8089.5 MHz (2400.277 MHz için `10489.777.00`).
- Kart, ayarlı frekans artı **TX** ofsetinde gönderir, ayarlı frekans artı **RX** ofsetinde alır. RX ofseti LNB osilatörünün
  hatasını, TX ofseti kartın kristal hatasını karşılar.
- PTT basılı tutulduğunda 200 ms düz taşıyıcı gönderir (her modda), sonra 800 ms dinler ve tekrarlar. Her gönderimin dönüşü,
  başlangıcından yaklaşık 250 ms sonra, dinleme süresinin içinde gelir. PTT bırakılınca kart her zamanki gibi alır.

Süreler `firmware/src/main.c` içindeki `QO_SEND_TICKS` ve `QO_LISTEN_TICKS`'tir.

## Olası QO-100 çalışma düzeni

Henüz kurulmadı, denenmedi: bu kartın etrafında tamamen portatif bir QO-100 istasyonu fikri.

**QO-100** (Es'hail-2), Kasım 2018'de fırlatılan, 25.9° Doğu'daki yer sabit bir uydudur. Yer sabit yörüngedeki ilk amatör
telsiz transponderlerini taşır; bunlar AMSAT-DL ile birlikte işletilir. Türkiye dahil Avrupa, Afrika, Orta Doğu ile Asya ve
Güney Amerika'nın bir kısmını kapsar. Dar bant transponderi 2400.050–2400.300 MHz'de alır ve 8089.5 MHz yukarıda,
10489.550–10489.800 MHz'de gönderir. Uydu gökyüzünde hareket etmez, bu yüzden sabit çanaklar yeterlidir ve bir istasyon kendi
sinyalinin yaklaşık çeyrek saniye sonra geri geldiğini duyabilir.

![Olası portatif QO-100 istasyonu](docs/images/qo100-station.svg)

**Alıcı**
- **Anten:** bir çanak.
- **LNB, modifiye.** Standart bir LNB, 9750 MHz yerel osilatörünü 25 MHz kristalini 390 ile çarparak elde eder. Kristal yerine
  (10489.5 − 2400) / 390 ≈ **20.742 MHz**'lik bir referans konursa (bir kristal ya da onun yerine beslenen bir TCXO /
  sentezleyici), osilatör 8089.5 MHz'e kayar. Downlink LNB'den 2400.0–2400.5 MHz'de, 13 cm bandının içinde çıkar; kart onu
  QO-100 ayar modunda alır. LNB'nin koaks üzerinden DC beslemesi ve kartın önünde bir DC blok yine gerekir.
- **ESP32'ye doğrudan giriş.** LNB, PCB anteni yerine modülün RF hattını besler (WROOM-1U: u.FL konnektörü). Modülün kapağı
  kaldırılarak RX ve TX yolları bile ayrılabilir.
- Ses çıkışında (GPIO 18) **mini amfi ve hoparlör**.

**Verici**
- **Anten:** çanak besleyicisi olarak bir helis.
- Kartın arkasında **SKY** (Skyworks) PA modülü; son kat olarak bir **EDUP** Wi-Fi booster eklenebilir. Wi-Fi booster'lar kısa
  paketler için yapılmıştır: sürekli SSB / CW çalışmada ısınmalarını kontrol edin ve son katın arkasına bir 2.4 GHz bant geçiren
  filtre koyun.
- Bu depodaki gibi **ESP32** kartı, **SH1106** OLED modülü ve **mikrofon**.
- **Pil:** her şey PC olmadan tek bir pille çalışır; tüm istasyon taşınabilir.

## Derleme ve yükleme

[ESP-IDF v5.5](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/get-started/) gerekir. Derleme onun araç
zincirini, başlık dosyalarını, ROM linker betiklerini ve PHY kütüphanesini kullanır, ama derleme sistemini kullanmaz.

```sh
. ~/esp/esp-idf/export.sh
cd firmware
make                                  # build/rtx-sa.bin
make flash PORT=/dev/ttyACM0          # bootloader 0x0, bölüm tablosu 0x8000, imaj 0x10000 (flash'ın üzerine yazar)
```

Sonraki güncellemelerde sadece imajı yazmak yeterli: `esptool.py --chip esp32s3 --port /dev/ttyACM0 write_flash 0x10000
build/rtx-sa.bin`. Ayarlar `0x9000` sektöründe (`nvs` bölümü) durur. `esptool.py erase_region 0x9000 0x1000` ile varsayılanlara
dönülür.

`firmware/src/main.c` başındaki derleme ayarları:
- `CW_MESSAGE`
- frekans, mod ve WPM'in varsayılanları
- `OLED_SH1106`, ekran tipi: 1 SH1106, 0 SSD1306 (ikisi de görüntü verir, fark yalnızca 2 piksel)
- `XTAL_PPB`, yani kristal düzeltmesi; örneğin taşıyıcı 2400 MHz'de 55 kHz aşağıdaysa `+23000`
- AM derinliği, FM sapması, SSB pilot taşıyıcısı (`SSB_CARRIER`, kapalı) ve SSB duraklama kapısı (`SSB_GATE`)
- termal model (`THERMAL`, `TH_*`).

Alıcıyı ekran ya da ses yükselteci olmadan denetlemek için bir hata ayıklama imajı derlenebilir. Bu imaj alım sırasında
istasyonun çevresindeki IQ'yu, demodüle edilmiş sesi ve giriş seviyesini kartın doğal USB portundan gönderir.
`tools/rx_debug.py` bunları okur:

```sh
make BUILD=build-debug DEFS="-DRX_DEBUG=1"   # isteğe bağlı: -DRADIO_GAIN=N, alma kazancı seçicisi (varsayılan 24)
esptool.py --chip esp32s3 --port /dev/ttyACM0 write_flash 0x10000 build-debug/rtx-sa.bin
python3 tools/rx_debug.py /dev/ttyACM1 4 spektrum.png ses.wav   # UART değil, doğal USB portu
```

## Ölçümler

ESP32-S3-DevKitC-1 uyumlu bir kartta, alıcı olarak PlutoSDR ile yapıldı. Ses modlarında mikrofon yerine 1 kHz test tonu kullanıldı.

| | Sonuç |
|---|---|
| CW | CQ çağrısı çözülüyor; 15 ve 20 WPM ölçüldü |
| USB | ton taşıyıcının 1.0 kHz üstünde; karşı yan bant −34 dB'nin altında |
| LSB | ton taşıyıcının 1.0 kHz altında; karşı yan bant −32 dB |
| SSB taşıyıcısı | USB, 2 s iki ton (700 ve 1900 Hz), ardından 2 s sessizlik: tonlarla taşıyıcı −45 dBc (PEP), aralarda ayarlı frekansta −38 dBc; espdr-tx'in %5'lik pilotuyla ve kapısız −19 ve −10 dBc idi. Üçüncü derece IMD yaklaşık −30 dBc |
| AM | ±1 kHz'de yan bantlar −8 / −11.5 dBc (yaklaşık %65 modülasyon; asimetri kazanç kontrolünün faz kaymasından) |
| FM | ±1, 2, 3, 4 kHz'de Bessel çizgileri ve sönmüş taşıyıcı: modülasyon indeksi 2.4, yani 2.4 kHz sapma |
| Zamanlama | USB yayını sırasında ekran sürekli yenilenirken en uzun tur 25 µs'nin 21.3 µs'si; hiç taşma yok |
| Ayarlar | flash'a yazıldı ve geri okundu; reset sonrası frekans ve WPM geri geldi |
| QO-100 ayarı | PTT basılıyken: 201 ms taşıyıcı, ardından 867 ms boşluk (alıcıya geçiş 21 ms, 800 ms dinleme, vericiye dönüş yaklaşık 41 ms), periyot 1.07 s; alıcı taşıyıcı başladıktan 226 ms sonra çalışıyor, uydunun dönüşünden (yaklaşık 250 ms) önce. PlutoSDR ve `tools/rx_debug.py` ile, uydu olmadan ölçüldü |
| Alıcı | USB, 0 dB kazançla PlutoSDR tonu, `tools/rx_debug.py` ile okundu: 31.25 ksps IQ'da gürültünün 47–52 dB üstünde, seste spektrumun ortancasının 80 dB üstünde 1.1 kHz ton; örnek kaybı yok; ton PlutoSDR'ın ayarının 4.5 kHz üstünde göründü |

### Bilinen sınırlamalar

- **Alıcı.** Havada yalnızca USB denendi. Çipin tam 2400.000 ve 2440.000 MHz'de güçlü bir spur'ü var (esp32-sdr-trx'in alıcı
  kılavuzu): oradaki test tonu duyulmadı, birkaç yüz kHz yukarıdaki aynı ton duyuldu.
- **Kristal hatası.** Kartın frekansı 40 MHz kristali kadar doğrudur. Bu kart 2400 MHz'de 55 kHz aşağıdaydı (Pluto'nun kendi
  referans hatası dahil); `XTAL_PPB` ile düzeltilir.
- **Termal kayma.** Model sayıları esp32-sdr-trx'in 1 numaralı kartına aittir, her kart için geçerli değildir. Başka bir kartta CW'nin
  ilk 16 saniyesi düzeltmeyle −160 Hz, düzeltmesiz +60 Hz kaydı. Kendi kartınızın modelini esp32-sdr-trx'in `scripts/drift/`
  betikleriyle çıkarın.
- **Faz sıçramaları.** Yaklaşık her 105 ms'de taşıyıcının fazı 0.5 ms boyunca yaklaşık 100° sıçrar. esp32-sdr-trx'in imajında da
  aynı sıçramalar var; yani kaynağı bu kod değil, çiptir.
- **İstenmeyen çizgiler.** Taşıyıcının 4–6 kHz altında, düz CW'de bile görülen, yaklaşık −30 dB'lik çizgiler var.
- **Güç ayarı yok.** Bu kartta kazanç kodları yalnızca 13–15 dB'lik bir aralığı kapsar ve AGC konuşma tepelerini en güçlü kodun
  yaklaşık 6 dB altında tutar. Zarfın sessiz kısımları daha aşağı inemez; bu yüzden verici aralarda tonu kapatır (`SSB_GATE`).
  Daha düşük bir seviye konuşma tepelerini en zayıf koda indirir; orada USB ve LSB zarflarını kaybeder, yalnızca fazları kalır.
  Bu yüzden verici her zaman tam seviyede çalışır. Gücü bir zayıflatıcı ya da amfiyle ayarlayın.
- **PLL'in kuantalama gürültüsü.** Taşıyıcının etrafında bir taban oluşturur; sayılar esp32-sdr-trx'in verici kılavuzunda.

## Depo yapısı

```
firmware/
  src/main.c        PTT: alma veya gönderme; modlar, mikrofon, CW, termal düzeltme
  src/rx.c          alıcı: NCO, filtreler, demodülatörler, AGC, PWM ses
  src/capture.c ... IQ yakalama ve desimatör (esp32-sdr-trx'ten)
  src/panel.c       ön panel: alanlar, enkoder, butonlar, ekran
  src/oled.c        SSD1306 / SH1106 sürücüsü, beklemeyen yazılım I2C
  src/settings.c    flash'taki ayar kaydı (ROM SPI flash rutinleri)
  src/radio.c ...   radyonun başlatılması, alıcı ve vericinin giriş noktaları (esp32-sdr-trx'ten)
  flash/            ESP-IDF bootloader ve bölüm tablosu
  tools/rx_debug.py alıcının hata ayıklama akışını okur (RX_DEBUG=1)
docs/images/        çizimler (üretilmiş SVG)
```

## Katkılar ve lisans

- **Jochen Hammes ([@jochenhammes](https://github.com/jochenhammes)).**
  [esp32-sdr-trx](https://github.com/jochenhammes/esp32-sdr-trx), bu projenin kullandığı vericinin özgün araştırması ve kodu.
- **h0m3us3r.** [eSpDR](https://github.com/h0m3us3r/eSpDR), esp32-sdr-trx'in üzerine kurulduğu ESP32-S3 radyo başlatma kodu.
- **[ESP32-DATV-SA](https://github.com/barisdinc/ESP32-DATV-SA).** Ön panel kontrollerinin örnek alındığı proje.
- Kodlama asistanı olarak Claude Code (Anthropic) ile taşındı, genişletildi ve belgelendi. Yukarıdaki bütün ölçümler gerçek donanımda
  yapıldı.

Lisans: esp32-sdr-trx ve eSpDR gibi [Zero-Clause BSD](LICENSE). `firmware/flash/` içindeki bootloader ve bölüm tablosu
Espressif'e aittir (Apache-2.0). Ayrıntılar [NOTICE](NOTICE) dosyasında.
