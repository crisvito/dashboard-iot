// Screen Distance Guard - Tahap 1 (logika lokal, tanpa WiFi)
// Board: ESP32 DevKit V1 (30 pin)

// ---- Pin ----
const int TRIG = 17;
const int ECHO = 16;     // lewat voltage divider (1k atas, 2k bawah)
const int LDR_PIN = 34;  // ADC1
const int LED_R = 25;
const int LED_G = 26;
const int LED_B = 27;
const int BUZZER = 23;

// ---- Ambang (bisa diubah saat kalibrasi) ----
const float DIST_AMAN = 50;        // cm: >= ini = aman
const float DIST_WASPADA = 30;     // cm: 30-50 = waspada, < 30 = bahaya
const float DIST_TIDAK_ADA = 120;  // cm: > ini dianggap tidak ada orang
const int LIGHT_GELAP = 1000;      // ADC 0-4095, kalibrasi lewat Serial Monitor
const unsigned long DELAY_ALARM = 3000;  // ms pelanggaran sebelum buzzer bunyi

unsigned long mulaiPelanggaran = 0;

float bacaJarak() {
  digitalWrite(TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  long durasi = pulseIn(ECHO, HIGH, 30000);  // timeout 30 ms
  if (durasi == 0) return 999;               // tidak ada echo
  return durasi * 0.0343 / 2;
}

void setLED(bool r, bool g, bool b) {
  digitalWrite(LED_R, r);
  digitalWrite(LED_G, g);
  digitalWrite(LED_B, b);
}

void setup() {
  Serial.begin(115200);
  pinMode(TRIG, OUTPUT);
  pinMode(ECHO, INPUT);
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  pinMode(BUZZER, OUTPUT);
}

void loop() {
  float jarak = bacaJarak();
  int cahaya = analogRead(LDR_PIN);
  bool gelap = cahaya < LIGHT_GELAP;  // balik tanda "<" jadi ">" kalau arah sensor terbalik
  const char* status;
  bool pelanggaran = false;

  if (jarak > DIST_TIDAK_ADA) {
    status = "TIDAK ADA ORANG";
    setLED(0, 0, 0);
  } else if (jarak < DIST_WASPADA || gelap) {
    status = "BAHAYA";
    setLED(1, 0, 0);
    pelanggaran = true;
  } else if (jarak < DIST_AMAN) {
    status = "WASPADA";
    setLED(1, 1, 0);
  } else {
    status = "AMAN";
    setLED(0, 1, 0);
  }

  // Buzzer baru bunyi kalau pelanggaran berlangsung >= DELAY_ALARM
  if (pelanggaran) {
    if (mulaiPelanggaran == 0) mulaiPelanggaran = millis();
    digitalWrite(BUZZER, millis() - mulaiPelanggaran >= DELAY_ALARM);
  } else {
    mulaiPelanggaran = 0;
    digitalWrite(BUZZER, LOW);
  }

  Serial.printf("jarak=%.1f cm | cahaya=%d | %s\n", jarak, cahaya, status);
  delay(200);
}
