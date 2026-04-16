#include <DHT.h>
#include <WiFi.h>
#define ENABLE_DATABASE
#include <WiFiClientSecure.h>
#include <FirebaseClient.h>

#define WIFI_SSID "IOT"
#define WIFI_PASSWORD "123456789"
#define API_KEY "AIzaSyCrAnFaXDmnqrZiH9f-jpVzuqN2eqknTCM"
#define DATABASE_URL "https://iot-smart-home-f8fa9-default-rtdb.europe-west1.firebasedatabase.app"

// DHT22
#define DHTPIN 23
#define DHTTYPE DHT11

// UART
#define UART_RX_PIN 16
#define UART_TX_PIN 17

// ───── RELAY JD MAPPING (IMPORTANT) ─────
#define RELAY_JD1 22
#define RELAY_JD2 23
#define RELAY_JD3 24
#define RELAY_JD4 25
#define RELAY_JD5 26
#define RELAY_JD6 27  // lampe escaliers
#define RELAY_JD7 28  // lampe garage exterieure
#define RELAY_JD8 29  // lampe garage interieure
#define RELAY_JD9 30  // gachette porte
#define RELAY_JD10 31 // lampe principale salon
#define RELAY_JD11 32 // climatiseur (2)
#define RELAY_JD12 33 // alimentation

// ───── LOGICAL ALIASES ─────
#define RELAY_KITCHEN1 RELAY_JD1
#define RELAY_KITCHEN2 RELAY_JD2
#define RELAY_STAIRS RELAY_JD6
#define RELAY_GARAGE_EXT RELAY_JD7
#define RELAY_GARAGE_INT RELAY_JD8
#define RELAY_DOOR RELAY_JD9
#define RELAY_LIVINGROOM RELAY_JD10
#define RELAY_AC RELAY_JD11

// Thresholds
#define DOOR_DISTANCE_CM 15
#define TEMP_THRESHOLD 20.0

WiFiClientSecure ssl_client;
using AsyncClient = AsyncClientClass;
AsyncClient aClient(ssl_client);
NoAuth no_auth;
FirebaseApp app;
RealtimeDatabase Database;
DHT dht(DHTPIN, DHTTYPE);

String currentMode = "manual";
bool cmd_ac = true;
bool cmd_garage_ext = true;
bool cmd_garage_int = true;
bool cmd_livingroom = true;
bool cmd_kitchen1 = true;
bool cmd_kitchen2 = true;
bool cmd_stairs = true;
bool cmd_door = true;
bool firebaseReady = true;

unsigned long lastSensorUpload = 0;
const unsigned long UPLOAD_INTERVAL = 3000;
const unsigned long GAZ_HOLD_MS = 60000;
const unsigned long INFRA_LIGHT_HOLD_MS = 60000;

// UART buffer
String uartBuffer = "";

// Sensor values (from Mega)
bool motionDetected = false;
bool gazDetected = false;
bool flameDetected = false;
bool infra1Detected = false;
bool infra2Detected = false;
long doorDistance = 100;
unsigned long gazHoldUntil = 0;
unsigned long infraLightHoldUntil = 0;

bool hasReached(unsigned long deadline)
{
  return (long)(millis() - deadline) >= 0;
}

bool isUnsignedNumber(const String &value)
{
  if (value.length() == 0)
    return false;

  for (size_t i = 0; i < value.length(); i++)
  {
    if (!isDigit(value[i]))
      return false;
  }

  return true;
}

void handleInputEvent(int pin, bool state)
{
  switch (pin)
  {
  case 3:
    motionDetected = state;
    break;
  case 4:
    if (state)
    {
      gazDetected = true;
      gazHoldUntil = millis() + GAZ_HOLD_MS;
    }
    else if (hasReached(gazHoldUntil))
    {
      gazDetected = false;
    }
    break;
  case 5:
    flameDetected = state;
    break;
  case 6:
    infra1Detected = state;
    if (state)
      infraLightHoldUntil = millis() + INFRA_LIGHT_HOLD_MS;
    break;
  case 7:
    infra2Detected = state;
    if (state)
      infraLightHoldUntil = millis() + INFRA_LIGHT_HOLD_MS;
    break;
  default:
    Serial.printf("Unknown input pin: %d\n", pin);
    break;
  }
}

// ───── UART SEND ─────
void sendRelay(int pin, bool activate)
{
  Serial2.printf("R,%d,%d\n", pin, activate ? 1 : 0);
}

// ───── UART RECEIVE ─────
void receiveMega()
{
  while (Serial2.available())
  {
    char c = Serial2.read();

    if (c == '\n')
    {
      Serial.println("UART RX: " + uartBuffer);

      uartBuffer.trim();

      if (uartBuffer.startsWith("I,"))
      {
        int i1 = uartBuffer.indexOf(',', 2);

        if (i1 != -1)
        {
          String pinText = uartBuffer.substring(2, i1);
          String stateText = uartBuffer.substring(i1 + 1);

          if (isUnsignedNumber(pinText) && (stateText == "0" || stateText == "1"))
          {
            int pin = pinText.toInt();
            bool state = stateText == "1";
            handleInputEvent(pin, state);
          }
        }
      }

      uartBuffer = "";
    }
    else if (c != '\r')
    {
      uartBuffer += c;
    }
  }
}

// ───── WIFI ─────
void connectWiFi()
{
  WiFi.begin(WIFI_SSID, WIFI_PASSWORD);
  Serial.print("Connecting to WiFi");

  int retries = 0;
  while (WiFi.status() != WL_CONNECTED && retries < 20)
  {
    delay(500);
    Serial.print(".");
    retries++;
  }

  if (WiFi.status() == WL_CONNECTED)
    Serial.println("\nWiFi connected!");
  else
    Serial.println("\nWiFi failed.");
}

// ───── FIREBASE ─────
void initFirebase()
{
  ssl_client.setInsecure();
  initializeApp(aClient, app, getAuth(no_auth), 2000);
  app.getApp<RealtimeDatabase>(Database);
  Database.url(DATABASE_URL);

  unsigned long t = millis();
  while (!app.ready() && millis() - t < 10000)
  {
    app.loop();
    delay(300);
  }

  firebaseReady = app.ready();
}

// ───── FIREBASE OPS ─────
void uploadSensors(float temp, float humidity, bool gaz, bool flame, bool infra1, bool infra2, bool motion, String doorState)
{
  if (!firebaseReady || WiFi.status() != WL_CONNECTED)
    return;

  bool okTemp = Database.set<float>(aClient, "/sensors/temperature", temp);
  bool okHumidity = Database.set<float>(aClient, "/sensors/humidity", humidity);
  bool okGaz = Database.set<bool>(aClient, "/sensors/gaz", gaz);
  bool okFlame = Database.set<bool>(aClient, "/sensors/flame", flame);
  bool okInfra1 = Database.set<bool>(aClient, "/sensors/infra1", infra1);
  bool okInfra2 = Database.set<bool>(aClient, "/sensors/infra2", infra2);
  bool okMotion = Database.set<bool>(aClient, "/sensors/motion", motion);
  bool okDoor = Database.set<String>(aClient, "/access/door", doorState);
}

void fetchCommands()
{
  if (!firebaseReady || WiFi.status() != WL_CONNECTED)
    return;

  currentMode = Database.get<String>(aClient, "/mode");

  cmd_ac = Database.get<bool>(aClient, "/commands/ac");
  cmd_door = Database.get<bool>(aClient, "/commands/door");
  cmd_garage_ext = Database.get<bool>(aClient, "/commands/garageext");
  cmd_garage_int = Database.get<bool>(aClient, "/commands/garageint");
  cmd_livingroom = Database.get<bool>(aClient, "/commands/livingroom");
  cmd_kitchen1 = Database.get<bool>(aClient, "/commands/kitchen1");
  cmd_kitchen2 = Database.get<bool>(aClient, "/commands/kitchen2");
  cmd_stairs = Database.get<bool>(aClient, "/commands/stairs");
}

// ───── RELAY LOGIC ─────
void applyRelays(float temp, bool gasDetected, bool motion, float humidity)
{
  if (currentMode == "manual")
  {
    sendRelay(RELAY_AC, cmd_ac);
    sendRelay(RELAY_KITCHEN1, cmd_kitchen1);
    sendRelay(RELAY_KITCHEN2, cmd_kitchen2);
    sendRelay(RELAY_STAIRS, cmd_stairs);
    sendRelay(RELAY_GARAGE_INT, cmd_garage_int);
    sendRelay(RELAY_GARAGE_EXT, cmd_garage_ext);
    sendRelay(RELAY_LIVINGROOM, cmd_livingroom);
    sendRelay(RELAY_DOOR, cmd_door);
  }
  else
  {
    bool highTemp = temp > TEMP_THRESHOLD;
    bool humid = humidity > 30;
    bool highGas = gasDetected;
    bool infraLightActive = !hasReached(infraLightHoldUntil);

    sendRelay(RELAY_STAIRS, infraLightActive ? false : true);
    sendRelay(RELAY_AC, !highTemp && !humid);
    sendRelay(RELAY_KITCHEN1, highGas);
    sendRelay(RELAY_KITCHEN2, highGas);
    sendRelay(RELAY_GARAGE_INT, highGas);
    sendRelay(RELAY_GARAGE_EXT, highGas);
    sendRelay(RELAY_LIVINGROOM, highGas);
    sendRelay(RELAY_DOOR, cmd_door);
  }
}

// ───── SETUP ─────
void setup()
{
  Serial.begin(115200);
  Serial2.begin(115200, SERIAL_8N1, UART_RX_PIN, UART_TX_PIN);

  dht.begin();

  connectWiFi();
  initFirebase();
}

// ───── LOOP ─────
void loop()
{
  app.loop();

  receiveMega();

  if (gazDetected && hasReached(gazHoldUntil))
  {
    gazDetected = false;
  }

  if (WiFi.status() != WL_CONNECTED)
    connectWiFi();

  float temp = dht.readTemperature();
  float humidity = dht.readHumidity();

  if (isnan(temp) || isnan(humidity))
  {
    delay(2000);
    return;
  }

  bool doorOpen = (doorDistance > 0 && doorDistance < DOOR_DISTANCE_CM);
  String doorState = doorOpen ? "open" : "closed";

  if (millis() - lastSensorUpload >= UPLOAD_INTERVAL)
  {
    uploadSensors(temp, humidity, gazDetected, flameDetected, infra1Detected, infra2Detected, motionDetected, doorState);
    fetchCommands();
    lastSensorUpload = millis();
  }

  applyRelays(temp, gazDetected, motionDetected, humidity);

  delay(500);
}
