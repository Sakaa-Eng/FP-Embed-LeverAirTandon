#include <Arduino.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_GC9A01A.h>
#include "driver/gpio.h"
#include "esp_sleep.h"
#include "esp_timer.h"

enum class ModeOperasi : uint8_t {
  REALTIME = 0,
  DEEP_SLEEP_2M = 1,
  UKUR_ARUS = 2
};

namespace Config {
constexpr uint32_t CPU_FREQ_MHZ = 80;
constexpr uint32_t SERIAL_BAUD = 115200;

constexpr uint8_t BOOT_PIN = 0;
constexpr uint8_t TRIG_PIN = 4;
constexpr uint8_t ECHO_PIN = 5;

constexpr uint8_t LCD_CS_PIN = 10;
constexpr uint8_t LCD_MOSI_PIN = 11;
constexpr uint8_t LCD_SCK_PIN = 12;
constexpr uint8_t LCD_DC_PIN = 13;
constexpr uint8_t LCD_RST_PIN = 14;
constexpr uint8_t LCD_BLK_PIN = 15;
constexpr uint32_t LCD_SPI_HZ = 24000000;

constexpr float JARAK_SENSOR_KE_DASAR_CM = 15.0f;
constexpr float JARAK_PENUH_CM = 2.0f;
constexpr float MIN_JARAK_VALID_CM = 2.0f;
constexpr float MAX_JARAK_VALID_CM = 400.0f;
constexpr float KECEPATAN_SUARA_CM_PER_US = 0.0343f;

constexpr uint8_t JUMLAH_PING = 5;
constexpr uint64_t ECHO_IDLE_TIMEOUT_US = 5000ULL;
constexpr uint64_t ECHO_TIMEOUT_US = 30000ULL;
constexpr uint64_t LIGHT_SLEEP_US = 60ULL * 1000ULL;
constexpr uint64_t DEEP_SLEEP_US = 120ULL * 1000000ULL;
constexpr uint32_t REALTIME_DELAY_MS = 1000;
constexpr uint32_t PREVIEW_DEEPSLEEP_MS = 4000;
constexpr uint32_t INFO_UKUR_ARUS_MS = 2000;
constexpr uint32_t UKUR_ACTIVE_MS = 10000;
constexpr uint64_t UKUR_LIGHT_SLEEP_US = 10ULL * 1000000ULL;
constexpr uint32_t DEBOUNCE_MS = 40;
}

RTC_DATA_ATTR ModeOperasi g_mode = ModeOperasi::REALTIME;
RTC_DATA_ATTR uint32_t g_bootCount = 0;

Adafruit_GC9A01A g_tft(&SPI, Config::LCD_DC_PIN, Config::LCD_CS_PIN, Config::LCD_RST_PIN);
bool g_lcdAktif = false;
bool g_kerangkaDigambar = false;

struct HasilPengukuran {
  float pingCm[Config::JUMLAH_PING];
  uint8_t sampelValid;
  float jarakMedianCm;
  float tinggiAirCm;
  float persentase;
  uint64_t durasiAktifUs;
  uint64_t durasiLightSleepUs;
};

void konfigurasiSensor() {
  setCpuFrequencyMhz(Config::CPU_FREQ_MHZ);

  pinMode(Config::TRIG_PIN, OUTPUT);
  digitalWrite(Config::TRIG_PIN, LOW);
  gpio_hold_dis(static_cast<gpio_num_t>(Config::TRIG_PIN));

  pinMode(Config::ECHO_PIN, INPUT);
  pinMode(Config::BOOT_PIN, INPUT_PULLUP);
}

void nyalakanLcd() {
  if (g_lcdAktif) {
    return;
  }

  pinMode(Config::LCD_BLK_PIN, OUTPUT);
  digitalWrite(Config::LCD_BLK_PIN, LOW);
  gpio_hold_dis(static_cast<gpio_num_t>(Config::LCD_BLK_PIN));

  pinMode(Config::LCD_RST_PIN, OUTPUT);
  digitalWrite(Config::LCD_RST_PIN, HIGH);
  gpio_hold_dis(static_cast<gpio_num_t>(Config::LCD_RST_PIN));

  SPI.begin(Config::LCD_SCK_PIN, -1, Config::LCD_MOSI_PIN, Config::LCD_CS_PIN);
  g_tft.begin(Config::LCD_SPI_HZ);
  g_tft.setRotation(0);
  g_tft.fillScreen(GC9A01A_BLACK);
  digitalWrite(Config::LCD_BLK_PIN, HIGH);

  g_lcdAktif = true;
  g_kerangkaDigambar = false;
}

void matikanLcd() {
  if (g_lcdAktif) {
    g_tft.sendCommand(GC9A01A_DISPOFF);
    g_tft.sendCommand(GC9A01A_SLPIN);
    delay(5);
    g_lcdAktif = false;
    g_kerangkaDigambar = false;
  }

  pinMode(Config::LCD_BLK_PIN, OUTPUT);
  digitalWrite(Config::LCD_BLK_PIN, LOW);
  gpio_hold_en(static_cast<gpio_num_t>(Config::LCD_BLK_PIN));

  pinMode(Config::LCD_RST_PIN, OUTPUT);
  digitalWrite(Config::LCD_RST_PIN, HIGH);
  gpio_hold_en(static_cast<gpio_num_t>(Config::LCD_RST_PIN));
}

void masukDeepSleep(uint64_t durasiUs, bool serialAktif) {
  digitalWrite(Config::TRIG_PIN, LOW);
  gpio_hold_en(static_cast<gpio_num_t>(Config::TRIG_PIN));
  gpio_deep_sleep_hold_en();

  if (serialAktif) {
    Serial.printf("Masuk deep-sleep %llu detik...\n\n",
                  static_cast<unsigned long long>(durasiUs / 1000000ULL));
    Serial.flush();
  }

  esp_sleep_enable_timer_wakeup(durasiUs);
  esp_deep_sleep_start();
}

bool cekTombolBootDitekan() {
  if (digitalRead(Config::BOOT_PIN) != LOW) {
    return false;
  }
  delay(Config::DEBOUNCE_MS);
  if (digitalRead(Config::BOOT_PIN) != LOW) {
    return false;
  }
  while (digitalRead(Config::BOOT_PIN) == LOW) {
    delay(10);
  }
  delay(Config::DEBOUNCE_MS);
  return true;
}

bool tungguDenganCekBoot(uint32_t durasiMs) {
  const uint32_t mulaiMs = millis();
  while (millis() - mulaiMs < durasiMs) {
    if (cekTombolBootDitekan()) {
      return true;
    }
    delay(20);
  }
  return false;
}

void cetakTengah(const char* teks, int16_t y, uint8_t ukuran, uint16_t warna, uint16_t bg) {
  const int16_t lebar = static_cast<int16_t>(strlen(teks)) * 6 * ukuran;
  const int16_t x = (240 - lebar) / 2;
  g_tft.setCursor(x > 0 ? x : 0, y);
  g_tft.setTextSize(ukuran);
  g_tft.setTextColor(warna, bg);
  g_tft.print(teks);
}

void gambarKerangkaLcd(ModeOperasi mode) {
  g_tft.fillScreen(GC9A01A_BLACK);
  g_tft.drawCircle(120, 120, 117, 0x2945);
  g_tft.drawCircle(120, 120, 116, 0x2945);

  if (mode == ModeOperasi::REALTIME) {
    cetakTengah("REALTIME", 26, 2, GC9A01A_CYAN, GC9A01A_BLACK);
    cetakTengah("BOOT: DeepSleep", 200, 1, 0x8410, GC9A01A_BLACK);
  } else {
    cetakTengah("DEEP-SLEEP 2M", 26, 2, GC9A01A_YELLOW, GC9A01A_BLACK);
    cetakTengah("BOOT: Ukur Arus", 200, 1, 0x8410, GC9A01A_BLACK);
  }

  g_tft.drawRoundRect(40, 116, 160, 18, 6, GC9A01A_WHITE);
  g_kerangkaDigambar = true;
}

void tampilkanHasilLcd(const HasilPengukuran& hasil, ModeOperasi mode) {
  if (!g_kerangkaDigambar) {
    gambarKerangkaLcd(mode);
  }

  char buf[32];

  g_tft.fillRect(36, 62, 168, 42, GC9A01A_BLACK);
  if (hasil.sampelValid > 0) {
    uint16_t warna = GC9A01A_GREEN;
    if (hasil.persentase < 25.0f) {
      warna = GC9A01A_RED;
    } else if (hasil.persentase < 50.0f) {
      warna = GC9A01A_ORANGE;
    } else if (hasil.persentase >= 85.0f) {
      warna = GC9A01A_CYAN;
    }

    snprintf(buf, sizeof(buf), "%.1f%%", hasil.persentase);
    cetakTengah(buf, 68, 4, warna, GC9A01A_BLACK);

    g_tft.fillRect(43, 119, 154, 12, 0x1082);
    const int16_t fillW = static_cast<int16_t>((hasil.persentase / 100.0f) * 154.0f);
    if (fillW > 0) {
      g_tft.fillRect(43, 119, fillW, 12, warna);
    }

    g_tft.fillRect(32, 144, 176, 44, GC9A01A_BLACK);
    snprintf(buf, sizeof(buf), "Air: %.1f cm", hasil.tinggiAirCm);
    cetakTengah(buf, 146, 2, GC9A01A_WHITE, GC9A01A_BLACK);
    snprintf(buf, sizeof(buf), "Jarak: %.1f cm", hasil.jarakMedianCm);
    cetakTengah(buf, 168, 2, 0xBDF7, GC9A01A_BLACK);
  } else {
    cetakTengah("ERR", 68, 4, GC9A01A_RED, GC9A01A_BLACK);
    g_tft.fillRect(43, 119, 154, 12, 0x1082);
    g_tft.fillRect(32, 144, 176, 44, GC9A01A_BLACK);
    cetakTengah("Cek Sensor!", 154, 2, GC9A01A_RED, GC9A01A_BLACK);
  }

  g_tft.fillRect(60, 188, 120, 10, GC9A01A_BLACK);
  snprintf(buf, sizeof(buf), "Siklus #%lu", static_cast<unsigned long>(g_bootCount));
  cetakTengah(buf, 188, 1, 0x8410, GC9A01A_BLACK);
}

void tampilkanBannerFase(const char* judul, const char* fase, const char* catatan, uint16_t warna) {
  nyalakanLcd();
  g_tft.fillScreen(GC9A01A_BLACK);
  g_tft.drawCircle(120, 120, 117, warna);
  g_tft.drawCircle(120, 120, 116, warna);

  cetakTengah(judul, 64, 2, warna, GC9A01A_BLACK);
  cetakTengah(fase, 104, 2, GC9A01A_WHITE, GC9A01A_BLACK);
  cetakTengah(catatan, 142, 1, GC9A01A_CYAN, GC9A01A_BLACK);
  cetakTengah("Tekan RST -> Realtime", 168, 1, GC9A01A_YELLOW, GC9A01A_BLACK);
}

float bacaJarakSekaliCm() {
  const int64_t tIdleStart = esp_timer_get_time();
  while (digitalRead(Config::ECHO_PIN) == HIGH) {
    if (static_cast<uint64_t>(esp_timer_get_time() - tIdleStart) > Config::ECHO_IDLE_TIMEOUT_US) {
      return -1.0f;
    }
  }

  digitalWrite(Config::TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(Config::TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(Config::TRIG_PIN, LOW);

  const int64_t tWaitStart = esp_timer_get_time();
  while (digitalRead(Config::ECHO_PIN) == LOW) {
    if (static_cast<uint64_t>(esp_timer_get_time() - tWaitStart) > Config::ECHO_TIMEOUT_US) {
      return -1.0f;
    }
  }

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

const char* namaMode(ModeOperasi mode) {
  switch (mode) {
    case ModeOperasi::REALTIME:
      return "REALTIME";
    case ModeOperasi::DEEP_SLEEP_2M:
      return "DEEP-SLEEP 2M";
    case ModeOperasi::UKUR_ARUS:
      return "UKUR ARUS";
    default:
      return "UNKNOWN";
  }
}

void cetakHasil(const HasilPengukuran& hasil, esp_sleep_wakeup_cause_t wakeupCause, ModeOperasi mode) {
  Serial.printf("\n=== Siklus #%lu | %s | Wakeup: %s | CPU: %lu MHz ===\n",
                static_cast<unsigned long>(g_bootCount),
                namaMode(mode),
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
}

void jalankanUjiUkurArus() {
  g_mode = ModeOperasi::UKUR_ARUS;
  g_bootCount++;

  tampilkanBannerFase("UKUR ARUS 1/3", "ACTIVE 10 dtk", "Catat mA saat LCD mati", GC9A01A_GREEN);
  delay(Config::INFO_UKUR_ARUS_MS);
  matikanLcd();

  const uint32_t mulaiAktifMs = millis();
  while (millis() - mulaiAktifMs < Config::UKUR_ACTIVE_MS) {
    (void)bacaJarakSekaliCm();
    delay(20);
  }

  tampilkanBannerFase("UKUR ARUS 2/3", "LIGHT-SLEEP 10s", "Catat mA saat LCD mati", GC9A01A_CYAN);
  delay(Config::INFO_UKUR_ARUS_MS);
  matikanLcd();
  masukLightSleep(Config::UKUR_LIGHT_SLEEP_US);

  tampilkanBannerFase("UKUR ARUS 3/3", "DEEP-SLEEP 120s", "Catat mA saat LCD mati", GC9A01A_ORANGE);
  delay(Config::INFO_UKUR_ARUS_MS);
  matikanLcd();
  masukDeepSleep(Config::DEEP_SLEEP_US, false);
}

void jalankanSiklusDeepSleep(esp_sleep_wakeup_cause_t wakeupCause) {
  g_bootCount++;
  const HasilPengukuran hasil = ukurLevelAir();

  nyalakanLcd();
  tampilkanHasilLcd(hasil, ModeOperasi::DEEP_SLEEP_2M);
  cetakHasil(hasil, wakeupCause, ModeOperasi::DEEP_SLEEP_2M);

  const uint8_t detikTotal = Config::PREVIEW_DEEPSLEEP_MS / 1000;
  for (uint8_t sisa = detikTotal; sisa > 0; sisa--) {
    char buf[24];
    snprintf(buf, sizeof(buf), "Tidur %us", sisa);
    g_tft.fillRect(72, 46, 96, 12, GC9A01A_BLACK);
    cetakTengah(buf, 46, 1, GC9A01A_YELLOW, GC9A01A_BLACK);

    if (tungguDenganCekBoot(1000)) {
      g_bootCount = 0;
      Serial.println("\n[INFO] Beralih ke MODE UKUR ARUS 3 fase.");
      Serial.flush();
      jalankanUjiUkurArus();
    }
  }

  matikanLcd();
  masukDeepSleep(Config::DEEP_SLEEP_US, true);
}

void setup() {
  konfigurasiSensor();

  const esp_sleep_wakeup_cause_t wakeupCause = esp_sleep_get_wakeup_cause();
  if (wakeupCause != ESP_SLEEP_WAKEUP_TIMER) {
    g_mode = ModeOperasi::REALTIME;
    g_bootCount = 0;
  }

  if (g_mode == ModeOperasi::UKUR_ARUS) {
    jalankanUjiUkurArus();
  }

  Serial.begin(Config::SERIAL_BAUD);

  if (g_mode == ModeOperasi::DEEP_SLEEP_2M) {
    jalankanSiklusDeepSleep(wakeupCause);
  }

  nyalakanLcd();
  gambarKerangkaLcd(ModeOperasi::REALTIME);
  Serial.println("\n[INFO] Mode REALTIME aktif. Tekan BOOT -> Deep-Sleep 2M -> Ukur Arus | RST -> Realtime.");
}

void loop() {
  if (g_mode != ModeOperasi::REALTIME) {
    return;
  }

  g_bootCount++;
  const HasilPengukuran hasil = ukurLevelAir();
  tampilkanHasilLcd(hasil, ModeOperasi::REALTIME);
  cetakHasil(hasil, ESP_SLEEP_WAKEUP_UNDEFINED, ModeOperasi::REALTIME);

  if (tungguDenganCekBoot(Config::REALTIME_DELAY_MS)) {
    g_mode = ModeOperasi::DEEP_SLEEP_2M;
    g_bootCount = 0;
    g_kerangkaDigambar = false;
    jalankanSiklusDeepSleep(ESP_SLEEP_WAKEUP_UNDEFINED);
  }
}
