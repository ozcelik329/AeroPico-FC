# RC6 Configurator ile eski uçuş yazılımlarının tanınması

31 Aralık 2026 · Test edilen kaynak `dd63219` · Chromium ve Playwright · **3/3 geçti**

RC6 web paketini `npm run build` ile derledim. Her sürüm için ayrı bir tarayıcı sayfası açtım. Sayfadaki Web Serial girişine ilgili yazılımın sanal USB çıkışının ilk 3.590 ms’lik bölümünü zaman sırasıyla verdim. Test için sürüm metni veya heartbeat paketi oluşturmadım.

| USB’deki tam sürüm | Kart adında görünen metin | ARM, Force Arm ve servo testi |
|---|---|---|
| `v1.0.0-rc4-bench` | AeroPico FC · RC4 · Bench | Üçü de kilitli |
| `v1.0.0-rc5` | AeroPico FC · RC5 | Üçü de kullanılabilir |
| `v1.0.0-rc5-bench` | AeroPico FC · RC5 · Bench | Üçü de kilitli |

Her kayıtta ilk bağlantıda “Sürüm bekleniyor” göründü. Tam sürüm, cihaz başlığı ve pencere başlığı aynı sürümü gösterdi. DISARM düğmesi kullanılabilirdi. Bağlantıyı kesince “Kart bekleniyor” ve “Bilinmiyor” göründü, pencere başlığı “AeroPico Configurator” oldu. Tarayıcıda JavaScript hatası görülmedi.

RC4 kaynaklarında tek sürüm etiketi `-bench` içeriyor. Configurator bu etiketi görünce korumayı uyguluyor. Düğme kilidi, eski kartın fiziksel çıkışlarının durumunu kanıtlamaz. Configurator üzerinden hareket komutu göndermedim. Kart, fiziksel USB bağlantısı ve uçuş denenmedi.

## Kayıtların kökeni

- RC4 paketindeki `src` ve `tools/simulation` dizinlerini `ec6291c` ile karşılaştırdım. Dosyalar aynıydı. Bu iki dizin GitHub geçmişindeki `316d9db` kaydıyla da aynı. Ayrı bir kopyada o sürümün kendi simülatörünü `make -j4` ile derleyip `./run default 60 rc4.csv rc4.bin` komutunu çalıştırdım.
- RC5 paketinin `dogrulama/navigation` klasöründen `monitor/stale.bin` ve `bench/stale.bin` kayıtlarını doğrudan okudum.
- Kayıt biçimi ve sanal seri bağlantı için RC6’daki `tools/aeropico-configurator/tests/nav_ui.py` dosyasının `records`, `captured_version` ve `SERIAL` yardımcılarını kullandım.

| Dosya | SHA-256 |
|---|---|
| RC4 `rc4.bin` | `f8a5e7abbf087599ac51ad971c35872c62d1cb3a9c0019167972dd143bc45135` |
| RC5 `monitor/stale.bin` | `ac19809a0eadd9d3823ff7130d95243e6d39806113434eb4fefdd50fbba0cddd` |
| RC5 `bench/stale.bin` | `a32c3e6f435d573b3b9f1dcb804466fbbe2e4f253bab2c9916452a869f819267` |
| RC6 `output/web/configurator.js` | `7d058623e1037a3b773f76e551418604d624f175c251227dafe7fb66002069c2` |
