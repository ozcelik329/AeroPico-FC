# AeroPico FC · RC4 yazılım doğrulaması

30 Aralık 2026 · Raspberry Pi Pico 2, RP2350 · v1.0.0-rc4-bench

[Başlangıç sayfası](BASLA.html) · [Etkileşimli simülasyon](SIMULASYON.html) · [Yeniden çalıştırma](tools/simulation/README.md) · [Değişen dosyalar](dogrulama/degisen-rc3-rc4.txt)

**Sonuç.** RC3 raporundaki hatalar için yazılım düzeltmeleri uygulandı. Aşağıdaki senaryolar RC4 ile yeniden çalıştırıldı. İki bağımsız derlemenin ürettiği UF2 dosyaları bayt düzeyinde aynı. Yazılım gerçek bir karta yüklenmedi. Servo hareketi, fiziksel bağlantı kararlılığı ve uçuş doğrulaması için ölçüm yok.

## RC3 ile karşılaştırma

| Deney | RC3 | RC4 |
|---|---|---|
| Zamanlayıcı araya girdiğinde GP19 yazmacı | 1880 → 1000 → 1880 → 1000 µs | 1880 → 1000 → 1000 → 1000 µs |
| Düşük batarya nedeniyle DISARM | Önceki gaz değeri 2 ms daha gözlendi | 1 ms örneklemede eski değer görülmedi |
| GY-87 iletişimi 2 saniye kesildi | IMU geri geldi. Pusula ve barometre kapalı kaldı | Üç sensör geri geldi. Sistem DISARM kaldı |
| Aynı kesintide en yüksek mutlak yatış, ±12° giriş | 32,54° | 11,92° |
| Maksimum yayın talebi, 180 saniye | PIO 488.478 baytlık yazmayı reddetti. 91 Blackbox kaydı düştü | 0 reddedilen bayt, 0 düşen kayıt. Radyo yayınları ayrıca sınırlandı |
| USB yazma 8 saniye durdu | 187 paket düştü. 4 listeden 3’ü tam | 238 dönemsel mesaj duraklatıldı. 0 kuyruk kaybı, 4/4 tam liste |
| Configurator seri veriyi çözdü | ATTITUDE ve RC_CHANNELS işlenmedi | 72.032/72.032 tutum ve 36.016/36.016 RC mesajı çözüldü |
| Linux kalibrasyon geri okuması | VERIFY_FAILED | Her senaryoda doğrulandı |

**Gaz ve servo çıkışı.** Aynı PWM biriminin iki kanalı birlikte yazılıyor. DISARM geçişi bir önceki çevrimden bekleyen komutları geçersiz kılıyor. [ARM yazmaç deneyi](dogrulama/simulasyon/arm-comparison.json) zamanlayıcıyı geciktirip yazma sırasında kesmeyi devreye aldı. Eski gaz komutu bu zorlanmış sıralamada yeniden belirmedi. Bu deney olası bütün çift çekirdek sıralamalarını kapsamaz. Yazmaç güncellemesi ile fiziksel pinin değişmesi farklı zamanlarda olabilir.

**Sensörlerin geri gelmesi.** MPU6050 kimliği ve çalışma ayarları yeniden doğrulanıyor. Pusula ve barometre için kimlik, yapılandırma ve taze örnek aranıyor. Uzun veri boşluğunda önceki eğim doğrudan kullanılmıyor. En az 250 ms’lik aradan sonra üç farklı sakin örnek bekleniyor. Jiroskop hızı en çok 3°/sn, ivme büyüklüğü 1 g ±0,05 g olmalı. Bu sağlanana kadar yönelim tahmini geçersiz kalıyor. Yerçekimiyle yatış ve yunuslama toparlanabilir. Bu işlem mutlak yön ölçümü sağlamaz.

**İletişim.** Ortak 57.600 baud GP12 çıkışında tutum ve VFR_HUD en çok 10 Hz, RC 5 Hz, SYS_STATUS ve GPS durum mesajı 2 Hz. USB daha yüksek giriş ayarlarını korur. PIO alıcısı kapalı olduğu için parametre yanıtları USB isteğine döner. İki çıkışın sıra sayacı ayrıdır. Aktarım kapasitesi düştüğünde canlı verinin tamamını gecikmeli olarak oynatmak yerine dönemsel yayın duraklatılır. Kuyruk ve planlama sayaçları ayrı raporlanır. USB fiziksel olarak koparsa yarım komut, eski liste ve bağlantı durumu temizlenir. Arayüz yeni heartbeat alıp komut kuyruğu boşaldığında eksik parametre listesini en fazla üç kez ister. Eylem komutları otomatik tekrarlanmaz.

**Kalibrasyon ve batarya.** Kalibrasyon kaydındaki dolgu baytları sabitlendi. Önceki kayıtlar kendi sağlama toplamıyla doğrulandıktan sonra okunuyor. RC3’te Linux’ta görülen hata ARM emülasyonunda tekrar etmemişti. RC4’te üç dolgu değeriyle ARM kayıt ve geri okuma deneyi geçti. Batarya izleme açıkken son ölçülmüş gerilim SYS_STATUS içinde mV cinsinden gönderiliyor. Örnekte 12.002 mV okundu. Kalan kapasite ölçülmediğinde arayüz bunu bilinmiyor olarak gösterir.

## Dört bağımsız dayanıklılık deneyi

Her koşu iki **sanal** saattir. Her biri ayrı açılışla başlar. Toplam 14.400.000 kontrol adımı ve 1.440.000 dört kanallı PWM örneklemesi vardır. Beklenmedik USB kopması, geçersiz alıcı durumu, kendiliğinden güvenlik moduna geçiş, watchdog zaman aşımı veya Blackbox kaybı gözlenmedi.

| Koşu | SBUS çerçevesi | Servo servis testi | En uzun USB heartbeat arası | Tam liste |
|---|---:|---:|---:|---:|
| Sürekli kontrol ve gecikme | 719.277 | 0 | 1.030 ms | 480/480 |
| Varsayılan ayarlar | 720.000 | 360 | 1.005 ms | 480/480 |
| Batarya izleme açık | 720.000 | 360 | 1.005 ms | 480/480 |
| DISARM servis testi | 720.000 | 360 | 1.005 ms | 480/480 |

Sürekli kontrol koşusunda her 7 saniyede bir 35 ms USB beklemesi, I²C işlem başına 0–100 µs ek gecikme ve kasıtlı 723 eksik SBUS çerçevesi vardı. En uzun alıcı veri aralığı 25 ms idi. 7.201 saniyelik anlık görüntünün 7.080’inde üç servo komutu da merkezden farklıydı. GP16 için 1300–1700 µs, GP17 için 1396–1604 µs ve GP18 için 1426–1574 µs değerleri kaydedildi. Üç kanallı normal kontrol ile sırayla yapılan servis testleri ayrı ölçümlerdir.

## Sekiz kesinti ve yük deneyi

| Profil | Gözlem |
|---|---|
| board | GY-87 iletişimi kesildikten 27 ms sonra DISARM. Yeniden iletişimden sonra ilk sağlıklı IMU, barometre ve pusula örnekleri sırasıyla yaklaşık 90, 140 ve 610 ms sonra kaydedildi |
| reset | GY-87 ayarları da silindi. Üç sensör geri geldi ve yeni ARM komutu olmadan çıkışlar etkinleşmedi |
| faults | SBUS sessizliği başladıktan 495 ms sonra DISARM. Yüksek gazdaki yeni ARM isteği reddedildi. Beş saniye kapalı kalan sanal USB yeniden açıldıktan sonra veri aktı |
| radio | Alıcının güvenlik bayrağından 5 ms sonra DISARM. Tutulan yön kolu yeniden ARM oluşturmadı |
| power | Düşük ADC girişinden 155 ms sonra DISARM. Gerçek kartın güç kaybı simüle edilmedi |
| stall | USB yazma kapasitesi sıfırken canlı veri iletilemedi. En uzun heartbeat aralığı 8,125 saniye. Kuyruk taşmadı |
| overload | USB’de 50/25/10 Hz istekleri, Blackbox 50 Hz. Toplam 9.277 Blackbox kaydı çözüldü. Radyo hız planlaması nedeniyle 21.079 yüksek hızlı örnek GP12’ye ayrıca gönderilmedi |
| combined | On dakika boyunca her dakika GY-87 ayar kaybı ve 8 saniye USB tıkanması. En yüksek hız talebinde 10/10 toparlanma, 40/40 tam liste, 0 Blackbox kaybı. Her dakika yeni bir ARM komutu ayrıca gönderildi |

## Yazılım denetimleri

- [275 yerel test](dogrulama/native.xml) geçti. [Ayrı bağlantı testi](dogrulama/native.txt) geçti. Hata matrisi aynı testlerin bir bölümünü yeniden kullanır. [23 test grubu ve 18 matris maddesi](dogrulama/senaryolar.json) ayrı toplam olarak eklenmedi.
- [Beş komut sırası](dogrulama/servis-stres.txt) biner kez çalıştırıldı. Servis ve ARM çakışması ya da ARM etkinken kalibrasyon kaydı gözlenmedi.
- [Pico 2 ARM emülasyonu](dogrulama/elf-report.json) gerçek Configurator kodlayıcısıyla üç yüzeyi ayrı ayrı sınadı. Varsayılan servis isteği 1600 µs ve 700 ms idi. Gaz kanalı servis hareketine izin vermedi.
- [Configurator](dogrulama/configurator.txt) JavaScript kontrolleri, 8 test ve Chromium sanal seri port deneyi geçti. [PWM kayıt aracının 10 testi](dogrulama/pwm-analiz.txt) geçti.
- [Derleme özeti](dogrulama/derleme.txt), [simülasyon denetimleri](dogrulama/simulasyon.txt) ve [ham zaman çizelgeleri](dogrulama/simulasyon) pakettedir.

## Kalan fiziksel doğrulama

Bu yapılandırmada fiziksel GPS konum sürücüsü, SD kart ve DMA etkin değil. Testler gerçek USB kablosunu, servo yükünü, alıcı ve sensörlerin elektriksel davranışını, her iki çekirdeğin tüm olası zamanlamalarını veya uçuş dinamiğini doğrulamaz. GY-87 modeli MPU6050, HMC5883L ve BMP085 kullanır. Başka bir modül sürümünde aynı sonuç garanti edilmez.

**Motor ve ESC beslemesini ayırın, pervaneyi sökün.** İlk kontrolde kartta kaydedilmiş pinleri okuyun. Yüzeyleri DISARM durumunda tek tek deneyin. Alıcı, USB ve sensörleri birlikte çalıştırırken gerçek PWM darbelerini ve servo beslemesini ölçün. Güvenlik kilitlerini atlamayın. [Masa testi listesi](docs/Bench_Test_Checklist.md) ve [ölçüm planı](DENEY_PLANI_2204A.md) bu aşama içindir. Uçuş onayı verilmedi.
