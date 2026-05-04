// ============================================================
//  HealthWatch - ساعة صحية ذكية
//  المكونات: ESP32 + MAX30102 + MPU6050 + DS18B20 + LCD + LEDs + Buzzer
//  Firebase Realtime Database
//
//  المكتبات المطلوبة (Library Manager في Arduino IDE):
//    1- Firebase ESP Client       (مطور: mobizt)
//    2- MAX30105                  (مطور: SparkFun)
//    3- MPU6050                   (مطور: Electronic Cats)
//    4- DallasTemperature         (مطور: Miles Burton)
//    5- OneWire                   (مطور: Paul Stoffregen)
//    6- LiquidCrystal_I2C         (مطور: Frank de Brabander)
// ============================================================

#include <Arduino.h>
#include <WiFi.h>
#include <Firebase_ESP_Client.h>
#include <addons/TokenHelper.h>
#include <addons/RTDBHelper.h>
#include <Wire.h>
#include <MAX30105.h>
#include <heartRate.h>
#include <spo2_algorithm.h>
#include <MPU6050.h>
#include <OneWire.h>
#include <DallasTemperature.h>
#include <LiquidCrystal_I2C.h>

// ============================================================
//  اعدادات WiFi
// ============================================================
#define WIFI_SSID        "WE_9BA47"
#define WIFI_PASSWORD    "1ac466ac"

// ============================================================
//  اعدادات Firebase
// ============================================================
#define API_KEY          "AIzaSyCq5jY9JPWwwfE5az7DlgffE1pUUAQNNDI"
#define DATABASE_URL     "https://healthwatch-9e675-default-rtdb.firebaseio.com/"
#define USER_EMAIL       "device@healthwatch.com"
#define USER_PASSWORD    "device_password_123"
#define DEVICE_ID        "watch_001"

// ============================================================/
//  Pins التوصيل
// ============================================================
#define DS18B20_PIN      4    // حساس الحرارة - Data
#define BUZZER_PIN      15    // البازر
#define LED_GREEN_PIN    2    // LED اخضر  - حالة جيدة
#define LED_YELLOW_PIN   5    // LED اصفر  - تحذير
#define LED_RED_PIN     18    // LED احمر  - خطر / انذار
#define BUTTON_PIN      19    // زر رد المريض (انا بخير)
#define SDA_PIN         21    // I2C SDA
#define SCL_PIN         22    // I2C SCL

// ============================================================
//  حدود القيم الطبيعية
// ============================================================
#define HR_MIN           50   // اقل نبض طبيعي (BPM)
#define HR_MAX          120   // اقصى نبض طبيعي (BPM)
#define SPO2_MIN         90   // اقل اكسجين مقبول (%)
#define TEMP_MIN         35.0 // اقل حرارة طبيعية (C)
#define TEMP_MAX         38.5 // اقصى حرارة طبيعية (C)

// ============================================================
//  اعدادات التوقيت
// ============================================================
#define SEND_INTERVAL    5000  // ارسال بيانات كل 5 ثواني
#define RESPONSE_TIMEOUT 30000 // انتظار رد المريض 30 ثانية
#define FALL_WINDOW      3000  // نافذة اكتشاف السقوط (ms)

// ============================================================
//  عتبات اكتشاف السقوط
// ============================================================
#define FREE_FALL_THRESHOLD   0.4   // اقل من 0.4g = هبوط حر
#define IMPACT_THRESHOLD      2.8   // اكثر من 2.8g = ارتطام

// ============================================================
//  كائنات Firebase
// ============================================================
FirebaseData   fbdo_write;
FirebaseAuth   auth;
FirebaseConfig config;

// ============================================================
//  كائنات الحساسات
// ============================================================
MAX30105          particleSensor;
MPU6050           mpu;
OneWire           oneWire(DS18B20_PIN);
DallasTemperature tempSensor(&oneWire);
LiquidCrystal_I2C lcd(0x27, 16, 2);

// ============================================================
//  متغيرات القراءات
// ============================================================
float    temperature     = 0.0;
int      heartRate       = 0;
int      spo2            = 0;
float    accelMag        = 0.0;

uint32_t irBuffer[100];
uint32_t redBuffer[100];
int32_t  spo2Val;
int8_t   validSPO2;
int32_t  hrVal;
int8_t   validHR;

// ============================================================
//  متغيرات الانذار
// ============================================================
bool     alertActive        = false;
bool     emergencyTriggered = false;
bool     fallDetected       = false;
bool     freeFallDetected   = false;
String   activeAlertType    = "";

unsigned long alertStartTime  = 0;
unsigned long lastSendTime    = 0;
unsigned long fallWindowStart = 0;

// ============================================================
//  Enum للـ LED
// ============================================================
enum LedColor { GREEN, YELLOW, RED };

// ============================================================
//  تعريف مسبق للدوال
// ============================================================
void connectWiFi();
void lcdPrint(String line1, String line2);
void setLED(LedColor color);
void blinkAll(int times, int ms);
void readTemperature();
void readMAX30102();
void checkFall();
void checkVitalSigns();
void sendAlert(String type, String message);
void triggerFallAlert();
void triggerEmergency();
void cancelAlert(String reason);
void checkResponseButton();
void sendDataToFirebase();
void updateDisplay();

// ============================================================
//  SETUP
// ============================================================
void setup() {
  Serial.begin(115200);
  delay(500);
  Serial.println("\n=============================");
  Serial.println("   HealthWatch v1.0 Starting");
  Serial.println("=============================");

  pinMode(BUZZER_PIN,     OUTPUT);
  pinMode(LED_GREEN_PIN,  OUTPUT);
  pinMode(LED_YELLOW_PIN, OUTPUT);
  pinMode(LED_RED_PIN,    OUTPUT);
  pinMode(BUTTON_PIN,     INPUT_PULLUP);

  blinkAll(3, 200);

  // --- LCD ---
  Wire.begin(SDA_PIN, SCL_PIN);
  lcd.init();
  lcd.backlight();
  lcdPrint("HealthWatch v1.0", "Starting up...");
  delay(1000);

  // --- MAX30102 ---
  Serial.print("[INIT] MAX30102... ");
  if (!particleSensor.begin(Wire, I2C_SPEED_FAST)) {
    Serial.println("FAILED");
    lcdPrint("MAX30102 Error!", "Check wiring");
    delay(2000);
  } else {
    particleSensor.setup(60, 4, 2, 100, 411, 4096);
    Serial.println("OK");
  }

  // --- MPU6050 ---
  Serial.print("[INIT] MPU6050... ");
  mpu.initialize();
  mpu.setFullScaleAccelRange(MPU6050_ACCEL_FS_4);
  if (!mpu.testConnection()) {
    Serial.println("FAILED");
    lcdPrint("MPU6050 Error!", "Check wiring");
    delay(2000);
  } else {
    Serial.println("OK");
  }

  // --- DS18B20 ---
  Serial.print("[INIT] DS18B20... ");
  tempSensor.begin();
  if (tempSensor.getDeviceCount() == 0) {
    Serial.println("FAILED");
    lcdPrint("DS18B20 Error!", "Check wiring");
    delay(2000);
  } else {
    Serial.println("OK");
  }

  // --- WiFi ---
  lcdPrint("Connecting WiFi", WIFI_SSID);
  connectWiFi();

  // --- Firebase ---
  config.api_key               = API_KEY;
  config.database_url          = DATABASE_URL;
  auth.user.email              = USER_EMAIL;
  auth.user.password           = USER_PASSWORD;
  config.token_status_callback = tokenStatusCallback;

  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);

  lcdPrint("Firebase", "Connecting...");
  unsigned long fbStart = millis();
  while (!Firebase.ready() && millis() - fbStart < 15000) {
    delay(300);
    Serial.print(".");
  }

  if (Firebase.ready()) {
    Serial.println("\n[FIREBASE] Connected OK");
    Firebase.RTDB.setString(&fbdo_write, "/devices/" DEVICE_ID "/status/online",   "true");
    Firebase.RTDB.setString(&fbdo_write, "/devices/" DEVICE_ID "/status/firmware", "1.0.0");
  } else {
    Serial.println("\n[FIREBASE] Timeout - offline mode");
  }

  setLED(GREEN);
  lcdPrint("System Ready!", "Watch is ON");
  tone(BUZZER_PIN, 1000, 150); delay(200);
  tone(BUZZER_PIN, 1500, 150); delay(200);
  tone(BUZZER_PIN, 2000, 150); delay(500);
  Serial.println("[SYSTEM] HealthWatch is running!");
}

// ============================================================
//  LOOP
// ============================================================
void loop() {
  checkResponseButton();
  checkFall();

  if (alertActive && !emergencyTriggered) {
    long remaining = RESPONSE_TIMEOUT - (long)(millis() - alertStartTime);
    if (remaining <= 0) {
      triggerEmergency();
    } else {
      int secsLeft = remaining / 1000;
      lcd.setCursor(0, 1);
      lcd.print("Respond: ");
      lcd.print(secsLeft);
      lcd.print("s   ");
      if ((millis() / 500) % 2 == 0) {
        digitalWrite(LED_RED_PIN, HIGH);
        tone(BUZZER_PIN, 800, 100);
      } else {
        digitalWrite(LED_RED_PIN, LOW);
      }
    }
  }

  if (millis() - lastSendTime >= SEND_INTERVAL) {
    readTemperature();
    readMAX30102();
    updateDisplay();
    if (Firebase.ready()) sendDataToFirebase();
    lastSendTime = millis();
  }

  delay(10);
}

// ============================================================
//  قراءة DS18B20
// ============================================================
void readTemperature() {
  tempSensor.requestTemperatures();
  float t = tempSensor.getTempCByIndex(0);
  if (t != DEVICE_DISCONNECTED_C && t > 0 && t < 50) {
    temperature = t;
    Serial.printf("[TEMP] %.2f C\n", temperature);
  } else {
    Serial.println("[TEMP] Read error");
  }
}

// ============================================================
//  قراءة MAX30102
// ============================================================
void readMAX30102() {
  for (byte i = 0; i < 100; i++) {
    while (!particleSensor.available()) particleSensor.check();
    redBuffer[i] = particleSensor.getRed();
    irBuffer[i]  = particleSensor.getIR();
    particleSensor.nextSample();
  }

  maxim_heart_rate_and_oxygen_saturation(
    irBuffer, 100, redBuffer,
    &spo2Val, &validSPO2,
    &hrVal,   &validHR
  );

  if (validHR   && hrVal   > 20 && hrVal   < 250) heartRate = (int)hrVal;
  if (validSPO2 && spo2Val > 50 && spo2Val <= 100) spo2      = (int)spo2Val;

  Serial.printf("[MAX30102] HR=%d bpm | SpO2=%d%%\n", heartRate, spo2);
  checkVitalSigns();
}

// ============================================================
//  اكتشاف السقوط - MPU6050
// ============================================================
void checkFall() {
  int16_t ax, ay, az, gx, gy, gz;
  mpu.getMotion6(&ax, &ay, &az, &gx, &gy, &gz);

  float aX = ax / 8192.0;
  float aY = ay / 8192.0;
  float aZ = az / 8192.0;
  accelMag = sqrt(aX*aX + aY*aY + aZ*aZ);

  // المرحلة 1: هبوط حر
  if (!freeFallDetected && accelMag < FREE_FALL_THRESHOLD) {
    freeFallDetected = true;
    fallWindowStart  = millis();
    Serial.printf("[FALL] Free fall detected! mag=%.2fg\n", accelMag);
    return;
  }

  // المرحلة 2: ارتطام خلال 3 ثواني
  if (freeFallDetected && !fallDetected) {
    if (millis() - fallWindowStart > FALL_WINDOW) {
      freeFallDetected = false;
      return;
    }
    if (accelMag > IMPACT_THRESHOLD) {
      fallDetected     = true;
      freeFallDetected = false;
      Serial.printf("[FALL] IMPACT DETECTED! mag=%.2fg\n", accelMag);
      triggerFallAlert();
    }
  }
}

// ============================================================
//  انذار السقوط
// ============================================================
void triggerFallAlert() {
  sendAlert("FALL_DETECTED", "Fall detected! Please respond.");
  if (Firebase.ready())
    Firebase.RTDB.setBool(&fbdo_write,
      "/devices/" DEVICE_ID "/alerts/fall_detected", true);
}

// ============================================================
//  التحقق من القيم الحيوية
// ============================================================
void checkVitalSigns() {
  if (alertActive) return;

  String msg = "";
  if (heartRate > 0 && heartRate > HR_MAX) msg += "High HR:" + String(heartRate) + "bpm ";
  if (heartRate > 0 && heartRate < HR_MIN) msg += "Low HR:"  + String(heartRate) + "bpm ";
  if (spo2 > 0 && spo2 < SPO2_MIN)        msg += "Low SpO2:" + String(spo2) + "% ";
  if (temperature > 0 && temperature > TEMP_MAX) msg += "High Temp:" + String(temperature,1) + "C ";
  if (temperature > 0 && temperature < TEMP_MIN) msg += "Low Temp:"  + String(temperature,1) + "C ";

  if (msg.length() > 0) {
    Serial.println("[ALERT] Critical vitals: " + msg);
    sendAlert("VITAL_SIGNS", msg);
  }
}

// ============================================================
//  ارسال الانذار
// ============================================================
void sendAlert(String type, String message) {
  alertActive        = true;
  emergencyTriggered = false;
  activeAlertType    = type;
  alertStartTime     = millis();

  setLED(RED);
  for (int i = 0; i < 3; i++) { tone(BUZZER_PIN, 1200, 300); delay(400); }

  lcdPrint("!! ALERT !!", "Press OK button");
  Serial.println("[ALERT] TYPE=" + type + " | " + message);

  if (Firebase.ready()) {
    String b = "/devices/" DEVICE_ID "/alerts/";
    Firebase.RTDB.setString(&fbdo_write, b + "type",              type);
    Firebase.RTDB.setString(&fbdo_write, b + "message",           message);
    Firebase.RTDB.setBool  (&fbdo_write, b + "alert_active",      true);
    Firebase.RTDB.setBool  (&fbdo_write, b + "response_received", false);
    Firebase.RTDB.setBool  (&fbdo_write, b + "emergency_called",  false);
    Firebase.RTDB.setInt   (&fbdo_write, b + "alert_timestamp",   (int)(millis()/1000));
  }
}

// ============================================================
//  اطلاق الطوارئ
// ============================================================
void triggerEmergency() {
  emergencyTriggered = true;
  alertActive        = false;
  fallDetected       = false;

  Serial.println("[EMERGENCY] Calling emergency services!");
  lcdPrint("** EMERGENCY **", "Calling Help!!!");

  for (int i = 0; i < 8; i++) {
    tone(BUZZER_PIN, 2000, 150); delay(200);
    tone(BUZZER_PIN, 800,  150); delay(200);
  }
  setLED(RED);

  if (Firebase.ready()) {
    String b = "/devices/" DEVICE_ID "/alerts/";
    Firebase.RTDB.setBool(&fbdo_write, b + "emergency_called",    true);
    Firebase.RTDB.setBool(&fbdo_write, b + "alert_active",        false);
    Firebase.RTDB.setInt (&fbdo_write, b + "emergency_timestamp", (int)(millis()/1000));
  }
}

// ============================================================
//  الغاء الانذار
// ============================================================
void cancelAlert(String reason) {
  alertActive        = false;
  emergencyTriggered = false;
  fallDetected       = false;
  freeFallDetected   = false;
  activeAlertType    = "";

  noTone(BUZZER_PIN);
  setLED(GREEN);
  lcdPrint("Alert Cancelled", reason);
  Serial.println("[ALERT] Cancelled: " + reason);

  if (Firebase.ready()) {
    String b = "/devices/" DEVICE_ID "/alerts/";
    Firebase.RTDB.setBool(&fbdo_write, b + "alert_active",      false);
    Firebase.RTDB.setBool(&fbdo_write, b + "response_received", true);
    Firebase.RTDB.setBool(&fbdo_write, b + "fall_detected",     false);
  }
  delay(2000);
}

// ============================================================
//  فحص زر الرد
// ============================================================
void checkResponseButton() {
  if (digitalRead(BUTTON_PIN) == LOW && alertActive) {
    delay(50);
    if (digitalRead(BUTTON_PIN) == LOW) {
      Serial.println("[BUTTON] Patient responded - OK!");
      cancelAlert("Patient OK!");
    }
  }
}

// ============================================================
//  ارسال البيانات لـ Firebase
// ============================================================
void sendDataToFirebase() {
  String b = "/devices/" DEVICE_ID "/readings/";
  Firebase.RTDB.setFloat(&fbdo_write, b + "temperature",     temperature);
  Firebase.RTDB.setInt  (&fbdo_write, b + "heart_rate",      heartRate);
  Firebase.RTDB.setInt  (&fbdo_write, b + "spo2",            spo2);
  Firebase.RTDB.setFloat(&fbdo_write, b + "accel_magnitude", accelMag);
  Firebase.RTDB.setInt  (&fbdo_write, b + "timestamp",       (int)(millis()/1000));
  Firebase.RTDB.setBool (&fbdo_write, "/devices/" DEVICE_ID "/status/online", true);
  Serial.println("[FIREBASE] Data sent");
}

// ============================================================
//  تحديث LCD
// ============================================================
void updateDisplay() {
  if (alertActive || emergencyTriggered) return;

  String line1 = "HR:" + String(heartRate) + " O2:" + String(spo2) + "%";
  String line2 = "Temp:" + String(temperature, 1) + "C";

  bool danger = (
    (heartRate > 0 && (heartRate > HR_MAX || heartRate < HR_MIN)) ||
    (spo2 > 0 && spo2 < SPO2_MIN) ||
    (temperature > 0 && (temperature > TEMP_MAX || temperature < TEMP_MIN))
  );
  bool warning = (heartRate > 100 || spo2 < 95 || temperature > 37.5);

  if (danger)       setLED(RED);
  else if (warning) setLED(YELLOW);
  else              setLED(GREEN);

  lcdPrint(line1, line2);
}

// ============================================================
//  طباعة على LCD
// ============================================================
void lcdPrint(String line1, String line2) {
  lcd.clear();
  lcd.setCursor(0, 0); lcd.print(line1.substring(0, 16));
  lcd.setCursor(0, 1); lcd.print(line2.substring(0, 16));
}

// ============================================================
//  التحكم في LED
// ============================================================
void setLED(LedColor color) {
  digitalWrite(LED_GREEN_PIN,  color == GREEN  ? HIGH : LOW);
  digitalWrite(LED_YELLOW_PIN, color == YELLOW ? HIGH : LOW);
  digitalWrite(LED_RED_PIN,    color == RED    ? HIGH : LOW);
}

void blinkAll(int times, int ms) {
  for (int i = 0; i < times; i++) {
    digitalWrite(LED_GREEN_PIN,  HIGH);
    digitalWrite(LED_YELLOW_PIN, HIGH);
    digitalWrite(LED_RED_PIN,    HIGH);
    delay(ms);
    digitalWrite(LED_GREEN_PIN,  LOW);
    digitalWrite(LED_YELLOW_PIN, LOW);
    digitalWrite(LED_RED_PIN,    LOW);
    delay(ms);
  }
}

// ============================================================
//  اتصال WiFi
// ============================================================
void connectWiFi() {
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("[WIFI] Connecting");
  int tries = 0;
  while (WiFi.status() != WL_CONNECTED && tries < 40) {
    delay(500); Serial.print("."); tries++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.println("\n[WIFI] Connected: " + WiFi.localIP().toString());
    lcdPrint("WiFi Connected!", WiFi.localIP().toString());
  } else {
    Serial.println("\n[WIFI] Failed - Offline mode");
    lcdPrint("WiFi Failed!", "Offline Mode");
  }
  delay(1500);
}