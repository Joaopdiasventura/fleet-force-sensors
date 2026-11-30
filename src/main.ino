
#include <Arduino.h>
#include <Wire.h>

#include <WiFi.h>
#include <HTTPClient.h>
#include <WiFiClientSecure.h>

#include <Adafruit_MPU6050.h>
#include <Adafruit_Sensor.h>
#include <TinyGPS++.h>

#include <time.h>
#include <sys/time.h>
#include <math.h>

const char vehicleId[] = "FLEET_FORCE_VEHICLE_01";
const char sessionId[] = "FLEET_FORCE_SESSION_01";

const char wifiSsid[] = "Wokwi-GUEST";
const char wifiPassword[] = "";

const char apiUrl[] =
    "https://fleet-force-bff.joaopdias.dev.br/telemetry-ingestions";

const char ntpServer1[] = "pool.ntp.org";
const char ntpServer2[] = "time.google.com";

const int gpsPositionPin = 34;
const int gpsSpeedPin = 35;

const int gpsRxPin = 16;
const int gpsTxPin = 17;

const unsigned long readingIntervalMs = 500;
const unsigned long telemetryIntervalMs = 5000;
const unsigned long prolongedIdlingMs = 60000;

const float speedLimitKmh = 80.0f;

const float harshAccelerationThreshold = 3.0f;
const float harshBrakingThreshold = -3.0f;
const float harshCornerAccelerationThreshold = 3.0f;
const float harshCornerRotationThreshold = 0.5f;

const float idleSpeedThreshold = 1.0f;

const float routeStartLatitude = -23.550520;
const float routeStartLongitude = -46.633308;

const float routeEndLatitude = -23.595000;
const float routeEndLongitude = -46.685000;

const bool simulateGps = true;

Adafruit_MPU6050 mpu;
TinyGPSPlus gps;
HardwareSerial gpsSerial(2);

float accelerationX = 0;
float accelerationY = 0;
float accelerationZ = 0;

float rotationZ = 0;

float latitude = routeStartLatitude;
float longitude = routeStartLongitude;

float speedKmh = 0;
float routeProgressPercent = 0;

bool gpsValid = false;
bool gpsSpeedValid = false;

bool ntpConfigured = false;

uint64_t readingTimestampMs = 0;

unsigned long lastReadingMs = 0;
unsigned long lastTelemetryMs = 0;

bool idleTracking = false;
unsigned long idleStartedMs = 0;

struct TelemetryClassification
{
    const char *scenario;
    const char *costSignal;
    bool inefficiency;
};

TelemetryClassification classification = {
    "NORMAL",
    "SEM_INEFICIENCIA",
    false};

bool isClockSynchronized()
{
    return time(nullptr) >= 1704067200;
}

uint64_t getTimestampMs()
{
    if (!isClockSynchronized())
        return 0;

    struct timeval tv;

    if (gettimeofday(&tv, nullptr) != 0)
        return 0;

    return static_cast<uint64_t>(tv.tv_sec) * 1000ULL +
           static_cast<uint64_t>(tv.tv_usec) / 1000ULL;
}

void initializeNtp()
{
    if (ntpConfigured)
        return;

    configTime(
        0,
        0,
        ntpServer1,
        ntpServer2);

    ntpConfigured = true;

    Serial.println("Sincronizacao NTP iniciada.");
}

void connectWifi()
{
    if (WiFi.status() == WL_CONNECTED)
    {
        initializeNtp();
        return;
    }

    Serial.print("Conectando ao WiFi");

    WiFi.begin(wifiSsid, wifiPassword, 6);

    unsigned long startedMs = millis();

    while (
        WiFi.status() != WL_CONNECTED &&
        millis() - startedMs < 10000)
    {
        delay(250);
        Serial.print(".");
    }

    Serial.println();

    if (WiFi.status() != WL_CONNECTED)
    {
        Serial.println("WiFi indisponivel.");
        return;
    }

    Serial.println("WiFi conectado.");

    Serial.print("IP: ");
    Serial.println(WiFi.localIP());

    initializeNtp();
}

void initializeMpu()
{
    Serial.println("Inicializando MPU6050...");

    while (!mpu.begin())
    {
        Serial.println("MPU6050 nao encontrado.");
        delay(500);
    }

    mpu.setAccelerometerRange(
        MPU6050_RANGE_8_G);

    mpu.setGyroRange(
        MPU6050_RANGE_500_DEG);

    mpu.setFilterBandwidth(
        MPU6050_BAND_21_HZ);

    Serial.println("MPU6050 inicializado.");
}

void readMpu()
{
    sensors_event_t acceleration;
    sensors_event_t gyro;
    sensors_event_t temperature;

    mpu.getEvent(
        &acceleration,
        &gyro,
        &temperature);

    accelerationX = acceleration.acceleration.x;
    accelerationY = acceleration.acceleration.y;
    accelerationZ = acceleration.acceleration.z;

    rotationZ = gyro.gyro.z;
}

void readSimulatedGps()
{
    int positionRaw = analogRead(gpsPositionPin);
    int speedRaw = analogRead(gpsSpeedPin);

    float progress =
        static_cast<float>(positionRaw) / 4095.0f;

    progress = constrain(progress, 0.0f, 1.0f);

    routeProgressPercent =
        progress * 100.0f;

    latitude =
        routeStartLatitude +
        (routeEndLatitude - routeStartLatitude) *
            progress;

    longitude =
        routeStartLongitude +
        (routeEndLongitude - routeStartLongitude) *
            progress;

    speedKmh =
        (static_cast<float>(speedRaw) / 4095.0f) *
        120.0f;

    speedKmh = constrain(speedKmh, 0.0f, 120.0f);

    gpsValid = true;
    gpsSpeedValid = true;
}

void readRealGps()
{
    while (gpsSerial.available() > 0)
    {
        gps.encode(gpsSerial.read());
    }

    gpsValid =
        gps.location.isValid() &&
        gps.location.age() < 5000;

    gpsSpeedValid =
        gps.speed.isValid() &&
        gps.speed.age() < 5000;

    if (gpsValid)
    {
        latitude = gps.location.lat();
        longitude = gps.location.lng();
    }

    if (gpsSpeedValid)
    {
        speedKmh = gps.speed.kmph();
    }

    routeProgressPercent = -1;
}

void readGps()
{
    if (simulateGps)
    {
        readSimulatedGps();
        return;
    }

    readRealGps();
}

void updateIdleState(unsigned long currentMs)
{
    if (!gpsSpeedValid)
    {
        idleTracking = false;
        idleStartedMs = 0;
        return;
    }

    if (speedKmh <= idleSpeedThreshold)
    {
        if (!idleTracking)
        {
            idleTracking = true;
            idleStartedMs = currentMs;
        }

        return;
    }

    idleTracking = false;
    idleStartedMs = 0;
}

bool isProlongedIdling(unsigned long currentMs)
{
    return idleTracking &&
           currentMs - idleStartedMs >= prolongedIdlingMs;
}

TelemetryClassification classifyTelemetry(
    unsigned long currentMs)
{
    updateIdleState(currentMs);

    const bool isMoving =
        gpsSpeedValid && speedKmh > idleSpeedThreshold;

    if (isProlongedIdling(currentMs))
        return {
            "MARCHA_LENTA_PROLONGADA",
            "COMBUSTIVEL_IMPRODUTIVO",
            true};

    if (!isMoving)
        return {
            "NORMAL",
            "SEM_INEFICIENCIA",
            false};

    if (accelerationX <= harshBrakingThreshold)
        return {
            "FRENAGEM_BRUSCA",
            "DESGASTE_FREIOS_E_PNEUS",
            true};

    if (
        fabsf(accelerationY) >=
            harshCornerAccelerationThreshold &&
        fabsf(rotationZ) >=
            harshCornerRotationThreshold)
        return {
            "CURVA_BRUSCA",
            "DESGASTE_PNEUS_E_RISCO",
            true};

    if (accelerationX >= harshAccelerationThreshold)
        return {
            "ACELERACAO_BRUSCA",
            "AUMENTO_CONSUMO_E_DESGASTE",
            true};

    if (speedKmh > speedLimitKmh)
        return {
            "EXCESSO_VELOCIDADE",
            "AUMENTO_CONSUMO_E_RISCO",
            true};

    return {
        "NORMAL",
        "SEM_INEFICIENCIA",
        false};
}

void readSensors()
{
    readMpu();
    readGps();

    readingTimestampMs = getTimestampMs();

    classification = classifyTelemetry(millis());
}

String buildTelemetryPayload()
{
    String payload;

    payload.reserve(640);

    char timestampBuffer[24];

    snprintf(
        timestampBuffer,
        sizeof(timestampBuffer),
        "%llu",
        static_cast<unsigned long long>(
            readingTimestampMs));

    payload += "{";

    payload += "\"vehicle_id\":\"";
    payload += vehicleId;
    payload += "\",";

    payload += "\"session_id\":\"";
    payload += sessionId;
    payload += "\",";

    payload += "\"timestamp_ms\":";
    payload += timestampBuffer;
    payload += ",";

    payload += "\"location\":{";

    payload += "\"source\":\"";

    if (simulateGps)
        payload += "WOKWI_GPS_SIMULATOR";
    else
        payload += "NEO_6M";

    payload += "\",";

    payload += "\"valid\":";
    payload += gpsValid ? "true" : "false";
    payload += ",";

    payload += "\"latitude\":";
    payload += String(latitude, 6);
    payload += ",";

    payload += "\"longitude\":";
    payload += String(longitude, 6);
    payload += ",";

    payload += "\"speed_kmh\":";
    payload += String(speedKmh, 2);
    payload += ",";

    payload += "\"route_progress_percent\":";
    payload += String(routeProgressPercent, 1);

    payload += "},";

    payload += "\"imu\":{";

    payload += "\"acceleration_x_ms2\":";
    payload += String(accelerationX, 3);
    payload += ",";

    payload += "\"acceleration_y_ms2\":";
    payload += String(accelerationY, 3);
    payload += ",";

    payload += "\"acceleration_z_ms2\":";
    payload += String(accelerationZ, 3);
    payload += ",";

    payload += "\"rotation_z_rads\":";
    payload += String(rotationZ, 3);

    payload += "},";

    payload += "\"scenario\":\"";
    payload += classification.scenario;
    payload += "\",";

    payload += "\"cost_signal\":\"";
    payload += classification.costSignal;
    payload += "\",";

    payload += "\"inefficiency\":";
    payload += classification.inefficiency
                   ? "true"
                   : "false";

    payload += "}";

    return payload;
}

void sendTelemetry()
{
    if (WiFi.status() != WL_CONNECTED)
        connectWifi();

    if (WiFi.status() != WL_CONNECTED)
    {
        Serial.println(
            "POST ignorado: WiFi indisponivel.");

        return;
    }

    if (!isClockSynchronized())
    {
        Serial.println(
            "POST ignorado: aguardando sincronizacao NTP.");

        return;
    }

    if (readingTimestampMs == 0)
    {
        Serial.println(
            "POST ignorado: leitura sem timestamp valido.");

        return;
    }

    String payload = buildTelemetryPayload();

    WiFiClientSecure client;

    client.setInsecure();

    HTTPClient http;

    http.setTimeout(4000);

    if (!http.begin(client, apiUrl))
    {
        Serial.println(
            "Falha ao inicializar HTTP.");

        return;
    }

    http.addHeader(
        "Content-Type",
        "application/json");

    Serial.println();
    Serial.println("Enviando telemetria:");
    Serial.println(payload);

    int statusCode = http.POST(payload);

    Serial.print("HTTP Status: ");
    Serial.println(statusCode);

    if (statusCode >= 200 && statusCode < 300)
    {
        Serial.println(
            "Telemetria enviada com sucesso.");

        Serial.println(http.getString());
    }
    else if (statusCode > 0)
    {
        Serial.println(
            "API rejeitou a telemetria.");

        Serial.println(http.getString());
    }
    else
    {
        Serial.print("Erro HTTP: ");

        Serial.println(
            http.errorToString(statusCode));
    }

    http.end();
}

void setup()
{
    Serial.begin(115200);

    pinMode(gpsPositionPin, INPUT);
    pinMode(gpsSpeedPin, INPUT);

    analogReadResolution(12);

    Wire.begin(21, 22);

    initializeMpu();

    if (!simulateGps)
    {
        gpsSerial.begin(
            9600,
            SERIAL_8N1,
            gpsRxPin,
            gpsTxPin);
    }

    connectWifi();

    readSensors();

    Serial.println("Telemetria iniciada.");
}

void loop()
{
    unsigned long currentMs = millis();

    if (
        currentMs - lastReadingMs >=
        readingIntervalMs)
    {
        lastReadingMs = currentMs;

        readSensors();
    }

    if (
        currentMs - lastTelemetryMs >=
        telemetryIntervalMs)
    {
        lastTelemetryMs = currentMs;

        sendTelemetry();
    }
}
