// Screen Distance Guard - v7 (WiFi + Firebase, kontrol dua arah, pengingat istirahat di alat)
// Board: ESP32 Dev Module
//
// Alur data:
//   ESP32 -> /latest   (ditimpa tiap "intervalKirim" detik, default 5)
//   ESP32 -> /readings (ditambah tiap 30 detik, dan saat status berubah)
//   Dashboard -> /config (ambang, senyap, interval, pengingat, perintah), dibaca ESP32 tiap 15 detik

#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <HTTPClient.h>

// ---- WiFi dan Firebase (ISI SENDIRI, jangan bagikan file ini kalau sudah berisi password) ----
const char *WIFI_SSID = "Yayasan Peduli";
const char *WIFI_PASS = "hitamputih87";
const String DB_URL = "https://screen-distance-guard-default-rtdb.asia-southeast1.firebasedatabase.app";

const char *VERSI = "v7";

// ---- Mode ----
const bool SIMULASI = false; // true = Wokwi, false = hardware asli (buzzer aktif)

// ---- Pin ----
const int TRIG = 17;
const int ECHO = 16;    // lewat voltage divider (1k atas, 2k bawah)
const int LDR_PIN = 34; // ADC1
const int LED_R = 25;
const int LED_G = 26;
const int LED_B = 27;
const int BUZZER = 23;

// ---- Pengaturan aktif: nilai awal di bawah, bisa diubah dari dashboard lewat /config ----
float distAman = 50;              // cm: >= ini = aman
float distWaspada = 30;           // cm: 30-50 = waspada, < 30 = bahaya
int ambangGelap = 3000;           // ADC 0-4095. Nilai NAIK saat gelap (terang ~2200, gelap ~3970)
unsigned long delayAlarm = 3000;  // ms pelanggaran sebelum buzzer bunyi
bool senyap = false;              // true = buzzer dimatikan (LED dan data tetap jalan)
int kirimDtk = 5;                 // detik antar pengiriman /latest (3 sampai 60)
int istirahatMenit = 20;          // pengingat istirahat tiap sekian menit duduk (0 = nonaktif)
const float DIST_TIDAK_ADA = 120; // cm: > ini dianggap tidak ada orang

// ---- Tetap ----
const unsigned long INTERVAL_RIWAYAT = 30000;
const unsigned long JEDA_MIN_RIWAYAT = 5000;
const unsigned long INTERVAL_CONFIG = 15000;     // ESP32 memeriksa /config tiap 15 detik
const unsigned long ISTIRAHAT_MS = 120000;       // meninggalkan layar 2 menit = istirahat
const unsigned long PENGINGAT_ULANG_MS = 300000; // ulangi pengingat tiap 5 menit kalau belum istirahat

unsigned long mulaiPelanggaran = 0;
unsigned long tLatest = 0, tRiwayat = 0, tWifi = 0, tConfig = 0;
const char *statusRiwayat = "";

// ---- Pelacak waktu duduk ----
unsigned long mulaiDuduk = 0;        // 0 = tidak sedang duduk
unsigned long terakhirAda = 0;       // millis terakhir ada orang terdeteksi
unsigned long pengingatTerakhir = 0; // 0 = belum ada pengingat di sesi duduk ini

// ---- Perintah dari dashboard (berupa angka yang berubah tiap tombol ditekan) ----
unsigned long tokenReset = 0, tokenResetLama = 0;
unsigned long tokenTes = 0, tokenTesLama = 0;
bool tokenSiap = false;

unsigned int gagal = 0; // jumlah pengiriman gagal sejak alat menyala

WiFiClientSecure client;
HTTPClient http;

float bacaJarak()
{
  digitalWrite(TRIG, LOW);
  delayMicroseconds(2);
  digitalWrite(TRIG, HIGH);
  delayMicroseconds(10);
  digitalWrite(TRIG, LOW);
  long durasi = pulseIn(ECHO, HIGH, 30000); // timeout 30 ms
  if (durasi == 0)
    return 999; // tidak ada echo
  return durasi * 0.0343 / 2;
}

void setLED(bool r, bool g, bool b)
{
  digitalWrite(LED_R, r);
  digitalWrite(LED_G, g);
  digitalWrite(LED_B, b);
}

void bunyi(bool aktif)
{
  if (!aktif)
  {
    digitalWrite(BUZZER, LOW);
    return;
  }
  if (SIMULASI)
  {
    for (int i = 0; i < 100; i++)
    { // Wokwi: nada ~2 kHz, 50 ms
      digitalWrite(BUZZER, HIGH);
      delayMicroseconds(250);
      digitalWrite(BUZZER, LOW);
      delayMicroseconds(250);
    }
  }
  else
  {
    digitalWrite(BUZZER, HIGH); // buzzer aktif asli: HIGH = bunyi terus
  }
}

// Bunyi pendek (untuk pengingat dan tes), lamanya dalam ms
void bunyiPendek(int ms)
{
  if (SIMULASI)
  {
    unsigned long t = millis();
    while (millis() - t < (unsigned long)ms)
    {
      digitalWrite(BUZZER, HIGH);
      delayMicroseconds(250);
      digitalWrite(BUZZER, LOW);
      delayMicroseconds(250);
    }
  }
  else
  {
    digitalWrite(BUZZER, HIGH);
    delay(ms);
    digitalWrite(BUZZER, LOW);
  }
}

// Pengingat istirahat: LED biru berkedip 3x, buzzer 3 bunyi pendek (kalau tidak disenyapkan)
void pengingatIstirahat()
{
  for (int i = 0; i < 3; i++)
  {
    setLED(0, 0, 1);
    if (!senyap)
      bunyiPendek(150);
    else
      delay(150);
    setLED(0, 0, 0);
    delay(150);
  }
}

// Tes dari dashboard: LED merah, hijau, biru bergantian, lalu buzzer (mengabaikan senyap)
void jalankanTes()
{
  setLED(1, 0, 0);
  delay(400);
  setLED(0, 1, 0);
  delay(400);
  setLED(0, 0, 1);
  delay(400);
  setLED(0, 0, 0);
  bunyiPendek(400);
}

void resetDuduk(bool adaOrang, unsigned long now)
{
  mulaiDuduk = adaOrang ? now : 0;
  pengingatTerakhir = 0;
}

String buatJson(float jarak, int cahaya, bool gelap, const char *status, const char *warna, bool buzzerAktif, unsigned long dudukDtk)
{
  String j = "{";
  j += "\"jarak\":" + String(jarak, 1);
  j += ",\"cahaya\":" + String(cahaya);
  j += ",\"gelap\":" + String(gelap ? "true" : "false");
  j += ",\"status\":\"" + String(status) + "\"";
  j += ",\"led\":\"" + String(warna) + "\"";
  j += ",\"buzzer\":" + String(buzzerAktif ? "true" : "false");
  j += ",\"senyap\":" + String(senyap ? "true" : "false");
  j += ",\"duduk\":" + String(dudukDtk);
  j += ",\"rssi\":" + String(WiFi.RSSI());
  j += ",\"uptime\":" + String(millis() / 1000);
  j += ",\"gagal\":" + String(gagal);
  j += ",\"fw\":\"" + String(VERSI) + "\"";
  j += ",\"ts\":{\".sv\":\"timestamp\"}}"; // waktu dari server Firebase
  return j;
}

// put = true -> PUT (timpa data di path), false -> POST (tambah data baru)
int kirim(bool put, const String &path, const String &json)
{
  if (WiFi.status() != WL_CONNECTED)
    return -100;
  if (!http.begin(client, DB_URL + path))
    return -101;
  http.addHeader("Content-Type", "application/json");
  int code = put ? http.PUT(json) : http.POST(json);
  http.end();
  if (code != 200)
    gagal++;
  return code;
}

int ambilTeks(const String &path, String &isi)
{
  if (WiFi.status() != WL_CONNECTED)
    return -100;
  if (!http.begin(client, DB_URL + path))
    return -101;
  int code = http.GET();
  if (code == 200)
    isi = http.getString();
  http.end();
  return code;
}

// Cari nilai dari JSON sederhana: "kunci":nilai
bool cariNilai(const String &s, const char *kunci, String &hasil)
{
  String pola = String("\"") + kunci + "\":";
  int i = s.indexOf(pola);
  if (i < 0)
    return false;
  i += pola.length();
  int j = i;
  while (j < (int)s.length() && s[j] != ',' && s[j] != '}')
    j++;
  hasil = s.substring(i, j);
  hasil.trim();
  return true;
}

void bacaConfig(unsigned long now, bool adaOrang)
{
  String body;
  int code = ambilTeks("/config.json", body);
  if (code != 200)
  {
    Serial.printf("[config] HTTP %d\n", code);
    return;
  }
  if (body == "null")
  { // dashboard belum menyimpan apa pun: pakai nilai awal
    tokenSiap = true;
    return;
  }

  float aman = distAman, waspada = distWaspada, tunda = delayAlarm / 1000.0;
  int gelap = ambangGelap, kirimBaru = kirimDtk, istBaru = istirahatMenit;
  bool sen = senyap;
  String v;
  if (cariNilai(body, "distAman", v))
    aman = v.toFloat();
  if (cariNilai(body, "distWaspada", v))
    waspada = v.toFloat();
  if (cariNilai(body, "ambangGelap", v))
    gelap = v.toInt();
  if (cariNilai(body, "delayAlarm", v))
    tunda = v.toFloat();
  if (cariNilai(body, "senyap", v))
    sen = (v == "true");
  if (cariNilai(body, "intervalKirim", v))
    kirimBaru = v.toInt();
  if (cariNilai(body, "intervalIstirahat", v))
    istBaru = v.toInt();
  if (cariNilai(body, "resetToken", v))
    tokenReset = strtoul(v.c_str(), nullptr, 10);
  if (cariNilai(body, "tesToken", v))
    tokenTes = strtoul(v.c_str(), nullptr, 10);

  // Batas aman supaya pengaturan yang salah tidak merusak logika
  aman = constrain(aman, 20, 110);
  waspada = constrain(waspada, 10, aman - 5);
  gelap = constrain(gelap, 500, 4090);
  tunda = constrain(tunda, 0, 60);
  kirimBaru = constrain(kirimBaru, 3, 60);
  if (istBaru != 0)
    istBaru = constrain(istBaru, 5, 120);

  distAman = aman;
  distWaspada = waspada;
  ambangGelap = gelap;
  delayAlarm = (unsigned long)(tunda * 1000);
  senyap = sen;
  kirimDtk = kirimBaru;
  istirahatMenit = istBaru;
  Serial.printf("[config] aman=%.0f waspada=%.0f gelap=%d tunda=%.0fs senyap=%s kirim=%ds istirahat=%dmnt\n",
                distAman, distWaspada, ambangGelap, tunda, senyap ? "ya" : "tidak", kirimDtk, istirahatMenit);

  // Perintah: dijalankan kalau angkanya berubah (nilai pertama setelah menyala tidak dijalankan)
  if (!tokenSiap)
  {
    tokenResetLama = tokenReset;
    tokenTesLama = tokenTes;
    tokenSiap = true;
    return;
  }
  if (tokenReset != tokenResetLama)
  {
    tokenResetLama = tokenReset;
    resetDuduk(adaOrang, now);
    Serial.println("[perintah] reset waktu duduk");
  }
  if (tokenTes != tokenTesLama)
  {
    tokenTesLama = tokenTes;
    Serial.println("[perintah] tes LED dan buzzer");
    jalankanTes();
  }
}

void setup()
{
  Serial.begin(115200);
  pinMode(TRIG, OUTPUT);
  pinMode(ECHO, INPUT);
  pinMode(LED_R, OUTPUT);
  pinMode(LED_G, OUTPUT);
  pinMode(LED_B, OUTPUT);
  pinMode(BUZZER, OUTPUT);

  client.setInsecure(); // tanpa verifikasi sertifikat: cukup untuk tugas, bukan untuk produk
  http.setReuse(true);
  http.setTimeout(5000);

  WiFi.mode(WIFI_STA);
  WiFi.setAutoReconnect(true);
  WiFi.begin(WIFI_SSID, WIFI_PASS);
  Serial.print("Menyambung WiFi");
  unsigned long t0 = millis();
  while (WiFi.status() != WL_CONNECTED && millis() - t0 < 15000)
  {
    delay(500);
    Serial.print(".");
  }
  if (WiFi.status() == WL_CONNECTED)
  {
    Serial.print("\nWiFi OK, IP: ");
    Serial.println(WiFi.localIP());
  }
  else
  {
    Serial.println("\nWiFi belum tersambung, alat tetap jalan tanpa cloud");
  }
}

void loop()
{
  float jarak = bacaJarak();
  int cahaya = analogRead(LDR_PIN);
  bool gelap = cahaya > ambangGelap; // sensor ini: nilai NAIK saat gelap
  bool adaOrang = jarak <= DIST_TIDAK_ADA;
  const char *status;
  const char *warna;
  bool pelanggaran = false;

  if (!adaOrang)
  {
    status = "TIDAK ADA ORANG";
    warna = "MATI";
    setLED(0, 0, 0);
  }
  else if (jarak < distWaspada || gelap)
  {
    status = "BAHAYA";
    warna = "MERAH";
    setLED(1, 0, 0);
    pelanggaran = true;
  }
  else if (jarak < distAman)
  {
    status = "WASPADA";
    warna = "KUNING";
    setLED(1, 1, 0);
  }
  else
  {
    status = "AMAN";
    warna = "HIJAU";
    setLED(0, 1, 0);
  }

  // Buzzer baru bunyi kalau pelanggaran berlangsung >= delayAlarm, dan tidak disenyapkan
  bool alarm = false;
  if (pelanggaran)
  {
    if (mulaiPelanggaran == 0)
      mulaiPelanggaran = millis();
    alarm = millis() - mulaiPelanggaran >= delayAlarm;
  }
  else
  {
    mulaiPelanggaran = 0;
  }
  bool buzzerAktif = alarm && !senyap;
  bunyi(buzzerAktif);

  unsigned long now = millis();

  // Waktu duduk: mulai saat ada orang, reset kalau meninggalkan layar >= 2 menit
  if (adaOrang)
  {
    if (mulaiDuduk == 0)
      resetDuduk(true, now);
    terakhirAda = now;
  }
  else if (mulaiDuduk != 0 && now - terakhirAda >= ISTIRAHAT_MS)
  {
    resetDuduk(false, now);
  }
  unsigned long dudukDtk = mulaiDuduk ? (now - mulaiDuduk) / 1000 : 0;

  // Pengingat istirahat di alat (LED biru + buzzer), diulang tiap 5 menit selama belum istirahat
  if (istirahatMenit > 0 && mulaiDuduk != 0 && dudukDtk >= (unsigned long)istirahatMenit * 60)
  {
    if (pengingatTerakhir == 0 || now - pengingatTerakhir >= PENGINGAT_ULANG_MS)
    {
      pengingatTerakhir = now;
      Serial.println("[pengingat] saatnya istirahat");
      pengingatIstirahat();
    }
  }

  // Sambung ulang WiFi kalau putus (dicoba tiap 15 detik)
  if (WiFi.status() != WL_CONNECTED && now - tWifi >= 15000)
  {
    tWifi = now;
    WiFi.reconnect();
  }

  // Baca pengaturan dan perintah dari dashboard
  if (now - tConfig >= INTERVAL_CONFIG)
  {
    tConfig = now;
    bacaConfig(now, adaOrang);
  }

  // Data terbaru (ditimpa)
  if (now - tLatest >= (unsigned long)kirimDtk * 1000UL)
  {
    tLatest = now;
    int code = kirim(true, "/latest.json", buatJson(jarak, cahaya, gelap, status, warna, buzzerAktif, dudukDtk));
    Serial.printf("[kirim latest] HTTP %d\n", code);
  }

  // Riwayat (ditambah): tiap 30 detik, atau saat status berubah
  bool statusBerubah = strcmp(status, statusRiwayat) != 0;
  if ((now - tRiwayat >= INTERVAL_RIWAYAT) || (statusBerubah && now - tRiwayat >= JEDA_MIN_RIWAYAT))
  {
    tRiwayat = now;
    statusRiwayat = status;
    int code = kirim(false, "/readings.json", buatJson(jarak, cahaya, gelap, status, warna, buzzerAktif, dudukDtk));
    Serial.printf("[kirim riwayat] HTTP %d\n", code);
  }

  Serial.printf("jarak=%.1f cm | cahaya=%d (%s) | status=%s | LED=%s | buzzer=%s%s | duduk=%lus | WiFi=%s (%d dBm)\n",
                jarak, cahaya, gelap ? "GELAP" : "TERANG", status, warna, buzzerAktif ? "ON" : "OFF",
                senyap ? " (senyap)" : "", dudukDtk, WiFi.status() == WL_CONNECTED ? "OK" : "OFF", WiFi.RSSI());
  delay(200);
}
