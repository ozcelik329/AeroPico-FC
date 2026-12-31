# AeroPico Configurator

AeroPico Configurator, AeroPico-FC için ilk kurulum ve servis aracıdır. GPS haritası kartın gönderdiği konumları gösterir. Uçuş sırasında aracı yönetmek veya görev planlamak için kullanılmaz.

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

## Bağlı kartın sürümü

Uygulama, karttan gelen `FW_VERSION` bildirimindeki sürüm numarasını üst başlıkta ve **Firmware** alanında gösterir. Kartın sürümü uygulamanın paket sürümünden bağımsızdır. Eksik bilgiyle bağlanırsa `AUTOPILOT_VERSION` mesajı ve sürüm bildirimi için en fazla iki okuma isteği gönderir. Sayısal MAVLink sürüm alanı tek başına RC numarasını veya bench profilini belirtmez. Tam sürüm gelene kadar ARM ve servo testi kilitlidir. Bağlantı kesildiğinde önceki kartın sürümü silinir.

## Canlı verileri yorumlama

Üst şerit kartın hesapladığı yatış, yunuslama ve sapma açılarını derece olarak gösterir. Yanındaki dört RC değeri, kartın kanal eşlemesinden sonra bildirdiği komutlardır. Alıcı bağlantısını RC Kanal Kontrol ile doğrulayın. Bir komutun ekranda görünmesi fiziksel servo hareketini doğrulamaz.

Bir veri akışı 2,5 saniye durursa ilgili alanlar boşalır. Heartbeat 3 saniyeden uzun süre kesilirse veya USB bağlantısı kapanırsa tüm canlı değerler temizlenir. Batarya gerilimi geçerliyse volt cinsinden gösterilir. Kart kapasite bildirmediğinde kalan oran bilinmiyor olarak görünür.

Eksik parametre listesi için uygulama güncel heartbeat bekler. Komut kuyruğu boşken yalnızca liste okuma isteğini artan aralıklarla en fazla üç kez yeniden gönderir. ARM, servo testi ve parametre yazma komutları otomatik olarak tekrarlanmaz. Liste eksik kalırsa USB bağlantısını kontrol edip **Parametreleri Oku** düğmesine basın.

PIO telemetri hattı ATTITUDE ve VFR_HUD için 10 Hz, RC_CHANNELS için 5 Hz, SYS_STATUS ve GPS için 2 Hz ile sınırlıdır. USB akışları ayarlanan hızları kullanır.

## GPS ve geçici hedef

GPS modülünün TX hattı Pico üzerindeki GP9 RX girişine gider. NMEA GGA için UART1 hızı 9600 baud’dur. GPS etkin olduğunda GP8 ve GP9 başka işlevlere atanamaz. **Modüller** bölümünde GPS ayarını değiştirirseniz önce değeri uygulayın, ardından flash’a kaydedin ve kartı yeniden başlatın.

**Araçlar → GPS** sekmesinde GGA konumu, denizden yükseklik, HDOP ve varsa yer izi açısı gösterilir. Uydu sayısı konum hesabında kullanılan uyduları belirtir. 2D konum tek başına AUTO izni vermez. En az altı uydu ve en fazla 2,50 HDOP gerekir. Kart ayrıca konumun güncelliğini, ev noktasını, yön bilgisini ve güvenlik koşullarını denetler.

**Büyüt** ile çevrimdışı haritayı açın. Dar pencerede sol sütundaki **GPS ve yönlendirme haritası** düğmesini kullanın. Haritada kuzey yukarıdadır. Mavi nokta son konumu, ok yer üzerindeki hareket yönünü, çizgi son 120 ölçümü gösterir. Ölçüm yaşı aynı zaman damgasını taşıyan tekrarlarla sıfırlanmaz. Konum kaybolunca, üç saniye güncellenmeyince veya bağlantı kesilince iz temizlenir. Uygulama konumu harita sağlayıcısına göndermez.

Kart güncel `NAV_HOME` ve `NAV_WP` koordinatlarını ilettiğinde harita ev noktasını, sınır çemberini ve hedefi işaretler. Mesafeler ve kuzeyden saat yönünde ölçülen açılar yaklaşık değerlerdir. **İze odaklan** görünümü büyütür. **Tümünü göster** sınırı ve hedefi tekrar kapsar. **İzi sil** yalnızca yerel geçmişi temizler. Eski sürümler sadece hedef veya ev durumunu bildirirse uygulama bu noktaların yerini tahmin etmez. Yazılan hedef koordinatları, karttan geri okunmadan haritada gösterilmez.

**Yalnızca izleme** göründüğünde AUTO, RETURN_HOME ve EMERGENCY_GLIDE kararları servo veya motor komutlarına uygulanmaz. `-bench` tanı sürümünde arayüz ARM ve servo testlerini de kilitler. Ekran otomatik mod başlatmaz.

Geçici hedef yüklemek için GPS etkin, kart DISARM durumunda ve hem GPS hem NAV raporu güncel olmalı. Enlem ve boylamı ondalık dereceyle girin. Virgül veya nokta ve en fazla yedi ondalık basamak kullanılabilir. Sınır, ev noktası çevresinde 50–2000 m yarıçaplı bir çemberdir. Hedefin 15 m varış bölgesi bunun içinde kalmalı. **Hedefi yükle** yalnızca kartın RAM’indeki hedefi değiştirir. Hedefi ve sınırı komut kabulünden sonra kartın NAV raporundan izleyin. Hedefi elle silebilirsiniz. ARM oturumu DISARM ile kapandığında hedef silinir.

Enlem ve boylam `COMMAND_INT` ile E7 olarak, yarıçap metre cinsinden gönderilir. `MAV_CMD_USER_2` (31011) için `COMMAND_ACK.result_param2` yüklemede 1, silmede 2’dir. Üç saniye güncellenmeyen ölçümler temizlenir. Raporlardan biri bayatsa hedef değiştirilemez.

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

GPS arayüzünü aynı SIL verileriyle sınamak için `OUT` değişkenine `monitor/stale.bin`, `bench/stale.bin` ve `active/stale.bin` dosyalarının bulunduğu ortak dizini verin. Repo kökünden çalıştırın.

```bash
OUT=/path/to/navigation-logs python3 tools/aeropico-configurator/tests/nav_ui.py
```

`CHROMIUM_BIN` Chromium yürütülebilir dosyasını seçer. Paket testi için aynı `CONFIGURATOR_HTML` ayarı geçerlidir. Testte port yalnızca bellekte çalışır. Girdi SIL kayıtlarından gelir, dışarı giden paketler yerel bellekte incelenir. Bu test fiziksel bağlantıyı doğrulamaz.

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
- Harita ve çok noktalı görev yönetimi
- Canli HUD
- RC override
- Log analiz platformu
