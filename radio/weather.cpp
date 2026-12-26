#include "weather.h"
#include <ArduinoJson.h>
#include <HTTPClient.h>

static bool fetch(const String &url, JsonDocument &doc) {
  HTTPClient http;
  http.useHTTP10(true);
  http.setTimeout(8000);
  if (!http.begin(url)) return false;
  bool ok = http.GET() == 200 && !deserializeJson(doc, http.getStream());
  http.end();
  return ok;
}

static String encoded(const String &s) {
  String out;
  for (unsigned char c : s) {
    if (isalnum(c)) out += (char)c;
    else {
      char hex[4];
      snprintf(hex, sizeof(hex), "%%%02X", c);
      out += hex;
    }
  }
  return out;
}

static const char *sky(int code) {
  if (code <= 1) return "clear";
  if (code <= 3) return "cloudy";
  if (code <= 48) return "fog";
  if (code <= 57) return "drizzle";
  if (code <= 67) return "rain";
  if (code <= 77) return "snow";
  if (code <= 82) return "showers";
  if (code <= 86) return "snow showers";
  return "thunderstorms";
}

String weatherReport(const String &place) {
  JsonDocument where;
  int comma = place.indexOf(',');
  String name = comma < 0 ? place : place.substring(0, comma);
  if (!fetch("http://geocoding-api.open-meteo.com/v1/search?count=1&name=" + encoded(name), where) || where["results"][0].isNull())
    return "No place called " + name + " was found.";
  JsonObject found = where["results"][0];
  JsonDocument doc;
  if (!fetch("http://api.open-meteo.com/v1/forecast?latitude=" + String(found["latitude"].as<float>(), 4) +
                 "&longitude=" + String(found["longitude"].as<float>(), 4) +
                 "&current=temperature_2m,weather_code,wind_speed_10m"
                 "&daily=temperature_2m_max,temperature_2m_min,precipitation_probability_max,weather_code&timezone=auto&forecast_days=3",
             doc))
    return "The weather service didn't answer.";
  String out = String(found["name"] | "") + ", " + (found["country"] | "") + ". Now " + String(lroundf(doc["current"]["temperature_2m"] | 0.0f)) +
               " C, " + sky(doc["current"]["weather_code"] | 0) + ", wind " + String(lroundf(doc["current"]["wind_speed_10m"] | 0.0f)) + " km/h.";
  const char *days[] = {"Today", "Tomorrow", "Day after tomorrow"};
  JsonObject d = doc["daily"];
  for (int i = 0; i < 3; i++)
    out += String(" ") + days[i] + ": " + sky(d["weather_code"][i] | 0) + ", " + String(lroundf(d["temperature_2m_min"][i] | 0.0f)) + " to " +
           String(lroundf(d["temperature_2m_max"][i] | 0.0f)) + " C, rain chance " + String(d["precipitation_probability_max"][i] | 0) + "%.";
  return out;
}
