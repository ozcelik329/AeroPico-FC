# RC6 bağımsız kod incelemesi

31 Aralık 2026 tarihinde GitHub ana dalındaki `00d61ff` ile `19f87fc` arasındaki değişiklikleri ayrı bir çalışma dizininde inceledim. Ardından üç düzeltmeyi içeren `1b28982` sürümünü ve `dd63219` ile eklenen paket eşleştirmesini inceledim.

## İlk inceleme · 19f87fc

- Altı native test grubunda 61 test geçti. Gruplar `test_flight_safety`, `test_servo_pwm`, `test_sensor_manager`, `test_pwm_abort`, `test_servo_pio` ve `test_gps_guidance` idi. Configurator’da 29 birim testi geçti. `git diff --check` sorun bildirmedi.
- `pioasm` ile yeniden üretilen dokuz komut kaynak ağacındaki başlıkla eşleşti. 3 MHz durum makinesi saati için 60.000 çevrim, 20 ms darbe dönemine karşılık geliyor. Süre hesabı ve komut testleri fiziksel GPIO ölçümü sağlamaz.
- DMA okumasında sayaçlar, STOP, denetleyici durumu ve hata bayrakları kontrol ediliyor. Seri aktarım kesilince etkilenen ölçüm geçersiz kılınıyor. Sensör yeniden doğrulandıktan sonra süre sınırlı I²C okumasına dönülebiliyor.
- Configurator, kartın tam `FW_VERSION` duyurusundan RC numarasını alıyor. Sekiz bayta kesilmiş sürüm alanı RC numarasını tanımlamaya yetmiyor. Haritadaki ev ve hedef noktaları kartın gönderdiği koordinatlara dayanıyor.

## İlk incelemede saptananlar

1. **DISARM zamanlaması.** PIO programını bağımsız olarak adımladım. İlk yükselen kenar 2. çevrimde oluştu. 12.000. çevrimde 1.880 µs komutu verdim. Son `PULL` işlendiğinde güvenli komut hazırsa ilk üç darbe 1.000, 1.000 ve 1.000 µs oldu. Güvenli komut 59.998. çevrimde, son okumadan bir çevrim sonra hazır olduğunda sıralama 1.000, 1.880 ve 1.000 µs oldu. Durum makinesinin aldığı komut bir kez çıkabilir. Dört çıkış eşzamanlı başlıyor ancak FIFO yazmaları sıralı. Yük altında dört pini mantık analizörüyle birlikte ölçmek gerekiyor.
2. **GPS sınır bildirimi.** `GpsGuidance.cpp` bazı arıza durumlarında sınırı hesaplamadan dönüyor. `nav.js` konum sağlıklıyken `H=1 F=0` bilgisinden yanlışlıkla “İhlal yok” sonucuna varabiliyor. Bu durumda hesaplanmadığı belirtilmeli. Ayrıca `NAV_HOME` yarıçapı tam metreye yuvarlarken Configurator iki ondalık basamak kabul ediyor.
3. **DMA kaynakları ve zamanlama.** SDK’daki `dma_channel_unclaim` yalnızca sahiplik kaydını kaldırıyor. Yeni bir DMA tüketicisi eklemeden önce kanal ve bekleyen kesme durumlarının temizlendiğini sınamak gerekir. 5 ms görev aralığı ve 6 ms zaman aşımı arasında yaklaşık 1 ms pay var. Gerçek kartta işlemci ve USB yükü altındaki süreler ölçülmeli.

## İlk düzeltmeler · 1b28982

Aynı altı test grubunu ve Configurator testlerini yeniden çalıştırdım. **62/62 native ve 30/30 Configurator testi geçti.** Kaynak farkında `git diff --check` sorun bildirmedi.

- **PIO.** Yeni test 59.997. ve 59.998. çevrimlerdeki iptali ayrı ayrı doğruluyor. Son okumadan sonra işleme alınmış tek bir darbe çıkabilmesi tasarımın zamanlama sınırı olarak sürüyor.
- **GPS.** İzleme profilinde `stale` ve `rc` senaryolarını baştan çalıştırdım. Kayıtlı NMEA girdisiyle üretilen `stale` akışındaki dört `NAV_HOME` bildirimi `300.50 V=1` taşıdı. Konum eskiyince bir sonraki bildirim `300.50 V=0` taşıdı. Yarıçap korundu. Arayüz artık sınır hesabı doğrulanmadığında “Doğrulanmadı” gösteriyor. `NAV` ve `NAV_HOME` ayrı paketlerde taşındığından tek paket kaybında iki bildirimin aynı ölçüme ait olduğu bu aşamada kesinleştirilemiyordu.
- **DMA.** Kanalı bırakmadan önce SDK temizliği çağrılıyor. Okuma ve yazma hata bitlerine tetikleme yapmayan yazmaç üzerinden temizleme değeri yazılıyor. Testte iki kanalın temizleme çağrılarını ve yazılan değerleri, SDK başlıklarında ise bit konumlarını kontrol ettim. Zamanlama payı için kart ölçümü gerekiyor.

## Son değerlendirme · dd63219

Firmware değişmedi. Configurator, ev ve hedef koordinatlarını artık MAVLink sıra numarasına ve bildirimin geliş süresine göre eşleştiriyor. **31/31 Configurator testi geçti.** Aynı `stale` kaydını uygulamanın MAVLink ayrıştırıcısıyla yeniden okudum. Dört geçerli sınır hesabı ile bir hesaplanmamış sınır bildirimi doğru ayrıldı.

- Dört ardışık rapor çiftinde ikinci `NAV` paketini atladım. Yeni ev ve hedef koordinatları önceki rapora bağlanmadı.
- Kayıttaki ileti metinleriyle 256 olası başlangıç sıra numarasını denedim. 255 → 0 → 1 geçişi dâhil tüm diziler eşleşti. 500 ms gecikmeyle gelen ev noktası reddedildi.

İncelemede saptanan GPS gösterimi ve DMA kanal temizliği sorunları bu yazılım testlerinde giderildi. PIO’nun son okuma sınırı ve gerçek karttaki zamanlama ölçümleri hâlâ geçerli iki kısıt.

Bu incelemede karta erişilmedi. HIL, servo hareketi, ESC tepkisi, gerçek GPS alımı ve uçuş doğrulanmadı.
