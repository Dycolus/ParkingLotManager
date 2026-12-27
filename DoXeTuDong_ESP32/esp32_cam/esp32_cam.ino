#include "esp_camera.h"
#include <WiFi.h>
#include <HTTPClient.h>
#include <WebServer.h>

// ===== CAU HINH WIFI & BACKEND =====
const char* WIFI_SSID = "Linh";
const char* WIFI_PASS = "Linhxinh";
const char* API_BASE  = "http://172.20.10.2:8000";

// Chup va gui anh len Web Dashboard moi 3 giay
const unsigned long CAPTURE_INTERVAL_MS = 3000;
unsigned long lastCaptureMs = 0;

// ===== PINOUT AI-THINKER ESP32-CAM =====
#define PWDN_GPIO_NUM     32
#define RESET_GPIO_NUM    -1
#define XCLK_GPIO_NUM      0
#define SIOD_GPIO_NUM     26
#define SIOC_GPIO_NUM     27
#define Y9_GPIO_NUM       35
#define Y8_GPIO_NUM       34
#define Y7_GPIO_NUM       39
#define Y6_GPIO_NUM       36
#define Y5_GPIO_NUM       21
#define Y4_GPIO_NUM       19
#define Y3_GPIO_NUM       18
#define Y2_GPIO_NUM        5
#define VSYNC_GPIO_NUM    25
#define HREF_GPIO_NUM     23
#define PCLK_GPIO_NUM     22

WebServer server(80);
bool camReady = false;
esp_err_t camErr = ESP_OK;

bool initCamera() {
  camera_config_t config;
  config.ledc_channel = LEDC_CHANNEL_0;
  config.ledc_timer   = LEDC_TIMER_0;
  config.pin_d0       = Y2_GPIO_NUM;
  config.pin_d1       = Y3_GPIO_NUM;
  config.pin_d2       = Y4_GPIO_NUM;
  config.pin_d3       = Y5_GPIO_NUM;
  config.pin_d4       = Y6_GPIO_NUM;
  config.pin_d5       = Y7_GPIO_NUM;
  config.pin_d6       = Y8_GPIO_NUM;
  config.pin_d7       = Y9_GPIO_NUM;
  config.pin_xclk     = XCLK_GPIO_NUM;
  config.pin_pclk     = PCLK_GPIO_NUM;
  config.pin_vsync    = VSYNC_GPIO_NUM;
  config.pin_href     = HREF_GPIO_NUM;
  config.pin_sccb_sda = SIOD_GPIO_NUM;
  config.pin_sccb_scl = SIOC_GPIO_NUM;
  config.pin_pwdn     = PWDN_GPIO_NUM;
  config.pin_reset    = RESET_GPIO_NUM;
  config.xclk_freq_hz = 10000000;
  config.pixel_format = PIXFORMAT_JPEG;
  config.grab_mode    = CAMERA_GRAB_WHEN_EMPTY;

  Serial.printf("[MEM] FreeHeap=%u | PSRAM=%d | FreePSRAM=%u\n",
                ESP.getFreeHeap(), psramFound(), ESP.getFreePsram());

  // Thu lan 1: PSRAM (neu co) voi VGA
  if (psramFound() && ESP.getFreePsram() > 100000) {
    config.frame_size   = FRAMESIZE_VGA;
    config.jpeg_quality = 14;
    config.fb_count     = 1;
    config.fb_location  = CAMERA_FB_IN_PSRAM;
    camErr = esp_camera_init(&config);
    if (camErr == ESP_OK) {
      Serial.println("[CAM] San sang (PSRAM VGA)!");
      return true;
    }
    Serial.printf("[CAM] Thu PSRAM VGA loi: 0x%x -> thu DRAM...\n", camErr);
  }

  // Thu lan 2: DRAM voi QVGA
  config.frame_size   = FRAMESIZE_QVGA;
  config.jpeg_quality = 16;
  config.fb_count     = 1;
  config.fb_location  = CAMERA_FB_IN_DRAM;
  camErr = esp_camera_init(&config);
  if (camErr == ESP_OK) {
    Serial.println("[CAM] San sang (DRAM QVGA)!");
    return true;
  }
  Serial.printf("[CAM] Thu DRAM QVGA loi: 0x%x -> thu QQVGA...\n", camErr);

  // Thu lan 3: DRAM voi QQVGA (sieu nhe 160x120)
  config.frame_size   = FRAMESIZE_QQVGA;
  config.jpeg_quality = 20;
  config.fb_count     = 1;
  config.fb_location  = CAMERA_FB_IN_DRAM;
  camErr = esp_camera_init(&config);
  if (camErr != ESP_OK) {
    Serial.printf("[CAM] Khoi tao LOI: 0x%x\n", camErr);
    return false;
  }
  Serial.println("[CAM] San sang (DRAM QQVGA)!");
  return true;
}

void captureAndUpload() {
  if (!camReady) {
    Serial.printf("[CAM] Chua khoi tao duoc camera! Ma loi: 0x%x\n", camErr);
    return;
  }
  if (WiFi.status() != WL_CONNECTED) return;

  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    Serial.println("[CAM] Khong lay duoc frame!");
    return;
  }

  HTTPClient http;
  http.begin(String(API_BASE) + "/api/upload");
  http.addHeader("Content-Type", "image/jpeg");
  int code = http.POST(fb->buf, fb->len);
  http.end();

  Serial.printf("[CAM] Upload %u bytes -> HTTP %d\n", fb->len, code);
  esp_camera_fb_return(fb);
}

void handleRoot() {
  server.send(200, "text/html",
    "<html><body style='background:#0f172a;color:#fff;font-family:sans-serif;text-align:center'>"
    "<h2>ESP32-CAM Nhom 12</h2>"
    "<img id='i' src='/capture' style='max-width:95%;border-radius:10px'/>"
    "<script>setInterval(()=>{document.getElementById('i').src='/capture?t='+Date.now()},2000)</script>"
    "</body></html>");
}

void handleCapture() {
  camera_fb_t* fb = esp_camera_fb_get();
  if (!fb) {
    server.send(500, "text/plain", "Camera capture failed");
    return;
  }
  server.sendHeader("Cache-Control", "no-store");
  server.send_P(200, "image/jpeg", (const char*)fb->buf, fb->len);
  esp_camera_fb_return(fb);
}

void setup() {
  Serial.begin(115200);
  Serial.println("\n=== ESP32-CAM NHOM 12 ===");

  camReady = initCamera();

  WiFi.begin(WIFI_SSID, WIFI_PASS);
  int retry = 0;
  while (WiFi.status() != WL_CONNECTED && retry < 20) {
    delay(400);
    Serial.print(".");
    retry++;
  }
  if (WiFi.status() == WL_CONNECTED) {
    Serial.print("\nWiFi OK! IP Camera: http://");
    Serial.println(WiFi.localIP());
  } else {
    Serial.println("\nKhong ket noi duoc WiFi.");
  }

  server.on("/", handleRoot);
  server.on("/capture", handleCapture);
  server.begin();
}

void loop() {
  server.handleClient();
  unsigned long now = millis();
  if (now - lastCaptureMs >= CAPTURE_INTERVAL_MS) {
    lastCaptureMs = now;
    captureAndUpload();
  }
}
