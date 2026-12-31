# RC6 native derleme düzeltmesi

Başlangıç revizyonu `c66fcbc`. Bildirilen 328/331 sonucu farklı bir native test ortamına ait. Bu çalışmada GCC 14.2 ile başlangıç sürümünde 364 test geçti. Ancak I²C shim'ini tek başına derleyince uint ve sabit genişlikli tamsayı tanımlarının eksikliği görüldü. Clang 19 ön yüzü ile başlangıç kaynaklarında test_flight_safety ve test_pwm_abort dosyaları Gate enum class üzerinde kullanılan skaler atomik işlemlerde hata verdi.

- I²C shim'i kendi tamsayı tanımlarını sağlıyor. Sensör testi bu başlığı ilk sırada içeriyor.
- FlightManager preflight durumu uint8_t ile atomik okunup yazılıyor. Gate türü, değerleri, bellek sıralaması ve yaş kontrolü korundu.
- CI içinde GCC ve Clang için bağımsız shim ve FlightManager derleme kontrolü eklendi.

Doğrulama sonuçları

- GCC native 364/364, native_link 1/1.
- Clang 19 libclang ile 52 native C++ çeviri biriminin tamamında sıfır derleme tanısı (sözdizimi ve tür kontrolü). Clang ile ayrı çalıştırılabilir dosya oluşturulup test edilmedi.
- Üç Pico 2 profili derlendi ve UF2/BIN doğrulaması geçti. Üç UF2 önceki RC6 dosyalarıyla bayt düzeyinde aynı.
- ELF ve tanı profili kontrolleri, mimari kontrol, beş servis sıralaması ve 12 sistem SIL senaryosu geçti.

Gerçek kart, servo ve uçuş testi yapılmadı. PIO ve DMA sürücülerinin kaynakları değiştirilmedi.
