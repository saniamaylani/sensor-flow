#include <WiFi.h>
#include <LiquidCrystal_I2C.h>
#include <Keypad.h>
#include <Preferences.h>
#include <Firebase_ESP_Client.h>

LiquidCrystal_I2C lcd(0x27, 16, 2);
Preferences prefs;     
FirebaseData fbdo;
FirebaseConfig config;
FirebaseAuth auth;

unsigned long sendDataPrevMillis = 0;

unsigned long pumpStartMillis = 0; 
unsigned long pumpRunTime = 0; 
unsigned long lastLocalChange = 0;


// Konfigurasi WiFi
const char* ssid = "sania";
const char* password = "87654321";
const char* api_key = "AIzaSyALs4qxqVZNeHLAP3quDaHtlhu039-6HXc";
const char* database_url = "https://aquaflowsensor-default-rtdb.asia-southeast1.firebasedatabase.app/";

// Pin dan Konstanta
int pumpPin = 25;
int buzzPin = 26;
const int flowPin = 19;
unsigned long pulses, tpulses;
const float K_FACTOR = 550;
const float COMPENSATION_LITERS = 0.03;

volatile unsigned long pulseCount = 0;
float debit = 0.0;
float volume = 0.0;
float target = 0.0;
float actualDosingTarget = 0.0;

bool statusPompa = false;
bool targetConfirmed = false;
String bufferKey = "";
bool typingTarget = false;

// Keypad
const byte ROWS = 4;
const byte COLS = 4;
char keys[ROWS][COLS] = {
  { '1','2','3','A' },
  { '4','5','6','B' },
  { '7','8','9','C' },
  { '*','0','#','D' }
};
byte rowPins[ROWS] = { 15,2,0,4 };
byte colPins[COLS] = { 16,17,5,18 };
Keypad keypad = Keypad(makeKeymap(keys), rowPins, colPins, ROWS, COLS);

// Fungsi bunyi buzzer
void beepBuzzer(int duration) {
  digitalWrite(buzzPin, HIGH);
  delay(duration);
  digitalWrite(buzzPin, LOW);
}

// ISR
void IRAM_ATTR pulseCounter() {
  pulseCount++;
}

void processKey(char key);

// setup
void setup() {
  Serial.begin(115200);
  lcd.begin();
  lcd.backlight();

  pinMode(pumpPin, OUTPUT);
  pinMode(buzzPin, OUTPUT);
  pinMode(flowPin, INPUT_PULLUP);

  digitalWrite(pumpPin, LOW);
  digitalWrite(buzzPin, LOW);

  attachInterrupt(digitalPinToInterrupt(flowPin), pulseCounter, RISING);

  prefs.begin("flowData", false);
  volume = prefs.getFloat("volume", 0.0);
  target = prefs.getFloat("target", 0.0);
  statusPompa = prefs.getBool("pumpStatus", false);
  digitalWrite(pumpPin, statusPompa ? HIGH : LOW);


  actualDosingTarget = target - COMPENSATION_LITERS;
  if (actualDosingTarget < 0) actualDosingTarget = 0;

  lcd.clear();
  lcd.print("Menghubungkan...");
  
  // WiFi setup
  WiFi.begin(ssid, password);
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  lcd.clear();
  lcd.print("WiFi Terhubung!");
  delay(1500);
  lcd.clear();

// Firebase setup
  config.api_key = api_key;
  config.database_url = database_url;

  auth.user.email = "anya@mail.com";
  auth.user.password = "123456";

  Firebase.begin(&config, &auth);
  Firebase.reconnectWiFi(true);
  Serial.println("Firebase siap digunakan!");

}

//Loop
void loop() {
  char key = keypad.getKey();
  if (key) processKey(key);

  static unsigned long lastMeasure = 0;
  if (millis() - lastMeasure >= 1000) {
    lastMeasure = millis();

    noInterrupts();
    pulses = pulseCount;
    tpulses += pulses;
    pulseCount = 0;
    interrupts();

    debit = (pulses / K_FACTOR) * 60;
    volume += debit / 60.0;

    // Kontrol pompa
    if (statusPompa) {
      digitalWrite(pumpPin, HIGH);
      //lcd.clear();
      //lcd.print("Pompa: ON");

      Serial.printf("Pulse: %lu | Debit: %.2f L/m | Volume: %.2f L\n", pulses, debit, volume);
if (statusPompa && targetConfirmed && target > 0 && volume >= target) {
    digitalWrite(pumpPin, LOW);
    statusPompa = false;
    targetConfirmed = false;
    lastLocalChange = millis();
    Firebase.RTDB.setBool(&fbdo, "/pump/status", false);

    pumpRunTime = (millis() - pumpStartMillis) / 1000;
    if (Firebase.ready()) Firebase.RTDB.setInt(&fbdo, "/pump/time", pumpRunTime);

    lcd.clear();
    lcd.print("Target tercapai");
    beepBuzzer(500);
  }
}
  else {
      digitalWrite(pumpPin, LOW);
    }
  }

  // Tampilkan data di LCD
  if (!typingTarget) {
    float v2 = (volume > target && target > 0) ? target : volume;

    lcd.setCursor(0, 0);
    lcd.print("D:");
    lcd.print(debit, 2);
    lcd.print(" V:");
    lcd.print(v2, 2);
    lcd.print("   ");

    lcd.setCursor(0, 1);
    lcd.print("T:");
    lcd.print(target, 1);
    lcd.print(" ");
    lcd.print(statusPompa ? "ON " : "OFF");

// Kirim data ke Firebase
if (Firebase.ready() && (millis() - sendDataPrevMillis > 5000 || sendDataPrevMillis == 0)) {
  sendDataPrevMillis = millis();

  Firebase.RTDB.setFloat(&fbdo, "/hasil_pembacaan/debit", debit);

  Firebase.RTDB.setString(&fbdo, "/pump/perangkat", "keypad");
  Firebase.RTDB.setBool(&fbdo, "/pump/status", statusPompa);
  Firebase.RTDB.setFloat(&fbdo, "/pump/target", target);
  Firebase.RTDB.setInt(&fbdo, "/pump/time", pumpRunTime);
  Firebase.RTDB.setFloat(&fbdo, "/pump/volume", volume);
}

static unsigned long lastCheck = 0;
if (Firebase.ready() && (millis() - lastCheck > 1000)) {
  lastCheck = millis();

  // 🔹 Cek status pompa di Firebase
  bool remoteStatus = statusPompa;
  if (Firebase.RTDB.getBool(&fbdo, "/pump/status", &remoteStatus)) {
    if (remoteStatus != statusPompa) {
      statusPompa = remoteStatus;
      digitalWrite(pumpPin, statusPompa ? HIGH : LOW);
      lastLocalChange = millis();

      if (statusPompa) {
        pumpStartMillis = millis();
        lcd.clear();
        lcd.print("Pompa: ON (FB)");
        Firebase.RTDB.setString(&fbdo, "/pump/perangkat", "firebase");
        beepBuzzer(100);
      } else {
        pumpRunTime = (millis() - pumpStartMillis) / 1000;
        Firebase.RTDB.setInt(&fbdo, "/pump/time", pumpRunTime);
        lcd.clear();
        lcd.print("Pompa: OFF (FB)");
        beepBuzzer(200);
      }
    }
  }
// target firebase
  float remoteTarget = 0.0;
  if (Firebase.RTDB.getFloat(&fbdo, "/pump/target", &remoteTarget)) {
    if (remoteTarget >= 0 && target != remoteTarget) {
      target = remoteTarget;
      prefs.putFloat("target", target);
      targetConfirmed = (target > 0);
      volume = 0.0;
      prefs.putFloat("volume", volume);
      lcd.setCursor(0, 1);
      lcd.print("Target:");
      lcd.print(target, 2);

    bool resetCommand = false;
    if (Firebase.RTDB.getBool(&fbdo, "/pump/reset", &resetCommand)) {
      if (resetCommand) {
        volume = 0.0;
        pumpRunTime = 0;
        prefs.putFloat("volume", 0.0);
        Firebase.RTDB.setBool(&fbdo, "/pump/reset", false); // reset flag di Firebase

        lcd.clear();
        lcd.print("Firebase reset");
        beepBuzzer(300);
          }
        }
      }
    }
  }
}
}

// key input
void processKey(char key) {
  if (targetConfirmed && key != 'B' && key != 'C' && key != 'D') {
    if (key != 'A') return;
  }

  if (key >= '0' && key <= '9') {
    bufferKey += key;
    typingTarget = true;
    lcd.clear();
    lcd.print("Target (L): ");
    lcd.print(bufferKey);
    beepBuzzer(50);
  }

  if (key == 'A') {
    lcd.clear();
    
    lcd.print(WiFi.localIP());
    delay(2000);
    beepBuzzer(50);
  }
  if (key == 'B') {
    lastLocalChange = millis();

    if (statusPompa) {
      if (Firebase.ready()) Firebase.RTDB.setBool(&fbdo, "/pump/status", false);
      Serial.println("Pompa dimatikan!");
      pumpRunTime = (millis() - pumpStartMillis) / 1000;
      if (Firebase.ready()) Firebase.RTDB.setInt(&fbdo, "/pump/time", pumpRunTime);
    } else {
      if (Firebase.ready()) Firebase.RTDB.setBool(&fbdo, "/pump/status", true);
      Serial.println("Pompa dinyalakan!");
      pumpStartMillis = millis();
      pumpRunTime = 0;
    }

    statusPompa = !statusPompa;
    digitalWrite(pumpPin, statusPompa ? HIGH : LOW);
    lcd.clear();
    lcd.print("Pompa ");
    lcd.print(statusPompa ? "ON" : "OFF");
    beepBuzzer(50);
    prefs.putBool("pumpStatus", statusPompa);
  }

  if (key == 'C') {
    volume = 0;
    prefs.putFloat("volume", volume);
    lcd.clear();
    lcd.print("Volume reset");
    beepBuzzer(100);
    delay(1000);
  }

else if (key == 'D') {
  if (typingTarget) {
    if (!bufferKey.endsWith(".") && bufferKey.indexOf('.') == -1) {
      bufferKey += ".";
      lcd.clear();
      lcd.print("Target (L): ");
      lcd.print(bufferKey);
      beepBuzzer(50);
    }
  } else {
    target = 0;
    volume = 0;
    pumpRunTime = 0;
    statusPompa = false;
    digitalWrite(pumpPin, LOW);

    prefs.putFloat("target", 0);
    prefs.putFloat("volume", 0);
    prefs.putUInt("pumpRunTime", 0);
    prefs.putBool("pumpStatus", false);

    if (Firebase.ready()) {
      Firebase.RTDB.setFloat(&fbdo, "/pump/target", 0);
      Firebase.RTDB.setFloat(&fbdo, "/pump/volume", 0);
      Firebase.RTDB.setInt(&fbdo, "/pump/time", 0);
      Firebase.RTDB.setBool(&fbdo, "/pump/status", false);
    }

    lcd.clear();
    lcd.print("Target direset");
    lcd.setCursor(0, 1);
    lcd.print("V:");
    lcd.print(volume, 2);
    beepBuzzer(150);
    delay(800);
    lcd.clear();
  }
}

if (key == '#' || key == 'E') {
  if (bufferKey.length() > 0) {
    target = bufferKey.toFloat();
    prefs.putFloat("target", target);
    bufferKey = "";
    typingTarget = false;
    targetConfirmed = true;

    // Reset volume dan mulai pompa
    volume = 0.0;
    prefs.putFloat("volume", volume);
    statusPompa = true;
    digitalWrite(pumpPin, HIGH);
    pumpStartMillis = millis();

    // Laporkan ke Firebase
    if (Firebase.ready()) {
      Firebase.RTDB.setBool(&fbdo, "/pump/status", true);
      Firebase.RTDB.setFloat(&fbdo, "/pump/target", target);
      Firebase.RTDB.setString(&fbdo, "/pump/perangkat", "keypad");
    }

    lcd.clear();
    lcd.print("Mulai pompa...");
    lcd.setCursor(0, 1);
    lcd.print("Target: ");
    lcd.print(target, 2);
    beepBuzzer(200);
  }
}

  if (key == '*') {
    if (bufferKey.length() > 0) bufferKey.remove(bufferKey.length() - 1);
    typingTarget = true;
    lcd.clear();
    lcd.print("Target (L): ");
    lcd.print(bufferKey);
    beepBuzzer(50);
  }
}