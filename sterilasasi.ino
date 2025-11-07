/*************************************************************
  🌐 Sterilisasi UV Otomatis + Blynk IoT (Final Fix Online)
  ---------------------------------------------------------
  ✅ ESP32 + DHT11 + TCS34725 + GUVA-S12SD + RTC DS3231 + LCD + LED WS2812
  ✅ Remote start & monitor via Blynk IoT Cloud
  ✅ Stabil koneksi WiFi & Blynk (tanpa loop blocking)
*************************************************************/

// ----------------------
// ⚠️ BLYNK TEMPLATE (Harus di paling atas!)
#define BLYNK_TEMPLATE_ID "TMPL6SCmmwHST"
#define BLYNK_TEMPLATE_NAME "Sterilisasi"
#define BLYNK_AUTH_TOKEN "Bg0OpBDPWUY9VESCyVC8scCIjxs9QOkX"
// ----------------------

#define BLYNK_PRINT Serial
#include <WiFi.h>
#include <WiFiClient.h>
#include <BlynkSimpleEsp32.h>

#include <Wire.h>
#include <LiquidCrystal_PCF8574.h>
#include "DHT.h"
#include "Adafruit_TCS34725.h"
#include "RTClib.h"
#include <Adafruit_NeoPixel.h>

// WiFi credentials
char ssid[] = "wifi-iot";
char pass[] = "password-iot";

// ----------------------
// LCD I2C (SDA=16, SCL=17)
#define LCD_SDA 16
#define LCD_SCL 17
#define LCD_ADDR 0x27
LiquidCrystal_PCF8574 lcd(LCD_ADDR);
TwoWire lcdWire = TwoWire(0);

// DHT11
#define DHTPIN 4
#define DHTTYPE DHT11
DHT dht(DHTPIN, DHTTYPE);

// GUVA-S12SD (UV)
#define UV_PIN 32
const float VREF = 3.3;
const int ADC_MAX = 4095;

// TCS34725 & RTC
TwoWire sensorWire = TwoWire(1);
Adafruit_TCS34725 tcs = Adafruit_TCS34725(
  TCS34725_INTEGRATIONTIME_614MS,
  TCS34725_GAIN_1X
);
RTC_DS3231 rtc;

// Reed Switch, Relay, Buzzer
#define REED_PIN 14
#define RELAY_UV 25
#define BUZZER_PIN 18

// LED Strip WS2812
#define LED_PIN 27
#define LED_COUNT 42
Adafruit_NeoPixel strip(LED_COUNT, LED_PIN, NEO_GRB + NEO_KHZ800);

// ----------------------
unsigned long waktuMulai = 0;
bool prosesAktif = false;
bool prosesSelesai = false;
bool buzzerSudahBunyi = false;

int lcdPage = 0;
unsigned long lastUpdate = 0;
const unsigned long lcdInterval = 1500;

unsigned long sterilisasiDurationMs = 60UL * 1000UL; // default 1 menit
const uint16_t THRESHOLD_C = 200;

// Virtual Pins
#define VPIN_DURATION V0
#define VPIN_TEMP     V1
#define VPIN_HUM      V2
#define VPIN_UV       V3
#define VPIN_STATUS   V4
#define VPIN_TIMELEFT V5
#define VPIN_START    V6

// ----------------------
void setRTCtoWIB() {
  rtc.adjust(DateTime(2025, 10, 16, 8, 0, 0));
  Serial.println("✅ RTC DS3231 disetel ke WIB!");
}

// ----------------------
// LED Strip
void ledStripOff() {
  strip.clear();
  strip.show();
}
void ledStripColor(uint8_t r, uint8_t g, uint8_t b) {
  for (int i = 0; i < LED_COUNT; i++) strip.setPixelColor(i, strip.Color(r, g, b));
  strip.show();
}
void ledStripRandom() {
  ledStripColor(random(0, 255), random(0, 255), random(0, 255));
}

// ----------------------
// Blynk callbacks
BLYNK_WRITE(VPIN_DURATION) {
  long menit = param.asLong();
  if (menit < 1) menit = 1;
  sterilisasiDurationMs = (unsigned long)menit * 60UL * 1000UL;
  Serial.printf("Durasi diset: %ld menit\n", menit);
  lcd.clear();
  lcd.print("Durasi:");
  lcd.setCursor(0, 1);
  lcd.printf("%ld menit", menit);
  delay(800);
  lcd.clear();
}

BLYNK_WRITE(VPIN_START) {
  int v = param.asInt();
  if (v == 1 && !prosesAktif) {
    bool pintuTertutup = (digitalRead(REED_PIN) == LOW);
    if (!pintuTertutup) {
      Blynk.virtualWrite(VPIN_STATUS, "Pintu Terbuka");
      Serial.println("❌ Tidak bisa start: pintu terbuka");
      Blynk.logEvent("pintu_terbuka", "Tidak dapat mulai: pintu terbuka!");
      return;
    }
    prosesAktif = true;
    prosesSelesai = false;
    waktuMulai = millis();
    buzzerSudahBunyi = false;
    digitalWrite(RELAY_UV, LOW);
    Blynk.virtualWrite(VPIN_STATUS, "Sterilisasi ON");
    Serial.println("✅ Sterilisasi remote START");
  }
}

BLYNK_CONNECTED() {
  Blynk.syncVirtual(VPIN_DURATION);
  Blynk.virtualWrite(VPIN_STATUS, "Siap");
  Serial.println("🌐 Blynk Cloud Connected!");
}

// ----------------------
// SETUP
void setup() {
  Serial.begin(115200);

  lcdWire.begin(LCD_SDA, LCD_SCL);
  lcd.begin(16, 2, lcdWire);
  lcd.setBacklight(255);
  lcd.print("Inisialisasi...");
  delay(800);

  sensorWire.begin(21, 22);
  dht.begin();
  strip.begin();
  strip.show();
  ledStripColor(0, 0, 255);

  if (!tcs.begin(TCS34725_ADDRESS, &sensorWire)) {
    lcd.clear(); lcd.print("TCS ERROR!"); while (1);
  }
  if (!rtc.begin(&sensorWire)) {
    lcd.clear(); lcd.print("RTC ERROR!"); while (1);
  }

  setRTCtoWIB();

  pinMode(REED_PIN, INPUT_PULLUP);
  pinMode(RELAY_UV, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(RELAY_UV, HIGH);
  digitalWrite(BUZZER_PIN, LOW);

  // 🔥 WiFi & Blynk
  Serial.println("🔌 Menghubungkan WiFi...");
  WiFi.begin(ssid, pass);
  int retry = 0;
  while (WiFi.status() != WL_CONNECTED && retry < 20) {
    delay(500);
    Serial.print(".");
    retry++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n✅ WiFi Terhubung!");
    Serial.print("IP ESP32: "); Serial.println(WiFi.localIP());
  } else {
    Serial.println("\n⚠️ Gagal konek WiFi!");
  }

  Blynk.config(BLYNK_AUTH_TOKEN, "blynk.cloud", 80);
  Blynk.connect();

  lcd.clear();
  lcd.print("Sistem Siap");
  lcd.setCursor(0, 1);
  lcd.print("Tunggu pintu...");
  delay(1000);
  lcd.clear();
}

// ----------------------
// LOOP
unsigned long lastBlynkSend = 0;
const unsigned long blynkInterval = 2000;

void loop() {
  Blynk.run();

  bool pintuTertutup = (digitalRead(REED_PIN) == LOW);
  DateTime now = rtc.now();

  float suhu = dht.readTemperature();
  float kelembapan = dht.readHumidity();

  int adcValue = analogRead(UV_PIN);
  float voltage = (adcValue * VREF) / ADC_MAX;
  float uvIntensity = voltage * 0.307;
  float uvIndex = uvIntensity / 0.025;

  bool uvNyala = (digitalRead(RELAY_UV) == LOW);
  if (uvNyala) ledStripOff();
  else if (millis() - lastUpdate > 1500) {
    ledStripRandom();
  }

  // --- MODE SIAP ---
  if (!prosesAktif && !prosesSelesai) {
    if (!pintuTertutup) {
      if (millis() - lastUpdate >= lcdInterval) {
        lcd.clear();
        lcd.print("Tunggu Pintu...");
        lcd.setCursor(0, 1);
        if (!isnan(suhu) && !isnan(kelembapan))
          lcd.printf("T:%.1fC H:%.0f%%", suhu, kelembapan);
        else
          lcd.print("Sensor Error");
        lastUpdate = millis();
      }
    } else {
      prosesAktif = true;
      waktuMulai = millis();
      buzzerSudahBunyi = false;
      digitalWrite(RELAY_UV, LOW);
      lcd.clear();
      lcd.print("Sterilisasi ON");
      delay(800);
    }
  }

  // --- PROSES AKTIF ---
  if (prosesAktif) {
    if (!pintuTertutup) {
      prosesAktif = false;
      digitalWrite(RELAY_UV, HIGH);
      lcd.clear();
      lcd.print("Pintu Dibuka!");
      Blynk.virtualWrite(VPIN_STATUS, "Pintu Dibuka - STOP");
      delay(1000);
      lcd.clear();
      return;
    }

    uint16_t r, g, b, c;
    tcs.getRawData(&r, &g, &b, &c);

    if (millis() - lastUpdate >= lcdInterval) {
      lcd.clear();
      switch (lcdPage) {
        case 0:
          lcd.print("Sterilisasi...");
          lcd.setCursor(0, 1);
          lcd.printf("T:%.1fC H:%.0f%%", suhu, kelembapan);
          break;
        case 1:
          lcd.printf("UV:%d  V:%.2f", adcValue, voltage);
          lcd.setCursor(0, 1);
          lcd.printf("Idx:%.1f", uvIndex);
          break;
        case 2: {
          unsigned long elapsed = millis() - waktuMulai;
          long sisa = (sterilisasiDurationMs > elapsed) ? (sterilisasiDurationMs - elapsed) / 1000UL : 0;
          lcd.print("Waktu Tersisa:");
          lcd.setCursor(0, 1);
          lcd.printf("%lus", sisa);
          break;
        }
      }
      lcdPage = (lcdPage + 1) % 3;
      lastUpdate = millis();
    }

    if (millis() - waktuMulai >= sterilisasiDurationMs) {
      tcs.getRawData(&r, &g, &b, &c);
      if (c < THRESHOLD_C) {
        lcd.clear();
        lcd.print("UV TIDAK TERDETEKSI");
        lcd.setCursor(0, 1);
        lcd.print("ULANG PROSES...");
        Blynk.virtualWrite(VPIN_STATUS, "UV Tdk Terdeteksi");
        delay(2000);
        waktuMulai = millis();
      } else {
        lcd.clear();
        lcd.print("STERIL SELESAI");
        digitalWrite(RELAY_UV, HIGH);
        prosesAktif = false;
        prosesSelesai = true;

        digitalWrite(BUZZER_PIN, HIGH);
        delay(1000);
        digitalWrite(BUZZER_PIN, LOW);

        if (!buzzerSudahBunyi) {
          Blynk.logEvent("selesai_steril", "Sterilisasi selesai — buka pintu untuk ambil barang.");
          Blynk.virtualWrite(VPIN_STATUS, "Selesai");
          buzzerSudahBunyi = true;
        }
      }
    }
  }

  // --- RESET SESUDAH SELESAI ---
  if (prosesSelesai && !pintuTertutup) {
    prosesSelesai = false;
    lcd.clear();
    lcd.print("Reset Sistem...");
    delay(800);
    lcd.clear();
  }

  // --- KIRIM DATA KE BLYNK ---
  if (millis() - lastBlynkSend >= blynkInterval) {
    if (prosesAktif) Blynk.virtualWrite(VPIN_STATUS, "Sterilisasi ON");
    else if (prosesSelesai) Blynk.virtualWrite(VPIN_STATUS, "Selesai");
    else Blynk.virtualWrite(VPIN_STATUS, pintuTertutup ? "Siap (Tertutup)" : "Siap (Terbuka)");

    if (!isnan(suhu)) Blynk.virtualWrite(VPIN_TEMP, suhu);
    if (!isnan(kelembapan)) Blynk.virtualWrite(VPIN_HUM, kelembapan);
    Blynk.virtualWrite(VPIN_UV, String(adcValue) + " / " + String(uvIndex, 2));

    if (prosesAktif) {
      unsigned long elapsed = millis() - waktuMulai;
      long sisa = (sterilisasiDurationMs > elapsed) ? (sterilisasiDurationMs - elapsed) / 1000UL : 0;
      Blynk.virtualWrite(VPIN_TIMELEFT, sisa);
    } else {
      Blynk.virtualWrite(VPIN_TIMELEFT, 0);
    }

    lastBlynkSend = millis();
  }

  delay(20);
}



