#include <Arduino.h>
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "esp_timer.h"

// ============================================================================
// Tugas Final Sistem Tertanam — Alt. C: Level Air Tandon (Node Sensor Hemat Energi)
// Platform : ESP32-S3 + Arduino-ESP32 Core 3.x
// Sensor   : Ultrasonik HC-SR04 (pulsa ECHO diukur dengan esp_timer)
// ============================================================================

// --- Toggle Operasi (dapat di-override via build_flags di platformio.ini) ---
// 1 = MODE REALTIME (testing/kalibrasi: update tiap ~1 detik, tanpa deep-sleep)
// 0 = MODE TUGAS RESMI (demo & ukur arus: light-sleep ±60 ms + deep-sleep 2 menit)
#ifndef MODE_REALTIME
#define MODE_REALTIME 1
#endif

// 1 = Aktifkan log Serial Monitor (115200 baud)
// 0 = Matikan log Serial untuk pengukuran arus murni tanpa overhead UART TX
#ifndef ENABLE_SERIAL_LOG
#define ENABLE_SERIAL_LOG 1
#endif

namespace Config {
constexpr uint32_t CPU_FREQ_MHZ = 80;                // 80 MHz hemat daya, APB clock tetap 80 MHz
constexpr uint32_t SERIAL_BAUD = 115200;

constexpr uint8_t TRIG_PIN = 4;
constexpr uint8_t ECHO_PIN = 5;

constexpr float JARAK_SENSOR_KE_DASAR_CM = 15.0f;    // Jarak sensor ke dasar wadah (kosong)
constexpr float JARAK_PENUH_CM = 2.0f;               // Jarak sensor ke air saat penuh (deadzone ~2 cm)
constexpr float MIN_JARAK_VALID_CM = 2.0f;           // Batas minimum spek HC-SR04
constexpr float MAX_JARAK_VALID_CM = 400.0f;         // Batas maksimum spek HC-SR04
constexpr float KECEPATAN_SUARA_CM_PER_US = 0.0343f; // ~343 m/s pada suhu ruang

constexpr uint8_t JUMLAH_PING = 5;
constexpr uint64_t ECHO_IDLE_TIMEOUT_US = 5000ULL;
constexpr uint64_t ECHO_TIMEOUT_US = 30000ULL;       // Timeout ~5 meter
constexpr uint64_t LIGHT_SLEEP_US = 60ULL * 1000ULL; // Jeda wajib ±60 ms antar-ping
constexpr uint64_t DEEP_SLEEP_US = 120ULL * 1000000ULL; // Jeda 2 menit antar-siklus
constexpr uint32_t REALTIME_DELAY_MS = 1000;
} // namespace Config

// Menyimpan jumlah siklus di RTC memory agar tetap bertahan saat deep-sleep
RTC_DATA_ATTR uint32_t g_bootCount = 0;

struct HasilPengukuran {
  float pingCm[Config::JUMLAH_PING];
  uint8_t sampelValid;
  float jarakMedianCm;
  float tinggiAirCm;
  float persentase;
  uint64_t durasiAktifUs;
  uint64_t durasiLightSleepUs;
};

void konfigurasiHardware() {
  setCpuFrequencyMhz(Config::CPU_FREQ_MHZ);

  // Set output LOW sebelum melepas gpio_hold agar pin TRIG tidak glitch saat bangun
  pinMode(Config::TRIG_PIN, OUTPUT);
  digitalWrite(Config::TRIG_PIN, LOW);
  gpio_hold_dis(static_cast<gpio_num_t>(Config::TRIG_PIN));

  pinMode(Config::ECHO_PIN, INPUT);
}

float bacaJarakSekaliCm() {
  // Pastikan jalur ECHO dalam kondisi IDLE (LOW) sebelum memicu ping baru
  const int64_t tIdleStart = esp_timer_get_time();
  while (digitalRead(Config::ECHO_PIN) == HIGH) {
    if (static_cast<uint64_t>(esp_timer_get_time() - tIdleStart) > Config::ECHO_IDLE_TIMEOUT_US) {
      return -1.0f;
    }
  }

  // Pulsa pemicu HC-SR04: LOW 2 us, HIGH 10 us, LOW
  digitalWrite(Config::TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(Config::TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(Config::TRIG_PIN, LOW);

  // Tunggu pulsa ECHO naik ke HIGH
  const int64_t tWaitStart = esp_timer_get_time();
  while (digitalRead(Config::ECHO_PIN) == LOW) {
    if (static_cast<uint64_t>(esp_timer_get_time() - tWaitStart) > Config::ECHO_TIMEOUT_US) {
      return -1.0f;
    }
  }

  // Ukur lebar pulsa HIGH dengan hardware timer
  const int64_t tEchoStart = esp_timer_get_time();
  while (digitalRead(Config::ECHO_PIN) == HIGH) {
    if (static_cast<uint64_t>(esp_timer_get_time() - tEchoStart) > Config::ECHO_TIMEOUT_US) {
      return -1.0f;
    }
  }
  const int64_t durasiUs = esp_timer_get_time() - tEchoStart;

  if (durasiUs <= 0) {
    return -1.0f;
  }

  const float jarakCm = (static_cast<float>(durasiUs) * Config::KECEPATAN_SUARA_CM_PER_US) / 2.0f;
  if (jarakCm < Config::MIN_JARAK_VALID_CM || jarakCm > Config::MAX_JARAK_VALID_CM) {
    return -1.0f;
  }
  return jarakCm;
}

void masukLightSleep(uint64_t durasiUs) {
  esp_sleep_enable_timer_wakeup(durasiUs);
  esp_light_sleep_start();
}

float hitungMedian(float* data, uint8_t count) {
  for (uint8_t i = 1; i < count; i++) {
    const float key = data[i];
    int8_t j = static_cast<int8_t>(i) - 1;
    while (j >= 0 && data[j] > key) {
      data[j + 1] = data[j];
      j--;
    }
    data[j + 1] = key;
  }

  if (count % 2 == 0) {
    return (data[(count / 2) - 1] + data[count / 2]) / 2.0f;
  }
  return data[count / 2];
}

HasilPengukuran ukurLevelAir() {
  HasilPengukuran hasil = {};
  float validPings[Config::JUMLAH_PING] = {};

  const int64_t tMulaiSiklusUs = esp_timer_get_time();

  for (uint8_t i = 0; i < Config::JUMLAH_PING; i++) {
    const float jarak = bacaJarakSekaliCm();
    hasil.pingCm[i] = jarak;

    if (jarak > 0.0f) {
      validPings[hasil.sampelValid++] = jarak;
    }

    // Jeda wajib ±60 ms antar-ping memakai light-sleep (tanpa UART TX di tengah loop)
    if (i < Config::JUMLAH_PING - 1) {
      const int64_t tSleepStart = esp_timer_get_time();
      masukLightSleep(Config::LIGHT_SLEEP_US);
      const int64_t tSleepElapsed = esp_timer_get_time() - tSleepStart;
      if (tSleepElapsed > 0) {
        hasil.durasiLightSleepUs += static_cast<uint64_t>(tSleepElapsed);
      }
    }
  }

  if (hasil.sampelValid > 0) {
    hasil.jarakMedianCm = hitungMedian(validPings, hasil.sampelValid);
    const float tinggiAirMaks = Config::JARAK_SENSOR_KE_DASAR_CM - Config::JARAK_PENUH_CM;
    hasil.tinggiAirCm = constrain(Config::JARAK_SENSOR_KE_DASAR_CM - hasil.jarakMedianCm, 0.0f, tinggiAirMaks);
    hasil.persentase = (hasil.tinggiAirCm / tinggiAirMaks) * 100.0f;
  }

  const int64_t totalUs = esp_timer_get_time() - tMulaiSiklusUs;
  if (totalUs > 0 && static_cast<uint64_t>(totalUs) > hasil.durasiLightSleepUs) {
    hasil.durasiAktifUs = static_cast<uint64_t>(totalUs) - hasil.durasiLightSleepUs;
  }

  return hasil;
}

const char* namaPenyebabBangun(esp_sleep_wakeup_cause_t cause) {
  switch (cause) {
    case ESP_SLEEP_WAKEUP_TIMER:
      return "Deep-Sleep Timer";
    case ESP_SLEEP_WAKEUP_UNDEFINED:
      return "Power-On / Reset";
    default:
      return "Lainnya";
  }
}

void cetakHasil(const HasilPengukuran& hasil, esp_sleep_wakeup_cause_t wakeupCause) {
#if ENABLE_SERIAL_LOG
  Serial.printf("\n=== Siklus #%lu | %s | Wakeup: %s | CPU: %lu MHz ===\n",
                static_cast<unsigned long>(g_bootCount),
                MODE_REALTIME ? "REALTIME" : "HEMAT ENERGI",
                namaPenyebabBangun(wakeupCause),
                static_cast<unsigned long>(getCpuFrequencyMhz()));

  for (uint8_t i = 0; i < Config::JUMLAH_PING; i++) {
    if (hasil.pingCm[i] > 0.0f) {
      Serial.printf("  Ping %u: %.2f cm\n", i + 1, hasil.pingCm[i]);
    } else {
      Serial.printf("  Ping %u: Timeout / di luar rentang\n", i + 1);
    }
  }

  if (hasil.sampelValid > 0) {
    Serial.printf("Median jarak ke permukaan : %.2f cm (%u/%u valid)\n",
                  hasil.jarakMedianCm, hasil.sampelValid, Config::JUMLAH_PING);
    Serial.printf("Estimasi tinggi air       : %.2f cm (%.1f%%)\n",
                  hasil.tinggiAirCm, hasil.persentase);
  } else {
    Serial.println("Semua ping gagal terbaca. Cek wiring sensor (TRIG=4, ECHO=5, VCC, GND).");
  }

  Serial.printf("Durasi fase               : Aktif %.2f ms | Light-Sleep %.2f ms | Deep-Sleep %llu s\n",
                static_cast<double>(hasil.durasiAktifUs) / 1000.0,
                static_cast<double>(hasil.durasiLightSleepUs) / 1000.0,
                static_cast<unsigned long long>(Config::DEEP_SLEEP_US / 1000000ULL));
#else
  (void)hasil;
  (void)wakeupCause;
#endif
}

void masukDeepSleep(uint64_t durasiUs) {
  // Tahan TRIG_PIN di posisi LOW agar tidak mengambang / false-trigger saat deep-sleep
  digitalWrite(Config::TRIG_PIN, LOW);
  gpio_hold_en(static_cast<gpio_num_t>(Config::TRIG_PIN));
  gpio_deep_sleep_hold_en();

#if ENABLE_SERIAL_LOG
  Serial.printf("Masuk deep-sleep selama %llu detik...\n\n",
                static_cast<unsigned long long>(durasiUs / 1000000ULL));
  Serial.flush();
#endif

  esp_sleep_enable_timer_wakeup(durasiUs);
  esp_deep_sleep_start();
}

void setup() {
  konfigurasiHardware();

#if ENABLE_SERIAL_LOG
  Serial.begin(Config::SERIAL_BAUD);
#endif

  const esp_sleep_wakeup_cause_t wakeupCause = esp_sleep_get_wakeup_cause();

#if !MODE_REALTIME
  g_bootCount++;
  const HasilPengukuran hasil = ukurLevelAir();
  cetakHasil(hasil, wakeupCause);
  masukDeepSleep(Config::DEEP_SLEEP_US);
#else
  (void)wakeupCause;
#if ENABLE_SERIAL_LOG
  Serial.println("\n[INFO] MODE_REALTIME aktif (update tiap ~1 detik).");
  Serial.println("[INFO] Ubah #define MODE_REALTIME menjadi 0 untuk demo resmi & ukur arus.");
#endif
#endif
}

void loop() {
#if MODE_REALTIME
  g_bootCount++;
  const HasilPengukuran hasil = ukurLevelAir();
  cetakHasil(hasil, esp_sleep_get_wakeup_cause());
  delay(Config::REALTIME_DELAY_MS);
#endif
}
