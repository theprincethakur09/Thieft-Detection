#include <Arduino.h>
#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <math.h>

// ============================================
// SENTINEL-IoT - HARDWARE CONFIGURATION
// ============================================

#define SHT30_SDA_PIN 4
#define SHT30_SCL_PIN 5
#define SHT30_ADDRESS 0x44

#define PIR_PIN 6

#define RED_LED_PIN 7
#define GREEN_LED_PIN 8

// 3.3V active buzzer (direct GPIO only if current is within GPIO limits)
#define BUZZER_PIN 3

// ============================================
// WIFI ACCESS POINT
// ============================================

const char* AP_SSID = "SENTINEL-IOT";
const char* AP_PASSWORD = "Sentinel@123";

WebServer server(80);

// ============================================
// SENSOR VARIABLES
// ============================================

float temperature = NAN;
float humidity = NAN;

bool sensorConnected = false;
bool motionDetected = false;

unsigned long bootTime = 0;
unsigned long lastSensorRead = 0;

const unsigned long SENSOR_INTERVAL = 2000;

// ============================================
// SHT30 CRC-8
// ============================================

uint8_t calculateCRC(uint8_t data[], uint8_t length) {
  uint8_t crc = 0xFF;

  for (uint8_t i = 0; i < length; i++) {
    crc ^= data[i];

    for (uint8_t bit = 0; bit < 8; bit++) {
      if (crc & 0x80) {
        crc = (crc << 1) ^ 0x31;
      } else {
        crc <<= 1;
      }
    }
  }

  return crc;
}

// ============================================
// READ SHT30
// ============================================

bool readSHT30() {
  Wire.beginTransmission(SHT30_ADDRESS);
  Wire.write(0x2C);
  Wire.write(0x06);

  if (Wire.endTransmission() != 0) {
    return false;
  }

  delay(20);

  uint8_t received = Wire.requestFrom(
    (uint8_t)SHT30_ADDRESS,
    (uint8_t)6
  );

  if (received != 6) {
    return false;
  }

  uint8_t data[6];

  for (int i = 0; i < 6; i++) {
    data[i] = Wire.read();
  }

  if (calculateCRC(data, 2) != data[2]) {
    return false;
  }

  if (calculateCRC(data + 3, 2) != data[5]) {
    return false;
  }

  uint16_t rawTemp =
    ((uint16_t)data[0] << 8) | data[1];

  uint16_t rawHumidity =
    ((uint16_t)data[3] << 8) | data[4];

  temperature =
    -45.0 + (175.0 * rawTemp / 65535.0);

  humidity =
    100.0 * rawHumidity / 65535.0;

  return true;
}

// ============================================
// MOTION AND OUTPUT CONTROL
// ============================================

void updateMotionOutputs() {
  motionDetected = (digitalRead(PIR_PIN) == HIGH);

  if (motionDetected) {
    digitalWrite(RED_LED_PIN, HIGH);
    digitalWrite(GREEN_LED_PIN, LOW);
    digitalWrite(BUZZER_PIN, HIGH);
  } else {
    digitalWrite(RED_LED_PIN, LOW);
    digitalWrite(GREEN_LED_PIN, HIGH);
    digitalWrite(BUZZER_PIN, LOW);
  }
}

// ============================================
// HTML DASHBOARD
// ============================================

const char dashboardHTML[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
<meta name="viewport" content="width=device-width, initial-scale=1">
<title>SENTINEL-IoT Dashboard</title>
<style>
* { box-sizing: border-box; }
body {
  margin: 0;
  font-family: Arial, sans-serif;
  background: #08111f;
  color: white;
}
header {
  background: #111e32;
  padding: 25px;
  text-align: center;
}
header h1 {
  color: #35d6c3;
  margin: 0;
}
.container {
  max-width: 900px;
  margin: auto;
  padding: 20px;
}
.grid {
  display: grid;
  grid-template-columns: repeat(auto-fit, minmax(210px, 1fr));
  gap: 16px;
}
.card {
  background: #14243a;
  padding: 22px;
  border-radius: 14px;
  border: 1px solid #263b55;
}
.card h3 {
  color: #9bb2ca;
  margin-top: 0;
}
.value {
  font-size: 30px;
  font-weight: bold;
  margin: 15px 0;
}
.status {
  font-size: 19px;
  font-weight: bold;
}
.red { color: #ff5555; }
.green { color: #35d6a0; }
.footer {
  text-align: center;
  color: #8195ad;
  margin-top: 25px;
  font-size: 13px;
}
</style>
</head>
<body>
<header>
  <h1>SENTINEL-IoT</h1>
  <p>Smart IoT Security Monitoring System</p>
</header>

<div class="container">
  <div class="grid">

    <div class="card">
      <h3>Temperature</h3>
      <div class="value" id="temperature">-- °C</div>
      <p>SHT30 Sensor</p>
    </div>

    <div class="card">
      <h3>Humidity</h3>
      <div class="value" id="humidity">-- %</div>
      <p>SHT30 Sensor</p>
    </div>

    <div class="card">
      <h3>Motion Detection</h3>
      <div class="status" id="motion">Checking...</div>
      <p>HC-SR501 PIR Sensor</p>
    </div>

    <div class="card">
      <h3>SHT30 Status</h3>
      <div class="status" id="sensorStatus">Checking...</div>
    </div>

    <div class="card">
      <h3>Red LED</h3>
      <div class="status" id="redStatus">OFF</div>
    </div>

    <div class="card">
      <h3>Green LED</h3>
      <div class="status" id="greenStatus">OFF</div>
    </div>

    <div class="card">
      <h3>Buzzer Alarm</h3>
      <div class="status" id="buzzerStatus">OFF</div>
    </div>

  </div>

  <div class="footer">
    <p>SENTINEL-IoT | ESP32-C3 Local Dashboard</p>
    <p id="uptime">Uptime: --</p>
  </div>
</div>

<script>
async function updateDashboard() {
  try {
    const response = await fetch('/data');
    const data = await response.json();

    document.getElementById('temperature').innerText =
      data.temperature === null
        ? '-- °C'
        : data.temperature.toFixed(1) + ' °C';

    document.getElementById('humidity').innerText =
      data.humidity === null
        ? '-- %'
        : data.humidity.toFixed(1) + ' %';

    const motion = document.getElementById('motion');

    if (data.motion) {
      motion.innerText = 'MOTION DETECTED';
      motion.className = 'status red';
    } else {
      motion.innerText = 'NO MOTION';
      motion.className = 'status green';
    }

    const sensor = document.getElementById('sensorStatus');
    sensor.innerText = data.sensorConnected ? 'ONLINE' : 'OFFLINE';
    sensor.className = data.sensorConnected
      ? 'status green'
      : 'status red';

    document.getElementById('redStatus').innerText =
      data.motion ? 'ON' : 'OFF';

    document.getElementById('greenStatus').innerText =
      data.motion ? 'OFF' : 'ON';

    document.getElementById('buzzerStatus').innerText =
      data.motion ? 'ON' : 'OFF';

    document.getElementById('uptime').innerText =
      'Uptime: ' + data.uptime + ' seconds';

  } catch (error) {
    console.log('Dashboard update failed:', error);
  }
}

updateDashboard();
setInterval(updateDashboard, 2000);
</script>
</body>
</html>
)rawliteral";

// ============================================
// JSON DATA API
// ============================================

void handleData() {
  String json = "{";

  json += "\"temperature\":";
  json += isnan(temperature) ? "null" : String(temperature, 2);

  json += ",\"humidity\":";
  json += isnan(humidity) ? "null" : String(humidity, 2);

  json += ",\"sensorConnected\":";
  json += sensorConnected ? "true" : "false";

  json += ",\"motion\":";
  json += motionDetected ? "true" : "false";

  json += ",\"uptime\":";
  json += String((millis() - bootTime) / 1000);

  json += "}";

  server.send(200, "application/json", json);
}

// ============================================
// SETUP
// ============================================

void setup() {
  Serial.begin(115200);
  delay(500);

  bootTime = millis();

  pinMode(PIR_PIN, INPUT);
  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  digitalWrite(RED_LED_PIN, LOW);
  digitalWrite(GREEN_LED_PIN, LOW);
  digitalWrite(BUZZER_PIN, LOW);

  Wire.begin(SHT30_SDA_PIN, SHT30_SCL_PIN);

  WiFi.mode(WIFI_AP);

  bool apStarted = WiFi.softAP(AP_SSID, AP_PASSWORD);

  if (apStarted) {
    Serial.println("WiFi hotspot started");
    Serial.print("IP Address: ");
    Serial.println(WiFi.softAPIP());
  } else {
    Serial.println("WiFi hotspot failed");
  }

  server.on("/", HTTP_GET, []() {
    server.send_P(200, "text/html", dashboardHTML);
  });

  server.on("/data", HTTP_GET, handleData);

  server.begin();

  Serial.println("SENTINEL-IoT ready");
}

// ============================================
// MAIN LOOP
// ============================================

void loop() {
  server.handleClient();

  updateMotionOutputs();

  if (millis() - lastSensorRead >= SENSOR_INTERVAL) {
    lastSensorRead = millis();

    sensorConnected = readSHT30();

    if (sensorConnected) {
      Serial.print("Temperature: ");
      Serial.print(temperature);
      Serial.print(" C | Humidity: ");
      Serial.print(humidity);
      Serial.println(" %");
    } else {
      Serial.println("SHT30 not detected");
    }

    Serial.print("Motion: ");
    Serial.println(motionDetected ? "DETECTED" : "NO MOTION");
  }
}
