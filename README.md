# Node Sensor Hemat Energi — Level Air Tandon (Alt. C)

Proyek **Tugas Final Sistem Tertanam (ITS)**: Node sensor pengukur level air tandon berbasis **ESP32-S3** dan sensor ultrasonik **HC-SR04** dengan strategi manajemen daya **Light-Sleep** dan **Deep-Sleep** menggunakan **Arduino-ESP32 Core 3.x** (PlatformIO).

## Spesifikasi Tugas (Alternatif C)

| Komponen / Parameter | Spesifikasi |
|---|---|
| Mikrokontroler | ESP32-S3-DevKitM-1 |
| Framework | Arduino-ESP32 Core 3.x (`pioarduino`) |
| Sensor & Antarmuka | Ultrasonik HC-SR04 (pulsa `ECHO` diukur dengan hardware timer `esp_timer_get_time`) |
| Light-Sleep | Jeda wajib **±60 ms** antar-ping (5 ping per siklus) |
| Deep-Sleep | Jeda **2 menit (120 detik)** antar-siklus pengukuran |
| Target Analisis | Pengukuran arus tiap fase & estimasi umur baterai **2000 mAh** |

## Wiring HC-SR04 ke ESP32-S3

| Pin HC-SR04 | Pin ESP32-S3 | Keterangan |
|---|---|---|
| `VCC` | `5V` | Catu daya sensor (atau `3V3` jika memakai versi HC-SR04P / 3.3V) |
| `GND` | `GND` | Ground |
| `TRIG` | `GPIO 4` | Output pemicu pulsa 10 µs |
| `ECHO` | `GPIO 5` | Input pulsa gema *(gunakan pembagi tegangan 1 kΩ + 2 kΩ jika sensor 5V agar aman untuk GPIO 3.3V)* |

## Strategi Hemat Energi & Optimasi Kode

1. **Light-Sleep (±60 ms antar-ping)**:
   - Datasheet HC-SR04 mensyaratkan jeda minimal ~60 ms antar pengukuran agar gema ultrasonik dari ping sebelumnya benar-benar mereda sebelum ping berikutnya dikirim.
   - Dibanding memakai `delay(60)` (CPU tetap aktif penuh), `esp_light_sleep_start()` menidurkan CPU sambil tetap mempertahankan isi RAM dan state program (variabel loop & buffer ping) sehingga bisa langsung melanjutkan ping berikutnya.
2. **Deep-Sleep (2 menit antar-siklus)**:
   - Level air tandon berubah secara perlahan, sehingga pengukuran setiap 2 menit sudah memadai.
   - `esp_deep_sleep_start()` mematikan CPU, RAM utama, dan periferal (hanya RTC timer & RTC memory `g_bootCount` yang aktif), menekan konsumsi arus hingga orde mikroampere.
3. **Optimasi Efisiensi & Keandalan**:
   - **Frekuensi CPU 80 MHz** (`setCpuFrequencyMhz(80)`): menurunkan arus fase aktif secara signifikan dibanding 240 MHz sambil menjaga APB clock 80 MHz untuk akurasi timer & UART 115200.
   - **Tanpa `delay()` saat boot & tanpa UART TX di tengah loop ping**: seluruh 5 ping dan 4 light-sleep diselesaikan terlebih dahulu sebelum mencetak ke Serial, menghindari pemborosan waktu bangun serta `Serial.flush()` berulang.
   - **GPIO Hold pada `TRIG_PIN`** (`gpio_hold_en` + `gpio_deep_sleep_hold_en`): menjaga pin trigger tetap `LOW` selama deep-sleep agar tidak mengambang / memicu sensor secara tidak sengaja.
   - **Median Filtering & Validasi Rentang (2–400 cm)**: lebih tahan terhadap *outlier* pantulan air dibanding rata-rata biasa, serta mengecek kondisi *idle* pin `ECHO` sebelum memicu ping.
   - **Pembacaan Wakeup Cause & Durasi Fase Otomatis**: Serial Monitor langsung menampilkan penyebab bangun (*Power-On / Reset* vs *Deep-Sleep Timer*) serta durasi aktual fase Aktif dan Light-Sleep tiap siklus untuk memudahkan perhitungan umur baterai.

## Toggle Konfigurasi di `src/main.cpp`

Di bagian atas [`src/main.cpp`](src/main.cpp) (bisa juga di-override via `build_flags` di [`platformio.ini`](platformio.ini)):

- `#define MODE_REALTIME`
  - `1` — **Mode Realtime (Testing/Kalibrasi)**: menjalankan 5 ping + light-sleep 60 ms dan menampilkan hasil terus-menerus tiap ~1 detik di Serial Monitor (`115200` baud).
  - `0` — **Mode Tugas Resmi (Demo & Ukur Arus)**: menjalankan 1 siklus pengukuran (5 ping + light-sleep 60 ms) lalu langsung masuk **deep-sleep 2 menit**.
- `#define ENABLE_SERIAL_LOG`
  - `1` — Mengaktifkan output Serial Monitor (`115200` baud).
  - `0` — Mematikan log Serial untuk pengukuran arus murni tanpa overhead UART TX.

Parameter geometri wadah di `namespace Config` ([`src/main.cpp`](src/main.cpp)):
- `JARAK_SENSOR_KE_DASAR_CM` (`15.0f`): jarak dari sensor ke dasar wadah saat air kosong.
- `JARAK_PENUH_CM` (`2.0f`): jarak dari sensor ke permukaan air saat penuh (deadzone HC-SR04 ~2 cm).

## Cara Build, Upload, dan Monitor

Pastikan PlatformIO CLI / ekstensi PlatformIO terpasang:

```bash
# Build
pio run

# Upload ke ESP32-S3
pio run -t upload

# Buka Serial Monitor (115200 baud)
pio device monitor
```

> Sesuaikan `upload_port` dan `monitor_port` di [`platformio.ini`](platformio.ini) dengan port COM board kamu.

## Template Perhitungan Umur Baterai (2000 mAh)

Isi hasil pengukuran arus dengan multimeter / PPK2 / INA219 pada mode `#define MODE_REALTIME 0` (gunakan nilai durasi fase Aktif & Light-Sleep yang tercetak di Serial Monitor):

| Fase | Durasi per Siklus ($t$) | Arus Terukur ($I$) | Muatan per Siklus ($I \times t$) |
|---|---|---|---|
| Active (boot + 5 ping + serial) | `... s` *(lihat log)* | `... mA` | `... mA·s` |
| Light-Sleep (4 × 60 ms) | `~0.24 s` | `... mA` | `... mA·s` |
| Deep-Sleep | `120.00 s` | `... mA` | `... mA·s` |

Rumus arus rata-rata dan estimasi umur baterai:

$$I_{\text{avg}} = \frac{I_{\text{active}} \cdot t_{\text{active}} + I_{\text{light}} \cdot t_{\text{light}} + I_{\text{deep}} \cdot t_{\text{deep}}}{t_{\text{active}} + t_{\text{light}} + t_{\text{deep}}}$$

$$\text{Umur Baterai (jam)} = \frac{2000\text{ mAh}}{I_{\text{avg}}\text{ (mA)}}, \qquad \text{Umur (hari)} = \frac{\text{Umur (jam)}}{24}$$
