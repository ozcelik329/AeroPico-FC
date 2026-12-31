# Fiziksel kart doğrulaması

**BLOCKED** · 31 Aralık 2026, 09.11.25 (UTC+03.00) · `codex/agent-hardware-validation`

Çalışma ortamında Pico 2 kartına erişilemedi. Bu gözlem, kartın kullanıcının bilgisayarına bağlı olup olmadığını veya çalışıp çalışmadığını belirlemiyor.

| Salt okunur kontrol | Gözlem |
| --- | --- |
| `pio device list --json-output` | `[]` |
| `serial.tools.list_ports.comports()` | 0 seri port |
| `/dev/ttyACM*`, `/dev/ttyUSB*`, `/dev/serial/by-id/*` | Eşleşme yok |
| `/dev/bus/usb`, `/sys/bus/usb/devices`, `/sys/class/tty` | Bu dizinler ortamda bulunmuyor. USB VID/PID okunamadı. |
| `/media` ve `/run/media` altında RP ile başlayan kullanıcı bağlama noktaları | Eşleşme yok |

Seri port açılmadı. Kart sıfırlanmadı, UF2 yüklenmedi ve cihaz komutu gönderilmedi. Servo, ESC, motor veya pervane çalıştırılmadı.

Kart üzerinde USB tanınması, gerçek MAVLink HEARTBEAT, tam parametre listesi, yeniden bağlantı ve güvenli bench yazılımının açılışı doğrulanamadı. Sensörlerin fiziksel bağlantısı, GPS alımı, PWM dalga biçimleri, servo hareketi, besleme kararlılığı, HIL ve uçuş deneyi için fiziksel kanıt yok. Yazılım testleri bu maddeleri kapatmıyor.
