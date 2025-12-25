#include <Arduino.h>
#include <driver/i2s.h>
#include "driver/adc.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <SPI.h>
#include <Adafruit_GFX.h>
#include <Adafruit_ST7789.h>

// -----------------------------------------------------------------------------
// CONFIGURATION
// -----------------------------------------------------------------------------

// ===== I2S (MAX98357A) =====
const int BCLK_PIN = 27;
const int LRC_PIN  = 26;
const int DIN_PIN  = 25;

// ===== ST7789 TFT (SPI) =====
#define TFT_CS   5
#define TFT_DC   4
#define TFT_RST  2
#define TFT_BL   15   // Backlight (optional)

// ===== Buttons =====
const int WAKE_BUTTON_PIN     = 12; // Cycle sentence
const int FUNCTION_BUTTON_PIN = 14; // Speak

// ===== LEDs =====
const int GREEN_LED_PIN = 16;
const int RED_LED_PIN   = 17;

// ===== Audio =====
const int SAMPLE_RATE = 16000;

// ===== WiFi =====
const char* ssid     = "SSID Name";
const char* password = "SSID Password";

// ===== Server =====
const char* SERVER_URL = "http://192.168.1.10:5002/get_audio_response";

// ===== Sentences =====
const char* sentences[] = {
  "temperature in amsterdam",
  "how are you",
  "your favorite color",
  "descripe your self",
  "what is 2+2",
  "what is the capital of France",
  "Are you love dogs",
  "what is the weather like today",
  "How can you help me",
  "Say anything"
};
const int NUM_SENTENCES = 10;
int currentSentenceIndex = 0;

// -----------------------------------------------------------------------------
// STATE MACHINE
// -----------------------------------------------------------------------------
enum class AppState {
  INITIALIZING,
  CONNECTING_WIFI,
  READY,
  GETTING_RESPONSE,
  PLAYING_AUDIO,
  ERROR
};

AppState currentState  = AppState::INITIALIZING;
AppState previousState = AppState::INITIALIZING;

// -----------------------------------------------------------------------------
// GLOBAL OBJECTS
// -----------------------------------------------------------------------------
Adafruit_ST7789 display = Adafruit_ST7789(TFT_CS, TFT_DC, TFT_RST);
HTTPClient http;
WiFiClient* audioStream = nullptr;

// Button edge detection
bool lastWakeButtonState     = HIGH;
bool lastFunctionButtonState = HIGH;

// -----------------------------------------------------------------------------
// HELPER FUNCTIONS
// -----------------------------------------------------------------------------

void setLEDs(bool red, bool green) {
  digitalWrite(RED_LED_PIN, red ? HIGH : LOW);
  digitalWrite(GREEN_LED_PIN, green ? HIGH : LOW);
}

void displayStatus(const char* message, uint16_t color = ST77XX_WHITE) {
  display.fillScreen(ST77XX_BLACK);
  display.setTextColor(color);
  display.setTextSize(2);
  display.setCursor(10, 40);
  display.println(message);
}

void displayPrompt() {
  display.fillScreen(ST77XX_BLACK);

  display.setTextColor(ST77XX_GREEN);
  display.setTextSize(2);
  display.setCursor(10, 10);
  display.println("READY");

  display.setTextColor(ST77XX_WHITE);
  display.setTextSize(2);
  display.setCursor(10, 60);
  display.println(sentences[currentSentenceIndex]);
}

void setupI2S() {
  i2s_config_t i2s_config = {
    .mode = (i2s_mode_t)(I2S_MODE_MASTER | I2S_MODE_TX),
    .sample_rate = SAMPLE_RATE,
    .bits_per_sample = I2S_BITS_PER_SAMPLE_16BIT,
    .channel_format = I2S_CHANNEL_FMT_ONLY_RIGHT,
    .communication_format = (i2s_comm_format_t)(I2S_COMM_FORMAT_STAND_I2S),
    .intr_alloc_flags = 0,
    .dma_buf_count = 8,
    .dma_buf_len = 64,
    .use_apll = false
  };

  i2s_driver_install(I2S_NUM_0, &i2s_config, 0, nullptr);

  i2s_pin_config_t pin_config = {
    .bck_io_num = BCLK_PIN,
    .ws_io_num  = LRC_PIN,
    .data_out_num = DIN_PIN,
    .data_in_num  = I2S_PIN_NO_CHANGE
  };

  i2s_set_pin(I2S_NUM_0, &pin_config);
}

WiFiClient* getAudioStream(const char* prompt) {
  displayStatus("Thinking...");
  setLEDs(true, false);

  http.begin(SERVER_URL);
  http.addHeader("Content-Type", "application/json");
  http.setTimeout(30000);

  String jsonPayload = "{\"prompt\":\"" + String(prompt) + "\"}";
  int httpResponseCode = http.POST(jsonPayload);

  if (httpResponseCode == HTTP_CODE_OK) {
    return http.getStreamPtr();
  } else {
    http.end();
    return nullptr;
  }
}

// -----------------------------------------------------------------------------
// SETUP
// -----------------------------------------------------------------------------
void setup() {
  Serial.begin(115200);

  pinMode(GREEN_LED_PIN, OUTPUT);
  pinMode(RED_LED_PIN, OUTPUT);
  pinMode(WAKE_BUTTON_PIN, INPUT_PULLUP);
  pinMode(FUNCTION_BUTTON_PIN, INPUT_PULLUP);

  setLEDs(false, false);

  // TFT init
  SPI.begin(18, -1, 23);
  display.init(240, 240);
  display.setRotation(0);
  display.fillScreen(ST77XX_BLACK);

  pinMode(TFT_BL, OUTPUT);
  digitalWrite(TFT_BL, HIGH);

  displayStatus("Initializing...");
  currentState = AppState::CONNECTING_WIFI;
}

// -----------------------------------------------------------------------------
// LOOP
// -----------------------------------------------------------------------------
void loop() {

  if (currentState != previousState) {
    switch (currentState) {
      case AppState::CONNECTING_WIFI:
        displayStatus("Connecting WiFi...");
        break;
      case AppState::READY:
        displayPrompt();
        setLEDs(false, true);
        break;
      case AppState::PLAYING_AUDIO:
        displayStatus("Speaking...");
        break;
      case AppState::ERROR:
        displayStatus("Error!");
        setLEDs(true, false);
        break;
      default:
        break;
    }
    previousState = currentState;
  }

  switch (currentState) {

    case AppState::CONNECTING_WIFI:
      WiFi.begin(ssid, password);
      if (WiFi.waitForConnectResult() == WL_CONNECTED) {
        setupI2S();
        currentState = AppState::READY;
      }
      break;

    case AppState::READY: {
      bool wakeState = digitalRead(WAKE_BUTTON_PIN);
      bool funcState = digitalRead(FUNCTION_BUTTON_PIN);

      if (wakeState == LOW && lastWakeButtonState == HIGH) {
        currentSentenceIndex = (currentSentenceIndex + 1) % NUM_SENTENCES;
        displayPrompt();
      }

      if (funcState == LOW && lastFunctionButtonState == HIGH) {
        currentState = AppState::GETTING_RESPONSE;
        break;
      }

      lastWakeButtonState     = wakeState;
      lastFunctionButtonState = funcState;
    } break;

    case AppState::GETTING_RESPONSE:
      audioStream = getAudioStream(sentences[currentSentenceIndex]);
      currentState = audioStream ? AppState::PLAYING_AUDIO : AppState::ERROR;
      break;

    case AppState::PLAYING_AUDIO: {
      static unsigned long lastBlink = 0;
      if (millis() - lastBlink > 500) {
        digitalWrite(RED_LED_PIN, !digitalRead(RED_LED_PIN));
        digitalWrite(GREEN_LED_PIN, HIGH);
        lastBlink = millis();
      }

      if (audioStream->available()) {
        uint8_t buffer[1024];
        size_t bytes_written;
        int bytesRead = audioStream->readBytes(buffer, sizeof(buffer));
        i2s_write(I2S_NUM_0, buffer, bytesRead, &bytes_written, portMAX_DELAY);
      }

      if (!audioStream->connected()) {
        http.end();
        i2s_zero_dma_buffer(I2S_NUM_0);
        setLEDs(false, false);
        currentState = AppState::READY;
      }
    } break;

    case AppState::ERROR:
      delay(3000);
      currentState = AppState::READY;
      break;

    default:
      break;
  }
}
