# RC6 eşzamanlı çalışma testi

Bu araç kart kullanmadan üretim görevlerini ve sürücüleri sanal çevre birimleriyle çalıştırır. [Sürüm kapısı](../../docs/FINAL_RELEASE_GATE.md) yazılım sonuçlarıyla donanım sınırlarını ayırır.

## Hazır kayıtları denetleme

Proje kökünde Python 3 ile çalıştırın. İlk adım için PlatformIO veya Node.js gerekmez.

```bash
python3 tools/simulation/verify.py dogrulama/simulasyon
```

## Deneyleri baştan çalıştırma

Test ortamı Linux x86-64, glibc, GNU Make, g++ 14.2, Node.js 24 ve PlatformIO Core 6.2 idi. Projeyi boşluk içermeyen bir dizine çıkarın. İlk derleme, platformio.ini dosyasındaki sabitlenmiş bağımlılıkları edinir. Kullanılan çerçeve ve kitaplıklar için önbellek veya internet gerekir. Komutlar kart programlamaz.

```bash
pio run -e pico
bash tools/simulation/run-all.sh
```

Pico 2 için derlenen kodu ayrıca sınamak için Python sanal ortamını etkinleştirip iki bağımlılığı kurun.

```bash
python3 -m venv .venv
source .venv/bin/activate
python3 -m pip install unicorn==2.1.4 pyelftools==0.33
CHECK_ELF=1 bash tools/simulation/run-all.sh
python3 tools/ci/rp2350_elf_smoke.py --report tools/simulation/out/elf-report.json
```

Çıktı klasörü varsayılan olarak `tools/simulation/out`. İsterseniz OUT ile başka konum belirleyin. ARM karşılaştırması seçilmezse doğrulama betiği bu aşamayı atladığını bildirir. Zamanlama ve günlüklere ilişkin beklentiler bu sürümün pin planı, baud hızı, simüle edilmiş sabit ADC girişi ve çalışma hızları için geçerlidir. Derleyici, kart yapılandırması veya model değişirse beklenen sonuçları yeniden değerlendirin.

Tek bir deney için simülatörü derledikten sonra aşağıdaki komutları kullanabilirsiniz.

```bash
cd tools/simulation
make -j4
bash suite.sh board
node replay.cjs ../aeropico-configurator/src/renderer/mavlink.js out/board.bin > out/replayed.json
cmp out/replayed.json out/board.json
```

## Deney düzeneği

- C++ simülasyonu ana görevleri, denetleyiciyi, sensör sürücülerini, SBUS çözümleyicisini, MAVLink, USB ve Blackbox kodunu birlikte çağırır. Her deney ayrı başlar. 5 saniye ısınmadan sonra CSV saati sıfırlanır. USB, Blackbox ve watchdog toplamları ilk açılışı da kapsayabilir. USB kuyruğu sonda boşaltılır.
- Görevler ortak sanal saatte 1 ms adımla yürür. I²C aktarım süreleri adım içinde modellenir. Zamanlayıcı aralığı 2 ms'dir. GP16–19 için PIO0 komut sözcükleri her 20 ms'de örneklenir. DISARM geçişi ve gaz komutu ayrıca 1 ms çözünürlükte karşılaştırılır. Uzun CSV dosyaları saniyede bir, 120 saniyeyi aşmayanlar 10 ms aralıkla yazılır.
- I²C modeli MPU6050, HMC5883L ve BMP085 kullanır. Her dakika 9–37. saniyeler arasında 4 saniye periyotla ±12° yatış verilir. 25 baytlık SBUS çerçeveleri her 10 ms'de bir yazılır. Yer istasyonu her saniye heartbeat ve 15 saniyede bir 56 parametrelik liste isteği üretir.
- USB çıktısı her okuma için little-endian biçiminde 32 bit zaman, 16 bit uzunluk ve veri baytları olarak yazılır. Sıfır uzunluk bağlantının kapandığını belirtir. Ham USB dosyası her çalıştırmada üretilir. ZIP boyutunu sınırlamak için hazır kayıtlarda çözülmüş mesaj sayıları, CRC ve sıra kontrolleri, zaman çizelgeleri ve günlükler bulunur.
- PIO seri hattı 57.600 baud ve bayt başına 87 PIO saat çevrimiyle modellenir. MAVLink ve Blackbox paketleri ayrı çözülür. usb_paused_samples geçici duraklatılan yayınları, pio_rate_limited radyo için daha seyrek planlanan örnekleri sayar. Sıfır kuyruk kaybı, kopuk bir hattın kesintisiz veri taşıdığı anlamına gelmez.
- ARM deneyi RP2350 ELF içinden seçilen işlevleri çağırır. Kesme ve görev sıralamasını zorlayarak PIO0 yapılandırmasını ve FIFO yazımlarını gözler. PIO komutları ayrıca `test_servo_pio` ile adım adım sınanır. Bu testin tek başına çıkış koduna güvenmeyin. JSON alanlarını ayrıca verify.py denetler.
- Gerçek USB sürücüsü, ARM çekirdeklerinin bütün olası sıralamaları, elektriksel dalgalanma, servo hareketi, mekanik yük ve uçuş dinamiği modellenmez. Standart 12 senaryoda GPS ve SD kayıt yolu kapalıdır. MPU6050 DMA etkindir. DMA modeli DREQ, sayaçlar ve veri akışını kapsar. Fiziksel veri yolu hakemliği ve IRQ gecikmeleri modellenmez. Ayrı GPS testinde kayıtlı alıcı verisi okunur.

| Profil | Süre | Girdi |
|---|---:|---|
| continuous | 7.200 sn | Sürekli ARM, kısa USB duraklamaları, 0–100 µs ek I²C gecikmesi, 997 SBUS paketinde bir eksik çerçeve |
| default | 7.200 sn | Her dakika üç servis komutu, bir ARM ve bir DISARM, manuel ve dengeleme |
| battery | 7.200 sn | Aynı çevrim ve etkin batarya takibi |
| bench | 7.200 sn | Normal pico yazılımında DISARM durumunda yalnızca servis hareketleri. Bu senaryo çıkışsız pico_bench derlemesinden ayrıdır. |
| board | 60 sn | 12–14. saniyelerde GY-87 iletişimi kapalı |
| reset | 60 sn | Aynı kesintinin sonunda sensörlerin geçici ayarları silinir |
| faults | 60 sn | SBUS sessizliği, USB kesintisi ve host tarafından yeniden açılması, sensör kesintileri |
| radio | 60 sn | 100 ms SBUS güvenlik bayrağı |
| power | 60 sn | Düşük batarya ADC girişi |
| stall | 60 sn | USB yazma kapasitesi 8 sn sıfır |
| overload | 180 sn | En yüksek yayın hızları ve 50 Hz Blackbox |
| combined | 600 sn | Yüksek yayın hızları, her dakika 2 sn sensör kesintisi ve sensör ayar kaybı, liste aktarılırken 8 sn USB tıkanması |

Dört uzun koşuda kontrolün açık olması beklenen süre tanımlıdır. Arızalı profillerde kayıtlardaki absent_when_expected_ms, normal yükteki takvime göre hesaplanır. Güvenlik nedeniyle DISARM kaldığı süre bu sayaca dahildir. Kesinti durumlarında doğrulama betiği gerçek kapanma ve geri dönüş kurallarını ayrıca denetler.

## GPS ve uzun süreli deneyler

Proje kökünden aşağıdaki komutları çalıştırın. Navigasyon deneyi, her profil için ayrı bir geçici dizinde tüm kaynakları derler. Girişler [GPSD kaydı ve lisansı](gpsd/NOTICE.txt) ile birlikte saklanır. Zaman damgası veya koordinat üretilmez. Dosya sonundan başa sararak konum süresi uzatılmaz.

```bash
bash tools/simulation/run-navigation.sh
bash tools/simulation/soak.sh
OUT=tools/simulation/out/navigation python3 tools/aeropico-configurator/tests/nav_ui.py
```

- `monitor` dağıtım davranışını modeller. `active` yalnızca yazılım modelindeki denetleyici çıkışlarını sınar. `bench` PIO0 çıkışlarının ve alarmın kapalı kaldığını doğrular.
- Her profilde konumun eskimesi, aynı UTC'nin tekrarı, çözüm kaybı, baştan çözümsüz alıcı, düşük kalite, pilot müdahalesi, eve dönüş, acil süzülüş isteği, RC kaybı, UART taşması ve eşzamanlı modüller ayrı ayrı çalışır.
- `all-modules` 655 özgün GGA cümlesini 1 Hz hızla aktarır. Her simülasyon milisaniyesinde telemetri, sensör, RC ve GPS koşullarını izler. Genel yük testi `soak.sh` GPS kapalıyken 24 saatlik denetim akışını çalıştırır.
- Arayüz deneyi için Playwright ve Chromium gereklidir. Kurulu bir Chromium kullanmak için `CHROMIUM_BIN` ayarlanabilir. `nav_ui.py` yalnızca yerel bellekteki baytları okur. Kablo veya seri aygıt açmaz.
- Paket ile gelen özet kayıtlar çevrimdışı denetlenebilir. Ham uzun USB akışları yerel komutlarla yeniden üretilir. Simülasyon süresi bilgisayarda geçen süreden farklıdır.

### Arayüzü gerçek hızında gözlemek

`OUT=tools/simulation/out/navigation python3 tools/aeropico-configurator/tests/live_replay.py` komutu üç adet 660 saniyelik kayıtla çalışır. Her profil ayrı bir Chromium sayfası açar. Tarayıcı saati değiştirilmez. Seri taşıma yalnızca bellek içinde çalışır. Masaüstüne ait bir aygıt açılmaz. Beşinci saniyede ilk GNSS cümlesi gelir. Sekizinci saniyeden 658. saniyeye kadar her saniye altı modül, parametre sayısı, ARM, heartbeat ve GPS modu denetlenir. Her profilde 651 gözlem beklenir. Kayıt bittiğinde arayüzün eski durumları temizlemesi de denetlenir.
