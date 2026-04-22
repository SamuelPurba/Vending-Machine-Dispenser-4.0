#include <WiFi.h>
#include <PubSubClient.h>

/*
  ESP32S IoT Water Vending Prototype
  - Bottle detection  : IR sensor
  - Volume counting   : Water flow sensor (pulse interrupt)
  - Filling actuator  : DC pump (PWM)
  - Communication     : MQTT
*/

// ==========================
// WiFi & MQTT Configuration
// ==========================
//const char* WIFI_SSID = "GANTI_SSID_WIFI";
const char* WIFI_PASS = "GANTI_PASSWORD_WIFI";

const char* MQTT_HOST = "broker.hivemq.com";
const int   MQTT_PORT = 1883;
const char* MQTT_CLIENT_ID = "esp32s-vending-proto-01";
const char* MQTT_TOPIC_CMD = "iot/vendingair/cmd";
const char* MQTT_TOPIC_STATE = "iot/vendingair/state";
const char* MQTT_TOPIC_TELEMETRY = "iot/vendingair/telemetry";

// ==========================
// Pin Mapping
// ==========================
const int PIN_FLOW = 27;      // Water flow sensor output
const int PIN_IR = 26;        // IR sensor output (LOW = bottle detected)
const int PIN_PUMP_PWM = 25;  // PWM output to MOSFET / driver

// ==========================
// Pump & Flow Parameters
// ==========================
const int PWM_CHANNEL = 0;
const int PWM_FREQ = 5000;
const int PWM_RESOLUTION = 8;       // 0..255
const int PUMP_PWM_FAST = 220;
const int PUMP_PWM_SLOW = 130;

volatile uint32_t flowPulseCount = 0;
float pulsesPerLiter = 4500.0;      // Calibration from dashboard/video
float targetMl = 0.0;
bool orderPaid = false;
bool fillingActive = false;
unsigned long fillStartMs = 0;
unsigned long lastTelemetryMs = 0;
unsigned long lastReconnectTryMs = 0;

WiFiClient wifiClient;
PubSubClient mqttClient(wifiClient);

void IRAM_ATTR onFlowPulse() {
  flowPulseCount++;
}

float getCurrentMl() {
  uint32_t pulseSnapshot = flowPulseCount;
  float liters = pulseSnapshot / pulsesPerLiter;
  return liters * 1000.0;
}

void publishState(const String &status, const String &detail) {
  String payload = "{";
  payload += "\"status\":\"" + status + "\",";
  payload += "\"detail\":\"" + detail + "\",";
  payload += "\"target_ml\":" + String(targetMl, 1) + ",";
  payload += "\"current_ml\":" + String(getCurrentMl(), 1) + ",";
  payload += "\"bottle_detected\":" + String(digitalRead(PIN_IR) == LOW ? "true" : "false");
  payload += "}";
  mqttClient.publish(MQTT_TOPIC_STATE, payload.c_str(), true);
}

void publishTelemetry() {
  String payload = "{";
  payload += "\"current_ml\":" + String(getCurrentMl(), 1) + ",";
  payload += "\"pulse_count\":" + String(flowPulseCount) + ",";
  payload += "\"filling_active\":" + String(fillingActive ? "true" : "false");
  payload += "}";
  mqttClient.publish(MQTT_TOPIC_TELEMETRY, payload.c_str(), false);
}

void setPumpPwm(uint8_t duty) {
  ledcWrite(PWM_CHANNEL, duty);
}

void stopFilling(const String &reason) {
  setPumpPwm(0);
  fillingActive = false;
  orderPaid = false;
  publishState("COMPLETE", reason);
}

void startFillingIfReady() {
  if (!orderPaid || fillingActive) return;
  bool bottleDetected = (digitalRead(PIN_IR) == LOW);
  if (!bottleDetected) {
    publishState("WAIT_BOTTLE", "Botol belum terdeteksi");
    return;
  }

  flowPulseCount = 0;
  fillStartMs = millis();
  fillingActive = true;
  setPumpPwm(PUMP_PWM_FAST);
  publishState("FILLING", "Pengisian dimulai");
}

void processFilling() {
  if (!fillingActive) return;

  float currentMl = getCurrentMl();
  float remainingMl = targetMl - currentMl;

  if (remainingMl <= 120.0) {
    setPumpPwm(PUMP_PWM_SLOW);  // Slow down near target to reduce overflow
  }

  if (currentMl >= targetMl) {
    stopFilling("Target volume tercapai");
    return;
  }

  if (millis() - fillStartMs > 120000UL) {
    setPumpPwm(0);
    fillingActive = false;
    orderPaid = false;
    publishState("ERROR", "Timeout pengisian > 120 detik");
  }
}

void handleCommand(String msg) {
  msg.trim();
  msg.replace("\n", "");
  msg.replace("\r", "");

  // Format command sederhana:
  // PAY:600
  // CAL:4500
  // STOP
  if (msg.startsWith("PAY:")) {
    float volume = msg.substring(4).toFloat();
    if (volume > 0) {
      targetMl = volume;
      orderPaid = true;
      fillingActive = false;
      publishState("PAID", "Pembayaran sukses, menunggu botol");
    } else {
      publishState("ERROR", "Volume tidak valid");
    }
    return;
  }

  if (msg.startsWith("CAL:")) {
    float ppl = msg.substring(4).toFloat();
    if (ppl > 100.0) {
      pulsesPerLiter = ppl;
      publishState("CALIBRATED", "Nilai pulse/liter diperbarui");
    } else {
      publishState("ERROR", "Nilai kalibrasi tidak valid");
    }
    return;
  }

  if (msg == "STOP") {
    setPumpPwm(0);
    fillingActive = false;
    orderPaid = false;
    publishState("CANCELLED", "Pengisian dihentikan dari dashboard");
    return;
  }

  publishState("ERROR", "Perintah tidak dikenali");
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) {
    msg += (char)payload[i];
  }
  handleCommand(msg);
}

void connectWiFi() {
  WiFi.mode(WIFI_STA);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
  }
}

void connectMQTT() {
  mqttClient.setServer(MQTT_HOST, MQTT_PORT);
  mqttClient.setCallback(mqttCallback);
  while (!mqttClient.connected()) {
    if (mqttClient.connect(MQTT_CLIENT_ID)) {
      mqttClient.subscribe(MQTT_TOPIC_CMD);
      publishState("ONLINE", "ESP32 terhubung ke MQTT");
    } else {
      delay(1500);
    }
  }
}
