# ESP32-RTX-SA: Bağımsız (Stand-Alone) 13 cm Çok Modlu Telsiz

[English](README.md) | **Türkçe**

Bir ESP32-S3 geliştirme kartı, bir ekran (2.8" 320×240 TFT veya küçük bir OLED), bir döner enkoder, birkaç buton ve bir mikrofonla 13 cm bandı
(2320–2450 MHz) için bir alıcı-verici kurulabiliyor. Bilgisayara ihtiyaç duymaz: flash'tan açılır ve almaya başlar.
PTT basılı tutulduğunda **USB, LSB, AM veya FM** ses gönderir ya da **CW** anahtarlar; **CW-P**'de iambic bir paddle anahtarlar. Frekans, mod ve CW hızı ön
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
> - PTT ve CW paddle anahtarlayıcısı
> - LSB, AM ve FM modları, CW anahtarı ve TX ekolayzeri.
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
> **Yayın yapmak için amatör telsiz lisansı gerekir.** Lisans frekansı, modu ve çağrı işaretinizi kapsamalıdır.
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
| Modlar | CW (PTT ile düz anahtar), CW-P (iambic paddle), USB, LSB, AM, FM (dar, ±2.5 kHz) |
| Güç | her zaman çipin tam seviyesi; gücü bir zayıflatıcı ya da amfi ayarlar (bkz. Bilinen sınırlamalar) |
| CW | 5–40 WPM, 5 ms yükselme/düşme; CW-P: GPIO 10 (dot) ve 11 (dash) üzerinde eleman hafızalı iambic A anahtarlayıcı |
| TX ekolayzeri | LOW (500 Hz'de raf), MID (1.2 kHz'de tepe), HIGH (2 kHz'de raf), seviye 1–10: 5 düz, adım 3 dB (−12 ile +15 dB) |
| Ekran | **ILI9341 2.8" 320×240 SPI TFT** (varsayılan; `make SCREEN=ili9488` ile ILI9488 4" 480×320) veya 128×64 OLED, **SH1106 (1.3") veya SSD1306 (0.96")** (`make SCREEN=oled`, `OLED_SH1106`; I2C adresi 0x3C veya 0x3D otomatik bulunur); bkz. [ILI9341 ekran](#ili9341-ekran) |
| Kontroller | butonlu EC11 enkoder, K1 K2 K3, PTT, bir CW paddle (isteğe bağlı); kullanım [ESP32-DATV-SA](https://github.com/barisdinc/ESP32-DATV-SA) ile aynı |
| Ayarlar | frekans, mod, WPM, ekolayzer, kristal kayma düzeltmesi (X), QO-100 modu, ofsetleri ve ses seviyesi flash'ta saklanır |
| Ofsetler | ayarlı frekanstan ±999.99 kHz RX ve TX, her modda |
| QO-100 | ekranda downlink görünür (frekans + 8089.5 MHz); PTT seçili modda her zamanki gibi gönderir |
| Frekans kararlılığı | esp32-sdr-trx'in termal kayma düzeltmesi (çip üstü sıcaklık sensörü ve kristal modeli), GPSDO referansı için panelden (X) kapatılır; kristal hatası derleme sırasında girilir |
| Alıcı | USB, LSB, CW, AM, FM (havada yalnızca USB denendi); 250 ksps IQ, LO frekansın 50 kHz altında, AGC, GPIO 18'den PWM ses |
| RX/TX | gönderirken GPIO 12 high, harici LNA ve PA için; RGB LED RX'te yeşil, TX'te kırmızı |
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
| TFT 320×240, SPI | 2.8" **ILI9341** modül (VCC GND CS RESET DC SDI SCK LED SDO), N3B ön panelindeki gibi; dokunmatik denetleyici varsa kullanılmaz |
| veya OLED 128×64, I2C | 1.3" **SH1106** veya 0.96" **SSD1306**, 4 pinli (GND VCC SCL SDA); modüllerin kendi pull-up dirençleri var (`make SCREEN=oled`) |
| Döner enkoder | EC11 veya KY-040 modülü (CLK DT SW); tık başına 4 geçiş (farklıysa `panel.c` içinde `ENC_TRANSITIONS`) |
| 4 buton | K1, K2, K3, PTT; hepsi GND'ye |
| CW paddle (isteğe bağlı) | dot ve dash kontakları GND'ye, CW-P için |
| Mikrofon modülü | **MAX9814** (AGC'li) veya MAX4466, 3.3 V ile; çıplak bir elektret ADC için çok zayıf kalır |

## Bağlantılar

![Bağlantı şeması](docs/images/wiring.svg)

| ESP32-S3 GPIO | Bağlantı | |
|---|---|---|
| 3V3 / GND | ekran, enkoder ve mikrofonun VCC / GND'si; TFT'nin LED'i (arka ışık) 3V3'e | her butonun diğer ucu GND'ye |
| **8** | TFT **SDI** (MOSI) / OLED **SDA** | TFT: 6.7 MHz SPI; OLED: yazılımla (bit-bang) I2C |
| **9** | TFT **SCK** / OLED **SCL** | |
| **13** | TFT **DC** (RS) | veri / komut |
| **14** | TFT **RESET** | |
| **21** | TFT **CS** | her aktarım sırasında low |
| **5** | enkoder **DT** (B) | ters dönüyorsa 5 ile 6'yı değiştirin |
| **6** | enkoder **CLK** (A) | |
| **7** | enkoder **SW** (basma) | = K3 |
| **15** | **K2** | önceki alan / imleç sola; basılı tutunca: iptal |
| **16** | **K3** | düzenle / onayla (kaydeder) |
| **17** | **K1** | sonraki alan / imleç sağa |
| **4** | **PTT** | basılı tutulduğu sürece yayın |
| **10** | paddle **dot** | CW-P |
| **11** | paddle **dash** | CW-P |
| **12** | **RX/TX** çıkışı | gönderirken high, alırken low: harici bir LNA ve PA'yı (veya bir sıralayıcıyı) anahtarlar |
| 48 ve 38 | RGB LED | kartın kendi WS2812'si: dinlerken yeşil, gönderirken kırmızı (v1.0 kartlar ve çoğu kopya 48, v1.1 38 kullanır; ikisi birden sürülür) |
| **1** | mikrofon **OUT** | ADC1 kanal 0, 0–3.1 V |
| **39** | ADF4351 **CLK** | sentezleyici, açılışta yazılır (yazılımla sürülen seri hat) |
| **40** | ADF4351 **DATA** | |
| **41** | ADF4351 **LE** | |
| **42** | ADF4351 **CE** | high: çip açık (veya karttaki CE'yi 3V3'e bağlayın) |
| **2** | ADF4351 **MUX** | dijital kilit algılama: 10 ms low kalırsa sentezleyici yeniden yazılır (sonra 1 s içinde tekrar değil) |
| **18** | ses **çıkışı** | PWM, 156 kHz taşıyıcı: iki RC alçak geçiren kat (1 kΩ + 100 nF, ardından 10 kΩ + 10 nF) ve küçük bir yükselteçle hoparlöre veya kulaklığa; tek katla D sınıfı bir yükselteç (PAM8403) ıslık çalar, anahtarlaması taşıyıcıyla vuru yapar |

**ADF4351.** Kendi 25 MHz referansı olan bir ADF4351 EVAL kartı RFOUT A'dan varsayılan olarak −4 dBm'de 1660.5 MHz üretir (VCO 3321 MHz'de,
2'ye bölünür; INT 132, FRAC 21, MOD 25, kilitlenene kadar çıkış susturulur). Kendi girişinden beslenir; topraklar ortaktır.
LO alanı LO ayar ekranını açar (ILI9341): frekans, çıkış gücü (−4, −1, +2, +5 dBm) ve referans
(10–100 MHz), ayarlarla birlikte kaydedilir; registerları `firmware/src/main.c` içindeki `adf_plan()` bunlardan hesaplar. Alırken kilit kaybolursa, yazma süren 0.4 ms için alma
durur ve ardından yeniden başlar. Kartın kilit LED'i aynı kilit algılamayı gösterir.

Bütün girişlerde dahili pull-up açıktır ve hepsi low'da aktiftir. GPIO 12 resetten sonra birkaç milisaniye boşta kalır:
LNA / PA anahtarının RX'te başlaması için ona 10 kΩ'luk bir pull-down ekleyin. GPIO 0, 3, 45, 46 (strapping), 19, 20 (USB) ve 26–37 (flash,
PSRAM) kullanılmaz. Pinler `firmware/src/panel.h` ve `main.c` içinde `#define` olarak tanımlı.

## ILI9341 ekran

![ILI9341 ekranları](docs/images/ili9341-screens.png)

<sub>Firmware'in kendi çizim koduyla bilgisayarda üretildi: frekans seçiliyken alım; 1 kHz hanesi düzenlenirken; ofsetlerle
QO-100 modu; MID yükseltilirken ekolayzer.</sub>

SPI üzerinden ILI9341 denetleyicili 2.8" 320×240 bir modül; N3B V/U/SHF & QO100 telsizinin ön panelindeki ekran. Alanlar ve
butonlar OLED'deki gibi çalışır (bkz. Kullanım), yalnızca daha büyük ve renklidir:

| Satır | Gösterir |
|---|---|
| üst | mod (USB, CW, ...), fontun üç katı; sağda yeşil üstünde **RX** veya kırmızı üstünde **TX** |
| frekans | frekansın tamamı (`2400.277.00`, QO-100 modunda downlink `10489.777.00`), haneler 24×56 piksel |
| alanlar | **QO OFF / QO-100**, **WPM**, **SPAN**, **LVL**, **VOL**, **X ON / X OFF**, **EQ**, fontun iki katı |
| alt | kHz cinsinden **RX** ve **TX** ofsetleri |

Seçili alan sarı ve altı çizilidir. Düzenlenirken sarı zemin üstünde siyahtır; frekans ve ofsetlerde yalnızca imlecin
altındaki hane. Ekolayzer ekranı **LOW**, **MID** ve **HIGH**'ı on parçalı bir çubuk ve seviyesiyle gösterir.

**Şelale ve spektrum.** Ekranın sağı dial çevresindeki alınan bandı gösterir, frekans aşağı doğru artar (en düşük üstte, dial
ortada bir çizgi üstünde): en yeni satırı sağdan girip sola kayan bir şelale ve yanında o satırın spektrumu; çubuklar
şelale tarafından büyür, uçlarında soluk sarı bir kontur vardır. **SPAN** genişliği seçer: 5, 10, 25 veya 50 kHz
(varsayılan); **LVL** (1–9, varsayılan 5) renk ölçeğini her adımda 3 dB kaydırır, yüksek seviye zayıf sinyalleri gösterir.
Ölçek, izlediği gürültü tabanının 36 dB üstüne kadar uzanır. İkisi de hemen etkili olur ve kaydedilmez. İş, yakalamanın
yoklamaları arasında çekirdek 1'de yapılır (`firmware/src/spectrum.c`): 250 ksps IQ dial 0 Hz'e gelecek şekilde kaydırılır,
yarım bant filtrelerle 2 ila 5 kez yarıya indirilir ve Hann pencereli 256 noktalı FFT'den geçirilir; güç, ekran bir önceki
satırı çizerken oluşan bloklar üzerinden ortalanır (5 kHz'de saniyede 30, 50 kHz'de 170). Ekrana saniyede yaklaşık 8 satır
ulaşır. Çekirdek 0 yalnızca çizer: şelaleyi denetleyicinin dikey kaydırması kaydırır, yeni satır tek bir piksel sütunudur.
Yeniden ayardan sonraki ilk satır yalnızca gürültü tabanını bulur ve gösterilmez.

**Bağlantı** (modül → ESP32-S3): SDI (MOSI) → GPIO 8, SCK → 9, DC/RS → 13, RESET → 14, CS → 21, LED → 3V3, VCC → 3V3 (modülün
kendi regülatörü varsa 5 V), GND → GND. SDO (MISO) ve dokunmatik pinleri (T_*) boş kalır. Bunlar OLED'in iki pini artı üç
pindir: enkoder, butonlar, PTT, paddle ve mikrofon yerinde kalır. N3B ön panelinin 20 pinli J1 konnektöründe: pin 1 DC, 2 CS,
3 MOSI, 4 SCK, 5 RESET, 6 +5 V (ekran ve arka ışık), 18–20 GND; 11–13 K2, K3, K1 (GPIO 15, 16, 17), 14–16 enkoder B, A, basma
(GPIO 5, 6, 7), 17 PTT (GPIO 4). Pin 8'de +12 V var: onu ve 7, 9, 10'u bağlamayın.

**Nasıl çiziliyor.** Denetleyici SPI üzerinden 18 bit renk, piksel başına üç byte alır; bir ekran kopyası ESP32-S3'ün RAM'ine
sığmaz. Bunun yerine ekran yaklaşık yirmi yazı kutusu olarak çizilir (`firmware/src/tft.c`) ve yalnızca değişen kutu yeniden
gönderilir; pikselleri gönderilirken font'tan üretilir. Ana döngü, öncekiler gittikçe SPI'a 21 piksel (63 byte) verir ve
aktarım döngü devam ederken sürer. SPI saati 6.7 MHz (80 MHz / 12): N3B panelindeki modül, konnektörü ve kablolarıyla 8 MHz'e
kadar çalıştı, 10 MHz'te (ILI9341'in yazma sınırı) komut kaçırdı. Bir hane yaklaşık 6 ms'de, tüm ekran 0.3 saniyede çizilir.
25 µs'lik döngü bütçesini korur: bench'te 40 MHz saatle, gönderirken ve ekran sürekli yeniden çizilirken bir tur 13.3 µs sürdü;
6.7 MHz'te çoğu çağrı hattı hâlâ meşgul bulur ve hemen döner. CS her aktarım arasında high olur, böylece saat hattındaki bir
parazit byte'ları kalıcı olarak kaydıramaz.

**Görüntü yanlışsa** (`firmware/src/tft.c` içinde):
- baş aşağı: `MADCTL` 0xE8 → 0x28;
- kırmızı ve mavi yer değiştirmiş: `MADCTL` 0xE8 → 0xE0 (RGB bir modül);
- tonlar ters (siyah beyaz, koyu tonlar açık görünüyor): `INVERT` 0 → 1 (ters çevirme isteyen bir modül);
- parazit, eksik parçalar veya boş ekran: daha büyük `SPI_DIV`, daha kısa kablolar, ikinci bir GND kablosu.

`make SCREEN=ili9488` bunun yerine 4" 480×320 ILI9488 modül için derler (aynı pinler, daha büyük haneler, 42×84 piksel); bu
derleme henüz bir modülde çalıştırılmadı.

## Kullanım

![Ekranlar](docs/images/screens.svg)

Açılışta telsiz PTT'ye, CW-P'de ise bir paddle koluna basılana kadar alır (**RX**).

| | Gezinme (alanın altı çizili) | Düzenleme (alan ters renkli) |
|---|---|---|
| Enkoder | sonraki / önceki alanı seçer | değeri değiştirir |
| K1 | sonraki alan | frekans: imleç bir hane sağa (daha küçük adım) |
| K2 | önceki alan | frekans: imleç bir hane sola; diğer alanlarda: iptal |
| K2 0.8 s basılı | – | iptal, eski değere döner |
| K3 veya enkoder basma | alanı düzenlemeye açar; **EQ** üzerinde: ekolayzeri açar | onaylar; ayarlar flash'a yazılır |

- **Frekans.** kHz ve 10 Hz haneleri büyük, MHz haneleri solda, modun altında küçük görünür. İmleç 10 MHz, 1 MHz, 100 kHz, 10 kHz, 1 kHz, 100 Hz ve 10 Hz haneleri arasında gezer. Enkoder çevrildikçe telsiz
  hemen yeni frekansa geçer; iptal edilirse eski frekansa döner.
- **Mod.** CW → CW-P → USB → LSB → AM → FM. CW'de PTT düz taşıyıcıyı anahtarlar (düz anahtar gibi).
- **CW-P.** Paddle, WPM hızında iambic bir anahtarlayıcıyı (mod A, eleman hafızalı) sürer: nokta 1.2 s / WPM, çizgi üç nokta,
  aralarında bir noktalık boşluk. İki kol birlikte sıkılınca nokta ve çizgi sırayla gelir. Paddle'sız bir kelime arası (yedi nokta)
  geçince telsiz yeniden alıma döner. PTT yine düz taşıyıcıyı anahtarlar.
- **WPM.** 5–40.
- **X ON / X OFF.** Kristalin termal kayma düzeltmesi, varsayılan olarak açık. Kartın 40 MHz'i kristal yerine bir GPSDO'dan
  geliyorsa kapatın: o zaman referans çipin sıcaklığıyla kaymaz.
- **EQ.** K3 ekolayzer ekranını açar: **LOW**, **MID** ve **HIGH**, her biri 1–10 arası, bir çubukla. Mikrofonun sesini AGC'den
  önce şekillendirir, toplam seviye değişmez. Üstteki **EQ** üzerinde K3 ya da K2'yi basılı tutmak ana ekrana döndürür.
- **QO OFF / QO-100.** QO-100 modu, aşağıya bakın.
- **RX, TX.** kHz cinsinden alma ve gönderme ofsetleri, her modda: telsiz ayarlı frekans artı RX'te alır, artı TX'te gönderir. K1 ve K2 imleci 100 kHz ile 10 Hz haneleri arasında
  gezdirir.
- **VOL.** Alınan sesin seviyesi, 0 (kapalı) ile 20 arası, adımı 2 dB; 17, ayar gelmeden önceki seviyedir. Enkoderi
  çevirdikçe değişir, iptal eski seviyeye döndürür.

### QO-100 modu

Uydudan dönen kendi sinyalinizi duymak için downlink'in (10489.5–10490 MHz) karta 2.4 GHz'de ulaşması gerekir; örneğin yerel
osilatörü 8089.5 MHz'e değiştirilmiş bir LNB ile. **QO-100** seçiliyken:

- Ekrandaki frekans downlink'tir: ayarlı frekans artı 8089.5 MHz (2400.277 MHz için `10489.777.00`).
- **RX** ofseti LNB osilatörünün hatasını, **TX** ofseti kartın kristal hatasını karşılar (ofsetler her modda geçerlidir).
- PTT diğer modlardaki gibi seçili modda gönderir; bırakılınca kart alır.

## Derleme ve yükleme

[ESP-IDF v5.5](https://docs.espressif.com/projects/esp-idf/en/release-v5.5/esp32s3/get-started/) gerekir. Derleme onun araç
zincirini, başlık dosyalarını, ROM linker betiklerini ve PHY kütüphanesini kullanır, ama derleme sistemini kullanmaz.

```sh
. ~/esp/esp-idf/export.sh
cd firmware
make                                  # build/rtx-sa.bin (ILI9341)
make SCREEN=ili9488                   # build-ili9488/rtx-sa.bin
make SCREEN=oled                      # build-oled/rtx-sa.bin (SSD1306 / SH1106)
make flash PORT=/dev/ttyACM0          # bootloader 0x0, bölüm tablosu 0x8000, imaj 0x10000, TFT açılış logosu 0x110000
                                      # (tools/splash.py, Pillow'lu Python gerekir; flash'ın üzerine yazar)
```

Sonraki güncellemelerde sadece imajı yazmak yeterli: `esptool.py --chip esp32s3 --port /dev/ttyACM0 write_flash 0x10000
build/rtx-sa.bin`. Ayarlar `0x9000` sektöründe (`nvs` bölümü) durur. `esptool.py erase_region 0x9000 0x1000` ile varsayılanlara
dönülür.

`firmware/src/main.c` başındaki derleme ayarları:
- frekans, mod ve WPM'in varsayılanları
- `OLED_SH1106`, OLED tipi (`SCREEN=oled` ile): 1 SH1106, 0 SSD1306 (ikisi de görüntü verir, fark yalnızca 2 piksel)
- `XTAL_PPB`, yani kristal düzeltmesi; örneğin taşıyıcı 2400 MHz'de 55 kHz aşağıdaysa `+23000`
- AM derinliği, FM sapması, SSB pilot taşıyıcısı (`SSB_CARRIER`, kapalı) ve SSB duraklama kapısı (`SSB_GATE`)
- termal model (`TH_*`; panelden X ile açılıp kapatılır).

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
| CW-P | 15 WPM, paddle firmware içinde taklit edildi: nokta 80 ms, çizgi 240 ms, boşluk 80 ms; iki kol birlikte: nokta ve çizgi sırayla; kelime arasından sonra alıma dönüyor |
| USB | ton taşıyıcının 1.0 kHz üstünde; karşı yan bant −34 dB'nin altında |
| LSB | ton taşıyıcının 1.0 kHz altında; karşı yan bant −32 dB |
| TX ekolayzeri | USB, mikrofon yerine beş eşit ton (500–2500 Hz), en güçlüye göre seviyeler: düz 0 / −1.5 / −2.5 / −4.0 / −5.9 dB; LOW 10, HIGH 1: 0 / −7.2 / −10.7 / −16.0 / −22.4 dB; MID 10, LOW ve HIGH 1: −14.6 / 0 / −3.1 / −14.3 / −22.6 dB |
| SSB taşıyıcısı | USB, 2 s iki ton (700 ve 1900 Hz), ardından 2 s sessizlik: tonlarla taşıyıcı −45 dBc (PEP), aralarda ayarlı frekansta −38 dBc; espdr-tx'in %5'lik pilotuyla ve kapısız −19 ve −10 dBc idi. Üçüncü derece IMD yaklaşık −30 dBc |
| AM | ±1 kHz'de yan bantlar −8 / −11.5 dBc (yaklaşık %65 modülasyon; asimetri kazanç kontrolünün faz kaymasından) |
| FM | ±1, 2, 3, 4 kHz'de Bessel çizgileri ve sönmüş taşıyıcı: modülasyon indeksi 2.4, yani 2.4 kHz sapma |
| Zamanlama | USB'de ekran sürekli yenilenirken en uzun tur 25 µs'nin 16.3 µs'si (ekran 41 parçada çizilir, her biri en fazla 6.4 µs) |
| ILI9341 ekranla alma | debug imajı, `tools/rx_debug.py`: alırken çekirdek 0'ın yaklaşık %1 boş payı var (her 16 tick'te 4 µs ek iş sorun olmadı; her tick'te 1 µs ya da her 4 tick'te 2 µs, yakalamanın bankaları kaçırıp yeniden başlamasına yol açtı, ses kesintisi olarak duyuldu). Buna S metrenin ibresi yol açıyordu; ekrana her 8 tick'te bir adım ve 7 µs'den uzun adım olmadan, ekran sürekli yenilenirken 2 dakikada hiç yeniden başlama olmadı |
| Şelale ve spektrum | debug imajı, `tools/rx_debug.py`, 10489.750'de QO-100 işaretçisi: işaretçi dial'ın üstünde, USB'de duyulduğu yerde; 5 kHz span'da saniyede 29.6 blok ve 8.6 satır, 50 kHz'de 173 blok ve 7.7 satır; her span'da 25 s boyunca yakalama yeniden başlamadı, ses kesintisiz; çekirdek 1'de en uzun adım 9 µs |
| Ayarlar | flash'a yazıldı ve geri okundu; reset sonrası frekans ve WPM geri geldi |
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
  src/tft.c         ILI9341 / ILI9488 sürücüsü: SPI, her turda birkaç piksel gönderilen yazı kutuları, şelalenin kaydırması
  src/spectrum.c    çekirdek 1'de üretilen şelale ve spektrum satırları
  src/oled.c        SSD1306 / SH1106 sürücüsü, beklemeyen yazılım I2C
  src/font.c        iki ekranın 5x7 fontu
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
