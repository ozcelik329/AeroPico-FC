# AeroPico FC · Ölçüm ve sunum planı

**Durum** — Bu sayfa deney planıdır. Henüz gerçek karttan sonuç kaydedilmedi. [Test raporunda](TEST_RAPORU.md) bilgisayarda üretilen sonuçlar ayrıca verilmiştir.

## Araştırma sorusu

Pico 2 üzerindeki uçuş kontrol yazılımı, USB telemetrisi sürerken seçilen yüzeye süreli bir komut verip diğer çıkışları koruyabiliyor mu? Alıcı bağlantısı kesilip geri geldiğinde yeni bir kumanda hareketi olmadan motoru etkinleştiren ARM durumu yeniden oluşuyor mu?

Önce ekip kendi hipotezini, karşılaştırmayı ve kabul ölçütlerini tarih atarak yazsın. Aşağıdakiler öneridir. Sonuçları gördükten sonra ölçütler değişirse ilk ölçütleri ve değişikliğin gerekçesini de saklayın.

## 1. Elektriksel sinyal

1. [Başlangıç kılavuzunu](BASLA.html) izleyin. Pervane sökülmüş, motor ve ESC güç bağlantıları fiziksel olarak ayrılmış olsun. GP20–GP21 köprüsü takılmasın. Önce servo bağlı olmadan yalnızca sinyalleri ölçün. DISARM durumunda kalın. Ölçü aletinin giriş gerilimi sınırlarını kontrol edin.
2. Karttan okunan atamaların GP16, GP17, GP18 ve GP19 olduğunu doğrulayın. Besleme, bilgisayar, USB portu, seri hız, kart, sensörler ve pin atamalarını aynı tutun. Kalibrasyonun bitmesini bekleyin. Gaz çıkışında yalnızca ölçü aleti olsun.
3. Dört kanalı ortak zaman tabanında, tercihen en az 1 MHz örneklemeyle kaydedin. Deneme başına tek Aileron komutu verin. Önce ve sonra en az 0,5 saniye nötr bölüm kaydedin. Çıkışlar varsayılan aralıkta olmalı, test isteği 1600 µs ve 700 ms olmalı.
4. Önerilen iki koşul, normal USB telemetrisi ve telemetri sürerken parametre listesinin tekrar okunmasıdır. Aynı kayıt aralığında ikinci koşulda gerçekten parametre iletildiğini logdan doğrulayın. Sıralamayı değiştirerek onar deneme yapın. Başarısız denemeleri ve geçersiz kayıtları ayrı sayın. Ayarları deneme sırasında değiştirmeyin.
5. Lojik analizörden her değişimde dört girişin birlikte kaydedildiği CSV alın. Başlık `Time [s],GP16,GP17,GP18,GP19` olmalı. Aynı anda değişen girişler tek satırda yer almalı. [PWM aracını](tools/bench/pwm.html) yerel tarayıcıda açın. Orijinal CSV’yi ve araç çıktısını birlikte saklayın.

| Önerilen ölçüt | Hedef | Başarısızlık örneği |
|---|---|---|
| Ardışık yükselen kenarlar | 20.000 ± 100 µs | 40 ms aralık iki darbe arasında boşluk gösterir |
| GP16 genişliği | 1500 → 1600 → 1500 µs, her evrede ±10 µs | Komuttan sonra merkezde kalma |
| GP16 test süresi | 33–37 ardışık test darbesi | Kısa, bölünmüş veya süresiz hareket komutu |
| GP17 ve GP18 | 1500 ± 10 µs | Komutun başka yüzeye de gitmesi |
| GP19 | 1000 ± 10 µs | Tek bir aşımda dahi testi durdurun |
| Kanalların yükselen kenar farkı | En çok 100 µs | Bir kanalda eksik veya çok geç darbe |

Bu eşikler proje içi önerilerdir. Bir yarışma kuralı veya uçuş sertifikası ölçütü değildir. Ölçüm belirsizliği ile örnekleme hızını raporlayın. Koşul başına tüm denemeleri gösterin, başarı oranını ve en kötü sapmayı verin. Tek bir denemedeki yüzlerce darbeyi bağımsız deney olarak saymayın.

## 2. Hareket, yönelim ve bağlantı kaybı

- **Tek servo.** Enerji kesikken doğrulanmış tek yüzeye, mekanik yükten ayrılmış bir servo bağlayın. Servo modeliyle uyumlu bağımsız besleme ve ortak GND kullanın. Aynı deneyde karttan okunan pin, gerçek sinyal, hareket ve merkeze dönüşü kaydedin. Komut onayı tek başına yeterli kanıt sağlamaz. Aşırı akım, gerilim çökmesi, ısınma, titreme veya reset gözlenirse enerjiyi kesin.
- **Yönelim.** Kart düz ve hareketsizken IMU’yu yeniden kalibre edin. Referans eğimölçerle 0°, +15°, −15° ve 0° konumlarını kontrollü olarak uygulayın. Kartın raporladığı yatışı, referans farkını ve başlangıca dönüş sapmasını kaydedin. Sensörün sıcaklığını ve ölçüm süresini belirtin. Bu deney uçuşta kararlılık sonucunu vermez.
- **Alıcı kaybı.** Deneyimli bir danışman gözetiminde yalnızca kart, alıcı ve kayıt cihazı ile çalışın. Tüm aktüatörler, motor ve ESC fiziksel olarak ayrılmış olsun. Alıcının kayıpta sabit kanal değeri mi, failsafe biti mi, yoksa sinyal kesilmesi mi ürettiğini ayrıca ölçün. Kayıp öncesi, kayıp anı ve geri dönüşte ARM durumunu, GP19’u, yüzeyleri ve zamanları kaydedin. Yeniden bağlantıda çubuk eski konumdayken istemsiz ARM olmamalı. Ön kontroller geçmiyorsa kilitleri devre dışı bırakmayın. Bağlantı testini yapılmadı olarak işaretleyin.
- **Karşılaştırma.** Eski sürümün bilinen ARM hatasını gerçek motorda yeniden oluşturmayın. Yazılım karşılaştırması için [RC3](dogrulama/imu-rc3.txt) ve [RC4](dogrulama/imu-rc4.txt) aynı sentetik girdiyi kullanıyor. Yazılım testlerini [simülasyon raporundaki](SIMULASYON.html) koşullarla karşılaştırın. Gerçek donanım sonuçlarını ayrı raporlayın.

## 3. Boş kayıt formu

| Deneme | Koşul ve ayarlar | CSV / video adı | En kötü periyot ve genişlik hatası | GP19 aralığı | Hareket ve merkeze dönüş | Sonuç ve gerekçe |
|---|---|---|---|---|---|---|
| 01 | | | | | | |
| 02 | | | | | | |

Her koşu için bir satır ekleyin. Tarih, yazılım özeti, ekip üyesi, donanım modeli, besleme, ölçüm aracı ve örnekleme hızını [ayrıntılı forma](docs/HIL_Bench_Artifact_Template.md) işleyin. Ölçülmeyen hücrelere “ölçülmedi” yazın.

## 4. Jüri önünde gösterilecek kanıt

Öğrenci, kendi deneyinden bir hata kaydını seçip nedenini, sınadığı alternatifleri ve düzeltmenin etkisini anlatabilmeli. Örneğin komut kabul edildiği halde servo neden hareketsiz kalabilir? Sensörün örneklendiği an ile işlendiği an arasındaki fark açıyı nasıl etkiliyor? Gaz darbesi üretilmesi ile motorun fiziksel hareketi nasıl ayrılıyor?

Bu sürümde yapay zekâ desteğiyle kod incelemesi, firmware ve Configurator düzeltmeleri, test yazımı, emülasyon, kayıt analizi aracı ve dokümantasyon yapıldı. Öğrencinin fiilen tasarladığı, uyguladığı, test ettiği ve yorumladığı bölümleri ayrı kaydedin. [RC3 ile RC4 arasındaki değişiklikler](dogrulama/degisen-rc3-rc4.txt) bu incelemeye başlangıç sağlar. Hazır değişiklikleri öğrenci bağımsız geliştirmiş gibi sunmayın. Açıkça belirtilen destek de yarışmanın öğrencinin kendi emeği ve tamamlanmış çalışma koşulunun yerini tutmaz.

[2204-A çağrısı ve rehber](https://tubitak.gov.tr/tr/yarismalar/2204-lise-ogrencileri-arastirma-projeleri-yarismasi) · [Ön değerlendirme](https://tubitak.gov.tr/sites/default/files/2025-11/on_degerlendirme_kriterleri_2025_web.pdf) · [Bölge ve final ölçütleri](https://tubitak.gov.tr/sites/default/files/2025-11/sergi_kriterleri_2025_web.pdf)
