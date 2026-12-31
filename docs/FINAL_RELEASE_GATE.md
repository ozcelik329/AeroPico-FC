# RC6 sürüm kararı

**BENCH_READY · 31 Aralık 2026 · `codex/rc6-pio-dma`**

Yazılım masa doğrulaması aşamasında. Pico 2 üzerinde ölçülmüş çıkış, gerçek sensör ve bağlantı sürekliliği, HIL ve uçuş kaydı bulunmuyor. RC6 çalışmasında fiziksel aygıta komut gönderilmedi.

| Profil | İşlev |
|---|---|
| `pico_usb_smoke` | USB CDC tanısı ve watchdog. Uçuş görevleri, MAVLink ve servo çıkışları yok. |
| `pico_bench` | Tanı ve yapılandırma. PIO0 servo çıkışları, ARM, Force Arm ve servo testi kilitli. |
| `pico` | Dört PIO0 çıkışı açılışta etkinleşebilir. GP19 için minimum darbe, ESC'nin fiziksel olarak enerjisiz olduğu anlamına gelmez. |

**Açık doğrulamalar** arasında logic analyzer ile GP16–GP19 zamanları, eşzamanlı kanal güncellemesi, DISARM sınırı, mekanik yön ve hareket aralığı, DMA zaman aşımı, fiziksel I²C kesintisinden kurtarma ve USB kopma sonrası davranış bulunuyor. İlk elektriksel ölçümlerde motor, ESC ve pervane ayrılmış olmalıdır. Fiziksel deneme öncesinde [sürüm raporundaki](V1_RELEASE_REPORT.md) kapsamı ve [bağımsız incelemeyi](RC6_INCELEME.md) okuyun.

---

# RC5 arşivi

## RC5 sürüm kararı

**BENCH_READY** · 31 Aralık 2026 · `codex/v1-gps-autonomy`

Bu karar, cihaz üzerinde ilk tanı aşamasına geçilebileceğini belirtir. **Kartta çalıştığı, servoların hareket ettiği veya uçağın güvenli uçacağı doğrulanmadı.** İlk kontrol için `pico_bench` profilinde PWM, ARM ve servo komutları kilitlidir. Normal `pico` imajı açılışta çıkış üretebilir.

## Kabul tablosu

| Denetim | Sonuç | Kapsam |
|---|---|---|
| Üç PlatformIO profili | GEÇTİ | `pico`, `pico_bench`, `pico_usb_smoke` derlendi ve her UF2 aynı derlemenin ikili dosyasıyla karşılaştırıldı. |
| Uçuş yazılımı | GEÇTİ | 352 yerel test, bir tam bağlama testi, hata enjeksiyonu ve servis sıralaması sınamaları. |
| Yazılım üzerinden PWM | GEÇTİ | ARM ELF emülasyonunda başlangıç değerleri, komut süresi, zaman aşımı ve tanı profilindeki çıkış kilidi. |
| Eşzamanlı görevler | GEÇTİ | 12 standart senaryo ve GPS kapalı ayrı 24 saatlik sanal koşu. |
| GPS | GEÇTİ · SIL | Kayıtlı GNSS girişli 33 senaryo. Paketlenen denetleyicide otomatik yönlendirme çıkışı kapalı. |
| Configurator | GEÇTİ | Web derlemesi, 25 Node testi, kaynak ve dağıtım sayfalarında Chromium kontrolleri. |
| Tek yönlü USB kesintisi | GEÇTİ | 8 saniye tıkanma ve ardından sürüm sorgusu. Kaydedilen yanıtla 56/56 parametre ve sürüm geri geldi. |
| Kesintisiz ekran güncelliği | SINIRLI | Son paketin üç paralel tarayıcı deneyinde dört gecikmiş gösterim. Ayrıntılar aşağıda. |
| Fiziksel kart | BLOCKED | Erişilebilen seri port sayısı 0. Kart programlanmadı. |
| Fiziksel servo, ESC, HIL ve uçuş | BLOCKED | Hiçbir eyleyici çalıştırılmadı. Ölçüm veya uçuş kaydı yok. |

## Gerçek hızda ekran gözlemi

Test programı fiziksel seri port açmadan denetleyici yazılımının ürettiği baytları tarayıcıya aktardı. Bir koşu 660 saniyelik akış kullanır. Her profilde 8–658. saniyeler arasında 651 gözlem yapılır. Başlangıç ve kapanışa ait durumlar bu aralığın dışında denetlenir. Her saniye yazan durumlar, iki gözlem arasında oluşabilecek bütün kısa olayları dışlamaz.

1. İlk koşuda yoğun yük altında ekran yenilemesi geride kaldı. Heartbeat göstergesi izleme profilinde 9, bench profilinde 10 ve deneysel profilde 10 kez canlı görünmedi. Eski kapanış denetimi de tarayıcı içerik güvenlik politikasına takıldı. Bu koşu başarısız sayıldı.
2. Aynı ayar kartlarının sürekli yeniden çizilmesi önlendi. Derlemelerle birlikte üç tarayıcı çalışırken 1.953 gözlemin 8'inde son heartbeat için “2 sn önce” yazdı. Taşıyıcıdaki en uzun gönderim gecikmesi 1.448 ms idi. Bu sekiz gözlemde 56/56 parametre ve 6/6 modül görünüyordu. Bu testin kesintisiz canlı gösterim koşulu geçmedi. Zaman aşımı veya canlılık eşiği gevşetilmedi.
3. Tek yönlü kesintide profilin bilinmemesi ayrı olarak giderildi. Yeniden bağlantıda sürüm onaylanmadan ARM ve servo komutları kilitli tutuldu. Salt okunur sürüm isteği MAVLink komutu 512 ile mesaj 148'i istedi. Yanıtlar üretim yazılımından kaydedilmiş sürüm, metin ve komut onay paketleridir. Bu deney canlı fiziksel karşılıklı iletişim kurmaz.

### Son dağıtım paketi

Önce üç Chromium süreci derlemeler bittikten sonra birlikte çalıştı. Sonra aynı üç kayıt tek tarayıcıda sırayla oynatıldı. Her profil için girişler bayt düzeyinde aynıydı. Tarayıcı saati değiştirilmedi. Gönderim gecikmesi oynatıcının baytları tarayıcıya geç aktardığı süreyi gösterir. Bu ölçüm fiziksel USB gecikmesi değildir.

| Profil | Gerçek süre | Tüm ekran ölçütleri | En yüksek gönderim gecikmesi | Gecikmiş gösterim |
|---|---:|---:|---:|---:|
| Paralel · monitor | 660,04 sn | 650/651 | 1783 ms | 1 |
| Paralel · bench | 660,03 sn | 649/651 | 2195 ms | 2 |
| Paralel · active | 660,02 sn | 650/651 | 1885 ms | 1 |
| Sıralı · monitor | 660,01 sn | 651/651 | 1676 ms | 0 |
| Sıralı · bench | 660,04 sn | 651/651 | 184 ms | 0 |
| Sıralı · active | 660,13 sn | 651/651 | 389 ms | 0 |

Son paketteki paralel koşu, tüm örneklerde “Canlı” ölçütünü geçmedi. 521. saniyede üç süreçte aynı anda, 614. saniyede bench profilinde “2 sn önce” yazdı. Toplam 1.949/1.953 gözlem bütün koşulları sağladı. Sıralı koşuda 1.953/1.953 gözlem geçiş koşullarını karşıladı. İki koşuda da 56/56 parametre ve 6/6 modül görünümü korundu. Akış durunca ARM ve yönlendirme durumu temizlendi. Beklenmeyen komut veya JavaScript hatası kaydedilmedi. Deneysel `active` çıktısı yalnızca yazılımın ürettiği kayıttır.

Temiz kopyada 29 komut sıfır çıkış kodu verdi. Tek tarayıcı deneyi bittikten sonra aynı 29 kontrol yeniden geçti. Üç imaj, 33 ham navigasyon akışı ve çözülmüş simülasyon sonuçları önceki koşuyla eşleşti. Yukarıdaki uzun tarayıcı deneyleri bu 29 komuta dahil değildir. Son arayüz düzenlemesi öncesinde başlatılan üç firmware derlemesiyle düzeltme sonrasındaki derlemeler aynı UF2 içeriklerini üretti. Son kod revizyonu `ed0dc41d009cd3b5b331967ab7a93b48673c14af`. Sonraki değişiklikler yalnızca belgelerdedir.

| UF2 | SHA-256 |
|---|---|
| pico_bench | `d21c4ef0d76b920e98f41afd76addfa61772a9bd01e23877eef79688b94a6b72` |
| pico_usb_smoke | `f261069cc8dfd7f8abf57d19fbcc9d314b7031074fb59faffe21f9b54ef8cf58` |
| pico | `7ec79aecc5521f47bc1f4011575f96895979f5f62280dc8e8ba82ae6b3b29f27` |

## Kapanmayan koşullar

| Bekleyen kanıt | Beklenen gözlem |
|---|---|
| USB ve gerçek modüller | Pico 2 tanınmalı. Kartın verdiği sürüm, heartbeat ve parametre listesi izlenmeli. Kablo kesintisi ile tek yönlü tıkanma ayrı kaydedilmeli. Sensör takılı kalırken geçersiz örnek de hata üretebilmeli. |
| Gerçek çıkış ve besleme | Eyleyicilerin enerjisi ayrılmış durumdayken PWM şekli ve zamanlaması bağımsız cihazla ölçülmeli. Fiziksel hareket, yön, sınırlar ve yükte besleme ayrıca yetkin gözetim altında doğrulanmalı. |
| HIL ve uçuş dinamiği | Alıcı kaybı, güncellik kaybı, güç ve zamanlama sorunları gerçek kart üzerinde sınanmalı. Kapalı çevrim hava aracı davranışı, ağırlık merkezi, mekanik ayarlar ve gövdeye uygun denetleyici ayarları doğrulanmalı. |
| Otonomi | HIL ve saha sonuçları yok. Tek yatay hedef ve hesaplanmış dönüş, gerçek rota tamamlama ya da güvenli iniş kanıtı sağlamaz. |

İlk tanı raporu [donanım kaydında](hardware-validation-log.md), sınamalar [sürüm raporunda](V1_RELEASE_REPORT.md) ve [GPS belgesinde](GPS_AUTONOMY_VALIDATION.md) açıklanmıştır. Tarihsel kılavuzlar yerine RC5 için bu belgeler esas alınmalıdır.
