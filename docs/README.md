# AeroPico FC Docs

## RC5

[Sürüm raporu](V1_RELEASE_REPORT.md) · [GPS](GPS_AUTONOMY_VALIDATION.md) · [Son karar](FINAL_RELEASE_GATE.md) · [Kart](hardware-validation-log.md) · [Ajanlar](agent-status.md)

Önceki sürümlerin incelemeleri tarihsel kayıt niteliğindedir. Güncel davranış ve çalıştırılan testler için RC5 raporunu kullanın.

Bu klasor yalnizca aktif ve bakimi suren proje dokumanlarini tutar.

## Ana Dokumanlar

- `AeroPico_FC_Iyilestirme_Yol_Haritasi.md`: Guncel uygulanabilir yol haritasi.
- `AeroPico_FC_v0.2.0_Professional_Software_Architecture_Review.md`: Guncel mimari ve risk inceleme raporu.
- `Project_Structure.md`: Kod katmanlari ve yeni dosya ekleme kurallari.

## Test ve Operasyon

- `AeroPico_FC_Kullanma_Kilavuzu.md`: Hic bilmeyen kullanici icin kurulum, yukleme, kalibrasyon, HIL ve ucus hazirlik kilavuzu.
- `AeroPico_FC_Gelistirici_Kullanma_Kilavuzu.md`: Hic bilmeyen gelistirici icin araclar, testler, CI, GitHub CLI ve gelistirme akisi.
- `Bench_Test_Checklist.md`: Donanim masasi dogrulama listesi.
- `First_Flight_Checklist.md`: Ilk ucus oncesi ve sonrasi kontrol listesi.

## Tasarim Notlari

- `Calibration_Persistence_Research.md`: Kalibrasyon saklama tasarimi.
- `EKF_Design_Note.md`: Estimator/EKF hazirlik notlari.
- Not: Mevcut `BaroVerticalKalman` tam-durum EKF degildir; yalnizca irtifa ve dikey hiz icin 2-durumlu bir Kalman filtresidir.
- `Innovation_Backlog.md`: Ileride urun farki yaratabilecek fikirler.
- `V1_0_Remaining_Work.md`: V1.0 icin kalan mimari, guvenlik, performans ve
  fiziksel dogrulama isleri.
- `External_Review_Findings_2026-07-09.md`: Harici PDF incelemesindeki
  P0/P1/P2 bulgularinin kod dogrulamasi ve kapanis takibi.
- `AeroPico_FC_v1_0_RCI_Release_Notes.md`: v1.0.0-rc1 yazilim kapsami,
  GCS uyumlulugu ve fiziksel dogrulama ayrimi.

## Devre Disi Hazirliklar

- GPS varsayılan olarak kapalıdır. RC5’te EN_GPS kaydedilip kart yeniden başlatıldığında UART1 üzerinden GGA okunabilir. Dağıtılan derlemelerde otomatik kontrol kapalıdır.
- Harici video sistemi flight controller kapsaminda degildir; analog/dijital FPV
  ayri bir link olarak kurulmalidir.
- GP12/GP13 PIO UART hatti, USB bench dogrulamasi sonrasi harici MAVLink
  telemetry radio icin ayrilmistir.

Eski faz snapshot'lari, tarihli brainstorm dosyalari ve guncel markdown raporunun eski PDF/DOCX export'lari tutulmaz.
