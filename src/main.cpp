#include <WiFi.h>
#include <WebServer.h>
#include <HTTPClient.h>
#include <ArduinoJson.h>

// ------- WLAN --------
const char* WLAN_SSID = "WI-UC1";
const char* WLAN_PASS = "UbiComp4";

// ------- Radio Browser API Base URL --------
const char* RADIO_API_BASE = "https://de1.api.radio-browser.info/json";

// ------- Länder für Radio-Suche --------
struct Land {
  const char* name;
  const char* code;
  const char* flag;
};

Land laender[] = {
  {"Deutschland", "DE", "🇩🇪"},
  {"Österreich", "AT", "🇦🇹"},
  {"Schweiz", "CH", "🇨🇭"},
  {"USA", "US", "🇺🇸"},
  {"Vereinigtes Königreich", "GB", "🇬🇧"}
};
const int ANZAHL_LAENDER = sizeof(laender) / sizeof(laender[0]);

// ------- Genres für Suche --------
const char* genres[] = {"pop", "rock", "jazz", "classical", "electronic", "news"};
const int ANZAHL_GENRES = sizeof(genres) / sizeof(genres[0]);

// ------- Speicher für Radiostationen --------
struct RadioStation {
  String name;
  String url;
  String country;
  String codec;
  int bitrate;
  String tags;
  int votes;
  bool valid;
};

const int MAX_STATIONS = 20;
RadioStation stationen[MAX_STATIONS];
int aktuelleAnzahlStationen = 0;

// ------- Zeitsteuerung --------
const unsigned long CACHE_DAUER_MS = 30UL * 60UL * 1000UL; // 30 Minuten Cache
unsigned long letzteAbfrage = 0;
String letztesSuchkriterium = "";

// ------- Webserver --------
WebServer server(80);

// ------- Forward-Declarations --------
void handleRoot();
void handleStationsJson();
void handleSearchByCountry();
void handleSearchByGenre();
void handleTopStations();
void fetchTopStations();
void fetchStationsByCountry(const char* countryCode);
void fetchStationsByGenre(const char* genre);
String htmlSeite();

// ------- Setup --------
void setup() {
  Serial.begin(115200);
  delay(100);

  // WLAN verbinden
  Serial.printf("Verbinde mit WLAN %s ...\n", WLAN_SSID);
  WiFi.begin(WLAN_SSID, WLAN_PASS);
  while (WiFi.status() != WL_CONNECTED) {
    delay(250);
    Serial.print(".");
  }
  Serial.println("\nWLAN verbunden!");
  Serial.print("IP: ");
  Serial.println(WiFi.localIP());

  // Webserver Routen
  server.on("/", HTTP_GET, handleRoot);
  server.on("/stations", HTTP_GET, handleStationsJson);
  server.on("/search/country", HTTP_GET, handleSearchByCountry);
  server.on("/search/genre", HTTP_GET, handleSearchByGenre);
  server.on("/top", HTTP_GET, handleTopStations);
  server.begin();
  Serial.println("Webserver gestartet.");

  // Erste Abfrage: Top-Stationen
  fetchTopStations();
  letzteAbfrage = millis();
}

// ------- Loop --------
void loop() {
  server.handleClient();
  delay(10);
}

// ------- HTTP-Handler -------
void handleRoot() {
  String page = htmlSeite();
  server.send(200, "text/html; charset=utf-8", page);
}

void handleStationsJson() {
  DynamicJsonDocument doc(8192);
  JsonArray stationArray = doc.createNestedArray("stations");
  
  for (int i = 0; i < aktuelleAnzahlStationen; i++) {
    if (stationen[i].valid) {
      JsonObject s = stationArray.createNestedObject();
      s["name"] = stationen[i].name;
      s["url"] = stationen[i].url;
      s["country"] = stationen[i].country;
      s["codec"] = stationen[i].codec;
      s["bitrate"] = stationen[i].bitrate;
      s["tags"] = stationen[i].tags;
      s["votes"] = stationen[i].votes;
    }
  }
  
  String resp;
  serializeJson(doc, resp);
  server.send(200, "application/json; charset=utf-8", resp);
}

void handleSearchByCountry() {
  if (server.hasArg("code")) {
    String code = server.arg("code");
    fetchStationsByCountry(code.c_str());
    letzteAbfrage = millis();
    server.send(200, "text/plain; charset=utf-8", "OK");
  } else {
    server.send(400, "text/plain; charset=utf-8", "Missing parameter: code");
  }
}

void handleSearchByGenre() {
  if (server.hasArg("genre")) {
    String genre = server.arg("genre");
    fetchStationsByGenre(genre.c_str());
    letzteAbfrage = millis();
    server.send(200, "text/plain; charset=utf-8", "OK");
  } else {
    server.send(400, "text/plain; charset=utf-8", "Missing parameter: genre");
  }
}

void handleTopStations() {
  fetchTopStations();
  letzteAbfrage = millis();
  server.send(200, "text/plain; charset=utf-8", "OK");
}

// ------- Radio Browser API Abfragen -------
void parseStationsFromJson(const String& payload) {
  const size_t CAP = 16384;
  DynamicJsonDocument doc(CAP);
  DeserializationError err = deserializeJson(doc, payload);
  
  aktuelleAnzahlStationen = 0;
  
  if (!err && doc.is<JsonArray>()) {
    JsonArray arr = doc.as<JsonArray>();
    int count = 0;
    
    for (JsonObject obj : arr) {
      if (count >= MAX_STATIONS) break;
      
      stationen[count].name = obj["name"].as<String>();
      stationen[count].url = obj["url"].as<String>();
      stationen[count].country = obj["country"].as<String>();
      stationen[count].codec = obj["codec"].as<String>();
      stationen[count].bitrate = obj["bitrate"].as<int>();
      stationen[count].tags = obj["tags"].as<String>();
      stationen[count].votes = obj["votes"].as<int>();
      stationen[count].valid = true;
      
      count++;
    }
    
    aktuelleAnzahlStationen = count;
    Serial.printf("Gefunden: %d Stationen\n", count);
  } else {
    Serial.println("JSON Parse Error");
  }
}

void fetchTopStations() {
  String url = String(RADIO_API_BASE) + "/stations/topvote/20";
  
  Serial.println("Abfrage: Top 20 Stationen");
  
  HTTPClient http;
  http.begin(url);
  http.addHeader("User-Agent", "ESP32RadioBrowser/1.0");
  
  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();
    parseStationsFromJson(payload);
    letztesSuchkriterium = "Top Voted";
  } else {
    Serial.printf("HTTP Error: %d\n", httpCode);
    aktuelleAnzahlStationen = 0;
  }
  http.end();
}

void fetchStationsByCountry(const char* countryCode) {
  String url = String(RADIO_API_BASE) + "/stations/bycountrycodeexact/" 
               + String(countryCode) + "?limit=20&order=votes&reverse=true";
  
  Serial.printf("Abfrage: Stationen für Land %s\n", countryCode);
  
  HTTPClient http;
  http.begin(url);
  http.addHeader("User-Agent", "ESP32RadioBrowser/1.0");
  
  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();
    parseStationsFromJson(payload);
    letztesSuchkriterium = String("Land: ") + countryCode;
  } else {
    Serial.printf("HTTP Error: %d\n", httpCode);
    aktuelleAnzahlStationen = 0;
  }
  http.end();
}

void fetchStationsByGenre(const char* genre) {
  String url = String(RADIO_API_BASE) + "/stations/bytag/" 
               + String(genre) + "?limit=20&order=votes&reverse=true";
  
  Serial.printf("Abfrage: Stationen für Genre %s\n", genre);
  
  HTTPClient http;
  http.begin(url);
  http.addHeader("User-Agent", "ESP32RadioBrowser/1.0");
  
  int httpCode = http.GET();
  if (httpCode == HTTP_CODE_OK) {
    String payload = http.getString();
    parseStationsFromJson(payload);
    letztesSuchkriterium = String("Genre: ") + genre;
  } else {
    Serial.printf("HTTP Error: %d\n", httpCode);
    aktuelleAnzahlStationen = 0;
  }
  http.end();
}

// ------- HTML Seite -------
String htmlSeite() {
  String page = R"rawliteral(
<!doctype html>
<html lang="de">
<head>
  <meta charset="utf-8" />
  <meta name="viewport" content="width=device-width,initial-scale=1" />
  <title>ESP32 Radio Browser</title>
  <style>
    * {
      margin: 0;
      padding: 0;
      box-sizing: border-box;
    }

    body {
      font-family: 'Inter', -apple-system, BlinkMacSystemFont, 'Segoe UI', sans-serif;
      background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
      min-height: 100vh;
      padding: 2rem;
      color: #333;
    }

    .container {
      max-width: 1400px;
      margin: 0 auto;
    }

    .header {
      text-align: center;
      color: white;
      margin-bottom: 2rem;
      animation: fadeIn 0.6s ease-out;
    }

    .header h1 {
      font-size: 2.5rem;
      font-weight: 700;
      margin-bottom: 0.5rem;
      text-shadow: 2px 2px 4px rgba(0,0,0,0.2);
    }

    .header p {
      font-size: 1.1rem;
      opacity: 0.9;
    }

    .search-bar {
      background: rgba(255,255,255,0.15);
      backdrop-filter: blur(10px);
      padding: 1.5rem;
      border-radius: 16px;
      margin-bottom: 2rem;
      animation: slideDown 0.6s ease-out;
    }

    .search-info {
      color: white;
      margin-bottom: 1rem;
      font-size: 0.95rem;
    }

    .search-tabs {
      display: flex;
      gap: 0.5rem;
      margin-bottom: 1rem;
      flex-wrap: wrap;
    }

    .tab-btn {
      background: rgba(255,255,255,0.2);
      border: 2px solid transparent;
      padding: 0.7rem 1.5rem;
      border-radius: 50px;
      color: white;
      font-size: 0.95rem;
      font-weight: 600;
      cursor: pointer;
      transition: all 0.3s ease;
    }

    .tab-btn:hover {
      background: rgba(255,255,255,0.3);
      transform: translateY(-2px);
    }

    .tab-btn.active {
      background: white;
      color: #667eea;
      border-color: white;
    }

    .filter-section {
      display: none;
      gap: 0.8rem;
      flex-wrap: wrap;
      margin-top: 1rem;
    }

    .filter-section.active {
      display: flex;
    }

    .filter-btn {
      background: rgba(255,255,255,0.25);
      border: 2px solid transparent;
      padding: 0.8rem 1.3rem;
      border-radius: 12px;
      color: white;
      font-size: 0.9rem;
      cursor: pointer;
      transition: all 0.3s ease;
      font-weight: 500;
    }

    .filter-btn:hover {
      background: rgba(255,255,255,0.35);
      transform: scale(1.05);
    }

    .filter-btn.selected {
      background: rgba(255,255,255,0.9);
      color: #667eea;
      border-color: white;
      box-shadow: 0 4px 15px rgba(255,255,255,0.3);
    }

    .pagination {
      display: flex;
      justify-content: center;
      align-items: center;
      gap: 0.8rem;
      margin: 2rem 0;
      flex-wrap: wrap;
    }

    .page-btn {
      background: rgba(255,255,255,0.9);
      border: 2px solid transparent;
      padding: 0.7rem 1.2rem;
      border-radius: 10px;
      color: #667eea;
      font-size: 0.95rem;
      font-weight: 600;
      cursor: pointer;
      transition: all 0.3s ease;
      min-width: 45px;
    }

    .page-btn:hover:not(:disabled) {
      background: white;
      transform: translateY(-2px);
      box-shadow: 0 4px 15px rgba(255,255,255,0.3);
    }

    .page-btn.active {
      background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
      color: white;
      border-color: white;
    }

    .page-btn:disabled {
      opacity: 0.4;
      cursor: not-allowed;
    }

    .page-info {
      color: white;
      font-size: 0.95rem;
      font-weight: 500;
      padding: 0.5rem 1rem;
      background: rgba(255,255,255,0.2);
      border-radius: 10px;
    }

    .stations-grid {
      display: grid;
      grid-template-columns: repeat(auto-fill, minmax(350px, 1fr));
      gap: 1.5rem;
      animation: fadeIn 1s ease-out;
    }

    .station-card {
      background: rgba(255,255,255,0.95);
      border-radius: 20px;
      padding: 1.5rem;
      box-shadow: 0 10px 40px rgba(0,0,0,0.2);
      transition: all 0.4s ease;
      position: relative;
      overflow: hidden;
    }

    .station-card::before {
      content: '';
      position: absolute;
      top: 0;
      left: 0;
      right: 0;
      height: 5px;
      background: linear-gradient(90deg, #667eea 0%, #764ba2 100%);
    }

    .station-card:hover {
      transform: translateY(-8px);
      box-shadow: 0 15px 50px rgba(0,0,0,0.3);
    }

    .station-header {
      display: flex;
      align-items: center;
      gap: 1rem;
      margin-bottom: 1rem;
    }

    .station-icon {
      font-size: 2.5rem;
      filter: drop-shadow(2px 2px 4px rgba(0,0,0,0.1));
    }

    .station-info {
      flex: 1;
    }

    .station-name {
      font-size: 1.2rem;
      font-weight: 700;
      color: #333;
      margin-bottom: 0.3rem;
      display: -webkit-box;
      -webkit-line-clamp: 2;
      -webkit-box-orient: vertical;
      overflow: hidden;
    }

    .station-country {
      font-size: 0.9rem;
      color: #666;
    }

    .station-details {
      display: grid;
      grid-template-columns: 1fr 1fr;
      gap: 0.8rem;
      margin: 1rem 0;
    }

    .detail-box {
      background: linear-gradient(135deg, rgba(102,126,234,0.1) 0%, rgba(118,75,162,0.1) 100%);
      padding: 0.8rem;
      border-radius: 10px;
      text-align: center;
    }

    .detail-label {
      font-size: 0.75rem;
      color: #666;
      text-transform: uppercase;
      letter-spacing: 0.5px;
      margin-bottom: 0.3rem;
    }

    .detail-value {
      font-size: 1.1rem;
      font-weight: 700;
      color: #333;
    }

    .station-tags {
      display: flex;
      flex-wrap: wrap;
      gap: 0.5rem;
      margin: 1rem 0;
    }

    .tag {
      background: rgba(102,126,234,0.15);
      padding: 0.4rem 0.8rem;
      border-radius: 20px;
      font-size: 0.8rem;
      color: #667eea;
      font-weight: 500;
    }

    .play-btn {
      width: 100%;
      background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
      color: white;
      border: none;
      padding: 1rem;
      border-radius: 12px;
      font-size: 1rem;
      font-weight: 600;
      cursor: pointer;
      transition: all 0.3s ease;
      margin-top: 1rem;
    }

    .play-btn:hover {
      transform: scale(1.02);
      box-shadow: 0 5px 20px rgba(102,126,234,0.4);
    }

    .votes-badge {
      position: absolute;
      top: 1rem;
      right: 1rem;
      background: linear-gradient(135deg, #ff6b6b 0%, #ee5a6f 100%);
      color: white;
      padding: 0.4rem 0.8rem;
      border-radius: 20px;
      font-size: 0.85rem;
      font-weight: 600;
      box-shadow: 0 2px 10px rgba(255,107,107,0.3);
    }

    .no-data {
      text-align: center;
      padding: 3rem;
      color: white;
      font-size: 1.2rem;
      background: rgba(255,255,255,0.15);
      backdrop-filter: blur(10px);
      border-radius: 16px;
    }

    .audio-popup {
      display: none;
      position: fixed;
      bottom: 0;
      left: 0;
      right: 0;
      background: linear-gradient(135deg, #667eea 0%, #764ba2 100%);
      padding: 1.5rem;
      box-shadow: 0 -10px 40px rgba(0,0,0,0.3);
      z-index: 1000;
      animation: slideUp 0.4s ease-out;
    }

    .audio-popup.show {
      display: block;
    }

    .audio-content {
      max-width: 1400px;
      margin: 0 auto;
      display: flex;
      align-items: center;
      gap: 1.5rem;
      flex-wrap: wrap;
    }

    .audio-info {
      flex: 1;
      min-width: 200px;
    }

    .audio-title {
      color: white;
      font-size: 1.2rem;
      font-weight: 700;
      margin-bottom: 0.3rem;
    }

    .audio-status {
      color: rgba(255,255,255,0.8);
      font-size: 0.9rem;
    }

    .audio-controls {
      display: flex;
      gap: 1rem;
      align-items: center;
    }

    .audio-player {
      flex: 1;
      min-width: 300px;
      max-width: 500px;
    }

    .close-player {
      background: rgba(255,255,255,0.2);
      border: none;
      color: white;
      padding: 0.7rem 1.2rem;
      border-radius: 10px;
      cursor: pointer;
      font-weight: 600;
      transition: all 0.3s ease;
    }

    .close-player:hover {
      background: rgba(255,255,255,0.3);
    }

    @keyframes slideUp {
      from { 
        transform: translateY(100%); 
      }
      to { 
        transform: translateY(0); 
      }
    }

    @keyframes fadeIn {
      from { opacity: 0; }
      to { opacity: 1; }
    }

    @keyframes slideDown {
      from { 
        opacity: 0; 
        transform: translateY(-20px); 
      }
      to { 
        opacity: 1; 
        transform: translateY(0); 
      }
    }

    @media (max-width: 768px) {
      .header h1 { font-size: 2rem; }
      .stations-grid { grid-template-columns: 1fr; }
      .station-details { grid-template-columns: 1fr; }
      .audio-content { flex-direction: column; align-items: stretch; }
      .pagination { gap: 0.5rem; }
      .page-btn { padding: 0.6rem 0.8rem; min-width: 40px; font-size: 0.85rem; }
    }
  </style>
</head>
<body>
  <div class="container">
    <div class="header">
      <h1>📻 ESP32 Radio Browser</h1>
      <p>Entdecke Tausende Internet-Radiostationen weltweit</p>
    </div>

    <div class="search-bar">
      <div class="search-info">
        <div>Aktuell angezeigt: <strong id="currentSearch">Top Voted</strong></div>
        <div style="font-size: 0.85rem; opacity: 0.8; margin-top: 0.3rem;">
          Gefundene Stationen: <strong id="stationCount">0</strong>
        </div>
      </div>

      <div class="search-tabs">
        <button class="tab-btn active" data-tab="top">🏆 Top Stationen</button>
        <button class="tab-btn" data-tab="country">🌍 Nach Land</button>
        <button class="tab-btn" data-tab="genre">🎵 Nach Genre</button>
      </div>

      <div class="filter-section" id="countryFilters">
        <button class="filter-btn" data-country="DE">🇩🇪 Deutschland</button>
        <button class="filter-btn" data-country="AT">🇦🇹 Österreich</button>
        <button class="filter-btn" data-country="CH">🇨🇭 Schweiz</button>
        <button class="filter-btn" data-country="US">🇺🇸 USA</button>
        <button class="filter-btn" data-country="GB">🇬🇧 UK</button>
      </div>

      <div class="filter-section" id="genreFilters">
        <button class="filter-btn" data-genre="pop">Pop</button>
        <button class="filter-btn" data-genre="rock">Rock</button>
        <button class="filter-btn" data-genre="jazz">Jazz</button>
        <button class="filter-btn" data-genre="classical">Classical</button>
        <button class="filter-btn" data-genre="electronic">Electronic</button>
        <button class="filter-btn" data-genre="news">News</button>
      </div>
    </div>

    <div class="pagination" id="paginationTop"></div>
    <div class="stations-grid" id="stationsGrid"></div>
    <div class="pagination" id="paginationBottom"></div>
  </div>

  <div class="audio-popup" id="audioPopup">
    <div class="audio-content">
      <div class="audio-info">
        <div class="audio-title" id="nowPlayingTitle">Station Name</div>
        <div class="audio-status">🔴 Live Stream</div>
      </div>
      <div class="audio-controls">
        <audio id="audioPlayer" class="audio-player" controls preload="none"></audio>
        <button class="close-player" onclick="closePlayer()">✕ Schließen</button>
      </div>
    </div>
  </div>

  <script>
    let stations = [];
    let currentSearch = "Top Voted";
    let currentPage = 1;
    const stationsPerPage = 20;
    let activeFilter = null;
    let activeFilterType = null;

    // Tab-Wechsel
    document.querySelectorAll('.tab-btn').forEach(btn => {
      btn.addEventListener('click', () => {
        document.querySelectorAll('.tab-btn').forEach(b => b.classList.remove('active'));
        btn.classList.add('active');
        
        document.querySelectorAll('.filter-section').forEach(s => s.classList.remove('active'));
        
        const tab = btn.dataset.tab;
        if (tab === 'country') {
          document.getElementById('countryFilters').classList.add('active');
        } else if (tab === 'genre') {
          document.getElementById('genreFilters').classList.add('active');
        } else if (tab === 'top') {
          clearFilterSelection();
          fetchTopStations();
        }
      });
    });

    // Country Filter
    document.querySelectorAll('[data-country]').forEach(btn => {
      btn.addEventListener('click', async () => {
        const country = btn.dataset.country;
        setFilterSelection(btn, 'country', country);
        await fetch('/search/country?code=' + country);
        setTimeout(loadStations, 800);
      });
    });

    // Genre Filter
    document.querySelectorAll('[data-genre]').forEach(btn => {
      btn.addEventListener('click', async () => {
        const genre = btn.dataset.genre;
        setFilterSelection(btn, 'genre', genre);
        await fetch('/search/genre?genre=' + genre);
        setTimeout(loadStations, 800);
      });
    });

    function setFilterSelection(btn, type, value) {
      document.querySelectorAll('.filter-btn').forEach(b => b.classList.remove('selected'));
      btn.classList.add('selected');
      activeFilter = value;
      activeFilterType = type;
      currentPage = 1;
    }

    function clearFilterSelection() {
      document.querySelectorAll('.filter-btn').forEach(b => b.classList.remove('selected'));
      activeFilter = null;
      activeFilterType = null;
      currentPage = 1;
    }

    async function fetchTopStations() {
      await fetch('/top');
      setTimeout(loadStations, 800);
    }

    async function loadStations() {
      try {
        const resp = await fetch('/stations');
        if (!resp.ok) throw new Error('HTTP ' + resp.status);
        const data = await resp.json();
        
        if (data.stations && Array.isArray(data.stations)) {
          stations = data.stations;
          document.getElementById('stationCount').textContent = stations.length;
          displayStations();
          renderPagination();
        }
      } catch (e) {
        console.error('Fehler beim Laden:', e);
        document.getElementById('stationsGrid').innerHTML = 
          '<div class="no-data">❌ Fehler beim Laden der Stationen</div>';
      }
    }

    function displayStations() {
      const grid = document.getElementById('stationsGrid');
      
      if (!stations || stations.length === 0) {
        grid.innerHTML = '<div class="no-data">🔍 Keine Stationen gefunden</div>';
        return;
      }

      const startIdx = (currentPage - 1) * stationsPerPage;
      const endIdx = startIdx + stationsPerPage;
      const pageStations = stations.slice(startIdx, endIdx);

      grid.innerHTML = pageStations.map(station => {
        const tags = station.tags ? station.tags.split(',').slice(0, 3) : [];
        const codec = station.codec || 'N/A';
        const bitrate = station.bitrate > 0 ? station.bitrate + ' kbps' : 'N/A';
        
        return `
          <div class="station-card">
            <div class="votes-badge">❤️ ${station.votes}</div>
            <div class="station-header">
              <div class="station-icon">📻</div>
              <div class="station-info">
                <div class="station-name">${escapeHtml(station.name)}</div>
                <div class="station-country">🌍 ${escapeHtml(station.country)}</div>
              </div>
            </div>
            
            <div class="station-details">
              <div class="detail-box">
                <div class="detail-label">Codec</div>
                <div class="detail-value">${escapeHtml(codec.toUpperCase())}</div>
              </div>
              <div class="detail-box">
                <div class="detail-label">Bitrate</div>
                <div class="detail-value">${bitrate}</div>
              </div>
            </div>
            
            ${tags.length > 0 ? `
              <div class="station-tags">
                ${tags.map(tag => `<span class="tag">${escapeHtml(tag.trim())}</span>`).join('')}
              </div>
            ` : ''}
            
            <button class="play-btn" onclick="playStation('${escapeHtml(station.url)}', '${escapeHtml(station.name)}')">
              ▶️ Stream abspielen
            </button>
          </div>
        `;
      }).join('');

      window.scrollTo({ top: 0, behavior: 'smooth' });
    }

    function renderPagination() {
      const totalPages = Math.ceil(stations.length / stationsPerPage);
      
      if (totalPages <= 1) {
        document.getElementById('paginationTop').innerHTML = '';
        document.getElementById('paginationBottom').innerHTML = '';
        return;
      }

      const paginationHTML = `
        <button class="page-btn" onclick="goToPage(1)" ${currentPage === 1 ? 'disabled' : ''}>
          ⏮ Erste
        </button>
        <button class="page-btn" onclick="goToPage(${currentPage - 1})" ${currentPage === 1 ? 'disabled' : ''}>
          ◀ Zurück
        </button>
        <span class="page-info">
          Seite ${currentPage} von ${totalPages}
        </span>
        <button class="page-btn" onclick="goToPage(${currentPage + 1})" ${currentPage === totalPages ? 'disabled' : ''}>
          Vor ▶
        </button>
        <button class="page-btn" onclick="goToPage(${totalPages})" ${currentPage === totalPages ? 'disabled' : ''}>
          Letzte ⏭
        </button>
      `;

      document.getElementById('paginationTop').innerHTML = paginationHTML;
      document.getElementById('paginationBottom').innerHTML = paginationHTML;
    }

    function goToPage(page) {
      const totalPages = Math.ceil(stations.length / stationsPerPage);
      if (page < 1 || page > totalPages) return;
      
      currentPage = page;
      displayStations();
      renderPagination();
    }

    function escapeHtml(text) {
      const div = document.createElement('div');
      div.textContent = text;
      return div.innerHTML;
    }

    function playStation(url, name) {
      const popup = document.getElementById('audioPopup');
      const player = document.getElementById('audioPlayer');
      const title = document.getElementById('nowPlayingTitle');
      
      title.textContent = name;
      player.src = url;
      popup.classList.add('show');
      
      player.play().catch(err => {
        console.error('Fehler beim Abspielen:', err);
        alert('Fehler beim Laden des Streams. Bitte versuche es erneut.');
      });
    }

    function closePlayer() {
      const popup = document.getElementById('audioPopup');
      const player = document.getElementById('audioPlayer');
      
      player.pause();
      player.src = '';
      popup.classList.remove('show');
    }

    window.addEventListener('load', () => {
      loadStations();
      setInterval(loadStations, 60000);
    });
  </script>
</body>
</html>
)rawliteral";
  return page;
}