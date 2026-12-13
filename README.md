# Node Sensor Hemat Energi — Level Air Tandon (Alt. C)

Proyek **Tugas Final Sistem Tertanam (ITS)**: Node sensor pengukur level air tandon berbasis **ESP32-S3**, sensor ultrasonik **HC-SR04**, dan layar bulat **LCD TFT GC9A01 (240×240)** dengan manajemen daya **Light-Sleep** dan **Deep-Sleep** menggunakan **Arduino-ESP32 Core 3.x** (PlatformIO).

---

## Apa Saja yang Dilakukan Proyek Ini?

1. **Pengukuran Level Air Ultrasonik (HC-SR04 + Hardware Timer)**:
   - Mengirim pulsa pemicu `TRIG` (10 µs) dan mengukur lebar pulsa `ECHO` dengan presisi mikrodetik menggunakan `esp_timer_get_time()`.
   - Mengambil **5× sampel (ping)** per siklus, memvalidasi rentang bacaan (2–400 cm), lalu menghitung nilai **median** agar tahan terhadap *noise* atau *outlier* pantulan permukaan air.
   - Mengonversi jarak ke estimasi tinggi air (cm) dan persentase (%) pada wadah uji coba (tinggi total 15 cm, *deadzone* sensor penuh 2 cm).
2. **Tampilan Visual di LCD TFT GC9A01 & Serial Monitor**:
   - Menampilkan persentase level air, bar grafik indikator warna, tinggi air (cm), jarak sensor (cm), mode aktif, serta nomor siklus pada layar bulat 240×240.
   - Pada Serial Monitor (`115200` baud), menampilkan log per ping, nilai median, penyebab bangun (*wakeup cause*), serta durasi aktual fase Aktif dan Light-Sleep.
3. **Optimasi Konsumsi Daya**:
   - Menurunkan frekuensi CPU ke **80 MHz** (`setCpuFrequencyMhz(80)`).
   - Menjalankan seluruh pengukuran (5 ping + 4× Light-Sleep) sebelum menyalakan LCD/Serial pada mode hemat energi.
   - Mematikan layar dan lampu latar LCD (`DISPOFF`, `SLPIN`, `BLK = LOW`) serta mengunci level pin (`gpio_hold_en`) pada `TRIG`, `BLK`, dan `RST` selama **Deep-Sleep**.
4. **Kontrol 3 Mode Operasi via Tombol Onboard (`BOOT` / `GPIO 0` & `RST`)**:
   - **`REALTIME`** *(default saat power-on / tekan `RST`)*: LCD menyala terus, memperbarui pembacaan tiap ~1 detik (tetap memakai Light-Sleep 60 ms antar-ping).
   - **`DEEP-SLEEP 2M`** *(tekan `BOOT` 1×)*: melakukan 1 siklus ukur → menampilkan hasil di LCD selama 4 detik → mematikan LCD & masuk **Deep-Sleep 2 menit (120 detik)** secara berulang.
   - **`UKUR ARUS`** *(tekan `BOOT` 1× lagi saat hitung mundur 4 detik)*: menjalankan uji 3 fase bertahap dengan LCD dan Serial mati total (**Active 10 detik**, **Light-Sleep 10 detik**, **Deep-Sleep 120 detik**) agar arus tiap fase mudah dibaca dengan multimeter.

---

## Mengapa Proyek Ini Membutuhkan Light-Sleep dan Deep-Sleep?

### 1. Mengapa Membutuhkan **Light-Sleep** (±60 ms antar-ping)?
- **Kebutuhan Fisik Sensor**: Berdasarkan datasheet HC-SR04, diperlukan jeda minimal **±60 ms** antar-pengukuran agar gelombang ultrasonik (*echo* sisa) dari ping sebelumnya benar-benar mereda dan tidak mengacaukan pembacaan ping berikutnya.
- **Efisiensi Energi**: Jika jeda 60 ms dilakukan dengan `delay(60)`, CPU tetap menyala penuh (*idle busy-wait*) selama total 4 × 60 ms = **240 ms** per siklus. Dengan **`esp_light_sleep_start()`**, CPU ditidurkan sementara tetapi **isi RAM, variabel loop, dan akumulator hasil ping tetap tersimpan**, sehingga pengukuran ping berikutnya bisa langsung dilanjutkan dalam hitungan mikrodetik tanpa harus *reboot*.

### 2. Mengapa Membutuhkan **Deep-Sleep** (2 menit antar-siklus)?
- **Karakteristik Sistem Tandon**: Ketinggian air tandon berubah secara perlahan, sehingga pengukuran setiap **2 menit (120 detik)** sudah sangat memadai dan tidak perlu memantau terus-menerus setiap detik.
- **Penghematan Maksimal**: Dalam satu siklus ~120,25 detik, lebih dari **99% waktu** dihabiskan hanya untuk menunggu siklus berikutnya. Dengan **`esp_deep_sleep_start()`**, CPU, SRAM utama, dan periferal dimatikan total (hanya **RTC Timer** dan **RTC Memory** untuk menyimpan mode & jumlah siklus yang tetap aktif), serta LCD/backlight diputus. Hal ini menekan arus rata-rata secara drastis sehingga node sensor dapat bertahan jauh lebih lama menggunakan baterai.

---

## Wiring Rangkaian

### Sensor HC-SR04 → ESP32-S3-DevKitM-1
| Pin HC-SR04 | Pin ESP32-S3 | Keterangan |
|---|---|---|
| `VCC` | `5V` | Catu daya sensor 5 V |
| `GND` | `GND` | Ground |
| `TRIG` | `GPIO 4` | Output pemicu pulsa 10 µs |
| `ECHO` | `GPIO 5` | Input pulsa gema *(melalui pembagi tegangan 1 kΩ + 2 kΩ agar aman untuk GPIO 3.3 V)* |

### LCD TFT GC9A01 (240×240 SPI) → ESP32-S3-DevKitM-1
| Pin GC9A01 | Pin ESP32-S3 | Fungsi |
|---|---|---|
| `VCC` | `3V3` | Catu daya LCD 3.3 V |
| `GND` | `GND` | Ground |
| `SCL` | `GPIO 12` | SPI Clock |
| `SDA` | `GPIO 11` | SPI MOSI |
| `RES` | `GPIO 14` | Reset LCD |
| `DC` | `GPIO 13` | Data / Command |
| `CS` | `GPIO 10` | Chip Select SPI |
| `BLK` | `GPIO 15` | Kontrol Backlight *(dimatikan saat Deep-Sleep)* |

### Catu Daya Baterai
- 2× Baterai **18650 1200 mAh (3.7 V)** dirangkai **seri (2S ≈ 7.4 V)** → **Step-Down (Buck Converter)** disetel ke **~5.0 V** → masuk ke pin **`5V`** dan **`GND`** ESP32-S3.

---

## Hasil Pengukuran Arus Tiap Fase & Estimasi Umur Baterai (2000 mAh)

| Fase | Durasi per Siklus ($t$) | Arus Terukur ($I$) | Muatan per Siklus ($I \times t$) |
|---|---|---|---|
| Active (5 ping + olah data) | `... s` | `... mA` | `... mA·s` |
| Light-Sleep (4 × 60 ms) | `... s` | `... mA` | `... mA·s` |
| Deep-Sleep | `120.00 s` | `... mA` | `... mA·s` |

Rumus arus rata-rata ($I_{\text{avg}}$) dan estimasi umur baterai acuan **2000 mAh**:

$$I_{\text{avg}} = \frac{I_{\text{active}} \cdot t_{\text{active}} + I_{\text{light}} \cdot t_{\text{light}} + I_{\text{deep}} \cdot t_{\text{deep}}}{t_{\text{active}} + t_{\text{light}} + t_{\text{deep}}}$$

$$\text{Umur Baterai (jam)} = \frac{2000\text{ mAh}}{I_{\text{avg}}\text{ (mA)}}, \qquad \text{Umur (hari)} = \frac{\text{Umur (jam)}}{24}$$

- **Kesimpulan Estimasi Umur Baterai**: `... jam (... hari)`

---

## Cara Build, Upload, dan Monitor

```bash
# Build
pio run

# Upload ke ESP32-S3 (lepas baterai terlebih dahulu)
pio run -t upload

# Buka Serial Monitor (115200 baud)
pio device monitor
```
