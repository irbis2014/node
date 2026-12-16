#include <ESP8266WiFi.h>
#include <ESPAsyncTCP.h>
#include <ESPAsyncWebServer.h>
#include <LittleFS.h>
#include <PubSubClient.h>
#include <ArduinoJson.h>
#include <ElegantOTA.h>

struct Config {
  char ssid[32] = "";
  char pass[64] = "";
  char mqtt_host[64] = "m1.wqtt.ru";
  int mqtt_port = 1883;
  char mqtt_user[32] = "";
  char mqtt_pass[64] = "";
} cfg;

WiFiClient espClient;
PubSubClient mqtt(espClient);
AsyncWebServer server(80);

String latestJson = "{\"t\":0,\"h\":0,\"p\":0,\"gas\":0,\"alarm\":0,\"vib\":0,\"snd\":0,\"r1\":0,\"r2\":0}";
unsigned long lastMqttReconnect = 0;
bool shouldReboot = false;

void loadConfig() {
  if (!LittleFS.exists("/config.json")) return;
  File f = LittleFS.open("/config.json", "r");
  if (!f) return;
  StaticJsonDocument<512> doc;
  if (deserializeJson(doc, f) == DeserializationError::Ok) {
    strlcpy(cfg.ssid, doc["ssid"] | "", sizeof(cfg.ssid));
    strlcpy(cfg.pass, doc["pass"] | "", sizeof(cfg.pass));
    strlcpy(cfg.mqtt_host, doc["mqtt_host"] | "m1.wqtt.ru", sizeof(cfg.mqtt_host));
    cfg.mqtt_port = doc["mqtt_port"] | 1883;
    strlcpy(cfg.mqtt_user, doc["mqtt_user"] | "", sizeof(cfg.mqtt_user));
    strlcpy(cfg.mqtt_pass, doc["mqtt_pass"] | "", sizeof(cfg.mqtt_pass));
  }
  f.close();
}

void saveConfig() {
  StaticJsonDocument<512> doc;
  doc["ssid"] = cfg.ssid;
  doc["pass"] = cfg.pass;
  doc["mqtt_host"] = cfg.mqtt_host;
  doc["mqtt_port"] = cfg.mqtt_port;
  doc["mqtt_user"] = cfg.mqtt_user;
  doc["mqtt_pass"] = cfg.mqtt_pass;
  File f = LittleFS.open("/config.json", "w");
  if (f) {
    serializeJson(doc, f);
    f.close();
  }
}

void mqttCallback(char* topic, byte* payload, unsigned int length) {
  String msg;
  for (unsigned int i = 0; i < length; i++) msg += (char)payload[i];
  String t = String(topic);

  if (t == "home/r1/set") Serial.println(msg == "1" ? "CMD:R1=1" : "CMD:R1=0");
  else if (t == "home/r2/set") Serial.println(msg == "1" ? "CMD:R2=1" : "CMD:R2=0");
}

void reconnectMqtt() {
  if (strlen(cfg.mqtt_host) == 0 || strlen(cfg.mqtt_user) == 0) return;
  if (mqtt.connect("ESP12S_Sensors", cfg.mqtt_user, cfg.mqtt_pass)) {
    mqtt.subscribe("home/r1/set");
    mqtt.subscribe("home/r2/set");
  }
}

void publishToMqtt(const String& jsonStr) {
  if (!mqtt.connected()) return;
  StaticJsonDocument<256> doc;
  if (deserializeJson(doc, jsonStr) == DeserializationError::Ok) {
    mqtt.publish("home/sensor/temp", String((float)doc["t"]).c_str(), true);
    mqtt.publish("home/sensor/hum", String((float)doc["h"]).c_str(), true);
    mqtt.publish("home/sensor/press", String((float)doc["p"]).c_str(), true);
    mqtt.publish("home/sensor/gas", String((int)doc["gas"]).c_str(), true);
    mqtt.publish("home/sensor/alarm", String((int)doc["alarm"]).c_str(), true);
    mqtt.publish("home/sensor/vib", String((int)doc["vib"]).c_str(), false);
    mqtt.publish("home/sensor/snd", String((int)doc["snd"]).c_str(), false);
    mqtt.publish("home/r1/state", String((int)doc["r1"]).c_str(), true);
    mqtt.publish("home/r2/state", String((int)doc["r2"]).c_str(), true);
  }
}

void setupWiFi() {
  WiFi.mode(WIFI_AP_STA);
  WiFi.softAP("SmartHome_Setup", "12345678");

  if (strlen(cfg.ssid) > 0) {
    WiFi.begin(cfg.ssid, cfg.pass);
    unsigned long start = millis();
    while (WiFi.status() != WL_CONNECTED && millis() - start < 10000) {
      delay(250);
    }
    if (WiFi.status() == WL_CONNECTED) {
      WiFi.softAPdisconnect(true);
      WiFi.mode(WIFI_STA);
    }
  }
}

void setup() {
  Serial.begin(115200);
  LittleFS.begin();
  loadConfig();
  setupWiFi();

  mqtt.setServer(cfg.mqtt_host, cfg.mqtt_port);
  mqtt.setCallback(mqttCallback);

  server.serveStatic("/", LittleFS, "/").setDefaultFile("index.html");

  server.on("/data", HTTP_GET, [](AsyncWebServerRequest *request) {
    request->send(200, "application/json", latestJson);
  });

  server.on("/cmd", HTTP_POST, [](AsyncWebServerRequest *request) {
    if (request->hasParam("r") && request->hasParam("s")) {
      Serial.println("CMD:R" + request->getParam("r")->value() + "=" + request->getParam("s")->value());
      request->send(200, "text/plain", "OK");
    } else {
      request->send(400, "text/plain", "Bad Request");
    }
  });

  server.on("/get_cfg", HTTP_GET, [](AsyncWebServerRequest *request) {
    StaticJsonDocument<256> doc;
    doc["ssid"] = cfg.ssid;
    doc["mqtt_host"] = cfg.mqtt_host;
    doc["mqtt_port"] = cfg.mqtt_port;
    doc["mqtt_user"] = cfg.mqtt_user;
    String out;
    serializeJson(doc, out);
    request->send(200, "application/json", out);
  });

  server.on("/save_cfg", HTTP_POST, [](AsyncWebServerRequest *request) {
    if (request->hasParam("ssid", true)) strlcpy(cfg.ssid, request->getParam("ssid", true)->value().c_str(), sizeof(cfg.ssid));
    if (request->hasParam("pass", true) && request->getParam("pass", true)->value().length() > 0) {
      strlcpy(cfg.pass, request->getParam("pass", true)->value().c_str(), sizeof(cfg.pass));
    }
    if (request->hasParam("mqtt_host", true)) strlcpy(cfg.mqtt_host, request->getParam("mqtt_host", true)->value().c_str(), sizeof(cfg.mqtt_host));
    if (request->hasParam("mqtt_port", true)) cfg.mqtt_port = request->getParam("mqtt_port", true)->value().toInt();
    if (request->hasParam("mqtt_user", true)) strlcpy(cfg.mqtt_user, request->getParam("mqtt_user", true)->value().c_str(), sizeof(cfg.mqtt_user));
    if (request->hasParam("mqtt_pass", true) && request->getParam("mqtt_pass", true)->value().length() > 0) {
      strlcpy(cfg.mqtt_pass, request->getParam("mqtt_pass", true)->value().c_str(), sizeof(cfg.mqtt_pass));
    }
    saveConfig();
    request->send(200, "text/plain", "Saved. Rebooting...");
    shouldReboot = true;
  });

  ElegantOTA.begin(&server);
  server.begin();
}

void loop() {
  ElegantOTA.loop();

  if (shouldReboot) {
    delay(1000);
    ESP.restart();
  }

  if (WiFi.status() == WL_CONNECTED) {
    if (!mqtt.connected()) {
      if (millis() - lastMqttReconnect > 5000) {
        lastMqttReconnect = millis();
        reconnectMqtt();
      }
    } else {
      mqtt.loop();
    }
  }

  if (Serial.available()) {
    String line = Serial.readStringUntil('\n');
    line.trim();
    if (line.startsWith("{") && line.endsWith("}")) {
      latestJson = line;
      publishToMqtt(latestJson);
    }
  }
}
