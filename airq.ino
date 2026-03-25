#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>

// -------- WIFI --------
const char* ssid = "MSI3031";
const char* password = "ARMY5640";

// -------- PINS --------
#define DUST_LED_PIN 2
#define DUST_SENSOR_PIN 34
#define RELAY_PIN 26
#define DHTPIN 25
#define DHTTYPE DHT11

// -------- OBJECTS --------
WebServer server(80);
DHT dht(DHTPIN, DHTTYPE);
LiquidCrystal_I2C lcd(0x27, 16, 2);

// -------- VARIABLES --------
float temperature = 0;
float humidity = 0;

float dustDensity = 0;
float filteredDust = 0;
float previousDust = 0;

float cleanAirVoltage = 0;

// 🔥 TUNED VALUE
float sensitivity = 0.15;

// RELAY CONTROL
bool relayState = false;
bool autoMode = true;

// HYSTERESIS
float ON_THRESHOLD = 120;
float OFF_THRESHOLD = 80;

// DUST DETECTION DELAY
unsigned long dustDetectTime = 0;
bool dustDetected = false;

unsigned long lastRead = 0;

// -------- WEB PAGE --------
String webpage = R"rawliteral(
<!DOCTYPE html><html>
<head>
<meta name="viewport" content="width=device-width, initial-scale=1">
<style>
body{font-family:Arial;text-align:center;background:#0f2027;color:white;}
.card{background:white;color:black;padding:15px;margin:10px;border-radius:12px;}
button{padding:10px;margin:5px;border:none;border-radius:8px;}
</style>
</head>
<body>

<h2>Smart Air Monitoring</h2>

<div class="card">Dust: <span id="d">--</span></div>
<div class="card">Temp: <span id="t">--</span></div>
<div class="card">Hum: <span id="h">--</span></div>
<div class="card">Motor: <span id="r">--</span></div>
<div class="card">Mode: <span id="m">--</span></div>

<button onclick="fetch('/on')">ON</button>
<button onclick="fetch('/off')">OFF</button>
<button onclick="fetch('/auto')">AUTO</button>
<button onclick="fetch('/manual')">MANUAL</button>

<script>
setInterval(()=>{
fetch('/data').then(r=>r.json()).then(d=>{
document.getElementById("d").innerHTML=d.dust.toFixed(1);
document.getElementById("t").innerHTML=d.temp;
document.getElementById("h").innerHTML=d.hum;
document.getElementById("r").innerHTML=d.relay;
document.getElementById("m").innerHTML=d.mode;
});
},1000);
</script>

</body></html>
)rawliteral";

// -------- HANDLERS --------
void handleRoot(){ server.send(200,"text/html",webpage); }

void handleData(){
  String json="{\"dust\":"+String(dustDensity)+
              ",\"temp\":"+String(temperature)+
              ",\"hum\":"+String(humidity)+
              ",\"relay\":\""+String(relayState?"ON":"OFF")+
              "\",\"mode\":\""+String(autoMode?"AUTO":"MANUAL")+"\"}";
  server.send(200,"application/json",json);
}

// -------- RELAY --------
void relayON(){
  digitalWrite(RELAY_PIN, LOW);
  relayState = true;
}
void relayOFF(){
  digitalWrite(RELAY_PIN, HIGH);
  relayState = false;
}

void handleOn(){ relayON(); server.send(200,"text/plain","ON"); }
void handleOff(){ relayOFF(); server.send(200,"text/plain","OFF"); }
void handleAuto(){ autoMode=true; server.send(200,"text/plain","AUTO"); }
void handleManual(){ autoMode=false; server.send(200,"text/plain","MANUAL"); }

// -------- CALIBRATION --------
void calibrateSensor(){
  Serial.println("Calibrating... Keep in clean air");

  float sum = 0;

  for(int i=0;i<50;i++){
    digitalWrite(DUST_LED_PIN, LOW);
    delayMicroseconds(280);
    int val = analogRead(DUST_SENSOR_PIN);
    digitalWrite(DUST_LED_PIN, HIGH);

    float voltage = val * (3.3 / 4095.0);
    sum += voltage;
    delay(50);
  }

  cleanAirVoltage = (sum / 50.0) - 0.05;

  Serial.print("Offset: ");
  Serial.println(cleanAirVoltage);
}

// -------- SETUP --------
void setup(){
  Serial.begin(115200);

  pinMode(DUST_LED_PIN, OUTPUT);
  pinMode(RELAY_PIN, OUTPUT);

  relayOFF();

  dht.begin();

  Wire.begin(33,32);
  lcd.begin(16,2);
  lcd.backlight();

  lcd.print("Calibrating...");
  calibrateSensor();
  lcd.clear();

  WiFi.begin(ssid, password);
  lcd.print("Connecting...");
  while (WiFi.status() != WL_CONNECTED) {
    delay(500);
    Serial.print(".");
  }

  lcd.clear();
  lcd.print("Connected!");
  lcd.setCursor(0,1);
  lcd.print(WiFi.localIP());
  delay(2000);
  lcd.clear();

  server.on("/",handleRoot);
  server.on("/data",handleData);
  server.on("/on",handleOn);
  server.on("/off",handleOff);
  server.on("/auto",handleAuto);
  server.on("/manual",handleManual);

  server.begin();
}

// -------- LOOP --------
void loop(){
  server.handleClient();

  if(millis() - lastRead > 1000){
    lastRead = millis();

    // -------- AVERAGING --------
    int sum = 0;
    for(int i=0;i<10;i++){
      digitalWrite(DUST_LED_PIN, LOW);
      delayMicroseconds(280);
      sum += analogRead(DUST_SENSOR_PIN);
      digitalWrite(DUST_LED_PIN, HIGH);
      delay(10);
    }
    int val = sum / 10;

    float voltage = val * (3.3 / 4095.0);

    // -------- RAW DUST --------
    float rawDust = (voltage - cleanAirVoltage) * 1000 * sensitivity;
    if(rawDust < 0) rawDust = 0;

    // -------- STRONG SMOOTHING --------
    filteredDust = (0.85 * filteredDust) + (0.15 * rawDust);
    dustDensity = filteredDust;

    // -------- DUST DETECTION --------
    if(dustDensity > 100){
      if(!dustDetected){
        dustDetected = true;
        dustDetectTime = millis();
      }
    } else {
      dustDetected = false;
    }

    // -------- DHT --------
    temperature = dht.readTemperature();
    humidity = dht.readHumidity();

    Serial.print("Dust: ");
    Serial.println(dustDensity);

    // -------- SMART RELAY --------
    if(autoMode){

      if(dustDetected && (millis() - dustDetectTime > 2000)){
        if(dustDensity > ON_THRESHOLD){
          relayON();
        }
      }

      if(dustDensity < OFF_THRESHOLD){
        relayOFF();
      }
    }

    // -------- LCD --------
    lcd.clear();
    lcd.setCursor(0,0);
    lcd.print("D:");
    lcd.print((int)dustDensity);
    lcd.print(" T:");
    lcd.print((int)temperature);

    lcd.setCursor(0,1);
    if(dustDensity < 100) lcd.print("Normal");
    else if(dustDensity < 300) lcd.print("Moderate");
    else if(dustDensity < 500) lcd.print("High");
    else lcd.print("Danger");

    lcd.print(" ");
    lcd.print(relayState?"ON":"OFF");
  }
}