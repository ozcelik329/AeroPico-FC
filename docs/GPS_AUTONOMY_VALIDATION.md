# RC6 GPS ve yönlendirme doğrulaması

**31 Aralık 2026 · Otomatik uçuş çıkışları dağıtılan firmware'de kapalıdır.**

GPS varsayılanı `EN_GPS=0`. Alıcı verisi için UART1 GP9 RX, 9.600 baud NMEA GGA kullanılır. GP8 ve GP9 ayrılmış olmalıdır. Değiştirilen modül ayarları flash belleğe kaydedilip kart yeniden başlatıldığında uygulanır. `pico` ve `pico_bench` profillerinde yönlendirme hesabı yalnız izlenebilir. Testlerde geçen `active` seçeneği yalnız yazılım simülasyonunda kullanıldı.

## Harita

- Geçerli GPS ölçümleri son 120 örnekle sınırlı bir iz oluşturur. Bağlantı ve konum eskidiğinde geçerli konum gösterimi kaldırılır. Harita kuzey yukarı yerel bir ızgaradır.
- `NAV_HOME` ve `NAV_WP` gerçek karar anındaki koordinatları 10⁻⁷ derece biriminde taşır. Konumdan bir ev noktası türetilmez. Haritadaki hedefi kartın doğruladığı değer belirler. Hedef değişikliği yalnız DISARM durumunda yapılabilir.
- Yarıçap iki ondalık basamakla iletilir. `V=0` sınırın hesaplanamadığını belirtir. Koordinatlar yeni NAV raporundan sonra en fazla 500 ms içinde ve beklenen MAVLink paket sırasında kabul edilir. Eksik rapor, arıza veya yetersiz konum kalitesinde “İhlal yok” onayı verilmez.
- Sınır bilgisi yalnız yatay mesafeyi kapsar. Yön oku yer izini gösterir. Alıcı hareket etmiyorsa burun yönünün kanıtı değildir.

Üç profilin her birinde 11 senaryo geçti. Her 660 saniyelik tüm modüller simülasyonunda 660 heartbeat ve 1.320 GPS iletisi üretildi. Eski veya geçersiz veri, yinelenen cümle, düşük kalite, pilot müdahalesi, RC kaybı, UART taşması, eve dönüş ve süzülüş ayrı incelendi. Tam sonuçlara [bağımsız kayıttan](RC6_BAGIMSIZ_SIL.md) ulaşılabilir. Kartta GPS alımı, uçuş dinamikleri ve otonom uçuş için HIL veya saha kaydı yoktur.

---

# RC5 arşivi

## AeroPico FC RC5 · GPS ve yönlendirme doğrulaması

31 Aralık 2026 · RP2350 · `codex/v1-gps-autonomy`

**Sınır** – Dağıtılan yazılımlarda otomatik yönlendirme çıkışları kapalıdır. Configurator'da AUTO veya RETURN_HOME görünmesi bir yönlendirme hesabını bildirir. Uçağın o hedefe döneceğine dair kanıt oluşturmaz. Fiziksel GPS, HIL ve uçuş doğrulaması bekliyor.

## Hangi veri kabul ediliyor?

Varsayılan `EN_GPS=0`. Modül yapılandırması etkinleştirilip kart yeniden başlatıldığında UART1, GP9 RX ve GP8 TX uçlarını 9600 baud ile kullanır. Hatalı pin atamaları ve devre dışı UART sağlıklı GPS olarak raporlanmaz. GPS gerekli seçildiğinde normal ARM için geçerli konum aranır.

| Denetim | Karar |
|---|---|
| NMEA | GGA cümlesinin uzunluğu, karakterleri, XOR sağlama toplamı, UTC ve sayısal alanları denetlenir. Kalite 1, 2, 4 veya 5 uydu çözümü olarak kabul edilir. |
| Güncellik | Son geçerli konum yaşı 3.000 ms'ye ulaştığında kullanımı biter. Tekrarlanan UTC bu süreyi yenilemez. Yeni çözümsüz bildirimde eski konum derhal bırakılır. |
| Alıcı kuyruğu | Taşmada veya iki okuma arasındaki süre 100 ms'yi aştığında konum geçersiz kılınır ve eski baytlar temizlenir. |
| Yönlendirmeye uygunluk | En az 6 kullanılan uydu ve 0 < HDOP ≤ 2,50 gerekir. Zayıf bir ölçüm ham telemetride görülebilir. |
| Yer izi | Ardışık uygun konumlar arasında en az 8 m hareket, tutarlı UTC ve yerel zaman farkı ile 3–80 m/sn hız aranır. Başlangıca göre hesaplanan IMU yaw açısı coğrafi kuzey sayılmaz. |
| MAVLink | `GPS_RAW_INT` ile veri yok, çözüm yok veya 2D ayrımı yapılır. GGA tek başına 3D çözüm kanıtlamaz. Kullanılan uydu sayısı NAV metninde taşınır. Görüşteki uydu sayısı bilinmediğinden ilgili MAVLink alanı 255'tir. |

Bu eşikler yazılımda kullanılan seçimlerdir. Gerçek uçağın seyir hızı, rüzgâr ve alıcının gürültüsü ile doğrulanmaları gerekir. GGA kayıtları kimlik doğrulaması veya mutlak zaman güvencesi sağlamaz.

## Kumanda önceliği ve modlar

1. Home ancak gözlenen DISARM → ARM geçişinde, güncel konum, sağlıklı RC ve IMU ile kaydedilir. Geç gelen ilk konum, kalkış noktası olarak atanmaz. DISARM önceki oturumun hedefini ve home bilgisini temizler.
2. Configurator tek bir yatay hedefi RAM'e alır. Kart DISARM durumundayken `COMMAND_INT` içinde `MAV_CMD_USER_2` (31011), `MAV_FRAME_GLOBAL`, x ve y olarak derece × 10⁷, param1 olarak 50–2.000 m yarıçap kullanır. Diğer isteğe bağlı alanlar sıfırdır. Koordinatlarla yarıçapın birlikte sıfır olması silme isteğidir. ACK sonucunun ikinci alanında kaydetme için 1, silme için 2 aranır. Hedef tümüyle çit içinde olmalıdır.
3. ARM sonrası Stabilize, merkezde yatış, yunuslama ve yön dümenleri, sağlıklı yeni RC çerçeveleri ve CH9/CH10 için en az 250 ms düşük/düşük gözlemi gerekir. İstenen konum yine en az 250 ms sürmelidir. Aynı örneği tekrar okumak süreyi ilerletmez.
4. Pilot müdahalesi, ilgili çubukların merkezden 80 µs'yi aşan sapması veya Stabilize modundan çıkış yönlendirmeyi bırakır. 100 ms'ye ulaşan RC yaşı, failsafe, IMU kaybı ve kritik arızalar isteği engeller. Hata sonrası anahtarlar yüksek tutulduğunda görev kendiliğinden sürmez.

| CH9 / CH10 | Hesaplanan istek | Yazılım sınırı |
|---|---|---|
| Düşük / düşük | Manuel seçim | İstek ve kilitli dönüş bırakılır. |
| Orta / düşük | AUTO | Uygun konum, home, çit içinde tek hedef ve güncel yer izi gerekir. |
| Yüksek / düşük | RETURN_HOME | Home, uygun konum ve güncel yer izi gerekir. |
| Düşük / yüksek | EMERGENCY_GLIDE | Kanatları yatay tutma ve gazı kesme isteği üretir. Süzülüş hızı, irtifa veya iniş yönetimi içermez. |

Çit home merkezli ve yataydır. Varsayılan yarıçap 300 m'dir. Otomatik rota isteğinde sınır aşıldığında dönüş kilitlenir. Çitin içine girilmesi hedef görevini kendiliğinden sürdürmez. Hedefe 15 m kaldığında yönlendirme bırakılır. Hesaplanan yatış en çok ±15° olur. Manuel kumandada çit kontrolü ele almaz. Bu özellikler çok noktalı rota, otomatik kalkış ve iniş sağlamaz.

## Deneyin kaynağı ve kapsamı

[GPSD veri dosyaları ve izin metni](../tools/simulation/gpsd/NOTICE.txt) kaynak revizyonunu ve seçilen satırları içerir. Kayıtlardaki UTC, koordinat ve sağlama toplamı korunmuştur. BT451 kaydından çözümsüz, zayıf ve hareketli bölümler, Garmin kaydından reddedilmesi gereken kalite 8 örneği alındı. ZED-F9P kaydındaki 655 ardışık GNGGA cümlesi 1 Hz hızında bir kez okundu. Bunlar AeroPico ile toplanmış saha kayıtları değildir.

Üç ayrı yazılım profili kullanıldı. `monitor` dağıtım mantığını, `active` sadece yazılımdaki yönlendirme çıkış yolunu, `bench` ise PWM kapalı davranışı denetledi. Derleyici, yönlendirme çıkışını bench ile veya watchdog kapalıyken etkinleştirme girişimlerini reddetti. Deneysel yönlendirme içeren bir UF2 dağıtılmıyor.

| Senaryo | Ölçülen davranış |
|---|---|
| `stale`, `duplicate` | Yeni konum kesildiğinde veya aynı UTC tekrarlandığında AUTO sona erdi. Normal izleme kaydında AUTO 7.114 ms'de başladı ve 10.083 ms'de NO_FIX oldu. Bu süre boyunca çıkışa uygulanan yönlendirme 0 ms idi. |
| `loss`, `no-fix`, `weak` | Çözüm kaybı eski konumu geçersiz kıldı. Çözümsüz veya zayıf girişle otomatik rota başlamadı. |
| `pilot`, `rc`, `overflow` | Pilot müdahalesi, RC kaybı ve alıcı taşması denendi. Müdahale sonrasında kendiliğinden yeniden devreye girilmedi. |
| `rth`, `glide` | Eve dönüş isteği konum eskidiğinde bırakıldı. Acil süzülüş isteği GPS bağımsız hesaplandı. Mekanik tepki ölçülmedi. |
| `all-modules` | 660 saniyelik her akışın 652,4 saniyesinde ortak koşullar 1 ms adımla izlendi. Bu uzun kayıt MANUAL durumunu sınar. Hareketli yönlendirme deneyleri ayrı ve kısadır. |

Bir konum kaydı denetleyicinin tepkisine göre yön değiştirmediğinden bu deney kapalı çevrim uçuş kararlılığını kanıtlamaz. Geometri, çit, varış, zaman taşması ve home eksikliği için yerel testler de vardır. Gerçek alıcı ve hava aracı üzerinde zamanlama ile yön ve tepki doğrulanmadan otonomi tamamlanmış sayılmaz.

## Yeniden üretim

Proje kökünde çalıştırın. Gerekli araçlar [simülasyon kılavuzunda](../tools/simulation/README.md) listelenir. Son komut gerçek hızda üç ayrı akışı sırayla oynatır.

```bash
ASAN_OPTIONS=detect_leaks=0 bash tools/simulation/nmea-integrity.sh
export OUT="$PWD/tools/simulation/out/navigation"
bash tools/simulation/run-navigation.sh
python3 tools/aeropico-configurator/tests/list_replay.py
python3 tools/aeropico-configurator/tests/nav_ui.py
python3 tools/aeropico-configurator/tests/live_replay.py
```

Kaynak pakette `dogrulama/navigation` altında her vaka için ham akış ve görev kaydı, `dogrulama/browser-1x` altında gerçek hızdaki ekran gözlemleri bulunur. [Son değerlendirme](FINAL_RELEASE_GATE.md) sürümün kabul koşullarını açıklar.

Protokol başvuruları [GGA alan tanımları](https://help.fieldsystems.trimble.com/r780/nmea0183-messages-gga.htm) ve [MAVLink GPS_RAW_INT](https://mavlink.io/en/messages/common.html#GPS_RAW_INT).
