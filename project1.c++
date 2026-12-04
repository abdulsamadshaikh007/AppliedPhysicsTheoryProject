#include <WiFi.h>
#include <WebServer.h>
#include <ESP32Servo.h>

// Wi-Fi Access Point Credentials
const char* ssid = "ESP32_Radar";
const char* password = "password123";

// Pin Definitions
const int TRIG_PIN = 5;
const int ECHO_PIN = 18;
const int SERVO_PIN = 13;
const int BUZZER_PIN = 14; // Optional: keeps standard HIGH=ON, LOW=OFF logic

// Radar & Power Stability Settings
const int ALERT_DISTANCE = 25; // Alert threshold in cm
const int MAX_DISTANCE = 100;  // Max radar range in cm

Servo radarServo;
WebServer server(80);

int currentAngle = 90;       // Start at center (90°) to minimize startup torque
int stepAngle = 1;           // 1-degree smooth steps prevent current surges
long currentDistance = 0;
unsigned long lastMoveTime = 0;
const int moveInterval = 55; // Steady step interval (ms) for smooth sweep

const char index_html[] PROGMEM = R"rawliteral(
<!DOCTYPE html>
<html>
<head>
  <meta name="viewport" content="width=device-width, initial-scale=1">
  <title>ESP32 Ultrasonic Radar</title>
  <style>
    body {
      background-color: #050a05;
      color: #00ff41;
      font-family: 'Courier New', Courier, monospace;
      text-align: center;
      margin: 0;
      padding: 20px;
    }
    h1 { margin-bottom: 5px; text-shadow: 0 0 10px #00ff41; }
    .stats { font-size: 1.2rem; margin-bottom: 15px; }
    canvas {
      background-color: #001400;
      border: 2px solid #00ff41;
      border-radius: 10px;
      box-shadow: 0 0 20px rgba(0, 255, 65, 0.3);
      max-width: 100%;
    }
  </style>
</head>
<body>
  <h1>ESP32 ULTRASONIC RADAR</h1>
  <div class="stats">
    Angle: <span id="ang">90</span>&deg; | 
    Distance: <span id="dist">0</span> cm | 
    Status: <span id="stat">CLEAR</span>
  </div>
  <canvas id="radarCanvas" width="700" height="400"></canvas>

  <script>
    const canvas = document.getElementById('radarCanvas');
    const ctx = canvas.getContext('2d');
    const cx = canvas.width / 2;
    const cy = canvas.height - 20;
    const maxRadius = 340;
    const maxCm = 100;
    let blips = [];

    function drawRadarGrid() {
      ctx.strokeStyle = 'rgba(0, 255, 65, 0.35)';
      ctx.lineWidth = 1;
      for (let i = 1; i <= 4; i++) {
        ctx.beginPath();
        ctx.arc(cx, cy, (maxRadius / 4) * i, Math.PI, 0, false);
        ctx.stroke();
      }
      for (let a = 0; a <= 180; a += 30) {
        let rad = (a * Math.PI) / 180;
        ctx.beginPath();
        ctx.moveTo(cx, cy);
        ctx.lineTo(cx - maxRadius * Math.cos(rad), cy - maxRadius * Math.sin(rad));
        ctx.stroke();
      }
    }

    function updateRadar(angle, distance) {
      ctx.fillStyle = 'rgba(0, 20, 0, 0.15)';
      ctx.fillRect(0, 0, canvas.width, canvas.height);
      drawRadarGrid();

      let rad = (angle * Math.PI) / 180;
      ctx.strokeStyle = '#00ff41';
      ctx.lineWidth = 3;
      ctx.beginPath();
      ctx.moveTo(cx, cy);
      ctx.lineTo(cx - maxRadius * Math.cos(rad), cy - maxRadius * Math.sin(rad));
      ctx.stroke();

      if (distance > 0 && distance <= maxCm) {
        let r = (distance / maxCm) * maxRadius;
        let bx = cx - r * Math.cos(rad);
        let by = cy - r * Math.sin(rad);
        blips.push({ x: bx, y: by, life: 1.0 });
      }

      for (let i = blips.length - 1; i >= 0; i--) {
        let b = blips[i];
        ctx.fillStyle = `rgba(255, 40, 40, ${b.life})`;
        ctx.beginPath();
        ctx.arc(b.x, b.y, 6, 0, Math.PI * 2);
        ctx.fill();
        b.life -= 0.03;
        if (b.life <= 0) blips.splice(i, 1);
      }

      document.getElementById('ang').innerText = angle;
      document.getElementById('dist').innerText = distance > maxCm ? '>100' : distance;
      const statEl = document.getElementById('stat');
      if (distance > 0 && distance < 25) {
        statEl.innerText = 'INTRUDER ALERT!';
        statEl.style.color = '#ff2828';
      } else {
        statEl.innerText = 'CLEAR';
        statEl.style.color = '#00ff41';
      }
    }

    setInterval(() => {
      fetch('/data')
        .then(res => res.json())
        .then(data => updateRadar(data.angle, data.distance))
        .catch(err => console.error(err));
    }, 55);
  </script>
</body>
</html>
)rawliteral";

long measureDistance() {
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);

  // 6000us timeout covers ~103 cm max range without blocking the servo sweep
  long duration = pulseIn(ECHO_PIN, HIGH, 6000);
  if (duration == 0) return 999;
  return duration * 0.0343 / 2;
}

void handleRoot() {
  server.send(200, "text/html", index_html);
}

void handleData() {
  String json = "{\"angle\":" + String(currentAngle) + ",\"distance\":" + String(currentDistance) + "}";
  server.send(200, "application/json", json);
}

void setup() {
  Serial.begin(115200);

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);

  // 1. Start Wi-Fi FIRST and let radio stabilize before energizing the motor
  WiFi.softAP(ssid, password);
  WiFi.setTxPower(WIFI_POWER_11dBm);
  delay(500);

  Serial.print("Radar AP IP Address: ");
  Serial.println(WiFi.softAPIP());

  server.on("/", handleRoot);
  server.on("/data", handleData);
  server.begin();

  // 2. Attach servo AFTER Wi-Fi is stable, starting softly at center (90°)
  radarServo.attach(SERVO_PIN);
  radarServo.write(90);
  delay(300);
}

void loop() {
  server.handleClient();

  if (millis() - lastMoveTime >= moveInterval) {
    lastMoveTime = millis();

    radarServo.write(currentAngle);
    currentDistance = measureDistance();

    
    if (currentDistance > 0 && currentDistance < ALERT_DISTANCE) {
      digitalWrite(BUZZER_PIN, HIGH);
    } else {
      digitalWrite(BUZZER_PIN, LOW);
    }

    currentAngle += stepAngle;
    if (currentAngle >= 180 || currentAngle <= 0) {
      stepAngle = -stepAngle;
    }
  }
}
