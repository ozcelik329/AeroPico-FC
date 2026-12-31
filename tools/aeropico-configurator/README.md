# AeroPico Configurator · RC4

AeroPico Configurator, AeroPico-FC icin ilk kurulum ve servis aracidir.
Ground Control Station degildir; ucus sirasinda harita, HUD, mission veya
canli kontrol amaciyla kullanilmaz.

Bu klasor repoda tutulacak temiz kaynak halidir. `node_modules`, macOS
metadata dosyalari ve paketlenmis zip arsivleri bilerek repoya alinmaz.

## Kapsam

- USB/serial ile flight controller'a baglanma
- MAVLink parametrelerini okuma
- PID, mixer, servo, RC ve failsafe parametrelerini yazma
- Parametreleri `PARAM_SAVE` ile flash'a kaydetme
- Moduller icin ilk durum ekrani
- Kalibrasyon ve bench test komutlarini MAVLink servis komutu olarak firmware'e gonderme
- Her servis komutu icin pending / accepted / rejected durum takibi
- Heartbeat uzerinden armed/disarmed durumunu gosterme
- Armed durumda IMU/Mag kalibrasyon ve servo test gibi riskli komutlari kilitleme
- AeroPico varsayilan pin haritasi
- Servo, RC, failsafe ve telemetry parametreleri icin istemci tarafi aralik
  dogrulamasi
- Basit config denetimi: servo araligi, RC kanal cakismasi, batarya/RC pin
  atamasi ve modul durumu

## Tarayıcıda açma

ZIP’i çıkarın. [Configurator’ı](src/renderer/index.html) masaüstü Chrome ile açın. USB Bağlan düğmesine basıp Pico 2 portunu seçin. Bu kullanım için Node.js gerekmez. Web Serial erişimi kapalıysa aşağıdaki Electron yolunu kullanın.

İlk servo testi sırasında motor ve ESC beslemesini ayırın, pervaneyi sökün, GP20–GP21 köprüsünü çıkarın. DISARM bilgisini bekleyin. Varsayılan Aileron sinyali GP16, fiziksel pin 21 üzerindedir. Önce karttan okunan atamayı kontrol edin.

## Canlı verileri yorumlama

Üst şerit kartın hesapladığı yatış, yunuslama ve sapma açılarını derece olarak gösterir. Yanındaki dört RC değeri, kartın kanal eşlemesinden sonra bildirdiği komutlardır. Alıcı bağlantısını RC Kanal Kontrol ile doğrulayın. Bir komutun ekranda görünmesi fiziksel servo hareketini doğrulamaz.

Bir veri akışı 2,5 saniye durursa ilgili alanlar boşalır. Heartbeat 3 saniyeden uzun süre kesilirse veya USB bağlantısı kapanırsa tüm canlı değerler temizlenir. Batarya gerilimi geçerliyse volt cinsinden gösterilir. Kart kapasite bildirmediğinde kalan oran bilinmiyor olarak görünür.

Eksik parametre listesi için uygulama güncel heartbeat bekler. Komut kuyruğu boşken yalnızca liste okuma isteğini artan aralıklarla en fazla üç kez yeniden gönderir. ARM, servo testi ve parametre yazma komutları otomatik olarak tekrarlanmaz. Liste eksik kalırsa USB bağlantısını kontrol edip **Parametreleri Oku** düğmesine basın.

PIO telemetri hattı ATTITUDE ve VFR_HUD için 10 Hz, RC_CHANNELS için 5 Hz, SYS_STATUS ve GPS için 2 Hz ile sınırlıdır. USB akışları ayarlanan hızları kullanır.

## Electron ile çalıştırma

Bu yol için Node.js 22.12 veya üzeri gerekir. CI denetimi Node.js 24 kullanır.

```bash
cd tools/aeropico-configurator
npm ci
npm start
```

## Çevrimdışı paket ve test

Aşağıdaki komutları `tools/aeropico-configurator` dizininde çalıştırın. Web paketi için Node.js yeterlidir. `npm run build` kaynak HTML içindeki betikleri sırasıyla birleştirir, söz dizimini denetler ve gerekli dosyaları `output/web` altına kopyalar. Dizinin tamamını taşıyın ve `index.html` dosyasını açın.

```bash
npm run build
npm test
```

Otomatik arayüz testi kayıtlı MAVLink çerçevelerini tarayıcıda oynatır. Fiziksel port açmaz. Python Playwright ve Chromium kuruluysa repo kökünden `python3 tools/ci/test_configurator_ui.py` çalıştırın. Web paketini sınamak için `CONFIGURATOR_HTML=tools/aeropico-configurator/output/web/index.html` ortam değişkenini ayarlayın.

## Guvenlik ve Paketleme Notlari

- Electron `contextIsolation`, `sandbox` ve `nodeIntegration: false` ile
  calisir.
- Electron sürümünde preload köprüsü port seçimini sınırlar. Tarayıcı sürümünde Web Serial izin penceresi açılır.
- Arayuz dis ag fontu veya CDN kullanmaz; offline calisacak sekilde sistem
  fontlariyla tasarlanmistir.
- Zip icinde `node_modules` varsa bu sadece yerel tasima kolayligi icindir;
  gelistirme kaynagi olarak bu klasor kullanilmalidir.

## Beklenen Firmware Tarafi

Mevcut firmware'de MAVLink `PARAM_REQUEST_LIST`, `PARAM_SET`, `PARAM_VALUE`
ve AeroPico servis komutlari desteklenir. Servis komutlari `COMMAND_LONG`
icindeki `MAV_CMD_USER_1` ile tasinir:

| UI komutu | Firmware aksiyonu |
| --- | --- |
| IMU Kalibrasyon | IMU bias kalibrasyonu ve flash kaydi |
| Mag Kalibrasyon | Ilk basista toplama baslatma, ikinci basista hard-iron kaydetme |
| RC Mapping Kontrol | Simdilik parametre tabanli RC mapping'e yonlendirilir |
| Servo Yon Testi | Sadece disarmed/safe durumda kisa servo pulse testi |
| RC Kanal Kontrol | Receiver valid/failsafe durumunu sorgular |
| Sensor Kontrol | IMU zorunlu, mag/baro opsiyonel capability durumunu sorgular |
| Preflight Kontrol | Firmware arming kapisindaki ilk red/OK sebebini ister |

Kartın bildirdiği modül durumu `SYS_STATUS` ve güncel sensör raporlarından gelir. I²C açılış kaydı, hat üzerinde geçmişte yanıt veren adresleri gösterir. Güncel veri kesilince canlı durum bilinmiyor olarak görünür.

Yazılan değer eşleşen `PARAM_VALUE` gelene kadar taslakta kalır. Flash düğmesi için listenin tamamı ve tüm yazma yanıtları gerekir. Kart, kaydı geri okuyup değerleri doğruladıktan sonra `PARAM_SAVE_OK` yollar.

`COMMAND_ACK` için kaynak, hedef, komut ve eylem eşleşmelidir. Servislerde `result_param2` eylem numarasıdır. 400 numaralı komutta bu alan ARM için 1, DISARM için 2, tezgâh Force ARM için 3 değerini taşır. Kalibrasyon kabulü, işlemin kuyruğa alındığını gösterir. Sonucu kart günlüğünden izleyin.

## Bilinen Sinirlar

- RC range kalibrasyonu henuz otomatik kanal min/max ogrenmez; mevcut firmware
  bunu runtime RC mapping parametreleriyle yonetir.
- Config denetimi cihazdan gelen parametre/status bilgisinin kalitesine baglidir.
- Bu arac ucus sirasinda kullanilacak bir GCS degildir.

## Bilincli Kapsam Disi

- Ucus sirasinda takip
- Harita / waypoint / mission
- Canli HUD
- RC override
- Log analiz platformu
