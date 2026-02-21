#define VERSION "\n=== KALO ESP32 Voice Assistant (last update: July 22, 2024) ======================"

#include <WiFi.h>
#include <SD.h>
#include <Audio.h>
#include <Arduino.h>
#include <WiFiClientSecure.h>
#include <ArduinoJson.h>
#include <SimpleTimer.h>

// ---------------- Global Variables ----------------
String text;
String filteredAnswer = "";
String repeat;
String fb = "";

SimpleTimer Timer;
float batteryVoltage;

// ---------------- Credentials ----------------
const char* ssid = "inno_s";
const char* password = "inno_plus";
const char* OPENAI_KEY = "***************************************";
const char* gemini_KEY = "YOUR_GEMINI_API_KEY";

#define TTS_MODEL 0   // 1 = OpenAI TTS; 0 = Google TTS

String OpenAI_Model = "gpt-3.5-turbo-instruct";
String OpenAI_Temperature = "0.20";
String OpenAI_Max_Tokens = "100";

#define AUDIO_FILE "/Audio.wav"
#define TTS_GOOGLE_LANGUAGE "en-IN"

// ---------------- Pin Assignments ----------------
#define pin_RECORD_BTN 27
#define pin_VOL_POTI 34
#define pin_repeat 13

#define pin_LED_RED 15
#define pin_LED_GREEN 2
#define pin_LED_BLUE 4

#define pin_I2S_DOUT 25
#define pin_I2S_LRC 26
#define pin_I2S_BCLK 21

const int relay = 14;

// ---------------- Global Objects ----------------
Audio audio_play;

// ---------------- Function Declarations ----------------
bool I2S_Record_Init();
bool Record_Start(String filename);
bool Record_Available(String filename, float* audiolength_sec);
String SpeechToText_Deepgram(String filename);
void Deepgram_KeepAlive();
void speakTextInChunks(String text, int maxLength);
void parseResponse(String response);
void led_RGB(int red, int green, int blue);

// =============================================================
// SETUP
// =============================================================
void setup() {

    pinMode(relay, OUTPUT);
    digitalWrite(relay, HIGH);

    Serial.begin(115200);
    Serial.setTimeout(100);

    analogReadResolution(12);

    pinMode(pin_LED_RED, OUTPUT);
    pinMode(pin_LED_GREEN, OUTPUT);
    pinMode(pin_LED_BLUE, OUTPUT);
    pinMode(pin_RECORD_BTN, INPUT_PULLUP);
    pinMode(pin_repeat, INPUT_PULLUP);
    pinMode(12, OUTPUT);
    digitalWrite(12, LOW);

    led_RGB(50, 0, 0); delay(500);
    led_RGB(0, 50, 0); delay(500);
    led_RGB(0, 0, 50); delay(500);
    led_RGB(0, 0, 0);

    Serial.println(VERSION);

    WiFi.mode(WIFI_STA);
    WiFi.begin(ssid, password);

    Serial.print("Connecting WLAN ");
    while (WiFi.status() != WL_CONNECTED) {
        Serial.print(".");
        delay(500);
    }
    Serial.println(". Done, device connected.");
    led_RGB(0, 50, 0);

    if (!SD.begin()) {
        Serial.println("ERROR - SD Card initialization failed!");
        return;
    }

    I2S_Record_Init();

    audio_play.setPinout(pin_I2S_BCLK, pin_I2S_LRC, pin_I2S_DOUT);
    audio_play.setVolume(21);

    Serial.println("> HOLD button for recording AUDIO .. RELEASE button for REPLAY & Deepgram transcription");
}

// =============================================================
// LOOP
// =============================================================
void loop() {

here:

    // ---------------- Recording ----------------
    if (digitalRead(pin_RECORD_BTN) == LOW) {

        led_RGB(50, 0, 0);
        delay(30);

        if (audio_play.isRunning()) {
            audio_play.connecttohost("");
        }

        Record_Start(AUDIO_FILE);
    }

    if (digitalRead(pin_RECORD_BTN) == HIGH) {

        led_RGB(0, 0, 0);

        float recorded_seconds;

        if (Record_Available(AUDIO_FILE, &recorded_seconds)) {

            if (recorded_seconds > 0.4) {

                String transcription = SpeechToText_Deepgram(AUDIO_FILE);
                Serial.println("COMMAND: " + transcription);

                if (transcription == "") {

                    String again = "Please Ask Again . . . . . . . . . . . ";

                    led_RGB(0, 0, 255);
                    speakTextInChunks(again, 93);

                    while (audio_play.isRunning()) {
                        audio_play.loop();
                    }

                    goto here;
                }

                // ---------------- Relay Commands ----------------
                if (transcription.startsWith("Turn on the light")) {

                    digitalWrite(relay, LOW);
                    fb = "The light is on";
                    speakTextInChunks(fb, 93);

                } else if (transcription.startsWith("Turn off the light")) {

                    digitalWrite(relay, HIGH);
                    fb = "The light is off";
                    speakTextInChunks(fb, 93);

                } else {

                    WiFiClientSecure client;
                    client.setInsecure();

                    if (client.connect("generativelanguage.googleapis.com", 443)) {

                        String url = "/v1beta/models/gemini-1.5-flash:generateContent?key=" + String(gemini_KEY);

                        String payload =
                            "{\"contents\": [{\"parts\":[{\"text\":\"" +
                            transcription +
                            "\"}]}],\"generationConfig\": {\"maxOutputTokens\": " +
                            OpenAI_Max_Tokens + "}}";

                        client.println("POST " + url + " HTTP/1.1");
                        client.println("Host: generativelanguage.googleapis.com");
                        client.println("Content-Type: application/json");
                        client.print("Content-Length: ");
                        client.println(payload.length());
                        client.println();
                        client.println(payload);

                        while (client.connected()) {
                            String line = client.readStringUntil('\n');
                            if (line == "\r") break;
                        }

                        String response = client.readString();
                        parseResponse(response);
                    }

                    client.stop();
                }

                // ---------------- Speaking Answer ----------------
                if (filteredAnswer != "") {

                    led_RGB(0, 0, 255);
                    Serial.println(filteredAnswer);
                    speakTextInChunks(filteredAnswer, 93);
                }
            }
        }
    }

    // ---------------- Repeat Button ----------------
    if (digitalRead(pin_repeat) == LOW) {

        delay(500);
        analogWrite(pin_LED_BLUE, 255);

        speakTextInChunks(repeat, 93);
    }

    audio_play.loop();

    if (audio_play.isRunning()) {

        analogWrite(pin_LED_BLUE, 255);

        if (digitalRead(pin_RECORD_BTN) == LOW) {
            goto here;
        }

    } else {
        analogWrite(pin_LED_BLUE, 0);
    }
}

// =============================================================
// Helper Functions
// =============================================================
void speakTextInChunks(String text, int maxLength) {

    int start = 0;

    while (start < text.length()) {

        int end = start + maxLength;

        if (end < text.length()) {
            while (end > start &&
                   text[end] != ' ' &&
                   text[end] != '.' &&
                   text[end] != ',') {
                end--;
            }
        }

        if (end == start) {
            end = start + maxLength;
        }

        String chunk = text.substring(start, end);
        audio_play.connecttospeech(chunk.c_str(), TTS_GOOGLE_LANGUAGE);

        while (audio_play.isRunning()) {
            audio_play.loop();
            if (digitalRead(pin_RECORD_BTN) == LOW) break;
        }

        start = end + 1;
    }
}

void led_RGB(int red, int green, int blue) {

    static int red_before, green_before, blue_before;

    if (red != red_before) {
        analogWrite(pin_LED_RED, red);
        red_before = red;
    }

    if (green != green_before) {
        analogWrite(pin_LED_GREEN, green);
        green_before = green;
    }

    if (blue != blue_before) {
        analogWrite(pin_LED_BLUE, blue);
        blue_before = blue;
    }
}
