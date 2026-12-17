#include <Wire.h>
#include <DHT.h>
#include <Adafruit_BMP280.h>
#include <ArduinoJson.h>

#define DHTPIN PA1
#define DHTTYPE DHT22
#define MQ_PIN PA0

#define VIB_PIN PA4     // Датчик вибрации (DO)
#define SOUND_PIN PA5   // Датчик звука (DO)

#define RELAY1_PIN PB12
#define RELAY2_PIN PB13

#define GAS_THRESHOLD 1800
#define SerialESP Serial // Используем стандартный UART1 (TX=PA9, RX=PA10)

DHT dht(DHTPIN, DHTTYPE);
Adafruit_BMP280 bmp;

bool bmpOk = false;
bool r1State = false;
bool r2State = false;
unsigned long lastSend = 0;

volatile bool vibTriggered = false;
volatile bool soundTriggered = false;
volatile unsigned long lastVibTime = 0;
volatile unsigned long lastSoundTime = 0;

void onVibration() {
  if (millis() - lastVibTime > 200) {
    vibTriggered = true;
    lastVibTime = millis();
  }
}

void onSound() {
  if (millis() - lastSoundTime > 200) {
    soundTriggered = true;
    lastSoundTime = millis();
  }
}

void setup() {
  pinMode(RELAY1_PIN, OUTPUT);
  pinMode(RELAY2_PIN, OUTPUT);
  digitalWrite(RELAY1_PIN, LOW);
  digitalWrite(RELAY2_PIN, LOW);

  pinMode(VIB_PIN, INPUT);
  pinMode(SOUND_PIN, INPUT);

  attachInterrupt(digitalPinToInterrupt(VIB_PIN), onVibration, CHANGE);
  attachInterrupt(digitalPinToInterrupt(SOUND_PIN), onSound, CHANGE);

  analogReadResolution(12);
  SerialESP.begin(115200);
  dht.begin();

  Wire.setSDA(PB7);
  Wire.setSCL(PB6);
  Wire.begin();
  if (bmp.begin(0x76) || bmp.begin(0x77)) {
    bmpOk = true;
  }
}

void loop() {
  if (SerialESP.available()) {
    String cmd = SerialESP.readStringUntil('\n');
    cmd.trim();
    if (cmd == "CMD:R1=1") r1State = true;
    else if (cmd == "CMD:R1=0") r1State = false;
    else if (cmd == "CMD:R2=1") r2State = true;
    else if (cmd == "CMD:R2=0") r2State = false;

    digitalWrite(RELAY1_PIN, r1State ? HIGH : LOW);
    digitalWrite(RELAY2_PIN, r2State ? HIGH : LOW);
  }

  if (millis() - lastSend >= 2000 || vibTriggered || soundTriggered) {
    lastSend = millis();

    noInterrupts();
    bool vib = vibTriggered;
    bool snd = soundTriggered;
    vibTriggered = false;
    soundTriggered = false;
    interrupts();

    float temp = dht.readTemperature();
    float hum = dht.readHumidity();
    float press = bmpOk ? (bmp.readPressure() / 133.322) : 0.0;
    int gasRaw = analogRead(MQ_PIN);
    bool gasAlarm = (gasRaw > GAS_THRESHOLD);

    if (gasAlarm && !r2State) {
      r2State = true;
      digitalWrite(RELAY2_PIN, HIGH);
    }

    JsonDocument doc;
    doc["t"] = isnan(temp) ? 0.0 : round(temp * 10) / 10.0;
    doc["h"] = isnan(hum) ? 0.0 : round(hum * 10) / 10.0;
    doc["p"] = round(press * 10) / 10.0;
    doc["gas"] = gasRaw;
    doc["alarm"] = gasAlarm ? 1 : 0;
    doc["vib"] = vib ? 1 : 0;
    doc["snd"] = snd ? 1 : 0;
    doc["r1"] = r1State ? 1 : 0;
    doc["r2"] = r2State ? 1 : 0;

    serializeJson(doc, SerialESP);
    SerialESP.println();
  }
}