# AeroPico FC v1.0.0-rc5

31 Aralık 2026 · Raspberry Pi Pico 2 / RP2350 · `codex/v1-gps-autonomy`

**BENCH_READY** – Yazılım, fiziksel kartta masaüstü doğrulamasına alınabilecek durumda. Uçuş için onay verilmedi. Gerçek kart, besleme, alıcı, mekanik yüzeyler ve hava aracı bu çalışmada gözlenmedi. [Son karar](FINAL_RELEASE_GATE.md) ve [donanım günlüğü](hardware-validation-log.md) açık kalan maddeleri gösterir.

## Doğru dosyayı seçme

| Profil | Kullanım | Beklenen davranış |
|---|---|---|
| **pico_bench** | İlk modül ve Configurator kontrolü | MAVLink açık. PWM donanımı kapalı. ARM, Force Arm ve servo komutları reddedilir. Eyleyici arızası ve failsafe işaretleri bu kilidi görünür kılar. Servo hareketi beklenmez. |
| pico_usb_smoke | USB açılışını diğer görevlerden ayırma | Yalnız CDC çalışma süresi ve watchdog. Bu imajda Configurator heartbeat'i beklenmez. |
| pico | PWM özellikli deneysel denetleyici | Manuel ve dengeleme kontrolü. Daha açılışta gerçek çıkış üretebilir. HIL veya fiziksel doğrulama olmadan uçuş için kullanılmamalıdır. |

İlk tanı sırasında motor, ESC ve servo güçleri ayrılmış ve pervane sökülmüş olmalıdır. Profil adı, karttan okunan sürüm ve gerçek çıkış ölçümü birbiriyle tutarlı olmalıdır. Hiçbir profil otomatik servo testi başlatmaz. Paket içindeki üç imajda da donanım watchdog'u açıktır.

## Başlangıç ve birleşim

GitHub `main` tabanı `dadfd905493bdea91bff6c48701cd19ad60246f4` korunmuştur. Önceki RC4 arşivinin SHA-256 değeri `aa5f91b05cd530c3451338069173cccc8be3ae84b5698a52fa4cea11fdbec429`. Kaynak katmanı `e3f0b19`, ortak çalışma tabanı `ec6291c`. Son temiz test kopyasında çalışan kod `ed0dc41d009cd3b5b331967ab7a93b48673c14af` revizyonudur.

Sekiz ajana `.codex/worktrees/aeropico/` altında ayrı çalışma ağacı ve dal verildi. Yedi yazılım alanı için ilk taramalar paralel yapıldı. Ortam aynı anda en çok üç alt ajan çalıştırabildiği için gerçek ajanlar kademeli başlatıldı. Tek dosyayı ilgilendiren devirleri orkestratör birleştirdi. Donanım görünürlüğüne yalnızca donanım ajanı baktı. İletişim kayıtları [durum](agent-status.md), [devir](agent-handoff.md) ve [olaylar](agent-events.ndjson) dosyalarındadır.

| Sıra ve dal son eki | Kaynak → birleşim | Dal sınaması | Birleşimden sonra |
|---|---|---:|---|
| 1 · usb-boot | `7b5f475` → `71bd613` | 280 yerel | pico geçti |
| 2 · sensor-recovery | `9246036` → `80ae358` | 286 yerel | pico geçti |
| 3 · arm-safety | `e7c88df` → `666739c` | 284 yerel | pico geçti |
| 4 · mavlink-configurator | `8f46868` → `6dd9af2` | 281 yerel | pico geçti |
| 5 · pwm-servo | `ae6a099` → `c3b0f7a` | 279 yerel | pico geçti |
| 6 · storage-tests | `b01dd28` → `944acae` | 290 yerel | pico geçti |
| 7 · gps-autonomy | `7ff1ca3` → `83a7be9` | 294 yerel | pico geçti |
| GPS arayüz devri | `5b2daac` → `570ad70` | 25 Node | pico geçti |

Aynı testler birden fazla dalda çalıştı. Sayılar toplanmaz. Donanım kaydı `28b5d17` üzerinden `953caee` ile alındı. Ajan dallarının son commitleri ayrıca durum kayıtlarını içerir. Her kod seçiminin derleme kaydı kaynak ZIP içindeki `dogrulama/entegrasyon` dizinindedir. Çalışma yerel Git geçmişinde tutuldu. Uzak depoya gönderim yapılmadı.

## Başlıca değişiklikler

| Alan | Uygulanan davranış |
|---|---|
| USB ve açılış | USB istemcisi hazır olana kadar ana görevleri bekletme kaldırıldı. CDC yazma bütçesi sınırlandı. Oturum değişiminde eski aktarım temizleniyor. Sensör başlatma ve telemetri ayrıldı. |
| Sensörler | Süre sınırlı I²C okuması varsayılan. MPU6050 kimliği ve taze örnek, BMP085/180 ölçümü, HMC5883L ve seçilen QMC5883L yolu ayrı denetleniyor. ACK tek başına sağlık bildirmiyor. Çıkarılan sensör, hata ve yapılandırma kaybından sonra yeniden başlatılabiliyor. |
| Kurulum | `EN_BARO`, `EN_MAG` ve `TYPE_MAG` sensör yöneticisine iletiliyor. Tanı ekranı tarama sonucunu ve güncel örnek durumunu ayrı gösteriyor. İsteğe bağlı DMA yolu varsayılan olarak kapalı. |
| ARM ve failsafe | Normal ARM güncel preflight ve fiziksel RC gerektiriyor. `EN_RC=0` normal ARM'ı kapatıyor. Aynı güvenlik kararı kullanılıyor. `ARM_DENIED` nedeni ve bit maskesi son isteği açıklıyor. Kritik batarya, zamanlama, watchdog ve eyleyici arızaları zorla aşılamıyor. |
| Force Arm | Yalnız PWM özellikli profilde, fiziksel köprü ve güncel preflight bilgisiyle sınırlı masa oturumu. Gaz komutu minimumda tutuluyor. Köprü çıkarıldığında oturum bitiyor. Köprü, çıkışsız `pico_bench` profilini açamaz. |
| MAVLink | Yeni bağlantıda heartbeat ve parametre süreci yenileniyor. Parametre yazma ile kalıcı kaydetme ayrı onaylanıyor. Komut ve hedef eşleşmesi denetleniyor. Sürüm, RC ve sensör durumu kartın mesajlarından okunuyor. |
| Configurator | Bağlantı eskidiğinde ARM durumu bilinmiyor olarak gösteriliyor. Son alınan sağlıklı görünüm korunmuyor. Aynı parametre listesi tekrar geldiğinde giriş kartları korunuyor. Arayüz çizimi gruplanıyor. Komut, sağlık ve ACK kontrolleri bekletilmiyor. |
| PWM | Servo hizmeti yalnız DISARM durumunda açık bir istekle başlayabilir. Yüzey, 1.000–2.000 µs darbe ve 100–1.500 ms süre sınanıyor. Gaz kanalı reddediliyor. Ters çevrilmiş yüzeylerde de hareket sınırları uygulanıyor. |
| Depolama | Flash işleminde aynı anda ikinci yazıcı reddediliyor. Kesilmiş yazım ve sayaç taşmasında önceki sağlam kayıt korunuyor. FIFO sırası ve Blackbox kuyruk kayıpları denetleniyor. |
| GPS | Gerçek kayıtlarla GGA, kalite ve zaman aşımı, hedef, home, yatay çit ve pilot önceliği sınandı. Varsayılan `EN_GPS=0`. Etkinleştirildiğinde dağıtılan yazılım yönlendirme kararını yalnızca izler. [Ayrıntılı doğrulama](GPS_AUTONOMY_VALIDATION.md) |

## Kart üzerindeki varsayılan uçlar

GPIO numaraları fiziksel başlık sıra numarası değildir. Ayarlanabilir uçlarda kaydedilen yapılandırma ayrıca incelenmelidir.

| İşlev | GPIO |
|---|---|
| SBUS RX | GP1, tersleyici üzerinden |
| SDA / SCL | GP4 / GP5 |
| GPS TX / RX | GP8 / GP9 |
| Telemetri TX | GP12, GP13 gelecekteki RX için ayrılmış |
| Kanatçık / irtifa / yön / gaz | GP16 / GP17 / GP18 / GP19 |
| Batarya ADC | GP26 |

## Deneyler ve gözlemler

| Gözlem | Doğrulanabilen sonuç | Kanıt yolu |
|---|---|---|
| Üç firmware profili | Üç derleme ve UF2 yükü ile ikili dosya karşılaştırmaları geçti. | `dogrulama/UF2-*.log` |
| Yerel testler | 352/352 test ve 1/1 tam bağlama testi geçti. 5 ayrı servis sıralamasında, her birinde 1.000 tekrarda ARM açıkken kayıt ve kural ihlali sıfırdı. | `native.xml`, `link.xml`, `stress.log` |
| Hata enjeksiyonu | 23 test grubunda 18 durumdan oluşan matris değerlendirildi. Bu gruplar yerel testlerle örtüşür. | `faults.json` |
| Dört uzun profil | Her biri iki saatlik sanal sürede toplam 14.400.000 kontrol çevrimi. Her birinde 480 tam parametre listesi. En uzun heartbeat aralığı 1.005 ms. | `simulasyon/*.log` |
| Sekiz arıza ve yoğunluk senaryosu | Sensörün kaybolması ve yeniden yapılandırılması, SBUS kaybı, batarya, USB kopuşu, USB yazma tıkanması ve birleşik yük denendi. | `simulate.log` |
| Bir günlük çalışma | GPS kapalı. Sanal 24 saatte 43.200.000 kontrol çevrimi, 4.320.000 PWM örneklemesi, 86.405 USB heartbeat ve 5.760 tam liste. İzlenen akışta bozuk çerçeve, sıra atlaması veya beklenmedik DISARM olmadı. | `soak/24h.*` |
| Eşzamanlı GPS | Üç profilin her birinde 660 saniyelik kayıt. Her birinin ortak kontrol penceresi 652,4 saniye. 45 tam liste, 660 heartbeat ve 1.320 GPS mesajı. En uzun heartbeat aralığı 1.005 ms, GPS mesajı aralığı 505 ms. | `navigation/*/all-modules.log` |
| GPS ve arayüz | Üç profilde toplam 33 akış. 2.370 heartbeat, 4.710 GPS mesajı ve 165 tam liste Configurator çözücüsünden geçti. Bozuk çerçeve ve sıra atlaması sıfır. | `decode.log` |
| Veri bütünlüğü | 655 GGA kaydında 11.190.675 tek bayt değişikliğinin hiçbiri kabul edilmedi. 43.885 kesilmiş cümleden sonra ayrıştırıcı tekrar hizalandı. | `nmea-integrity.log` |
| Configurator | Web paketi oluştu. 25/25 Node testi, kaynak ve paket üzerinde Chromium tanı, GPS ve yeniden bağlantı kontrolleri geçti. | `npm-test.log`, `ui-*.log`, `nav-ui-*.log`, `reconnect-*.log` |

### Servoların çalıştığına ilişkin kanıt

Cortex-M33 emülatörü, Pico 2 için derlenmiş ELF içinden seçilen işlevleri çalıştırdı. GP16–GP19 başlangıç karşılaştırma değerleri sırasıyla 1.500, 1.500, 1.500 ve 1.000 µs idi. Süreli servis komutu için 1.600 µs ve 700 ms sınandı. Komut yaşlandığında koruma ve hareketsiz duruma dönüş incelendi. Çıkışsız profilde hiç PWM dilimi açılmadı. ARM, Force Arm ve yüzey komutları reddedildi. Bu deneyin USB ve işletim sistemi çevresi modellendi. Sensör açılışının tamamı emülatörde yürütülmedi.

Sürekli profilde saniyede bir alınan 7.201 örneğin 7.143'ünde üç yüzeyin karşılaştırma değerleri aynı anda merkezden farklıydı. Modelde GP16 aralığı 1.300–1.700 µs, GP17 aralığı 1.396–1.604 µs ve GP18 aralığı 1.426–1.574 µs oldu. Bu sayılar test girdilerine verilen tepkidir. Gerçek pimde darbe, servo konumu, kumanda yönü, yük altında akım ve mekanik sınır ölçülmedi.

Standart simülasyondaki `bench` deney adı, PWM özellikli denetleyiciye sanal servis isteği gönderilmesini anlatır. **Dağıtılan `pico_bench` imajında PWM tamamen kapalıdır.** GPS deneyindeki `bench` profili bu çıkışsız davranışı denetler.

### Kesintiler ve yeniden bağlantı

Beş saniye kesilen sanal USB hattında heartbeat aralığı 5.970 ms'ye yükseldi. Sekiz saniyelik tek yönlü yazma tıkanmasında 8.960 ms, birleşik yükte en fazla 9.000 ms ölçüldü. Bu senaryolarda kesintiler tasarım gereği oluşturuldu. Uygulamanın eski durumu silmesi, denetim döngüsünün sürmesi ve akışın geri dönmesi incelendi. Bilgisayarın ya da kablonun hiç kopmayacağı sonucuna varılamaz.

İlk arayüz koşusunda yoğun yük altında tekrar çizimler birikti. İkinci koşuda önceki düzeltmenin ardından kısa gecikmeler gözlendi. Ayrıca tek yönlü kesintiden sonra kart, bilgisayardan hâlâ mesaj aldığı için sürümü kendiliğinden tekrar duyurmuyordu. Configurator artık değişmeyen formu koruyor ve gerekiyorsa yalnızca sürüm mesajını istiyor. İlk duyuru için üç saniye bırakılıyor. En fazla iki okuma isteği yapılır. Sürüm profili gelene kadar normal ARM, Force Arm ve servo testi kilitli kalır. DISARM kullanılabilir. Sonuç [sürüm kararında](FINAL_RELEASE_GATE.md) ayrıntılıdır.

### Sınırlar

- USB, I²C cihaz kayıtları, SBUS, ADC, PWM yazmaçları ve zaman sanal çevre birimleriyle modellendi. Yazılım, modül durumlarını ve kart heartbeat'ini kendi üretim yolundan çıkardı. GPS girdisi yayımlanmış alıcı kayıtlarından okundu. Hiçbir simülasyon fiziksel bağlantıyı kanıtlamaz.
- Bir günlük simülasyonda GPS, SD ve IMU DMA yolu kapalıydı. Uzun GPS kaydında kontrol MANUAL kaldı. Hareketli yönlendirme deneyleri ayrı, kısa senaryolardır. Gerçek çift çekirdek zamanlaması, USB sürücüsü, besleme düşümü ve uçuş dinamiği bu modelin dışındadır.
- FreeRTOS bağımlılığının `portmacro.h` dosyası `volatile` artırma ve azaltma uyarıları verdi. Derlemeler tamamlandı. GGA bozulma testinde AddressSanitizer ve UndefinedBehaviorSanitizer çalıştı. LeakSanitizer bu yürütme ortamında çalışamadığı için devre dışı bırakıldı.
- Tarayıcı testleri gerçek Chromium ve bellek içindeki seri taşıma ile yapıldı. Electron masaüstü kurulumu, fiziksel Web Serial sürücüsü, Windows ve macOS seri portları bu deneyde incelenmedi.

### Tekrar çalıştırma

Kaynak kökünden aşağıdaki komutlar kullanılabilir. [Deney kılavuzu](../tools/simulation/README.md) diğer gereksinimleri açıklar. Ham, uzun süreli standart USB akışları yeniden üretilebilir. Kaynak ZIP içinde çizelgeler, çözümleme sonuçları ve daha küçük GPS akışları yer alır.

```bash
pio run -e pico
pio run -e pico_bench
pio run -e pico_usb_smoke
pio test -e native
pio test -e native_link
npm --prefix tools/aeropico-configurator run build
npm --prefix tools/aeropico-configurator test
CHECK_ELF=1 bash tools/simulation/run-all.sh
bash tools/simulation/run-navigation.sh
OUT=tools/simulation/out/navigation STALL_CAPTURE=tools/simulation/out/stall.bin python3 tools/aeropico-configurator/tests/reconnect.py
bash tools/simulation/soak.sh
git diff --check
```

Genel pervane güvenliği ve yüzey yönü kontrolü için [ArduPilot Plane kurulum uyarıları](https://ardupilot.org/plane/docs/guide-four-channel-plane.html) incelenebilir. AeroPico ayarları ve bu deneyin kabul ölçütleri bu depoya aittir.
