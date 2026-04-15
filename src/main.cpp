#include <DHT.h>
#include <WiFi.h>
#define ENABLE_DATABASE
#include <WiFiClientSecure.h>
#include <FirebaseClient.h>

#define WIFI_SSID "IOT"
#define WIFI_PASSWORD "123456789"
#define API_KEY "AIzaSyCrAnFaXDmnqrZiH9f-jpVzuqN2eqknTCM"
#define DATABASE_URL "https://iot-smart-home-f8fa9-default-rtdb.europe-west1.firebasedatabase.app"

#define DHTPIN 0
#define DHTTYPE DHT22
#define TRIG_PIN 2
#define ECHO_PIN 13
#define MQ_PIN 32
#define PIR_PIN 35
#define BUZZER_PIN 16

#define RELAY_AC 23
#define RELAY_GARAGE 22
#define RELAY_LIGHT 21
#define RELAY_WINDOW 19
#define RELAY_GAS_ALARM 18
#define RELAY_TEMP_ALARM 5
#define RELAY_MASTER 17

#define DOOR_DISTANCE_CM 15
#define TEMP_THRESHOLD 30.0
#define GAS_THRESHOLD 0

WiFiClientSecure ssl_client;
using AsyncClient = AsyncClientClass;
AsyncClient aClient(ssl_client);
NoAuth no_auth;
FirebaseApp app;
RealtimeDatabase Database;
DHT dht(DHTPIN, DHTTYPE);

String currentMode = "manual";
bool cmd_ac = false;
bool cmd_garage = false;
bool cmd_light = false;
bool cmd_window = false;
bool firebaseReady = false;

unsigned long lastSensorUpload = 0;
const unsigned long UPLOAD_INTERVAL = 3000;

long readDistance()
{
  digitalWrite(TRIG_PIN, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG_PIN, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG_PIN, LOW);
  long duration = pulseIn(ECHO_PIN, HIGH, 30000);
  return duration * 0.034 / 2;
}

void setRelay(int pin, bool activate)
{
  digitalWrite(pin, activate ? LOW : HIGH);
}

void beep(int times, int ms)
{
  for (int i = 0; i < times; i++)
  {
    digitalWrite(BUZZER_PIN, HIGH);
    delay(ms);
    digitalWrite(BUZZER_PIN, LOW);
    delay(ms);
  }
}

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
  {
    Serial.println("\nWiFi connected! IP: " + WiFi.localIP().toString());
  }
  else
  {
    Serial.println("\nWiFi failed. Running offline.");
  }
}

void initFirebase()
{
  ssl_client.setInsecure();
  initializeApp(aClient, app, getAuth(no_auth), 2000);
  app.getApp<RealtimeDatabase>(Database);
  Database.url(DATABASE_URL);

  Serial.print("Authenticating");
  unsigned long t = millis();
  while (!app.ready() && millis() - t < 10000)
  {
    app.loop();
    Serial.print(".");
    delay(500);
  }
  firebaseReady = app.ready();
  Serial.println(firebaseReady ? "\nFirebase ready!" : "\nFirebase failed.");
}

void uploadSensors(float temp, int gas, bool motion, String doorState)
{
  if (!firebaseReady || WiFi.status() != WL_CONNECTED)
  {
    return;
  }

  object_t sensorsJson;
  JsonWriter writer;
  writer.create(sensorsJson, "temperature", (int)temp);
  writer.create(sensorsJson, "gas", gas);
  writer.create(sensorsJson, "motion", motion ? 1 : 0);
  Database.set<object_t>(aClient, "/sensors", sensorsJson);

  Database.set<String>(aClient, "/access/door", doorState);

  Serial.printf("Uploaded -> temp:%d gas:%d motion:%d door:%s\n",
                (int)temp, gas, motion ? 1 : 0, doorState.c_str());
}

void fetchCommands()
{
  if (!firebaseReady || WiFi.status() != WL_CONNECTED)
  {
    return;
  }

  String fetchedMode = Database.get<String>(aClient, "/mode");
  if (aClient.lastError().code() == 0)
  {
    currentMode = fetchedMode;
  }

  bool fetchedAc = Database.get<bool>(aClient, "/commands/ac");
  if (aClient.lastError().code() == 0)
  {
    cmd_ac = fetchedAc;
  }

  bool fetchedGarage = Database.get<bool>(aClient, "/commands/garage");
  if (aClient.lastError().code() == 0)
  {
    cmd_garage = fetchedGarage;
  }

  bool fetchedLight = Database.get<bool>(aClient, "/commands/light");
  if (aClient.lastError().code() == 0)
  {
    cmd_light = fetchedLight;
  }

  bool fetchedWindow = Database.get<bool>(aClient, "/commands/window");
  if (aClient.lastError().code() == 0)
  {
    cmd_window = fetchedWindow;
  }

  Serial.printf("Mode: %s | AC:%d Garage:%d Light:%d Window:%d\n",
                currentMode.c_str(), cmd_ac, cmd_garage, cmd_light, cmd_window);
}

void applyRelays(float temp, int gas, bool motion)
{
  if (currentMode == "manual")
  {
    setRelay(RELAY_AC, cmd_ac);
    setRelay(RELAY_GARAGE, cmd_garage);
    setRelay(RELAY_LIGHT, cmd_light);
    setRelay(RELAY_WINDOW, cmd_window);

    bool gasAlert = gas > GAS_THRESHOLD;
    bool tempAlert = temp > TEMP_THRESHOLD + 5;
    setRelay(RELAY_GAS_ALARM, gasAlert);
    setRelay(RELAY_TEMP_ALARM, tempAlert);
    setRelay(RELAY_MASTER, gasAlert || tempAlert);
  }
  else
  {
    bool highTemp = temp > TEMP_THRESHOLD;
    bool highGas = gas > GAS_THRESHOLD;

    setRelay(RELAY_AC, highTemp);
    setRelay(RELAY_WINDOW, highTemp && !highGas);
    setRelay(RELAY_LIGHT, motion);
    setRelay(RELAY_GARAGE, false);
    setRelay(RELAY_GAS_ALARM, highGas);
    setRelay(RELAY_TEMP_ALARM, highTemp);
    setRelay(RELAY_MASTER, highGas || (temp > TEMP_THRESHOLD + 5));

    if (firebaseReady)
    {
      Database.set<bool>(aClient, "/commands/ac", highTemp);
      Database.set<bool>(aClient, "/commands/light", motion);
      Database.set<bool>(aClient, "/commands/window", highTemp && !highGas);
    }
  }
}

void setup()
{
  Serial.begin(115200);
  dht.begin();

  pinMode(TRIG_PIN, OUTPUT);
  pinMode(ECHO_PIN, INPUT);
  pinMode(MQ_PIN, INPUT);
  pinMode(PIR_PIN, INPUT);
  pinMode(BUZZER_PIN, OUTPUT);

  int relays[] = {RELAY_AC, RELAY_GARAGE, RELAY_LIGHT, RELAY_WINDOW,
                  RELAY_GAS_ALARM, RELAY_TEMP_ALARM, RELAY_MASTER};
  for (int r : relays)
  {
    pinMode(r, OUTPUT);
    digitalWrite(r, HIGH);
  }

  connectWiFi();
  initFirebase();

  Serial.println("System ready.");
  beep(2, 100);
}

void loop()
{
  app.loop();

  if (WiFi.status() != WL_CONNECTED)
  {
    Serial.println("WiFi lost, reconnecting...");
    connectWiFi();
  }

  float temp = dht.readTemperature();
  float humidity = dht.readHumidity();
  long distance = readDistance();
  int gasValue = digitalRead(MQ_PIN);

  if (isnan(temp))
  {
    Serial.println("DHT22 error!");
    delay(2000);
    return;
  }

  bool doorOpen = (distance > 0 && distance < DOOR_DISTANCE_CM);
  String doorState = doorOpen ? "open" : "closed";

  bool motion = (digitalRead(PIR_PIN) == HIGH);

  if (millis() - lastSensorUpload >= UPLOAD_INTERVAL)
  {
    uploadSensors(temp, gasValue, motion, doorState);
    fetchCommands();
    lastSensorUpload = millis();
  }

  applyRelays(temp, gasValue, motion);

  if (gasValue > GAS_THRESHOLD)
  {
    beep(3, 150);
  }
  else if (doorOpen)
  {
    beep(1, 200);
  }

  delay(500);
  (void)humidity;
}
