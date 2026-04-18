/**
/**================== KONFIGURASI PREFERENCES WAJIB DIINPUT ==================
/**Tambahkan URLs berikut pada Additional Boards Manager URLs, pada Menu Preferences, di File :
https://github.com/espressif/esp-idf.git
https://github.com/pycom/esp-idf-2.0.git
https://github.com/arduino/arduino-ide.git
https://github.com/arduino/arduino-cli.git
https://github.com/arduino/Arduino.git
https://github.com/arduino/ArduinoCore-API.git
**/

// ================== KONFIGURASI WAJIB DIISI ==================
const char* WIFI_SSID = "BERUANGLAUTID";
const char* WIFI_PASSWORD = "TARDIGRADA";
// Dapatkan Server Key di: https://dashboard.sandbox.midtrans.com/
const char* MIDTRANS_SERVER_KEY = "U0ItTWlkLXNlcnZlci1YVVJGMk5HTjNNa3RwWkdjMk1XUTFNbTFsTkdFM01UUXhNR0kwTmpFPQ==";
// =============================================================

/*
 * ========================================================================
 * VENDING MACHINE DISPENSER AIR OTOMATIS DENGAN QRIS (ALL-IN-ONE FINAL)
 * ========================================================================
 * Papan       : ESP32 Dev Module
 * Library     : LiquidCrystal_I2C, WiFi, HTTPClient, ArduinoJson
 *              : WiFiClientSecure, Bounce2, Preferences
 * Fitur       : Watchdog Timer, Flow Sensor YF-S201, HTTPS Secure
 *              : Logging Transaksi, Anti Bounce Tombol, NVS Storage
 * Dibuat oleh : CV.BeruangLaut.ID
 * ========================================================================
 */

#include <LiquidCrystal_I2C.h>
#include <WiFi.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>
#include <WiFiClientSecure.h>
#include <Bounce2.h>
#include <Preferences.h>
#include "esp_task_wdt.h"
#include "SPIFFS.h"

// --- Konfigurasi Logging ---
#define LOG_FILE "/transactions.log"

// --- Konfigurasi Flow Sensor ---
#define FLOW_SENSOR_PIN 33
#define PULSA_PER_LITER 450.0   // YF-S201: 450 pulsa/liter (kalibrasi jika perlu)
volatile int pulseCount = 0;
portMUX_TYPE mux = portMUX_INITIALIZER_UNLOCKED;

// --- Konfigurasi Midtrans ---
const char* midtrans_server_url = "https://api.sandbox.midtrans.com/v2/charge";

// --- Definisi Pin ---
#define WDT_TIMEOUT 15
#define RELAY_PIN 32
#define BUTTON_GALON_BESAR_PIN 25
#define BUTTON_GALON_KECIL_PIN 26

// --- Harga & Volume ---
const int HARGA_GALON_BESAR = 20000;
const int HARGA_GALON_KECIL = 10000;
const float VOLUME_GALON_BESAR = 19.0;
const float VOLUME_GALON_KECIL = 10.0;

// --- Global Variable ---
LiquidCrystal_I2C lcd(0x27, 20, 4);  // Ganti 0x27 jika LCD tidak muncul
Bounce tombolBesar = Bounce();
Bounce tombolKecil = Bounce();

bool isPaymentPending = false;
String currentPaymentId = "";
unsigned long paymentStartTime = 0;
const unsigned long paymentTimeout = 120000;
bool isFilling = false;

float selectedVolumeTarget = 0.0;
int selectedPrice = 0;

Preferences preferences;
String lastOrderId = "";
String lastGeneratedOrderId = "";

// ================== DEKLARASI FUNGSI ==================
void tampilkanMenuUtama();
bool tesKoneksiMidtrans();
void prosesPembayaran(int harga, float volumeTarget);
String buatTagihanQRIS(int harga);
bool cekStatusPembayaran(String transactionId);
void aktifkanPompa(float volumeTargetLiter);
void simpanLog(String logEntry);
String getTimestamp();

// --- Interupsi Flow Sensor ---
void IRAM_ATTR pulseCounter() {
  portENTER_CRITICAL_ISR(&mux);
  pulseCount++;
  portEXIT_CRITICAL_ISR(&mux);
}

// ================== SETUP ==================
void setup() {
  Serial.begin(115200);
  Serial.println("\n\n=== VENDING MACHINE AIR IoT STARTING ===");

  if(!SPIFFS.begin(true)){
    Serial.println("SPIFFS Mount Failed. Logging tidak akan berfungsi.");
  }

  preferences.begin("vending", false);
  lastOrderId = preferences.getString("lastOrderId", "");

  //esp_task_wdt_init(WDT_TIMEOUT, true);
  //esp_task_wdt_add(NULL);

  pinMode(RELAY_PIN, OUTPUT);
  digitalWrite(RELAY_PIN, LOW);

  pinMode(BUTTON_GALON_BESAR_PIN, INPUT_PULLUP);
  pinMode(BUTTON_GALON_KECIL_PIN, INPUT_PULLUP);
  tombolBesar.attach(BUTTON_GALON_BESAR_PIN);
  tombolBesar.interval(50);
  tombolKecil.attach(BUTTON_GALON_KECIL_PIN);
  tombolKecil.interval(50);

  pinMode(FLOW_SENSOR_PIN, INPUT_PULLUP);
  attachInterrupt(digitalPinToInterrupt(FLOW_SENSOR_PIN), pulseCounter, FALLING);

  lcd.init();
  lcd.backlight();
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Dispenser Air IoT");
  lcd.setCursor(0, 1);
  lcd.print("v2.0 - Pro Final");
  delay(2000);

  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Konek WiFi:");
  lcd.setCursor(0, 1);
  lcd.print(WIFI_SSID);
  
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  int attempts = 0;
  while (WiFi.status() != WL_CONNECTED && attempts < 30) {
    delay(500);
    Serial.print(".");
    lcd.setCursor(attempts % 20, 2);
    lcd.print(".");
    attempts++;
    esp_task_wdt_reset();
  }
  
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println(String("\nWiFi Terhubung! IP: ") + WiFi.localIP().toString());
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("WiFi Terhubung!");
    lcd.setCursor(0, 1);
    lcd.print(WiFi.localIP().toString());
    delay(1500);
    
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Cek Server Midtrans");
    if (tesKoneksiMidtrans()) {
      lcd.setCursor(0, 1);
      lcd.print("Server OK");
    } else {
      lcd.setCursor(0, 1);
      lcd.print("Server Error!");
    }
    delay(1500);
    
    tampilkanMenuUtama();
  } else {
    Serial.println("\nGagal konek WiFi.");
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Gagal Konek WiFi");
    lcd.setCursor(0, 1);
    lcd.print("Cek Pengaturan!");
    while(true) { 
      delay(1000); 
      esp_task_wdt_reset(); 
    }
  }
}

// ================== LOOP UTAMA ==================
void loop() {
  esp_task_wdt_reset();

  tombolBesar.update();
  tombolKecil.update();

  if (!isPaymentPending && !isFilling) {
    if (tombolBesar.fell()) {
      prosesPembayaran(HARGA_GALON_BESAR, VOLUME_GALON_BESAR);
    }
    if (tombolKecil.fell()) {
      prosesPembayaran(HARGA_GALON_KECIL, VOLUME_GALON_KECIL);
    }
  }

  if (isPaymentPending) {
    if (millis() - paymentStartTime > paymentTimeout) {
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Waktu Habis!");
      lcd.setCursor(0, 1);
      lcd.print("Transaksi Dibatalkan");
      delay(3000);
      isPaymentPending = false;
      currentPaymentId = "";
      tampilkanMenuUtama();
    } else {
      static unsigned long lastCheck = 0;
      if (millis() - lastCheck > 3000) {
        if (cekStatusPembayaran(currentPaymentId)) {
          lcd.clear();
          lcd.setCursor(0, 0);
          lcd.print("Pembayaran Sukses!");
          lcd.setCursor(0, 1);
          lcd.print("Mengisi Air...");
          isPaymentPending = false;
          isFilling = true;
          
          aktifkanPompa(selectedVolumeTarget);
          
          lcd.clear();
          lcd.setCursor(0, 0);
          lcd.print("Selesai!");
          lcd.setCursor(0, 1);
          lcd.print("Terima Kasih");
          
          String logEntry = "SUKSES, " + getTimestamp() + 
                            ", Rp" + String(selectedPrice) + 
                            ", " + String(selectedVolumeTarget) + "L";
          simpanLog(logEntry);
          
          preferences.putString("lastOrderId", currentPaymentId);
          
          delay(3000);
          isFilling = false;
          currentPaymentId = "";
          tampilkanMenuUtama();
        }
        lastCheck = millis();
      }
    }
  }
}

// ================== FUNGSI TAMPILAN ==================
void tampilkanMenuUtama() {
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Pilih Ukuran Galon:");
  lcd.setCursor(0, 1);
  lcd.print("1. 19L (Rp20.000)");
  lcd.setCursor(0, 2);
  lcd.print("2. 10L (Rp10.000)");
  lcd.setCursor(0, 3);
  lcd.print("Tekan Tombol 1 atau 2");
}

// ================== FUNGSI MIDTRANS ==================
bool tesKoneksiMidtrans() {
  if (WiFi.status() != WL_CONNECTED) return false;
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.begin(client, "https://api.sandbox.midtrans.com/v2/");
  http.addHeader("Authorization", String("Basic ") + MIDTRANS_SERVER_KEY);
  int code = http.GET();
  http.end();
  return (code > 0);
}

void prosesPembayaran(int harga, float volumeTarget) {
  selectedPrice = harga;
  selectedVolumeTarget = volumeTarget;
  
  lcd.clear();
  lcd.setCursor(0, 0);
  lcd.print("Memproses Tagihan");
  lcd.setCursor(0, 1);
  lcd.print("Mohon Tunggu...");
  
  String response = buatTagihanQRIS(harga);
  if (response != "") {
    StaticJsonDocument<512> doc;
    DeserializationError error = deserializeJson(doc, response);
    if (error) {
      Serial.println(String("JSON Error: ") + String(error.c_str()));
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Gagal Proses Data");
      lcd.setCursor(0, 1);
      lcd.print("Coba Lagi Nanti");
      delay(3000);
      tampilkanMenuUtama();
      return;
    }
    // Midtrans status endpoint expects the order_id in the path (/v2/{order_id}/status)
    // prefer the returned order_id; if not present, fall back to the locally generated one
    String respOrderId = doc["order_id"].as<String>();
    if (respOrderId.length() > 0) {
      currentPaymentId = respOrderId;
    } else if (lastGeneratedOrderId.length() > 0) {
      currentPaymentId = lastGeneratedOrderId;
    } else {
      // as a last fallback, try transaction_id
      currentPaymentId = doc["transaction_id"].as<String>();
    }
    
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Scan QRIS (Sandbox)");
    lcd.setCursor(0, 1);
    lcd.print("ID: ");
    lcd.print(currentPaymentId.substring(0,12));
    lcd.print("...");
    lcd.setCursor(0, 2);
    lcd.print("Total: Rp");
    lcd.print(harga);
    lcd.setCursor(0, 3);
    lcd.print("Bayar dlm 2 menit");
    
    isPaymentPending = true;
    paymentStartTime = millis();
  } else {
    lcd.clear();
    lcd.setCursor(0, 0);
    lcd.print("Gagal Buat Tagihan");
    lcd.setCursor(0, 1);
    lcd.print("Periksa Jaringan");
    delay(3000);
    tampilkanMenuUtama();
  }
}

String buatTagihanQRIS(int harga) {
  if (WiFi.status() != WL_CONNECTED) return "";
  
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.begin(client, midtrans_server_url);
  http.addHeader("Content-Type", "application/json");
  http.addHeader("Accept", "application/json");
  http.addHeader("Authorization", String("Basic ") + MIDTRANS_SERVER_KEY);
  
  StaticJsonDocument<512> doc;
  doc["payment_type"] = "qris";
  JsonObject trans = doc.createNestedObject("transaction_details");
  String orderId = "ORDER-" + String(millis());
  lastGeneratedOrderId = orderId;
  trans["order_id"] = orderId;
  trans["gross_amount"] = harga;
  
  JsonObject qris = doc.createNestedObject("qris");
  qris["acquirer"] = "gopay";
  
  String requestBody;
  serializeJson(doc, requestBody);
  
  Serial.println(String("Request Midtrans: ") + requestBody);
  int httpResponseCode = http.POST(requestBody);
  String response = http.getString();
  http.end();
  
  Serial.printf("HTTP Code: %d\n", httpResponseCode);
  if (httpResponseCode == 200 || httpResponseCode == 201) {
    return response;
  } else {
    Serial.println(String("Error Response: ") + response);
    return "";
  }
}

bool cekStatusPembayaran(String transactionId) {
  String statusUrl = String("https://api.sandbox.midtrans.com/v2/") + transactionId + "/status";
  WiFiClientSecure client;
  client.setInsecure();
  HTTPClient http;
  http.begin(client, statusUrl);
  http.addHeader("Accept", "application/json");
  http.addHeader("Authorization", String("Basic ") + MIDTRANS_SERVER_KEY);
  
  int httpResponseCode = http.GET();
  if (httpResponseCode == 200) {
    String response = http.getString();
    StaticJsonDocument<512> doc;
    DeserializationError error = deserializeJson(doc, response);
    if (!error) {
      String status = doc["transaction_status"].as<String>();
      http.end();
      return (status == "settlement" || status == "capture");
    }
  }
  http.end();
  return false;
}

// ================== FUNGSI POMPA & FLOW SENSOR ==================
void aktifkanPompa(float volumeTargetLiter) {
  Serial.printf("Mengisi %.1f Liter...\n", volumeTargetLiter);
  digitalWrite(RELAY_PIN, HIGH);
  delay(200);
  
  float volumeTerkumpul = 0;
  unsigned long lastDisplayUpdate = 0;
  int localPulse = 0;
  
  while (volumeTerkumpul < volumeTargetLiter) {
    esp_task_wdt_reset();
    
    portENTER_CRITICAL(&mux);
    localPulse = pulseCount;
    pulseCount = 0;
    portEXIT_CRITICAL(&mux);
    
    volumeTerkumpul += (float)localPulse / PULSA_PER_LITER;
    
    if (millis() - lastDisplayUpdate > 1000) {
      lcd.clear();
      lcd.setCursor(0, 0);
      lcd.print("Mengisi: ");
      lcd.print(volumeTerkumpul, 1);
      lcd.print("L");
      lcd.setCursor(0, 1);
      lcd.print("Target : ");
      lcd.print(volumeTargetLiter, 1);
      lcd.print("L");
      lcd.setCursor(0, 2);
      lcd.print("Sisa   : ");
      lcd.print(volumeTargetLiter - volumeTerkumpul, 1);
      lcd.print("L");
      lastDisplayUpdate = millis();
    }
    delay(100);
  }
  
  digitalWrite(RELAY_PIN, LOW);
  delay(200);
  Serial.println("Pengisian selesai.");
}

// ================== FUNGSI LOGGING ==================
void simpanLog(String logEntry) {
  File logFile = SPIFFS.open(LOG_FILE, FILE_APPEND);
  if(!logFile){
    Serial.println("Gagal membuka file log");
    return;
  }
  logFile.println(logEntry);
  logFile.close();
  Serial.println(String("Log: ") + logEntry);
}

String getTimestamp() {
  unsigned long now = millis() / 1000;
  int jam = now / 3600;
  int menit = (now % 3600) / 60;
  int detik = now % 60;
  char buffer[20];
  sprintf(buffer, "%02d:%02d:%02d", jam, menit, detik);
  return String(buffer);
}
