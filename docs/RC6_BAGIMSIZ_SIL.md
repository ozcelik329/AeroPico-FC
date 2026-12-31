# RC6 bağımsız yazılım simülasyonu

31 Aralık 2026 tarihinde `1b28982de8e05a041281ecd367c5aa496716c418` sürümünü temiz bir Git çalışma alanında yeniden derledik. Önceki test çıktılarını kullanmadık. Kod derleyicisi GCC 14.2, inceleme araçları Node.js 24.24 ve Python 3.12 idi. Tüm süreler simülasyon saatine aittir.

| Deney | Sonuç | Gözlem |
| --- | --- | --- |
| Dört adet iki saatlik senaryo | 4/4 geçti | Toplam 14.400.000 kontrol çevrimi ve 1.920 tam parametre listesi. Her profilde en uzun heartbeat aralığı 1.005 ms. |
| Arıza ve yük senaryoları | 8/8 geçti | 570.000 ek çevrim. Birleşik testte 10 DISARM sonrasında gözlenen gaz komutu her seferinde 1.000 µs değerine döndü. Kasıtlı USB duraklamasında heartbeat aralığı 9 saniyeye çıktı ve veri akışı yeniden başladı. |
| GPS ve yönlendirme | 33/33 geçti | Üç profilin her birinde 11 senaryo. Her 660 saniyelik modül testinde 1.320 GPS mesajı ve 660 heartbeat saydık. 652,4 saniyelik gözlem penceresinde en eski konum 999 ms yaşındaydı. |
| 24 saatlik dayanıklılık, GPS kapalı | Geçti | 43.200.000 kontrol çevrimi, 4.320.000 servo komut çerçevesi, 17.280.629 DMA aktarımı ve 5.760 tam parametre listesi. DMA iptali, heartbeat kopması, IMU sağlık kaybı ve watchdog aşımı görülmedi. |

İki saatlik `continuous` kaydında GP16, GP17 ve GP18 komutları 7.201 örneğin 7.102’sinde aynı anda merkezden farklıydı. MPU6050 için açılış dâhil 1.440.629 DMA aktarımı kaydedildi, iptal olmadı. Sanal `board` senaryosunda üç I²C sensörünü 12. saniyede iki saniye boyunca devre dışı bıraktık. IMU 2.081 ms boyunca sağlıksızdı. Bir DMA aktarımı iptal edildi, sensör yeniden doğrulandı ve okuma normal I²C sorgulamasıyla sürdü. 15. saniyede IMU, barometre ve manyetometre yeniden veri sağladı. Sistem DISARM durumunu korudu. Bu senaryoyu ikinci kez çalıştırdık. Günlük, CSV, ham MAVLink ve JSON dosyaları iki koşuda da bayt düzeyinde eşleşti.

`monitor` profilinde eski konum denemesinde 10.082 ms anında `NO_FIX`, pilot müdahalesi denemesinde 8.107 ms anında `OVERRIDE` kaydedildi. `monitor` ve `bench` profillerinde yönlendirme çıkışa uygulanmadı. Yalnızca simülatörün `active` profilinde yönlendirme çıkışını sınadık. GPS girdisi kayıtlı NMEA verisiydi.

33 ham GPS kaydını Configurator çözücüsüyle yeniden okuduk. Kart sürümü 22 kayıtta RC6, kalan 11 kayıtta RC6 · Bench olarak tanındı. 2.217 hedef ve 1.380 ev konumu mesajı çözüldü. `stale` denemesinde sınır yarıçapı 300,50 m olarak korundu. `monitor` ve `active` profilleri, konum eskidikten sonra 10.935 ms anındaki `NAV_HOME` mesajında sınır kontrolü yapılmadığını `V=0` ile bildirdi.

Ham kayıtlardaki 85.128 MAVLink çerçevesinde CRC hatası veya sıra kaybı görülmedi. Configurator dokuz mesaj türünü çözerek 4.710 GPS ve 33 sürüm mesajını ayrıştırdı. Kayıtlardaki 22.923 `VFR_HUD` çerçevesi bu sürümün arayüz çözücüsü kapsamı dışında kaldı.

Sistem testindeki `bench` senaryosu DISARM durumunda servis komutlarını sınar. GPS testindeki `bench` derlemesi ise `pico_bench` profilinin çıkış kilidini sınar. Bu koşuda ARM ELF karşılaştırması, fiziksel PIO dalga biçimi, gerçek sensörler, servo hareketi, HIL ve uçuş sınanmadı.

## Tekrarlama ve kanıt

PlatformIO bağımlılıkları hazırken depo kökünde çalıştırdık.

```bash
export OUT="$PWD/tools/simulation/out" JOBS=4
bash tools/simulation/run-all.sh
OUT="$OUT/navigation" bash tools/simulation/run-navigation.sh
OUT="$OUT/soak" bash tools/simulation/soak.sh
for file in "$OUT"/navigation/*/*.bin; do
    node tools/simulation/replay.cjs tools/aeropico-configurator/src/renderer/mavlink.js "$file" > "${file%.bin}.json"
done
```

SHA-256 değerleri için gruplandırılmış günlükleri ve ham kayıtları kendi türleri içinde göreli dosya adına göre `LC_ALL=C` sırasıyla, araya ayraç eklemeden birleştirdik. Derleme günlüklerini ve özetleri dışarıda bıraktık.

| Dosyalar | SHA-256 |
| --- | --- |
| 12 sistem günlüğü | `fec580d654aca92194b0974531c24f7a6514631cdc7a83f0dd02a3deb6c29a6c` |
| 33 navigasyon günlüğü | `2573dc4c66068b3a9236946e5d59f18c5b173cb5bc1ca5aaa0a19fb8c33d55b9` |
| 33 ham navigasyon kaydı (`.bin`) | `51081a5c6affa6b1e8253e68d91be2599a6ec416620cfb0b1d22d25c1dc2ca11` |
| `navigation/monitor/stale.bin` | `08f67940c777962e1ccaad699de17aa10845d71c79ed1cd75ff0dead30fbfa9d` |
| `board.log` | `432127f51cd1f1a9b27ac92f08124619db4693316eb02488f41c2db8ceddd249` |
| `soak/24h.log` | `14cc15f42ada4bc46033dfa5a4e1c130c8829b1990565f8d3fb331241036eac9` |
| `soak/24h.csv` | `e692d200388ea887e1fa86505d872aab1cf72807aa650d4107851f4d67c966e6` |
| `soak/24h.json` | `cc7b8f1a0bcc266fd50bec18e9dc5958b75beada202ad56a3257bd1411aae57b` |
