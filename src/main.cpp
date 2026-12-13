#include <Arduino.h>
#include "esp_sleep.h"
#include "esp_timer.h"

// ============================================================================
// Tugas Final Sistem Tertanam — Alt. C: Level Air Tandon (Node Sensor Hemat Energi)
// Platform : ESP32-S3 + Arduino-ESP32 Core 3.x
// Sensor   : Ultrasonik HC-SR04 (pulsa ECHO, timer)
// ============================================================================

// --- Mode Operasi ---
// 1 = MODE REALTIME (untuk testing/kalibrasi: update tiap ~1 detik, tanpa deep-sleep 2 menit)
// 0 = MODE TUGAS RESMI (untuk demo & ukur arus: light-sleep ±60 ms antar-ping + deep-sleep 2 menit)
#define MODE_REALTIME     1

// --- Konfigurasi Pin HC-SR04 ---
#define TRIG_PIN          4
#define ECHO_PIN          5

// --- Konfigurasi Wadah Uji Coba (Gelas tinggi 15 cm) ---
#define TINGGI_GELAS_CM   15.0f   // tinggi total gelas dari dasar ke mulut gelas
#define JARAK_SENSOR_CM   2.0f    // jarak sensor ke permukaan air saat penuh (deadzone HC-SR04 ~2 cm)

// --- Konfigurasi Pengukuran & Sleep ---
#define JUMLAH_PING       5
#define ECHO_TIMEOUT_US   30000ULL                    // timeout 30 ms (~5 meter)
#define LIGHT_SLEEP_US    (60ULL * 1000ULL)           // jeda wajib ±60 ms antar-ping (light-sleep)
#define DEEP_SLEEP_US     (120ULL * 1000000ULL)       // jeda 2 menit antar-siklus (deep-sleep)
#define REALTIME_DELAY_MS 1000                        // jeda antar-siklus pada mode realtime

// Menyimpan jumlah siklus di RTC memory agar tidak hilang saat deep-sleep
RTC_DATA_ATTR uint32_t bootCount = 0;

// Mengukur jarak satu kali ping (cm) menggunakan pulsa ECHO & esp_timer
float bacaJarakCm() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  // Tunggu ECHO naik ke HIGH
  int64_t tStartWait = esp_timer_get_time();
  while (digitalRead(ECHO_PIN) == LOW) {
    if ((uint64_t)(esp_timer_get_time() - tStartWait) > ECHO_TIMEOUT_US) {
      return -1.0f;
    }
  }

  // Ukur durasi pulsa HIGH dengan hardware timer (mikrodetik)
  int64_t tEchoStart = esp_timer_get_time();
  while (digitalRead(ECHO_PIN) == HIGH) {
    if ((uint64_t)(esp_timer_get_time() - tEchoStart) > ECHO_TIMEOUT_US) {
      return -1.0f;
    }
  }
  int64_t durasiUs = esp_timer_get_time() - tEchoStart;

  if (durasiUs <= 0) {
    return -1.0f;
  }
  // Kecepatan suara ~343 m/s = 0.0343 cm/us (dibagi 2 karena bolak-balik)
  return (durasiUs * 0.0343f) / 2.0f;
}

// Menjalankan satu siklus pengukuran (5 ping + light-sleep ±60 ms antar-ping)
void jalankanSiklusPengukuran() {
  bootCount++;
  Serial.printf("\n=== Siklus #%lu: Pengukuran Level Air Tandon (%s) ===\n",
                (unsigned long)bootCount,
                MODE_REALTIME ? "REALTIME" : "HEMAT ENERGI");

  float totalJarak = 0.0f;
  int sampelValid = 0;

  for (int i = 0; i < JUMLAH_PING; i++) {
    float jarak = bacaJarakCm();
    if (jarak > 0.0f) {
      totalJarak += jarak;
      sampelValid++;
      Serial.printf("  Ping %d: %.2f cm\n", i + 1, jarak);
    } else {
      Serial.printf("  Ping %d: Timeout / tidak terbaca\n", i + 1);
    }

    // Jeda wajib ±60 ms antar-ping menggunakan LIGHT-SLEEP
    // (mencegah gema/echo sisa dari ping sebelumnya sekaligus menghemat daya)
    if (i < JUMLAH_PING - 1) {
      Serial.flush();
      esp_sleep_enable_timer_wakeup(LIGHT_SLEEP_US);
      esp_light_sleep_start();
    }
  }

  if (sampelValid > 0) {
    float rataJarak = totalJarak / sampelValid;
    float tinggiAirMaks = TINGGI_GELAS_CM - JARAK_SENSOR_CM; // 13.0 cm
    float tinggiAir = TINGGI_GELAS_CM - rataJarak;
    tinggiAir = constrain(tinggiAir, 0.0f, tinggiAirMaks);
    float persen = (tinggiAir / tinggiAirMaks) * 100.0f;

    Serial.printf("Rata-rata jarak ke permukaan : %.2f cm (%d/%d valid)\n",
                  rataJarak, sampelValid, JUMLAH_PING);
    Serial.printf("Estimasi tinggi air          : %.2f cm (%.1f%%)\n",
                  tinggiAir, persen);
  } else {
    Serial.println("Semua ping gagal terbaca. Cek wiring sensor (TRIG=4, ECHO=5, VCC, GND).");
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  digitalWrite(TRIG_PIN, LOW);

#if !MODE_REALTIME
  // --- MODE TUGAS RESMI ---
  // Jalankan 1 siklus pengukuran, lalu masuk DEEP-SLEEP selama 2 menit
  jalankanSiklusPengukuran();

  Serial.println("Masuk deep-sleep selama 2 menit...\n");
  Serial.flush();

  esp_sleep_enable_timer_wakeup(DEEP_SLEEP_US);
  esp_deep_sleep_start();
#else
  Serial.println("\n[INFO] Berjalan dalam MODE_REALTIME (update tiap ~1 detik).");
  Serial.println("[INFO] Ubah #define MODE_REALTIME menjadi 0 untuk mode deep-sleep 2 menit.");
#endif
}

void loop() {
#if MODE_REALTIME
  jalankanSiklusPengukuran();
  delay(REALTIME_DELAY_MS);
#endif
}
