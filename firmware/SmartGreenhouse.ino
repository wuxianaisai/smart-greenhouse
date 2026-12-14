#include <WiFi.h>
#include <WebServer.h>
#include <Wire.h>
#include <LiquidCrystal_I2C.h>
#include <DHT.h>
#include <RTClib.h>
#include <Preferences.h>
#include <LittleFS.h>
#include <esp_task_wdt.h>

struct Tray;

const char* ssid = "UMNAYA_TEPLITSA";
const char* password = "12345678";

#define DHTPIN 15
#define DHTTYPE DHT22
#define DRAIN_PUMP_PIN 13
#define COOLER_PIN 26
#define FILL_PUMP_PIN 27

const bool RELAY_ON = LOW;
const bool RELAY_OFF = HIGH;

DHT dht(DHTPIN, DHTTYPE);
LiquidCrystal_I2C lcd(0x27, 16, 2);
RTC_DS3231 rtc;
WebServer server(80);
Preferences preferences;
bool fsReady = false;
void logEvent(const String& type,const String& message);

enum WaterState {
  WATER_IDLE,
  WATER_FILLING,
  WATER_SOAKING,
  WATER_DRAINING,
  WATER_LONG_DRAINING
};

WaterState waterState = WATER_IDLE;
unsigned long waterStateStarted = 0;
bool cycleAutomatic = false;
bool cycleLongDrain = false;
int cycleScheduleIndex = -1;

uint32_t fillDuration = 25;
uint32_t soakDuration = 8 * 60;
uint32_t drainDuration = 60;
uint32_t longDrainDuration = 180;
int longDrainIntervalDays = 3;
int minWaterIntervalMinutes = 0;

uint32_t hardPumpTimeout = 600;
const uint32_t RECOVERY_DRAIN_DURATION = 120;

bool recoveryNeeded = false;
bool recoveryDrainActive = false;
bool recoveryResumePump = false;
WaterState interruptedState = WATER_IDLE;
uint32_t interruptedStartedUnix = 0;
uint32_t interruptedPumpStartedUnix = 0;
uint32_t interruptedPumpEndUnix = 0;
uint32_t interruptedPumpDuration = 0;
uint8_t recoveryCount = 0;
bool recoveryFault = false;

bool pumpPersistenceActive = false;
uint32_t pumpStartedUnix = 0;
uint32_t pumpPlannedEndUnix = 0;
uint32_t pumpDuration = 0;

bool hasWatering = false;
DateTime lastWateringDateTime(2000,1,1,0,0,0);
String lastWateringTime = "--:--";
String lastWateringDate = "--.--.----";

bool hasLongDrain = false;
DateTime lastLongDrainDate(2000,1,1,0,0,0);
int longDrainSkippedDateKey=0;
unsigned long lastLCDUpdate=0;

struct WaterTime { int hour; int minute; };
const int MAX_SCHEDULES = 5;
WaterTime scheduleTimes[MAX_SCHEDULES] = {{8,0},{13,0},{19,0},{-1,-1},{-1,-1}};
int scheduleCount = 3;
int intervalDays = 1;
int lastTriggeredDateKey[MAX_SCHEDULES] = {-1,-1,-1,-1,-1};
unsigned long lastScheduleCheck = 0;

// ============================================================
// КЛИМАТ
// ============================================================

float temperature = NAN;
float humidity = NAN;
unsigned long lastSensorRead = 0;
unsigned long lastValidSensorRead = 0;
int badSensorReads = 0;
int suspiciousTempReads = 0;
float candidateTemperature = NAN;
float candidateHumidity = NAN;
bool coolerAuto = true;
bool coolerRunning = false;
float coolerOnTemp = 23.0f;
float coolerOffTemp = 21.5f;
float coolerOnHumidity = 70.0f;
float coolerOffHumidity = 65.0f;
bool highHumidityVent = true;

// ============================================================
// ДАННЫЕ МИКРОЗЕЛЕНИ
// ============================================================

const int MAX_CULTURES = 40;
const int MAX_TRAYS = 100;
const int MAX_HISTORY = 2016;

struct Culture { int id; String name; int days; };
struct Tray { int id; int cultureId; DateTime sowDate; };
struct SensorSample { uint32_t timestamp; int16_t temperature10; int16_t humidity10; };

Culture cultures[MAX_CULTURES];
int cultureCount = 0;
int nextCultureId = 1;
Tray trays[MAX_TRAYS];
int trayCount = 0;
int nextTrayId = 1;
SensorSample historySamples[MAX_HISTORY];
int historyCount = 0;
int historyWriteIndex = 0;
unsigned long lastHistorySave = 0;

// ============================================================
// ВСПОМОГАТЕЛЬНОЕ
// ============================================================

int dateKey(const DateTime& dt) { return dt.year()*10000 + dt.month()*100 + dt.day(); }
String twoDigits(int v) { return v < 10 ? "0" + String(v) : String(v); }
String formatTime(const DateTime& dt) { return twoDigits(dt.hour()) + ":" + twoDigits(dt.minute()); }
String formatDate(const DateTime& dt) { return twoDigits(dt.day()) + "." + twoDigits(dt.month()) + "." + String(dt.year()); }
long secondsSinceMidnight(const DateTime& dt) { return dt.hour()*3600L + dt.minute()*60L + dt.second(); }
String escapeJson(const String& x) { String s=x; s.replace("\\","\\\\"); s.replace("\"","\\\""); return s; }
String htmlEscape(const String& x) { String s=x; s.replace("&","&amp;"); s.replace("<","&lt;"); s.replace(">","&gt;"); s.replace("\"","&quot;"); s.replace("'","&#39;"); return s; }

const char* waterStateName() {
  switch(waterState) {
    case WATER_FILLING: return "Заполнение";
    case WATER_SOAKING: return "Выдержка";
    case WATER_DRAINING: return "Слив";
    case WATER_LONG_DRAINING: return "Слив";
    default: return "Готов";
  }
}

bool cycleActive() { return waterState != WATER_IDLE; }

int64_t minutesSince(const DateTime& a, const DateTime& b) {
  return ((int64_t)a.unixtime() - (int64_t)b.unixtime()) / 60LL;
}

int daysSinceDate(const DateTime& now, const DateTime& then) {
  DateTime a(now.year(),now.month(),now.day(),0,0,0);
  DateTime b(then.year(),then.month(),then.day(),0,0,0);
  int64_t sec=(int64_t)a.unixtime()-(int64_t)b.unixtime();
  return (int)(sec/86400LL);
}

// ============================================================
// СОХРАНЕНИЕ НАСТРОЕК
// ============================================================

void saveConfig() {
  preferences.begin("watercfg", false);
  preferences.putUInt("fill",fillDuration);
  preferences.putUInt("soak",soakDuration);
  preferences.putUInt("drain",drainDuration);
  preferences.putUInt("longDrain",longDrainDuration);
  preferences.putInt("longInt",longDrainIntervalDays);
  preferences.putInt("minInt",0);
  preferences.putUInt("hardPump",hardPumpTimeout);
  preferences.putBool("coolAuto",coolerAuto);
  preferences.putFloat("coolOn",coolerOnTemp);
  preferences.putFloat("coolOff",coolerOffTemp);
  preferences.putFloat("humOn",coolerOnHumidity);
  preferences.putFloat("humOff",coolerOffHumidity);
  preferences.putBool("humVent",highHumidityVent);
  preferences.end();
}

void loadConfig() {
  preferences.begin("watercfg", true);
  fillDuration=preferences.getUInt("fill",25);
  soakDuration=preferences.getUInt("soak",480);
  drainDuration=preferences.getUInt("drain",60);
  longDrainDuration=preferences.getUInt("longDrain",180);
  longDrainIntervalDays=preferences.getInt("longInt",3);
  minWaterIntervalMinutes=0;
  hardPumpTimeout=preferences.getUInt("hardPump",600);
  coolerAuto=preferences.getBool("coolAuto",true);
  coolerOnTemp=preferences.getFloat("coolOn",23.0f);
  coolerOffTemp=preferences.getFloat("coolOff",21.5f);
  coolerOnHumidity=preferences.getFloat("humOn",70.0f);
  coolerOffHumidity=preferences.getFloat("humOff",65.0f);
  highHumidityVent=preferences.getBool("humVent",true);
  preferences.end();
  if(longDrainIntervalDays<0)longDrainIntervalDays=0;
  if(hardPumpTimeout==0)hardPumpTimeout=600;
  if(!isfinite(coolerOnTemp))coolerOnTemp=23.0f;
  if(!isfinite(coolerOffTemp))coolerOffTemp=21.5f;
  if(!isfinite(coolerOnHumidity))coolerOnHumidity=70.0f;
  if(!isfinite(coolerOffHumidity))coolerOffHumidity=65.0f;
  if(coolerOffTemp>=coolerOnTemp)coolerOffTemp=coolerOnTemp-0.5f;
  if(coolerOffHumidity>=coolerOnHumidity)coolerOffHumidity=coolerOnHumidity-1.0f;
}

void saveSchedule() {
  preferences.begin("schedule",false);
  preferences.putInt("count",scheduleCount); preferences.putInt("interval",intervalDays);
  for(int i=0;i<MAX_SCHEDULES;i++){
    preferences.putInt(("h"+String(i)).c_str(),scheduleTimes[i].hour);
    preferences.putInt(("m"+String(i)).c_str(),scheduleTimes[i].minute);
    preferences.putInt(("tr"+String(i)).c_str(),lastTriggeredDateKey[i]);
  }
  preferences.end();
}

void loadSchedule() {
  preferences.begin("schedule",true);
  scheduleCount=preferences.getInt("count",3);intervalDays=preferences.getInt("interval",1);
  if(scheduleCount<1)scheduleCount=1;if(scheduleCount>5)scheduleCount=5;
  if(intervalDays<0)intervalDays=0;if(intervalDays==1)intervalDays=0;
  for(int i=0;i<MAX_SCHEDULES;i++){
    scheduleTimes[i].hour=preferences.getInt(("h"+String(i)).c_str(),scheduleTimes[i].hour);
    scheduleTimes[i].minute=preferences.getInt(("m"+String(i)).c_str(),scheduleTimes[i].minute);
    lastTriggeredDateKey[i]=preferences.getInt(("tr"+String(i)).c_str(),-1);
  }
  preferences.end();
}

void saveWaterState() {
  preferences.begin("waterstate",false);
  preferences.putBool("hasWater",hasWatering);
  if(hasWatering) preferences.putUInt("lastWater",lastWateringDateTime.unixtime());
  preferences.putString("lastTime",lastWateringTime);
  preferences.putString("lastDate",lastWateringDate);
  preferences.putBool("hasLong",hasLongDrain);
  if(hasLongDrain) preferences.putUInt("lastLong",lastLongDrainDate.unixtime());
  preferences.putInt("longSkip",longDrainSkippedDateKey);
  preferences.putBool("active", cycleActive());
  preferences.putInt("state", (int)waterState);
  preferences.putUInt("stateUnix", rtc.now().unixtime());
  preferences.end();
}

void loadWaterState() {
  preferences.begin("waterstate",true);
  hasWatering=preferences.getBool("hasWater",false);
  uint32_t lw=preferences.getUInt("lastWater",0);
  if(hasWatering&&lw>1000000000UL)lastWateringDateTime=DateTime(lw);
  lastWateringTime=preferences.getString("lastTime","--:--");
  lastWateringDate=preferences.getString("lastDate","--.--.----");
  hasLongDrain=preferences.getBool("hasLong",false);
  uint32_t ld=preferences.getUInt("lastLong",0);
  if(hasLongDrain&&ld>1000000000UL)lastLongDrainDate=DateTime(ld);
  longDrainSkippedDateKey=preferences.getInt("longSkip",0);

  bool active=preferences.getBool("active",false);
  int st=preferences.getInt("state",0);
  interruptedState=(st>=WATER_FILLING&&st<=WATER_LONG_DRAINING)?(WaterState)st:WATER_IDLE;
  interruptedStartedUnix=preferences.getUInt("stateUnix",0);

  pumpPersistenceActive=preferences.getBool("pumpActive",false);
  interruptedPumpStartedUnix=preferences.getUInt("pumpStart",0);
  interruptedPumpEndUnix=preferences.getUInt("pumpEnd",0);
  interruptedPumpDuration=preferences.getUInt("pumpDuration",0);
  recoveryCount=preferences.getUChar("recoveryCount",0);
  recoveryFault=preferences.getBool("recoveryFault",false);

  recoveryResumePump=false;
  recoveryNeeded=false;

  DateTime now=rtc.now();
  uint32_t nowUnix=now.unixtime();
  bool interruptedPumpState=(interruptedState==WATER_FILLING||interruptedState==WATER_DRAINING||interruptedState==WATER_LONG_DRAINING);

  if(active && interruptedState!=WATER_IDLE){
    if(pumpPersistenceActive && interruptedPumpEndUnix>nowUnix &&
       (interruptedState==WATER_DRAINING || interruptedState==WATER_LONG_DRAINING)){
      recoveryNeeded=true;
      recoveryResumePump=true;
    } else if(interruptedPumpState || interruptedState==WATER_SOAKING){
      recoveryNeeded=true;
      recoveryResumePump=false;
    }
  }
  preferences.end();
}

// ============================================================
// КОНТУР ПОЛИВА
// ============================================================

void allWaterRelaysOff(){
  digitalWrite(FILL_PUMP_PIN,RELAY_OFF);
  digitalWrite(DRAIN_PUMP_PIN,RELAY_OFF);
}

void setCooler(bool on){
  bool changed=coolerRunning!=on;
  coolerRunning=on;
  digitalWrite(COOLER_PIN,on?RELAY_ON:RELAY_OFF);
  if(changed && fsReady)logEvent("Климат",on?"Охлаждение включено":"Охлаждение выключено");
}

bool longDrainDue(const DateTime& now) {
  if(longDrainSkippedDateKey==dateKey(now))return false;
  if(longDrainIntervalDays<=0)return true;
  if(!hasLongDrain)return true;
  return daysSinceDate(now,lastLongDrainDate) >= longDrainIntervalDays;
}

void skipLongDrainToday() {
  longDrainSkippedDateKey=dateKey(rtc.now());
  saveWaterState();
}

void persistActiveState() {
  preferences.begin("waterstate",false);
  preferences.putBool("active",cycleActive());
  preferences.putInt("state",(int)waterState);
  preferences.putUInt("stateUnix",rtc.now().unixtime());
  preferences.putBool("pumpActive",pumpPersistenceActive);
  preferences.putUInt("pumpStart",pumpStartedUnix);
  preferences.putUInt("pumpEnd",pumpPlannedEndUnix);
  preferences.putUInt("pumpDuration",pumpDuration);
  preferences.putUChar("recoveryCount",recoveryCount);
  preferences.putBool("recoveryFault",recoveryFault);
  preferences.end();
}

void persistPumpPhase(uint32_t duration) {
  DateTime now=rtc.now();
  pumpPersistenceActive=true;
  pumpStartedUnix=now.unixtime();
  pumpDuration=duration;
  pumpPlannedEndUnix=pumpStartedUnix+duration;
  persistActiveState();
}

void markWateringStart(bool automatic,int scheduleIndex) {
  DateTime now=rtc.now();
  hasWatering=true;
  lastWateringDateTime=now;
  lastWateringTime=formatTime(now);
  lastWateringDate=formatDate(now);
  if(automatic&&scheduleIndex>=0) lastTriggeredDateKey[scheduleIndex]=dateKey(now);
  saveWaterState();
  saveSchedule();
}

void startWaterCycle(bool automatic=false,int scheduleIndex=-1,bool force=false) {
  if(cycleActive() || recoveryFault)return;
  cycleAutomatic=automatic;
  cycleScheduleIndex=scheduleIndex;
  cycleLongDrain=false;

  waterState=WATER_FILLING;
  waterStateStarted=millis();
  markWateringStart(automatic,scheduleIndex);
  persistPumpPhase(fillDuration);
  allWaterRelaysOff();
  digitalWrite(FILL_PUMP_PIN,RELAY_ON);
  Serial.println("Начат цикл полива: заполнение");
  logEvent("Полив","Запущен цикл полива");
}

void startLongDrain(bool automatic=false) {
  if(cycleActive() || recoveryFault)return;
  cycleAutomatic=automatic;
  cycleScheduleIndex=-1;
  cycleLongDrain=true;

  waterState=WATER_LONG_DRAINING;
  waterStateStarted=millis();
  persistPumpPhase(longDrainDuration);
  allWaterRelaysOff();
  digitalWrite(DRAIN_PUMP_PIN,RELAY_ON);
  Serial.println(automatic?"Начат автоматический длинный слив":"Начат ручной длинный слив");
  logEvent("Полив",automatic?"Начат автоматический длинный слив":"Начат ручной длинный слив");
}

void finishWaterCycle() {
  allWaterRelaysOff();
  waterState=WATER_IDLE;
  cycleAutomatic=false;
  cycleLongDrain=false;
  cycleScheduleIndex=-1;
  recoveryDrainActive=false;
  recoveryNeeded=false;
  pumpPersistenceActive=false;
  pumpStartedUnix=0;
  pumpPlannedEndUnix=0;
  pumpDuration=0;
  persistActiveState();
  Serial.println("Цикл полива завершён");
  logEvent("Полив","Цикл полива завершён");
}

void stopWaterCycle(bool emergencyStop=false) {
  if(waterState==WATER_LONG_DRAINING && !recoveryDrainActive) skipLongDrainToday();
  allWaterRelaysOff();
  waterState=WATER_IDLE;
  cycleAutomatic=false;
  cycleLongDrain=false;
  cycleScheduleIndex=-1;
  recoveryDrainActive=false;
  recoveryNeeded=false;
  pumpPersistenceActive=false;
  pumpStartedUnix=0;
  pumpPlannedEndUnix=0;
  pumpDuration=0;
  persistActiveState();
  delay(60);
  lcd.init();lcd.backlight();lcd.clear();lastLCDUpdate=0;
  Serial.println(emergencyStop?"Цикл аварийно остановлен":"Цикл завершён");
  logEvent("Полив",emergencyStop?"Цикл остановлен вручную":"Цикл завершён");
}

void startRecovery() {
  allWaterRelaysOff();
  setCooler(false);

  DateTime now=rtc.now();
  uint32_t nowUnix=now.unixtime();

  if(recoveryCount>=3){
    recoveryFault=true;
    waterState=WATER_IDLE;
    recoveryNeeded=false;
    recoveryResumePump=false;
    pumpPersistenceActive=false;
    pumpStartedUnix=0;
    pumpPlannedEndUnix=0;
    pumpDuration=0;
    allWaterRelaysOff();
    persistActiveState();
    Serial.println("FAULT: превышено число попыток восстановления, насосы заблокированы");
    logEvent("Авария","Насосы заблокированы после неудачных восстановлений");
    return;
  }

  if(recoveryResumePump && interruptedPumpEndUnix>nowUnix &&
     (interruptedState==WATER_DRAINING || interruptedState==WATER_LONG_DRAINING)){
    uint32_t remaining=interruptedPumpEndUnix-nowUnix;
    const uint32_t RECOVERY_COMPENSATION_SEC=3;
    remaining += RECOVERY_COMPENSATION_SEC;
    uint32_t maxRecovery=interruptedPumpDuration+RECOVERY_COMPENSATION_SEC;
    if(remaining>maxRecovery)remaining=maxRecovery;

    waterState=interruptedState;
    waterStateStarted=millis();
    cycleAutomatic=false;
    cycleScheduleIndex=-1;
    cycleLongDrain=(waterState==WATER_LONG_DRAINING);
    recoveryDrainActive=false;
    recoveryNeeded=false;
    recoveryCount++;

    persistPumpPhase(remaining);
    digitalWrite(DRAIN_PUMP_PIN,RELAY_ON);
    Serial.print("RECOVERY: продолжение прерванного слива, осталось ");
    Serial.print(remaining);
    Serial.println(" сек");
    return;
  }

  if(RECOVERY_DRAIN_DURATION>0){
    waterState=WATER_LONG_DRAINING;
    waterStateStarted=millis();
    cycleAutomatic=false;
    cycleScheduleIndex=-1;
    cycleLongDrain=true;
    recoveryDrainActive=true;
    recoveryNeeded=false;
    recoveryResumePump=false;
    recoveryCount++;

    persistPumpPhase(RECOVERY_DRAIN_DURATION);
    digitalWrite(DRAIN_PUMP_PIN,RELAY_ON);
    Serial.println("RECOVERY: ограниченный аварийный восстановительный слив");
    logEvent("Восстановление","Запущен ограниченный восстановительный слив");
  }else{
    waterState=WATER_IDLE;
    recoveryDrainActive=false;
    recoveryNeeded=false;
    recoveryResumePump=false;
    pumpPersistenceActive=false;
    pumpStartedUnix=0;
    pumpPlannedEndUnix=0;
    pumpDuration=0;
    persistActiveState();
    Serial.println("RECOVERY: насосы выключены, слив отключён");
  }
}

void updateWaterCycle() {
  uint32_t elapsed=(uint32_t)((millis()-waterStateStarted)/1000UL);

  bool pumpPhase=(waterState==WATER_FILLING||waterState==WATER_DRAINING||waterState==WATER_LONG_DRAINING);
  if(pumpPhase && hardPumpTimeout>0 && elapsed>=hardPumpTimeout){
    Serial.println("FAULT: сработал HARD PUMP TIMEOUT");
    logEvent("Авария","Сработал аварийный предел насоса");
    allWaterRelaysOff();
    waterState=WATER_IDLE;
    cycleAutomatic=false;
    cycleLongDrain=false;
    cycleScheduleIndex=-1;
    recoveryNeeded=false;
    pumpPersistenceActive=false;
    pumpStartedUnix=0;
    pumpPlannedEndUnix=0;
    pumpDuration=0;
    persistActiveState();
    return;
  }

  if(waterState==WATER_FILLING && elapsed>=fillDuration){
    digitalWrite(FILL_PUMP_PIN,RELAY_OFF);
    pumpPersistenceActive=false;
    pumpStartedUnix=0;
    pumpPlannedEndUnix=0;
    pumpDuration=0;
    waterState=WATER_SOAKING;
    waterStateStarted=millis();
    persistActiveState();
    Serial.println("Заполнение завершено: выдержка");
    logEvent("Полив","Заполнение завершено, выдержка");
  } else if(waterState==WATER_SOAKING && elapsed>=soakDuration){
    waterState=WATER_DRAINING;
    waterStateStarted=millis();
    persistPumpPhase(drainDuration);
    digitalWrite(DRAIN_PUMP_PIN,RELAY_ON);
    Serial.println("Выдержка завершена: слив");
    logEvent("Полив","Выдержка завершена, начался слив");
  } else if(waterState==WATER_DRAINING && elapsed>=drainDuration){
    digitalWrite(DRAIN_PUMP_PIN,RELAY_OFF);
    pumpPersistenceActive=false;
    pumpStartedUnix=0;
    pumpPlannedEndUnix=0;
    pumpDuration=0;
    finishWaterCycle();
  } else if(waterState==WATER_LONG_DRAINING && elapsed >= (recoveryDrainActive ? RECOVERY_DRAIN_DURATION : longDrainDuration)){
    digitalWrite(DRAIN_PUMP_PIN,RELAY_OFF);
    pumpPersistenceActive=false;
    pumpStartedUnix=0;
    pumpPlannedEndUnix=0;
    pumpDuration=0;
    if(recoveryDrainActive){
      recoveryDrainActive=false;
      cycleLongDrain=false;
      cycleAutomatic=false;
      cycleScheduleIndex=-1;
      waterState=WATER_IDLE;
      recoveryResumePump=false;
      recoveryCount=0;
      recoveryFault=false;
      persistActiveState();
      Serial.println("RECOVERY: восстановительный слив завершён");
      logEvent("Восстановление","Восстановительный слив завершён");
    } else {
      if(cycleLongDrain){
        hasLongDrain=true;
        lastLongDrainDate=rtc.now();
        longDrainSkippedDateKey=0;
        saveWaterState();
      }
      finishWaterCycle();
    }
  }
}

// ============================================================
// РАСПИСАНИЕ
// ============================================================

bool isScheduledDayAllowed(const DateTime& now){
  int latest=-1;
  for(int i=0;i<MAX_SCHEDULES;i++)if(lastTriggeredDateKey[i]>latest)latest=lastTriggeredDateKey[i];
  if(latest<0)return true;
  int y=latest/10000,m=(latest/100)%100,d=latest%100;
  DateTime last(y,m,d,0,0,0);
  int days=daysSinceDate(now,last);
  if(days<0)return false;
  if(days==0)return true;
  return intervalDays<=0 || days>=intervalDays;
}

void checkSchedule(){
  if(millis()-lastScheduleCheck<1000UL)return;lastScheduleCheck=millis();
  if(cycleActive())return;
  DateTime now=rtc.now();
  int today=dateKey(now);long cur=secondsSinceMidnight(now);
  if(!isScheduledDayAllowed(now))return;
  for(int i=0;i<scheduleCount;i++){
    if(scheduleTimes[i].hour<0)continue;
    long target=scheduleTimes[i].hour*3600L+scheduleTimes[i].minute*60L;
    if(abs(cur-target)<=15 && lastTriggeredDateKey[i]!=today){startWaterCycle(true,i,false);break;}
  }
}

void checkLongDrainSchedule(){
  static unsigned long lastCheck=0;
  if(millis()-lastCheck<5000UL)return;
  lastCheck=millis();
  if(cycleActive() || recoveryFault || longDrainIntervalDays<=0)return;
  DateTime now=rtc.now();
  if(longDrainDue(now)) startLongDrain(true);
}

String getNextWatering(const DateTime& now){
  if(scheduleCount<=0)return "—";
  int latest=-1;
  for(int i=0;i<MAX_SCHEDULES;i++)if(lastTriggeredDateKey[i]>latest)latest=lastTriggeredDateKey[i];
  for(int offset=0;offset<=366;offset++){
    DateTime day=now+TimeSpan(offset,0,0,0);
    int dayKey=dateKey(day);
    bool allowed=true;
    if(latest>=0 && intervalDays>0){
      int y=latest/10000,m=(latest/100)%100,d=latest%100;
      DateTime last(y,m,d,0,0,0);
      allowed=daysSinceDate(day,last)>=intervalDays;
    }
    if(!allowed)continue;
    long nowSec=secondsSinceMidnight(now);
    for(int i=0;i<scheduleCount;i++){
      if(scheduleTimes[i].hour<0)continue;
      long target=scheduleTimes[i].hour*3600L+scheduleTimes[i].minute*60L;
      if(offset==0 && target<=nowSec)continue;
      if(offset==0 && lastTriggeredDateKey[i]==dayKey)continue;
      DateTime result(day.year(),day.month(),day.day(),scheduleTimes[i].hour,scheduleTimes[i].minute,0);
      return formatDate(result)+" · "+formatTime(result);
    }
  }
  return "—";
}

// ============================================================
// КЛИМАТ
// ============================================================

void readSensors(){
  if(millis()-lastSensorRead<2500UL)return;
  lastSensorRead=millis();

  float h=dht.readHumidity();
  float t=dht.readTemperature();

  bool finiteValues=isfinite(t)&&isfinite(h);
  bool physicalRange=finiteValues && t>=-40.0f && t<=80.0f && h>=0.0f && h<=100.0f;
  if(!physicalRange){
    badSensorReads++;
    Serial.printf("DHT INVALID: T=%f H=%f\n",t,h);
    return;
  }

  bool haveValid=isfinite(temperature)&&isfinite(humidity);
  bool jump=haveValid && (fabs(t-temperature)>10.0f || fabs(h-humidity)>25.0f);
  if(jump){
    bool sameCandidate=isfinite(candidateTemperature)&&isfinite(candidateHumidity)
      && fabs(t-candidateTemperature)<1.0f && fabs(h-candidateHumidity)<3.0f;
    if(sameCandidate){
      suspiciousTempReads++;
    }else{
      candidateTemperature=t;
      candidateHumidity=h;
      suspiciousTempReads=1;
    }
    Serial.printf("DHT SUSPICIOUS #%d: T=%f H=%f\n",suspiciousTempReads,t,h);
    if(suspiciousTempReads<3)return;
  }

  temperature=t;
  humidity=h;
  lastValidSensorRead=millis();
  badSensorReads=0;
  suspiciousTempReads=0;
  candidateTemperature=NAN;
  candidateHumidity=NAN;
}

void updateCooler(){
  if(!coolerAuto){return;}
  bool tempHigh=!isnan(temperature)&&temperature>=coolerOnTemp;
  bool tempLow=!isnan(temperature)&&temperature<=coolerOffTemp;
  bool humHigh=highHumidityVent&&!isnan(humidity)&&humidity>=coolerOnHumidity;
  bool humLow=!isnan(humidity)&&humidity<=coolerOffHumidity;
  if(!coolerRunning){
    if(tempHigh||humHigh)setCooler(true);
  }else{
    bool tempReady=!isnan(temperature)&&tempLow;
    bool humReady=!highHumidityVent || (!isnan(humidity)&&humLow);
    if(tempReady&&humReady)setCooler(false);
  }
}

// ============================================================
// КУЛЬТУРЫ / ЛОТКИ / ИСТОРИЯ
// ============================================================

int findCultureIndex(int id){for(int i=0;i<cultureCount;i++)if(cultures[i].id==id)return i;return -1;}
int findTrayIndex(int id){for(int i=0;i<trayCount;i++)if(trays[i].id==id)return i;return -1;}
String cultureNameById(int id){int i=findCultureIndex(id);return i>=0?cultures[i].name:"Неизвестная культура";}
int cultureDaysById(int id){int i=findCultureIndex(id);return i>=0?cultures[i].days:1;}

String stageForTray(const Tray& tr,const DateTime& now,int& day,int& total,int& pct){
  total=cultureDaysById(tr.cultureId);if(total<1)total=1;
  int64_t diff=(int64_t)now.unixtime()-(int64_t)tr.sowDate.unixtime();
  day=(int)(diff/86400LL)+1;if(day<1)day=1;
  pct=day>=total?100:(int)((long)day*100L/total);
  return day>=total?"Готов к сбору":"Растёт";
}

void ensureFiles(){
  if(!LittleFS.exists("/cultures.txt")){File f=LittleFS.open("/cultures.txt","w");f.close();}
  if(!LittleFS.exists("/trays.txt")){File f=LittleFS.open("/trays.txt","w");f.close();}
  if(!LittleFS.exists("/events.txt")){File f=LittleFS.open("/events.txt","w");f.close();}
}
void saveCultures(){File f=LittleFS.open("/cultures.txt","w");if(!f)return;for(int i=0;i<cultureCount;i++)f.printf("%d|%d|%s\n",cultures[i].id,cultures[i].days,cultures[i].name.c_str());f.close();}
void loadCultures(){cultureCount=0;nextCultureId=1;File f=LittleFS.open("/cultures.txt","r");if(!f)return;while(f.available()&&cultureCount<MAX_CULTURES){String l=f.readStringUntil('\n');l.trim();int p1=l.indexOf('|'),p2=l.indexOf('|',p1+1);if(p1<1||p2<0)continue;int id=l.substring(0,p1).toInt(),days=l.substring(p1+1,p2).toInt();String n=l.substring(p2+1);if(id<=0||days<=0||!n.length())continue;cultures[cultureCount++]={id,n,days};if(id>=nextCultureId)nextCultureId=id+1;}f.close();}
void saveTrays(){File f=LittleFS.open("/trays.txt","w");if(!f)return;for(int i=0;i<trayCount;i++)f.printf("%d|%d|%lu\n",trays[i].id,trays[i].cultureId,(unsigned long)trays[i].sowDate.unixtime());f.close();}
void loadTrays(){trayCount=0;nextTrayId=1;File f=LittleFS.open("/trays.txt","r");if(!f)return;while(f.available()&&trayCount<MAX_TRAYS){String l=f.readStringUntil('\n');l.trim();int p1=l.indexOf('|'),p2=l.indexOf('|',p1+1);if(p1<1||p2<0)continue;int id=l.substring(0,p1).toInt(),cid=l.substring(p1+1,p2).toInt();uint32_t ts=(uint32_t)strtoul(l.substring(p2+1).c_str(),nullptr,10);if(id<=0||cid<=0||ts<1000000000UL)continue;trays[trayCount++]={id,cid,DateTime(ts)};if(id>=nextTrayId)nextTrayId=id+1;}f.close();}

void addHistorySample(){if(isnan(temperature)||isnan(humidity))return;SensorSample s={(uint32_t)rtc.now().unixtime(),(int16_t)round(temperature*10),(int16_t)round(humidity*10)};historySamples[historyWriteIndex]=s;historyWriteIndex=(historyWriteIndex+1)%MAX_HISTORY;if(historyCount<MAX_HISTORY)historyCount++;}
void loadHistory(){historyCount=0;historyWriteIndex=0;File f=LittleFS.open("/history.bin","r");if(!f)return;size_t n=f.size()/sizeof(SensorSample);if(n>MAX_HISTORY){f.seek((n-MAX_HISTORY)*sizeof(SensorSample));n=MAX_HISTORY;}for(size_t i=0;i<n;i++){SensorSample s;if(f.read((uint8_t*)&s,sizeof(s))!=sizeof(s))break;historySamples[historyCount++]=s;}historyWriteIndex=historyCount%MAX_HISTORY;f.close();}
void saveHistory(){File f=LittleFS.open("/history.bin","w");if(!f)return;int start=historyCount==MAX_HISTORY?historyWriteIndex:0;for(int i=0;i<historyCount;i++){int idx=(start+i)%MAX_HISTORY;f.write((const uint8_t*)&historySamples[idx],sizeof(SensorSample));}f.close();}

// ============================================================
// ЖУРНАЛ СОБЫТИЙ
// ============================================================

const int MAX_EVENTS = 80;
struct EventRecord { uint32_t timestamp; String type; String message; };
EventRecord events[MAX_EVENTS];
int eventCount=0;
int eventWriteIndex=0;

void saveEvents(){
  File f=LittleFS.open("/events.txt","w");
  if(!f)return;
  int start=eventCount==MAX_EVENTS?eventWriteIndex:0;
  for(int i=0;i<eventCount;i++){
    int idx=(start+i)%MAX_EVENTS;
    String msg=events[idx].message;msg.replace("|","/");
    String typ=events[idx].type;typ.replace("|","/");
    f.printf("%lu|%s|%s\n",(unsigned long)events[idx].timestamp,typ.c_str(),msg.c_str());
  }
  f.close();
}

void loadEvents(){
  eventCount=0;eventWriteIndex=0;
  File f=LittleFS.open("/events.txt","r");
  if(!f)return;
  while(f.available()&&eventCount<MAX_EVENTS){
    String l=f.readStringUntil('\n');l.trim();
    int p1=l.indexOf('|'),p2=l.indexOf('|',p1+1);
    if(p1<1||p2<0)continue;
    uint32_t ts=(uint32_t)strtoul(l.substring(0,p1).c_str(),nullptr,10);
    String typ=l.substring(p1+1,p2),msg=l.substring(p2+1);
    if(ts<1000000000UL||!typ.length()||!msg.length())continue;
    events[eventCount++]={ts,typ,msg};
  }
  eventWriteIndex=eventCount%MAX_EVENTS;
  f.close();
}

void logEvent(const String& type,const String& message){
  if(!LittleFS.exists("/events.txt")){
    File f=LittleFS.open("/events.txt","w");if(f)f.close();
  }
  uint32_t ts=rtc.now().unixtime();
  events[eventWriteIndex]={ts,type,message};
  eventWriteIndex=(eventWriteIndex+1)%MAX_EVENTS;
  if(eventCount<MAX_EVENTS)eventCount++;
  saveEvents();
  Serial.printf("EVENT [%s] %s\n",type.c_str(),message.c_str());
}

// ============================================================
// LCD
// ============================================================

void updateLCD(){
  if(millis()-lastLCDUpdate<2500)return;lastLCDUpdate=millis();
  char a[17],b[17];
  if(isnan(temperature)||isnan(humidity))snprintf(a,sizeof(a),"T:--.-C H:--%%");
  else snprintf(a,sizeof(a),"T:%4.1fC H:%2.0f%%",temperature,humidity);
  snprintf(b,sizeof(b),"LAST:%s",lastWateringTime.c_str());
  for(int i=strlen(a);i<16;i++)a[i]=' ';a[16]='\0';
  for(int i=strlen(b);i<16;i++)b[i]=' ';b[16]='\0';
  lcd.setCursor(0,0);lcd.print(a);
  lcd.setCursor(0,1);lcd.print(b);
}

// ============================================================
// HTML + CSS
// ============================================================

String styles(){
  String s;
  s.reserve(31000);
  s += R"CSS(
<style>
@import url('https://fonts.googleapis.com/css2?family=Instrument+Serif:ital@0;1&family=Space+Grotesk:wght@300;400;500;600;700&family=JetBrains+Mono:wght@300;400;500&display=swap');

*,*::before,*::after{box-sizing:border-box;margin:0;padding:0;-webkit-tap-highlight-color:transparent}

:root{
  --ink:#0a0d0a;
  --ink-2:#101410;
  --ink-3:#171c17;
  --paper:#eee9dc;
  --paper-2:#c7c1af;
  --muted:#818778;
  --dim:#4c5147;
  --rule:rgba(238,233,220,.075);
  --rule-2:rgba(238,233,220,.16);
  --lime:#d4ff4d;
  --lime-2:#a9cc3d;
  --lime-dim:rgba(212,255,77,.1);
  --amber:#f0b04a;
  --red:#e0654a;
  --serif:"Instrument Serif",Georgia,serif;
  --sans:"Space Grotesk",system-ui,-apple-system,sans-serif;
  --mono:"JetBrains Mono",ui-monospace,monospace;
  --safe-b:env(safe-area-inset-bottom,0px);
  --nav-h:74px;
}

html,body{background:var(--ink);color:var(--paper);font-family:var(--sans);-webkit-font-smoothing:antialiased;text-rendering:optimizeLegibility;min-height:100dvh}
body{font-size:15px;line-height:1.5;overscroll-behavior-y:none;overflow-x:hidden}
button,input,select{font:inherit;color:inherit;background:none;border:0;outline:0}
button{cursor:pointer}
button:disabled{opacity:.32;cursor:not-allowed}
::selection{background:var(--lime);color:var(--ink)}
img,svg{display:block;max-width:100%}
input[type=number]::-webkit-outer-spin-button,input[type=number]::-webkit-inner-spin-button{-webkit-appearance:none;margin:0}
input[type=number]{-moz-appearance:textfield}
html{-webkit-text-size-adjust:100%}

body::before{
  content:"";position:fixed;inset:0;pointer-events:none;z-index:1;
  background-image:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='120' height='120'%3E%3Cfilter id='n'%3E%3CfeTurbulence baseFrequency='.85' numOctaves='2' seed='3'/%3E%3CfeColorMatrix values='0 0 0 0 .93 0 0 0 0 .91 0 0 0 0 .86 0 0 0 .035 0'/%3E%3C/filter%3E%3Crect width='100%25' height='100%25' filter='url(%23n)'/%3E%3C/svg%3E");
  mix-blend-mode:overlay;opacity:.9
}

.app{min-height:100dvh;display:flex;flex-direction:column;padding-bottom:calc(var(--nav-h) + var(--safe-b) + 20px);position:relative;z-index:2}
.shell{width:min(520px,100%);margin:0 auto;padding:0 22px;flex:1}

.topbar{
  position:sticky;top:0;z-index:40;
  display:flex;align-items:center;justify-content:space-between;gap:16px;
  height:54px;margin:0 -22px 6px;padding:0 22px;
  background:linear-gradient(to bottom,rgba(10,13,10,.96),rgba(10,13,10,.82));
  backdrop-filter:blur(16px);-webkit-backdrop-filter:blur(16px);
  border-bottom:1px solid var(--rule);
}
.brand{font:400 15px/1 var(--serif);color:var(--paper);text-align:left;padding:0}
.brand em{font-style:italic;color:var(--lime)}
.connection{display:flex;align-items:center;gap:8px;font:400 10.5px var(--mono);color:var(--muted);letter-spacing:.08em;text-transform:uppercase}
.connection .sep{color:var(--dim);margin:0 1px}
.dot{width:5px;height:5px;border-radius:50%;background:var(--lime);box-shadow:0 0 6px rgba(212,255,77,.8);animation:pulse 2.6s ease-in-out infinite}
.dot.bad{background:var(--red);box-shadow:0 0 6px rgba(224,101,74,.8)}
@keyframes pulse{0%,100%{opacity:1}50%{opacity:.28}}

.page{display:none;animation:fadeIn .34s cubic-bezier(.22,.61,.36,1) both}
.page.active{display:block}
@keyframes fadeIn{from{opacity:0;transform:translateY(6px)}to{opacity:1;transform:none}}

.meta-row{
  display:flex;align-items:baseline;justify-content:space-between;gap:12px;
  padding:22px 0 0;
  font:400 10.5px var(--mono);letter-spacing:.16em;text-transform:uppercase;color:var(--muted)
}
.meta-row .right{color:var(--dim)}

.hero{padding:12px 0 30px}
.hero-title{
  font:400 clamp(46px,13vw,68px)/0.98 var(--serif);
  letter-spacing:-.02em;color:var(--paper);margin-top:14px
}
.hero-title em{font-style:italic;color:var(--lime)}
.hero-note{margin-top:14px;font-size:13px;color:var(--muted);font-weight:400;letter-spacing:.005em;min-height:19px}

.metrics{
  display:grid;grid-template-columns:1.35fr 1fr;gap:0;
  border-top:1px solid var(--rule-2);border-bottom:1px solid var(--rule-2);
  margin-bottom:0
}
.metric{padding:24px 0 20px;display:flex;flex-direction:column;gap:12px;position:relative}
.metric+.metric{border-left:1px solid var(--rule-2);padding-left:22px}
.metric-label{font:400 10.5px var(--mono);letter-spacing:.16em;text-transform:uppercase;color:var(--muted)}
.metric-value{
  font:400 clamp(56px,16vw,80px)/1 var(--serif);letter-spacing:-.035em;
  color:var(--paper);display:flex;align-items:baseline;gap:4px;min-height:.9em
}
.metric+.metric .metric-value{font-size:clamp(38px,11vw,54px)}
.metric-unit{font:400 .34em var(--serif);font-style:italic;color:var(--muted);letter-spacing:0;margin-left:2px}
.metric-sub{margin-top:2px;font:400 10.5px var(--mono);letter-spacing:.06em;color:var(--dim);text-transform:uppercase}

.statline{
  display:grid;grid-template-columns:1fr 1fr;gap:0;
  border-bottom:1px solid var(--rule-2);margin-bottom:34px
}
.stat{padding:16px 0;display:flex;align-items:baseline;gap:12px}
.stat+.stat{border-left:1px solid var(--rule-2);padding-left:22px}
.stat span{font:400 10.5px var(--mono);letter-spacing:.14em;text-transform:uppercase;color:var(--muted)}
.stat b{font:400 26px/1 var(--serif);color:var(--paper);letter-spacing:-.02em;font-weight:400}

.section{padding:30px 0 0}
.section-head{
  display:flex;align-items:baseline;justify-content:space-between;gap:12px;
  padding-bottom:14px;border-bottom:1px solid var(--rule);margin-bottom:2px
}
.section-num{font:400 10.5px var(--mono);color:var(--lime);letter-spacing:.1em;margin-right:12px;vertical-align:top;position:relative;top:6px}
.section-title{font:400 24px/1 var(--serif);letter-spacing:-.015em;color:var(--paper);display:inline;font-weight:400}
.section-link{
  font:400 10.5px var(--mono);letter-spacing:.14em;text-transform:uppercase;color:var(--muted);
  padding:6px 0;display:inline-flex;align-items:center;gap:8px;transition:color .18s
}
.section-link::after{content:"→";font-family:var(--sans);font-size:13px;transition:transform .18s}
.section-link:active{color:var(--lime)}
.section-link:active::after{transform:translateX(3px)}

.card{background:transparent;border-top:1px solid var(--rule)}
.row{
  display:flex;align-items:center;gap:14px;width:100%;padding:16px 0;
  border-bottom:1px solid var(--rule);text-align:left;color:var(--paper)
}
.row:last-child{border-bottom:0}
.row-main{min-width:0;flex:1}
.row-title{font:500 15px var(--sans);letter-spacing:-.005em;color:var(--paper)}
.row-sub{margin-top:4px;font:400 12px var(--mono);color:var(--muted);letter-spacing:.01em;line-height:1.45}
.row-value{font:400 11.5px var(--mono);color:var(--muted);white-space:nowrap;letter-spacing:.04em}
.row-label{font:400 10.5px var(--mono);color:var(--dim);letter-spacing:.14em;text-transform:uppercase;display:block}

.pulse{padding:24px 0 26px;border-bottom:1px solid var(--rule)}
.pulse-top{display:flex;align-items:baseline;justify-content:space-between;gap:16px;margin-bottom:30px}
.pulse-phase{font:400 clamp(34px,10vw,46px)/1 var(--serif);letter-spacing:-.02em;color:var(--paper);font-weight:400}
.pulse-phase em{font-style:italic;color:var(--lime)}
.pulse-count{font:400 10.5px var(--mono);letter-spacing:.14em;text-transform:uppercase;color:var(--muted);text-align:right;max-width:180px;line-height:1.5}
.pulse-timeline{position:relative;height:52px}
.pulse-timeline::before{
  content:"";position:absolute;left:0;right:0;top:4px;height:1px;background:var(--rule-2)
}
.phase-list{position:absolute;inset:0;display:grid;grid-template-columns:1fr 1fr 1fr;align-items:start}
.phase{
  display:flex;flex-direction:column;align-items:flex-start;gap:15px;
  font:400 10.5px var(--mono);letter-spacing:.14em;text-transform:uppercase;
  color:var(--dim);transition:color .3s
}
.phase .tick{
  display:block;width:9px;height:9px;border:1px solid var(--rule-2);border-radius:50%;
  background:var(--ink);transition:all .3s;position:relative;z-index:1
}
.phase:nth-child(2){align-items:center}
.phase:nth-child(2) .tick{margin:0 auto}
.phase:nth-child(3){align-items:flex-end;text-align:right}
.phase:nth-child(3) .tick{margin-left:auto}
.phase.current{color:var(--lime)}
.phase.current .tick{background:var(--lime);border-color:var(--lime);box-shadow:0 0 0 4px var(--lime-dim);animation:pulse 2s ease-in-out infinite}
.phase.done{color:var(--muted)}
.phase.done .tick{background:var(--lime);border-color:var(--lime)}

.status-grid{
  display:grid;grid-template-columns:1fr 1fr;gap:0;
  border-bottom:1px solid var(--rule)
}
.status-cell{padding:22px 0}
.status-cell+.status-cell{border-left:1px solid var(--rule);padding-left:22px}
.status-label{font:400 10.5px var(--mono);letter-spacing:.14em;text-transform:uppercase;color:var(--muted)}
.status-value{margin-top:10px;font:400 22px/1.1 var(--serif);color:var(--paper);letter-spacing:-.015em;font-weight:400}
.status-note{margin-top:8px;font:400 10.5px var(--mono);color:var(--dim);letter-spacing:.05em}

.buttons{display:flex;gap:10px;flex-wrap:wrap}
.btn{
  height:46px;padding:0 20px;
  font:500 13px var(--sans);letter-spacing:.01em;
  transition:transform .16s,background .16s,color .16s,border-color .16s;
  display:inline-flex;align-items:center;justify-content:center;gap:8px;
  border-radius:2px;position:relative
}
.btn:active{transform:translateY(1px)}
.btn-primary{background:var(--lime);color:var(--ink);font-weight:600}
.btn-primary:hover{background:#e2ff7a}
.btn-ghost{border:1px solid var(--rule-2);color:var(--paper);background:transparent}
.btn-ghost:hover{border-color:var(--paper);background:rgba(238,233,220,.03)}
.btn-danger{background:transparent;border:1px solid var(--red);color:var(--red)}
.btn-danger:hover{background:rgba(224,101,74,.08)}
.btn-quiet{padding:0 8px;height:34px;font-size:16px;color:var(--muted);font-weight:400;border-radius:2px}
.btn-quiet:hover{color:var(--paper)}
.btn-small{height:34px;padding:0 12px;font-size:11px;letter-spacing:.06em}

.subtabs{display:flex;gap:0;border-bottom:1px solid var(--rule);margin-bottom:4px}
.subtab{
  padding:14px 18px 14px 0;position:relative;
  font:400 11px var(--mono);letter-spacing:.14em;text-transform:uppercase;color:var(--muted);
  transition:color .18s
}
.subtab+.subtab{padding-left:18px}
.subtab.active{color:var(--lime)}
.subtab.active::after{
  content:"";position:absolute;left:0;right:18px;bottom:-1px;height:1px;background:var(--lime)
}
.subtab+.subtab.active::after{left:18px}

.form-grid{display:grid;grid-template-columns:1fr 1fr;gap:14px 18px}
.field{display:flex;flex-direction:column;gap:8px}
.field label{
  font:400 10.5px var(--mono);letter-spacing:.14em;text-transform:uppercase;color:var(--muted);
  white-space:nowrap;overflow:hidden;text-overflow:ellipsis;min-height:14px
}
.input,.select{
  width:100%;height:48px;background:transparent;
  border:1px solid var(--rule-2);border-radius:2px;
  padding:0 14px;outline:0;font:400 15px var(--mono);color:var(--paper);
  transition:border-color .18s,background .18s
}
.input:focus,.select:focus{border-color:var(--lime);background:rgba(212,255,77,.03)}
.select{
  background-image:url("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='10' height='6' fill='none'%3E%3Cpath d='M1 1l4 4 4-4' stroke='%23818778' stroke-width='1.3' stroke-linecap='round' stroke-linejoin='round'/%3E%3C/svg%3E");
  background-repeat:no-repeat;background-position:right 14px center;padding-right:34px
}
.select option{background:var(--ink-2);color:var(--paper)}

.toggle-row{
  display:flex;justify-content:space-between;align-items:center;gap:16px;
  padding:20px 0;border-top:1px solid var(--rule)
}
.toggle{
  width:44px;height:24px;padding:2px;border-radius:99px;
  background:transparent;border:1px solid var(--rule-2);
  transition:border-color .2s;flex-shrink:0;position:relative
}
.toggle i{
  display:block;width:16px;height:16px;background:var(--muted);border-radius:50%;
  transition:transform .22s cubic-bezier(.4,0,.2,1),background .22s
}
.toggle.on{border-color:var(--lime)}
.toggle.on i{transform:translateX(20px);background:var(--lime)}
.toggle-title{font:500 15px var(--sans);color:var(--paper)}
.toggle-note{font:400 12px var(--mono);color:var(--muted);margin-top:4px;line-height:1.45;letter-spacing:.01em}

.climate-grid{
  display:grid;grid-template-columns:1fr 1fr;gap:0;
  border-top:1px solid var(--rule-2);border-bottom:1px solid var(--rule-2)
}
.climate-card{padding:26px 0;display:flex;flex-direction:column;gap:14px;position:relative}
.climate-card+.climate-card{border-left:1px solid var(--rule-2);padding-left:22px}
.big-number{font:400 clamp(40px,12vw,58px)/1 var(--serif);letter-spacing:-.03em;display:flex;align-items:baseline;gap:3px;font-weight:400}
.big-number small{font:400 .3em var(--serif);font-style:italic;color:var(--muted)}
.bar{height:2px;background:var(--rule-2);position:relative;overflow:hidden;margin-top:auto}
.bar i{position:absolute;left:0;top:0;bottom:0;background:var(--lime);transition:width .5s cubic-bezier(.4,0,.2,1);box-shadow:0 0 8px rgba(212,255,77,.5)}

.spark{display:block;width:100%;height:22px;opacity:.85;overflow:visible}
.spark polyline{fill:none;stroke:var(--lime);stroke-width:1;stroke-linecap:round;stroke-linejoin:round;vector-effect:non-scaling-stroke;opacity:.62}

.schedule-list{display:flex;gap:8px;flex-wrap:wrap;padding:20px 0}
.time-chip{
  padding:12px 16px;border:1px solid var(--rule-2);border-radius:2px;
  font:400 13px var(--mono);letter-spacing:.06em;color:var(--paper);background:transparent
}

.chart-box{padding:20px 0;border-bottom:1px solid var(--rule)}
.chart-title{font:400 10.5px var(--mono);letter-spacing:.16em;text-transform:uppercase;color:var(--muted);margin-bottom:18px}
canvas{display:block;width:100%;height:170px}
.stats-grid{
  display:grid;grid-template-columns:1fr 1fr;gap:0;
  border-top:1px solid var(--rule-2);border-bottom:1px solid var(--rule-2);margin-top:20px
}
.stat-card{padding:22px 0;border-right:1px solid var(--rule)}
.stat-card:nth-child(2n){border-right:0;padding-left:22px}
.stat-card:nth-child(-n+2){border-bottom:1px solid var(--rule)}
.stat-card label{font:400 10.5px var(--mono);letter-spacing:.14em;text-transform:uppercase;color:var(--muted);display:block}
.stat-card b{display:block;margin-top:10px;font:400 26px/1 var(--serif);letter-spacing:-.02em;color:var(--paper);font-weight:400}

.notice{padding:22px 0;border-top:1px solid var(--red);border-bottom:1px solid var(--red);margin-bottom:14px}
.notice b{font:500 15px var(--sans);color:var(--red);display:block;margin-bottom:6px}
.notice p{font:400 13px var(--sans);color:var(--muted);line-height:1.5}

.empty{padding:36px 0;color:var(--muted);font:400 13px var(--mono);letter-spacing:.04em;border-bottom:1px solid var(--rule);text-align:left}
.empty::before{content:"— ";color:var(--dim)}

.back{
  display:inline-flex;align-items:center;gap:8px;
  padding:22px 0 0;color:var(--muted);
  font:400 11px var(--mono);letter-spacing:.14em;text-transform:uppercase;
  transition:color .18s
}
.back::before{content:"←";font-family:var(--sans)}
.back:hover{color:var(--lime)}

.page-head{display:flex;align-items:flex-end;justify-content:space-between;gap:16px;padding:30px 0 24px}
.eyebrow{font:400 10.5px var(--mono);letter-spacing:.16em;text-transform:uppercase;color:var(--muted);display:block;margin-bottom:10px}
.page-title{font:400 clamp(38px,11vw,52px)/1 var(--serif);letter-spacing:-.025em;color:var(--paper);font-weight:400}
.page-title em{font-style:italic;color:var(--lime)}

.tray-id{width:40px;flex:none;font:400 11px var(--mono);color:var(--dim);letter-spacing:.06em}
.progress{height:2px;background:var(--rule);margin-top:12px;position:relative;overflow:hidden}
.progress i{display:block;height:100%;background:var(--lime);transition:width .5s cubic-bezier(.4,0,.2,1)}
.tray-actions{display:flex;gap:6px;align-items:center;flex-shrink:0}

/* Обёртка готового лотка: кнопка "собрано" снизу строки */
.tray-item{position:relative}
.tray-item .tray-collect{
  display:flex;width:100%;height:40px;margin-top:8px;
  align-items:center;justify-content:center;gap:10px;
  background:var(--lime);color:var(--ink);border-radius:2px;
  font:600 11px var(--mono);letter-spacing:.14em;text-transform:uppercase;
  transition:transform .16s,background .16s
}
.tray-item .tray-collect:hover{background:#e2ff7a}
.tray-item .tray-collect:active{transform:translateY(1px)}
.tray-item:last-child .row{border-bottom:0}
.tray-item:last-child .tray-collect{margin-bottom:0}

.tray-item.slicing{position:relative;overflow:hidden;animation:sliceRowOut .6s cubic-bezier(.4,0,.2,1) forwards}
.tray-item.slicing::after{
  content:"";position:absolute;top:0;bottom:0;left:0;width:1px;
  background:var(--lime);box-shadow:0 0 14px 2px var(--lime);
  animation:sliceSweep .38s cubic-bezier(.55,0,.9,1) forwards;z-index:2
}

.trays-header{display:flex;align-items:flex-end;justify-content:space-between;gap:14px;margin-bottom:0}
.trays-header .subtabs{margin-bottom:0;flex:1;min-width:0;overflow-x:auto;scrollbar-width:none}
.trays-header .subtabs::-webkit-scrollbar{display:none}
.view-toggle{display:flex;border:1px solid var(--rule-2);flex-shrink:0;margin-bottom:4px}
.vt-btn{
  width:38px;height:38px;display:flex;align-items:center;justify-content:center;
  color:var(--muted);font-size:15px;transition:color .18s,background .18s
}
.vt-btn.active{color:var(--lime);background:rgba(212,255,77,.06)}
.vt-btn+.vt-btn{border-left:1px solid var(--rule-2)}

.tray-grid{display:grid;grid-template-columns:repeat(3,1fr);gap:8px;padding:14px 0 0}
@media(min-width:400px){.tray-grid{grid-template-columns:repeat(4,1fr)}}
.tray-tile{
  aspect-ratio:1;position:relative;border:1px solid var(--rule-2);
  padding:11px 11px 9px;display:flex;flex-direction:column;justify-content:space-between;
  overflow:hidden;cursor:pointer;background:transparent;text-align:left;color:var(--paper);
  transition:border-color .2s,transform .14s;
  font-family:inherit
}
.tray-tile:active{transform:scale(.97)}
.tray-tile.ready{border-color:var(--lime)}
.tray-tile .tile-fill{
  position:absolute;left:0;right:0;bottom:0;
  background:linear-gradient(to top,rgba(212,255,77,.16),transparent);
  transition:height .55s cubic-bezier(.4,0,.2,1);pointer-events:none
}
.tray-tile .tile-id{font:400 10px var(--mono);color:var(--muted);letter-spacing:.1em;position:relative;z-index:1}
.tray-tile .tile-name{
  font:400 15px/1.12 var(--serif);color:var(--paper);
  margin-top:auto;position:relative;z-index:1;
  display:-webkit-box;-webkit-line-clamp:2;-webkit-box-orient:vertical;overflow:hidden
}
.tray-tile .tile-day{font:400 9.5px var(--mono);color:var(--dim);letter-spacing:.08em;margin-top:5px;position:relative;z-index:1}
.tray-tile.ready .tile-day{color:var(--lime)}

@keyframes sliceSweep{0%{left:0;opacity:1}100%{left:100%;opacity:.2}}
@keyframes sliceRowOut{
  0%,60%{opacity:1;transform:translateX(0)}
  100%{opacity:0;transform:translateX(12px)}
}
.row.slicing{position:relative;overflow:hidden;animation:sliceRowOut .6s cubic-bezier(.4,0,.2,1) forwards}
.row.slicing::after{
  content:"";position:absolute;top:0;bottom:0;left:0;width:1px;
  background:var(--lime);box-shadow:0 0 14px 2px var(--lime);
  animation:sliceSweep .38s cubic-bezier(.55,0,.9,1) forwards;z-index:2
}

@keyframes tileSlash{0%{left:-25%;opacity:1}80%{opacity:1}100%{left:130%;opacity:0}}
@keyframes tileFlash{0%{opacity:0}45%{opacity:1}100%{opacity:0}}
.tray-tile.slicing::before{
  content:"";position:absolute;top:-50%;left:-25%;width:2px;height:200%;
  background:var(--lime);box-shadow:0 0 14px var(--lime);
  transform:rotate(-25deg);z-index:3;
  animation:tileSlash .5s cubic-bezier(.55,0,.9,1) forwards
}
.tray-tile.slicing::after{
  content:"";position:absolute;inset:0;background:rgba(212,255,77,.22);
  z-index:2;animation:tileFlash .55s ease forwards
}

.bottom-nav{
  position:fixed;left:0;right:0;bottom:0;z-index:45;
  height:calc(var(--nav-h) + var(--safe-b));padding-bottom:var(--safe-b);
  background:rgba(10,13,10,.94);backdrop-filter:blur(20px);-webkit-backdrop-filter:blur(20px);
  border-top:1px solid var(--rule);
  display:flex;justify-content:center
}
.bottom-nav-inner{width:min(520px,100%);display:flex}
.tab{
  flex:1;display:flex;flex-direction:column;align-items:center;justify-content:center;gap:4px;
  position:relative;color:var(--dim);transition:color .2s;padding:0 4px
}
.tab .num{font:400 9.5px var(--mono);letter-spacing:.14em;opacity:.55;line-height:1}
.tab .label{font:500 10px var(--mono);letter-spacing:.1em;text-transform:uppercase;line-height:1}
.tab.active{color:var(--lime)}
.tab.active .num{opacity:1}
.tab.active::before{content:"";position:absolute;top:-1px;left:22%;right:22%;height:1px;background:var(--lime)}

.modal-back{display:none;position:fixed;inset:0;background:rgba(4,6,4,.7);z-index:60;animation:fadeIn .2s both}
.modal-back.open{display:block}
.modal{
  position:fixed;z-index:61;left:50%;bottom:0;width:min(520px,100%);
  max-height:88dvh;overflow:auto;transform:translate(-50%,105%);
  padding:14px 22px calc(32px + var(--safe-b));
  background:var(--ink-2);border-top:1px solid var(--rule-2);border-radius:0;
  transition:transform .32s cubic-bezier(.32,.72,0,1)
}
.modal.open{transform:translate(-50%,0)}
.handle{width:32px;height:2px;background:var(--rule-2);border-radius:0;margin:0 auto 22px}
.modal-title{font:400 30px/1.05 var(--serif);letter-spacing:-.02em;color:var(--paper);font-weight:400}
.modal-title em{font-style:italic;color:var(--lime)}
.modal-note{font:400 12.5px var(--mono);color:var(--muted);margin-top:8px;letter-spacing:.02em}
.modal-body{margin-top:26px}

@media(min-width:560px){
  .shell{padding:0 28px}
  .topbar{margin:0 -28px;padding:0 28px}
  .metrics{grid-template-columns:1.5fr 1fr}
  .stats-grid{grid-template-columns:repeat(4,1fr)}
  .stat-card:nth-child(2n){border-right:1px solid var(--rule);padding-left:0}
  .stat-card:nth-child(4n){border-right:0}
  .stat-card:nth-child(-n+2){border-bottom:0}
  .stat-card+.stat-card{border-left:1px solid var(--rule);padding-left:22px}
}
@media(prefers-reduced-motion:reduce){*,*::before,*::after{animation:none!important;transition:none!important}}
</style>
)CSS";
  return s;
}

const char PWA_MANIFEST[] PROGMEM = R"JSON({
  "name":"Умная теплица",
  "short_name":"Теплица",
  "start_url":"/",
  "display":"standalone",
  "orientation":"portrait",
  "background_color":"#0a0d0a",
  "theme_color":"#0a0d0a",
  "icons":[
    {"src":"/icon.svg","sizes":"any","type":"image/svg+xml","purpose":"any"}
  ]
})JSON";

const char PWA_ICON[] PROGMEM = R"SVG(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 192 192"><rect width="192" height="192" fill="#0a0d0a"/><path d="M96 162 C 96 100, 44 58, 22 58 C 22 122, 74 162, 96 162 Z" fill="#d4ff4d"/><path d="M96 162 C 96 100, 148 58, 170 58 C 170 122, 118 162, 96 162 Z" fill="#a9cc3d"/></svg>)SVG";

String rootPage(){
  DateTime now=rtc.now();
  String h;
  h.reserve(78000);
  h += R"HTML(
<!DOCTYPE html><html lang="ru"><head><meta charset="UTF-8">
<meta name="viewport" content="width=device-width,initial-scale=1,viewport-fit=cover">
<meta name="theme-color" content="#0a0d0a">
<meta name="apple-mobile-web-app-capable" content="yes">
<meta name="apple-mobile-web-app-title" content="Теплица">
<meta name="apple-mobile-web-app-status-bar-style" content="black-translucent">
<meta name="mobile-web-app-capable" content="yes">
<link rel="manifest" href="/manifest.json">
<link rel="icon" href="/icon.svg" type="image/svg+xml">
<link rel="apple-touch-icon" href="/icon.svg">
<title>Умная теплица · микрозелень</title>
)HTML";
  h += styles();
  h += R"HTML(
</head><body><div class="app"><div class="shell">

<header class="topbar">
  <button class="brand" onclick="go('overview')">умная <em>теплица</em></button>
  <div class="connection">
    <span id="topDot" class="dot"></span>
    <span id="topStatus">онлайн</span>
    <span class="sep">·</span>
    <span id="currentTime">--:--</span>
  </div>
</header>

<main>

<!-- ОБЗОР -->
<section id="overview" class="page active">
  <div class="meta-row"><span>Обзор · 01</span><span class="right" id="heroDate">-- --- ----</span></div>
  <div class="hero">
    <h1 id="heroTitle" class="hero-title">микрозелень<br><em>растёт.</em></h1>
    <p id="heroNote" class="hero-note">—</p>
  </div>

  <div class="metrics">
    <div class="metric">
      <div class="metric-label">Температура</div>
      <div class="metric-value" id="temperature">—</div>
      <div class="metric-sub">Воздух · DHT22</div>
    </div>
    <div class="metric">
      <div class="metric-label">Влажность</div>
      <div class="metric-value" id="humidity">—</div>
      <div class="metric-sub">Относительная</div>
    </div>
  </div>

  <div class="statline">
    <div class="stat"><span>Лотки</span><b id="trayCount">—</b></div>
    <div class="stat"><span>К сбору</span><b id="readyCount">—</b></div>
  </div>

  <div id="attentionSection" style="display:none">
    <div class="notice"><b id="attentionTitle"></b><p id="attentionText"></p></div>
  </div>

  <div class="section">
    <div class="section-head">
      <div><span class="section-num">01</span><h2 class="section-title">полив</h2></div>
      <button class="section-link" onclick="go('watering')">открыть</button>
    </div>
    <div class="card">
      <div class="row">
        <div class="row-main">
          <div class="row-title" id="pumpStatus">готов</div>
          <div class="row-sub">последний · <span id="lastWatering">—</span></div>
        </div>
        <div class="row-value" id="nextWatering">—</div>
      </div>
    </div>
  </div>

  <div class="section">
    <div class="section-head">
      <div><span class="section-num">02</span><h2 class="section-title">лотки</h2></div>
      <button class="section-link" onclick="go('trays')">все</button>
    </div>
    <div id="overviewTrays" class="card"></div>
  </div>

  <div class="section">
    <div class="section-head">
      <div><span class="section-num">03</span><h2 class="section-title">климат</h2></div>
      <button class="section-link" onclick="go('climate')">управление</button>
    </div>
    <div class="card">
      <div class="row"><div class="row-main"><div class="row-title">температура</div></div><div class="row-value" id="tempRow">—</div></div>
      <div class="row"><div class="row-main"><div class="row-title">влажность</div></div><div class="row-value" id="humRow">—</div></div>
      <div class="row"><div class="row-main"><div class="row-title">охлаждение</div></div><div class="row-value" id="coolerRow">—</div></div>
    </div>
  </div>
</section>

<!-- ЛОТКИ -->
<section id="trays" class="page">
  <div class="meta-row"><span>Выращивание</span><span class="right">№ 02</span></div>
  <div class="page-head">
    <div><h1 class="page-title">лотки.</h1></div>
    <button class="btn btn-primary" onclick="openTray()">Новый лоток</button>
  </div>
  <div class="trays-header">
    <div class="subtabs" id="trayTabs">
      <button class="subtab active" data-filter="all">все</button>
      <button class="subtab" data-filter="growing">растут</button>
      <button class="subtab" data-filter="ready">к сбору</button>
    </div>
    <div class="view-toggle" id="viewToggle">
      <button class="vt-btn active" data-view="list" aria-label="список">≡</button>
      <button class="vt-btn" data-view="grid" aria-label="грядка">▦</button>
    </div>
  </div>
  <div id="traysList"></div>
  <div class="section">
    <div class="section-head">
      <div><span class="section-num">01</span><h2 class="section-title">культуры</h2></div>
      <button class="section-link" onclick="go('cultures')">открыть</button>
    </div>
    <p class="row-sub" style="padding-top:18px">Культуры определяют цикл выращивания каждого лотка.</p>
  </div>
</section>

<!-- ПОЛИВ -->
<section id="watering" class="page">
  <div class="meta-row"><span>Контур воды</span><span class="right">№ 03</span></div>
  <div class="page-head" style="padding-bottom:12px">
    <div><h1 class="page-title">полив.</h1></div>
  </div>

  <div id="waterNotice"></div>

  <div class="pulse">
    <div class="pulse-top">
      <div class="pulse-phase" id="waterPageState">готов</div>
      <div class="pulse-count" id="waterPageDetail">ожидание</div>
    </div>
    <div class="pulse-timeline">
      <div class="phase-list">
        <div class="phase" data-phase="Заполнение"><span class="tick"></span><span>заполнение</span></div>
        <div class="phase" data-phase="Выдержка"><span class="tick"></span><span>выдержка</span></div>
        <div class="phase" data-phase="Слив"><span class="tick"></span><span>слив</span></div>
      </div>
    </div>
  </div>

  <div class="status-grid">
    <div class="status-cell">
      <div class="status-label">Следующий</div>
      <div class="status-value" id="waterPageNext">—</div>
      <div class="status-note">по расписанию</div>
    </div>
    <div class="status-cell">
      <div class="status-label">Последний</div>
      <div class="status-value" id="waterPageLast">—</div>
      <div class="status-note">пуск</div>
    </div>
  </div>

  <div class="section">
    <div class="buttons">
      <button class="btn btn-primary" id="startWater" onclick="startWater()">Запустить цикл</button>
      <button class="btn btn-danger" id="stopWater" onclick="stopWater()">Стоп</button>
    </div>
  </div>

  <div class="section">
    <div class="section-head">
      <div><span class="section-num">01</span><h2 class="section-title">профилактика</h2></div>
      <span class="row-value" id="longDrainStatus">по интервалу</span>
    </div>
    <p class="row-sub" style="padding:18px 0 20px;max-width:480px">Отдельная процедура удаления остаточной воды. Не входит в обычный цикл полива и выполняется самостоятельно раз в заданное число дней.</p>
    <button class="btn btn-ghost" id="longDrain" onclick="longDrain()">Запустить сейчас</button>
  </div>

  <div class="section">
    <div class="section-head">
      <div><span class="section-num">02</span><h2 class="section-title">расписание</h2></div>
      <button class="section-link" onclick="openSchedule()">изменить</button>
    </div>
    <div id="scheduleList" class="schedule-list"></div>
    <p class="row-sub" id="scheduleIntervalText"></p>
  </div>

  <div class="section">
    <div class="section-head">
      <div><span class="section-num">03</span><h2 class="section-title">параметры</h2></div>
      <span class="row-value">секунды</span>
    </div>
    <div class="form-grid" style="padding-top:20px">
      <div class="field"><label>Заполнение</label><input class="input" id="wf" type="number" min="0" value="__FILL__"></div>
      <div class="field"><label>Выдержка</label><input class="input" id="ws" type="number" min="0" value="__SOAK__"></div>
      <div class="field"><label>Слив</label><input class="input" id="wd" type="number" min="0" value="__DRAIN__"></div>
      <div class="field"><label>Предел · сек</label><input class="input" id="wh" type="number" min="0" value="__HARD__"></div>
    </div>
    <button class="btn btn-primary" style="margin-top:20px" onclick="saveWater()">Сохранить параметры</button>
  </div>

  <div class="section">
    <div class="section-head">
      <div><span class="section-num">04</span><h2 class="section-title">профилактика</h2></div>
      <span class="row-value">параметры</span>
    </div>
    <div class="form-grid" style="padding-top:20px">
      <div class="field"><label>Слив · сек</label><input class="input" id="wl" type="number" min="0" value="__LONG__"></div>
      <div class="field"><label>Интервал · дни</label><input class="input" id="wi" type="number" min="0" value="__LONGINT__"></div>
    </div>
    <button class="btn btn-ghost" style="margin-top:20px" onclick="saveWater()">Сохранить параметры</button>
  </div>
</section>

<!-- КЛИМАТ -->
<section id="climate" class="page">
  <div class="meta-row"><span>Воздух</span><span class="right">№ 04</span></div>
  <div class="page-head">
    <div><h1 class="page-title" id="climateStatus">норма.</h1></div>
  </div>

  <div class="climate-grid">
    <div class="climate-card">
      <div class="metric-label">Температура</div>
      <div class="big-number" id="climatePageTemp">—<small>°C</small></div>
      <svg class="spark" id="tempSpark" viewBox="0 0 100 22" preserveAspectRatio="none"><polyline points=""/></svg>
      <div class="bar"><i id="tempBar"></i></div>
    </div>
    <div class="climate-card">
      <div class="metric-label">Влажность</div>
      <div class="big-number" id="climatePageHum">—<small>%</small></div>
      <svg class="spark" id="humSpark" viewBox="0 0 100 22" preserveAspectRatio="none"><polyline points=""/></svg>
      <div class="bar"><i id="humBar"></i></div>
    </div>
  </div>

  <div class="section">
    <div class="section-head">
      <div><span class="section-num">01</span><h2 class="section-title">охлаждение</h2></div>
      <span class="status-line" style="font:400 10.5px var(--mono);letter-spacing:.14em;text-transform:uppercase;color:var(--muted);display:inline-flex;align-items:center;gap:8px">
        <span id="climateDot" class="dot"></span><span id="climatePageFan">выключено</span>
      </span>
    </div>
    <div class="toggle-row">
      <div><div class="toggle-title">Автоматический режим</div><div class="toggle-note">По температуре и влажности.</div></div>
      <button class="toggle" id="clAutoToggle" onclick="toggleAuto()"><i></i></button>
    </div>
    <div class="buttons" style="padding-top:20px">
      <button class="btn btn-primary" onclick="manualCooler(true)">Включить</button>
      <button class="btn btn-ghost" onclick="manualCooler(false)">Выключить</button>
    </div>
  </div>

  <div class="section">
    <div class="section-head">
      <div><span class="section-num">02</span><h2 class="section-title">пороги</h2></div>
      <span class="row-value">темп · %</span>
    </div>
    <div class="form-grid" style="padding-top:20px">
      <div class="field"><label>Включение · °C</label><input class="input" id="clOn" type="number" step="0.1" value="__CL_ON__"></div>
      <div class="field"><label>Выключение · °C</label><input class="input" id="clOff" type="number" step="0.1" value="__CL_OFF__"></div>
      <div class="field"><label>Включение · %</label><input class="input" id="clHumOn" type="number" step="0.1" value="__CL_HON__"></div>
      <div class="field"><label>Выключение · %</label><input class="input" id="clHumOff" type="number" step="0.1" value="__CL_HOFF__"></div>
    </div>
    <div class="toggle-row">
      <div><div class="toggle-title">Учитывать влажность</div><div class="toggle-note">Включать охлаждение при высокой влажности.</div></div>
      <button class="toggle" id="clHumEnabled" onclick="toggleHumidity()"><i></i></button>
    </div>
    <button class="btn btn-primary" style="margin-top:20px" onclick="saveClimate()">Сохранить климат</button>
  </div>
</section>

<!-- ЕЩЁ -->
<section id="more" class="page">
  <div class="meta-row"><span>Система</span><span class="right">№ 05</span></div>
  <div class="page-head" style="padding-bottom:14px">
    <div><h1 class="page-title">разделы.</h1></div>
  </div>
  <div class="card">
    <button class="row" onclick="go('cultures')"><div class="row-main"><div class="row-title">Культуры</div><div class="row-sub">названия и циклы выращивания</div></div><span class="row-value">→</span></button>
    <button class="row" onclick="go('stats')"><div class="row-main"><div class="row-title">Статистика</div><div class="row-sub">температура и влажность за период</div></div><span class="row-value">→</span></button>
    <button class="row" onclick="go('journal')"><div class="row-main"><div class="row-title">Журнал</div><div class="row-sub">события контроллера</div></div><span class="row-value">→</span></button>
    <button class="row" onclick="go('system')"><div class="row-main"><div class="row-title">Оборудование</div><div class="row-sub">ESP32, RTC, датчик и насосы</div></div><span class="row-value">→</span></button>
  </div>
</section>

<!-- КУЛЬТУРЫ -->
<section id="cultures" class="page">
  <a class="back" onclick="go('trays')">лотки</a>
  <div class="page-head">
    <div><div class="eyebrow">Справочник</div><h1 class="page-title">культуры.</h1></div>
    <button class="btn btn-primary" onclick="openCulture()">Новая</button>
  </div>
  <div id="culturesList" class="card"></div>
</section>

<!-- СТАТИСТИКА -->
<section id="stats" class="page">
  <a class="back" onclick="go('more')">система</a>
  <div class="page-head"><div><div class="eyebrow">История</div><h1 class="page-title">статистика.</h1></div></div>
  <div class="subtabs">
    <button class="subtab active stat-range" data-hours="24">24 часа</button>
    <button class="subtab stat-range" data-hours="168">7 дней</button>
  </div>
  <div class="section" style="padding-top:25px"><div class="chart-box"><div class="chart-title">Температура · °C</div><canvas id="tempChart"></canvas></div></div>
  <div class="section"><div class="chart-box"><div class="chart-title">Влажность · %</div><canvas id="humChart"></canvas></div></div>
  <div class="section">
    <div class="stats-grid">
      <div class="stat-card"><label>Средняя · °C</label><b id="avgTemp">—</b></div>
      <div class="stat-card"><label>Средняя · %</label><b id="avgHum">—</b></div>
      <div class="stat-card"><label>Мин / макс · °C</label><b id="tempMinMax">—</b></div>
      <div class="stat-card"><label>Мин / макс · %</label><b id="humMinMax">—</b></div>
    </div>
    <button class="btn btn-danger" style="margin-top:20px" onclick="clearHistory()">Очистить измерения</button>
  </div>
</section>

<!-- ЖУРНАЛ -->
<section id="journal" class="page">
  <a class="back" onclick="go('more')">система</a>
  <div class="page-head">
    <div><div class="eyebrow">События</div><h1 class="page-title">журнал.</h1></div>
    <button class="btn btn-ghost" onclick="clearJournal()">Очистить</button>
  </div>
  <div id="eventList" class="card"></div>
</section>

<!-- СИСТЕМА -->
<section id="system" class="page">
  <a class="back" onclick="go('more')">система</a>
  <div class="page-head"><div><div class="eyebrow">Контроллер</div><h1 class="page-title">железо.</h1></div></div>
  <div id="recoveryNotice"></div>
  <div class="card">
    <div class="row"><span class="row-title">Контроллер</span><span class="row-value">ESP32</span></div>
    <div class="row"><span class="row-title">Часы</span><span class="row-value">DS3231</span></div>
    <div class="row"><span class="row-title">Датчик</span><span class="row-value">DHT22 · GPIO 15</span></div>
    <div class="row"><span class="row-title">Насос заполнения</span><span class="row-value">GPIO 27</span></div>
    <div class="row"><span class="row-title">Насос слива</span><span class="row-value">GPIO 13</span></div>
    <div class="row"><span class="row-title">Охлаждение</span><span class="row-value">GPIO 26</span></div>
  </div>
</section>

</main></div>

<nav class="bottom-nav"><div class="bottom-nav-inner">
<button class="tab active" data-page="overview"><span class="num">01</span><span class="label">обзор</span></button>
<button class="tab" data-page="trays"><span class="num">02</span><span class="label">лотки</span></button>
<button class="tab" data-page="watering"><span class="num">03</span><span class="label">полив</span></button>
<button class="tab" data-page="climate"><span class="num">04</span><span class="label">климат</span></button>
<button class="tab" data-page="more"><span class="num">05</span><span class="label">ещё</span></button>
</div></nav>

<div id="modalBack" class="modal-back" onclick="closeModal()"></div><div id="modal" class="modal"><div class="handle"></div><div class="modal-title" id="modalTitle"></div><div class="modal-note" id="modalNote"></div><div class="modal-body" id="modalBody"></div></div>

<script>
const $=id=>document.getElementById(id),esc=s=>String(s??'').replace(/[&<>"']/g,m=>({'&':'&amp;','<':'&lt;','>':'&gt;','"':'&quot;',"'":'&#39;'}[m]));
const state={view:'overview',trays:[],cultures:[],schedule:__TIMES__,interval:__INTERVAL__,filter:'all',hours:24,auto:false,humEnabled:true,viewMode:'list',cycleRemaining:-1,cyclePhase:''};
const api=async u=>{const r=await fetch(u,{cache:'no-store'});const d=await r.json().catch(()=>({}));if(!r.ok)throw Error(d.error||'Ошибка запроса');return d};
function go(id){state.view=id;document.querySelectorAll('.page').forEach(x=>x.classList.toggle('active',x.id===id));document.querySelectorAll('.tab').forEach(x=>x.classList.toggle('active',x.dataset.page===id||(x.dataset.page==='more'&&['more','cultures','stats','journal','system'].includes(id))));window.scrollTo(0,0);if(id==='stats')loadHistory();if(id==='journal')loadJournal();if(id==='cultures')loadCultures();if(id==='trays')loadTrays()}
document.querySelectorAll('.tab').forEach(x=>x.onclick=()=>go(x.dataset.page));
document.querySelectorAll('#trayTabs .subtab').forEach(x=>x.onclick=()=>{document.querySelectorAll('#trayTabs .subtab').forEach(y=>y.classList.remove('active'));x.classList.add('active');state.filter=x.dataset.filter;renderTrays()});
document.querySelectorAll('#viewToggle .vt-btn').forEach(x=>x.onclick=()=>{
  document.querySelectorAll('#viewToggle .vt-btn').forEach(y=>y.classList.remove('active'));
  x.classList.add('active');
  state.viewMode=x.dataset.view;
  try{localStorage.setItem('trays.view',state.viewMode)}catch(e){}
  renderTrays();
});
try{const v=localStorage.getItem('trays.view');if(v==='grid'||v==='list'){state.viewMode=v;document.querySelectorAll('#viewToggle .vt-btn').forEach(y=>y.classList.toggle('active',y.dataset.view===v))}}catch(e){}
document.querySelectorAll('.stat-range').forEach(x=>x.onclick=()=>{document.querySelectorAll('.stat-range').forEach(y=>y.classList.remove('active'));x.classList.add('active');state.hours=+x.dataset.hours;loadHistory()});
function openModal(t,n,b){$('modalTitle').textContent=t;$('modalNote').textContent=n;$('modalBody').innerHTML=b;$('modalBack').classList.add('open');$('modal').classList.add('open')}function closeModal(){$('modalBack').classList.remove('open');$('modal').classList.remove('open')}
function toast(m){$('topStatus').textContent=m;setTimeout(()=>{$('topStatus').textContent='онлайн'},1800)}
function dateInputNow(){const d=new Date();return `${d.getFullYear()}-${String(d.getMonth()+1).padStart(2,'0')}-${String(d.getDate()).padStart(2,'0')}`}function dateToInput(s){const a=s.split('.');return a.length===3?`${a[2]}-${a[1]}-${a[0]}`:dateInputNow()}
function plural(n,one,few,many){const m10=n%10,m100=n%100;if(m10===1&&m100!==11)return one;if(m10>=2&&m10<=4&&(m100<12||m100>14))return few;return many}
function formatCountdown(sec){
  if(sec==null||sec<0)return '';
  if(sec<60)return '0:'+String(sec).padStart(2,'0');
  const m=Math.floor(sec/60),s=sec%60;
  if(m<60)return m+':'+String(s).padStart(2,'0');
  const h=Math.floor(m/60),mm=m%60;
  return h+':'+String(mm).padStart(2,'0')+':'+String(s).padStart(2,'0');
}
function buildHeroNote(d){
  if(d.recoveryFault)return 'насосы заблокированы';
  if(d.waterState!=='Готов'){
    const phase=(d.cyclePhase||'цикл').toLowerCase();
    if(d.cycleRemaining>0)return phase+' · осталось '+formatCountdown(d.cycleRemaining);
    return phase;
  }
  if(d.readyCount>0)return d.readyCount+' '+plural(d.readyCount,'лоток','лотка','лотков')+' к сбору';
  if(d.trayCount>0){
    const parts=[d.trayCount+' '+plural(d.trayCount,'лоток','лотка','лотков')];
    if(d.nextWatering&&d.nextWatering!=='—'){
      const tp=d.nextWatering.split(' · ')[1];
      if(tp)parts.push('полив '+tp);
    }
    return parts.join(' · ');
  }
  return 'добавьте первый лоток';
}
function renderTrays(){
  const list=state.trays.filter(t=>state.filter==='all'||state.filter==='ready'&&t.status==='Готов к сбору'||state.filter==='growing'&&t.status!=='Готов к сбору');

  if(state.viewMode==='grid'){
    $('traysList').innerHTML=list.length
      ? '<div class="tray-grid">'+list.map(t=>`
          <button class="tray-tile${t.status==='Готов к сбору'?' ready':''}" data-tray-id="${t.id}" onclick="${t.status==='Готов к сбору'?'collectTray':'openTray'}(${t.id})">
            <span class="tile-fill" style="height:${t.percent}%"></span>
            <span class="tile-id">№${String(t.id).padStart(2,'0')}</span>
            <span class="tile-name">${esc(t.culture)}</span>
            <span class="tile-day">${t.day}/${t.totalDays} дн${t.status==='Готов к сбору'?' · сбор':''}</span>
          </button>`).join('')+'</div>'
      : '<div class="empty">Пока нет лотков в этом разделе</div>';
  } else {
    $('traysList').innerHTML=list.length
      ? '<div class="card">'+list.map(t=>{
          const ready=t.status==='Готов к сбору';
          const row=`
            <div class="row" ${ready?'':'data-tray-id="'+t.id+'"'}>
              <div class="tray-id">№${String(t.id).padStart(2,'0')}</div>
              <div class="row-main">
                <div class="row-title">${esc(t.culture)}</div>
                <div class="row-sub">посев ${esc(t.sowDate)} · день ${t.day} из ${t.totalDays}</div>
                <div class="progress"><i style="width:${t.percent}%"></i></div>
              </div>
              <div class="tray-actions">
                <button class="btn btn-ghost btn-small" onclick="openTray(${t.id})">изменить</button>
                <button class="btn btn-quiet" onclick="deleteTray(${t.id})">×</button>
              </div>
            </div>`;
          return ready
            ? `<div class="tray-item" data-tray-id="${t.id}">
                 ${row}
                 <button class="tray-collect" onclick="collectTray(${t.id})">собрано</button>
               </div>`
            : row;
        }).join('')+'</div>'
      : '<div class="empty">Пока нет лотков в этом разделе</div>';
  }

  $('overviewTrays').innerHTML=state.trays.slice(0,4).map(t=>`
    <div class="row" data-tray-id="${t.id}">
      <div class="tray-id">№${String(t.id).padStart(2,'0')}</div>
      <div class="row-main">
        <div class="row-title">${esc(t.culture)}</div>
        <div class="row-sub">день ${t.day} из ${t.totalDays}</div>
        <div class="progress"><i style="width:${t.percent}%"></i></div>
      </div>
      <span class="row-value">${t.percent}%</span>
    </div>`).join('')||'<div class="empty">Пока нет лотков</div>';

  $('trayCount').textContent=state.trays.length;
}
async function loadTrays(){try{state.trays=await api('/api/trays');renderTrays()}catch(e){toast(e.message)}}
function openTray(id){const t=id?state.trays.find(x=>x.id===id):null;if(!state.cultures.length){go('cultures');return}openModal(t?'изменить лоток':'новый лоток','Культура и дата посева.',`<div class="form-grid"><div class="field" style="grid-column:1/-1"><label>Культура</label><select class="select" id="mCulture">${state.cultures.map(c=>`<option value="${c.id}" ${t&&t.cultureId===c.id?'selected':''}>${esc(c.name)} · ${c.days} дней</option>`).join('')}</select></div><div class="field"><label>Дата посева</label><input class="input" id="mDate" type="date" value="${t?dateToInput(t.sowDate):dateInputNow()}"></div></div><div class="buttons" style="margin-top:20px"><button class="btn btn-primary" onclick="saveTray(${id||0})">Сохранить</button><button class="btn btn-ghost" onclick="closeModal()">Отмена</button></div>`)}
async function saveTray(id){try{await api(`/api/tray/${id?'edit':'create'}?culture=${$('mCulture').value}&date=${encodeURIComponent($('mDate').value)}${id?'&id='+id:''}`);closeModal();loadTrays();toast('Сохранено')}catch(e){toast(e.message)}}
async function deleteTray(id){if(!confirm('Удалить лоток?'))return;try{await api('/api/tray/delete?id='+id);loadTrays();toast('Лоток удалён')}catch(e){toast(e.message)}}
async function collectTray(id){
  if(!confirm('Отметить лоток как собранный?'))return;
  const el=document.querySelector(`[data-tray-id="${id}"]`);
  if(el)el.classList.add('slicing');
  try{
    await api('/api/tray/collect?id='+id);
    setTimeout(()=>{loadTrays();toast('Собрано')},650);
  }catch(e){
    if(el)el.classList.remove('slicing');
    toast(e.message);
  }
}
async function loadCultures(){try{state.cultures=await api('/api/cultures');renderCultures()}catch(e){toast(e.message)}}
function renderCultures(){$('culturesList').innerHTML=state.cultures.length?state.cultures.map(c=>`<div class="row"><div class="row-main"><div class="row-title">${esc(c.name)}</div><div class="row-sub">цикл · ${c.days} дней</div></div><div class="tray-actions"><button class="btn btn-ghost btn-small" onclick="openCulture(${c.id})">изменить</button><button class="btn btn-quiet" onclick="deleteCulture(${c.id})">×</button></div></div>`).join(''):'<div class="empty">Создайте первую культуру</div>'}
function openCulture(id){const c=id?state.cultures.find(x=>x.id===id):null;openModal(c?'изменить культуру':'новая культура','Название и цикл до сбора.',`<div class="form-grid"><div class="field"><label>Название</label><input class="input" id="mName" value="${c?esc(c.name):''}" placeholder="Горох"></div><div class="field"><label>Цикл · дней</label><input class="input" id="mDays" type="number" min="1" max="60" value="${c?c.days:7}"></div></div><div class="buttons" style="margin-top:20px"><button class="btn btn-primary" onclick="saveCulture(${id||0})">Сохранить</button><button class="btn btn-ghost" onclick="closeModal()">Отмена</button></div>`)}
async function saveCulture(id){try{await api(`/api/culture/${id?'edit':'create'}?name=${encodeURIComponent($('mName').value)}&days=${$('mDays').value}${id?'&id='+id:''}`);closeModal();loadCultures();loadTrays();toast('Сохранено')}catch(e){toast(e.message)}}
async function deleteCulture(id){if(!confirm('Удалить культуру?'))return;try{await api('/api/culture/delete?id='+id);loadCultures();toast('Культура удалена')}catch(e){toast(e.message)}}
async function startWater(){try{await api('/api/water/start');updateStatus();toast('Цикл запущен')}catch(e){toast(e.message)}}
async function longDrain(){if(!confirm('Запустить профилактический слив?'))return;try{await api('/api/water/long-drain');updateStatus();toast('Слив запущен')}catch(e){toast(e.message)}}
async function stopWater(){if(!confirm('Остановить контур?'))return;try{await api('/api/water/stop');updateStatus();toast('Остановлено')}catch(e){toast(e.message)}}
async function saveWater(){try{await api(`/api/water/config?fill=${$('wf').value}&soak=${$('ws').value}&drain=${$('wd').value}&long=${$('wl').value}&longInt=${$('wi').value}&hard=${$('wh').value}`);toast('Параметры сохранены')}catch(e){toast(e.message)}}
function updateScheduleUI(){$('scheduleList').innerHTML=state.schedule.map(x=>`<span class="time-chip">${esc(x)}</span>`).join('');$('scheduleIntervalText').textContent=state.interval?`Повтор каждые ${state.interval} дней`:'каждый день'}
function openSchedule(){openModal('расписание','До пяти запусков в выбранные дни.',`<div class="field"><label>Периодичность</label><select class="select" id="mInterval">${[['0','каждый день'],['2','раз в 2 дня'],['3','раз в 3 дня'],['4','раз в 4 дня'],['5','раз в 5 дней'],['7','раз в неделю'],['14','раз в 14 дней']].map(x=>`<option value="${x[0]}">${x[1]}</option>`).join('')}</select></div><div style="height:20px"></div><div class="field"><label>Время запуска</label><div id="mTimes"></div></div><button class="btn btn-quiet" style="margin-top:10px" onclick="addTime()">+ добавить</button><div class="buttons" style="margin-top:20px"><button class="btn btn-primary" onclick="saveSchedule()">Сохранить</button><button class="btn btn-ghost" onclick="closeModal()">Отмена</button></div>`);$('mInterval').value=state.interval;renderModalTimes()}
function renderModalTimes(){$('mTimes').innerHTML=state.schedule.map((t,i)=>`<div style="display:flex;gap:7px;margin-top:7px"><input class="input" type="time" value="${t}" data-time="${i}"><button class="btn btn-ghost btn-small" onclick="removeTime(${i})">×</button></div>`).join('')}
function addTime(){if(state.schedule.length<5){state.schedule.push('08:00');renderModalTimes()}}
function removeTime(i){state.schedule.splice(i,1);renderModalTimes()}
async function saveSchedule(){if(!state.schedule.length){toast('Добавьте время');return}try{const q=state.schedule.map((_,i)=>`t${i}=${encodeURIComponent(document.querySelector(`[data-time="${i}"]`).value)}`).join('&');await api(`/api/schedule?interval=${$('mInterval').value}&${q}`);state.interval=+$('mInterval').value;closeModal();updateScheduleUI();toast('Расписание сохранено')}catch(e){toast(e.message)}}

async function updateStatus(){
  try{
    const d=await api('/api/status');
    const t=d.temperature==null?null:+d.temperature,hu=d.humidity==null?null:+d.humidity;
    $('temperature').innerHTML=t==null?'—':t.toFixed(1)+'<span class="metric-unit">°C</span>';
    $('humidity').innerHTML=hu==null?'—':Math.round(hu)+'<span class="metric-unit">%</span>';
    $('tempRow').textContent=t==null?'—':t.toFixed(1)+' °C';
    $('humRow').textContent=hu==null?'—':Math.round(hu)+' %';
    $('coolerRow').textContent=d.coolerRunning?'включено':'выключено';
    $('currentTime').textContent=d.time;
    $('heroDate').textContent=d.date+' · '+d.time;
    $('lastWatering').textContent=d.lastWatering||'ещё не было';
    $('nextWatering').textContent=d.nextWatering||'не задано';
    $('waterPageLast').textContent=d.lastWatering||'—';
    $('waterPageNext').textContent=d.nextWatering||'—';
    $('pumpStatus').textContent=d.cyclePhase||d.waterState;
    $('waterPageState').textContent=d.waterState;
    $('waterPageDetail').textContent=d.cyclePhase||'ожидание запуска';
    $('climateStatus').textContent=d.coolerRunning?'вентиляция.':'норма.';
    $('climatePageFan').textContent=d.coolerRunning?'включено':'выключено';
    $('climatePageTemp').innerHTML=t==null?'—<small>°C</small>':t.toFixed(1)+'<small>°C</small>';
    $('climatePageHum').innerHTML=hu==null?'—<small>%</small>':Math.round(hu)+'<small>%</small>';
    $('tempBar').style.width=t==null?'0%':Math.min(100,Math.max(3,((t-16)/14)*100))+'%';
    $('humBar').style.width=hu==null?'0%':Math.min(100,Math.max(3,hu))+'%';

    state.auto=!!d.coolerAuto;state.humEnabled=!!d.highHumidityVent;
    setToggle('clAutoToggle',state.auto);setToggle('clHumEnabled',state.humEnabled);
    $('clOn').value=d.coolerOnTemp;$('clOff').value=d.coolerOffTemp;
    $('clHumOn').value=d.coolerOnHumidity;$('clHumOff').value=d.coolerOffHumidity;

    const busy=d.waterState!=='Готов';
    $('startWater').disabled=busy||d.recoveryFault;
    $('longDrain').disabled=busy||d.recoveryFault;
    if($('longDrainStatus'))$('longDrainStatus').textContent=d.longDrainDue?'требуется':'в норме';
    $('stopWater').disabled=!busy;

    const phases=document.querySelectorAll('.phase');
    const idx=d.cyclePhase==='Заполнение'?0:d.cyclePhase==='Выдержка'?1:d.cyclePhase==='Слив'||d.cyclePhase==='Профилактический слив'?2:-1;
    phases.forEach((p,i)=>{p.classList.toggle('current',i===idx);p.classList.toggle('done',idx>i)});

    if(d.recoveryFault||d.recoveryCount>0){
      $('attentionSection').style.display='block';
      $('attentionTitle').textContent=d.recoveryFault?'Насосы заблокированы':'Система восстановлена после сбоя';
      $('attentionText').textContent=d.recoveryFault?'Проверьте оборудование и сбросьте аварию в разделе «система».':'Цикл восстановлен автоматически.';
      $('recoveryNotice').innerHTML=`<div class="notice"><b>${d.recoveryFault?'Насосы заблокированы':'Система восстановлена после сбоя'}</b><p>${d.recoveryFault?'После проверки оборудования выполните сброс аварии.':'Восстановление выполнено автоматически.'}</p><button class="btn btn-danger btn-small" style="margin-top:14px" onclick="resetRecovery()">Сбросить аварию</button></div>`;
    }else{
      $('attentionSection').style.display='none';$('recoveryNotice').innerHTML='';
    }

    if(d.recoveryFault){
      $('heroTitle').innerHTML='требует<br><em>внимания.</em>';
      $('heroNote').textContent='насосы заблокированы';
    }else if(d.waterState!=='Готов'){
      $('heroTitle').innerHTML='полив<br><em>идёт.</em>';
      $('heroNote').textContent=buildHeroNote(d);
    }else if(d.readyCount>0){
      $('heroTitle').innerHTML='к сбору.<br><em>готово.</em>';
      $('heroNote').textContent=buildHeroNote(d);
    }else{
      $('heroTitle').innerHTML='микрозелень<br><em>растёт.</em>';
      $('heroNote').textContent=buildHeroNote(d);
    }

    state.cycleRemaining=(d.cycleRemaining!=null)?+d.cycleRemaining:-1;
    state.cyclePhase=d.cyclePhase||'';

    $('readyCount').textContent=d.readyCount;
    $('topDot').classList.remove('bad');
    $('topStatus').textContent='онлайн';
  }catch(e){
    $('topDot').classList.add('bad');
    $('topStatus').textContent='нет связи';
  }
}

function setToggle(id,on){$(id).classList.toggle('on',!!on)}
function toggleAuto(){state.auto=!state.auto;setToggle('clAutoToggle',state.auto);saveClimate()}
function toggleHumidity(){state.humEnabled=!state.humEnabled;setToggle('clHumEnabled',state.humEnabled)}
async function saveClimate(){try{await api(`/api/climate/config?auto=${state.auto?1:0}&on=${$('clOn').value}&off=${$('clOff').value}&humOn=${$('clHumOn').value}&humOff=${$('clHumOff').value}&humEnabled=${state.humEnabled?1:0}`);toast('Климат сохранён')}catch(e){toast(e.message)}}
async function manualCooler(on){try{await api('/api/climate/manual?on='+(on?1:0));updateStatus();toast(on?'Охлаждение включено':'Охлаждение выключено')}catch(e){toast(e.message)}}
async function resetRecovery(){try{await api('/api/recovery/reset');updateStatus();toast('Авария сброшена')}catch(e){toast(e.message)}}

async function loadHistory(){
  try{
    const d=await api('/api/history?hours='+state.hours);
    const a=d.samples||[];
    $('avgTemp').textContent=d.count?d.avgTemperature+' °C':'—';
    $('avgHum').textContent=d.count?d.avgHumidity+' %':'—';
    $('tempMinMax').textContent=d.count?d.minTemperature+' / '+d.maxTemperature:'—';
    $('humMinMax').textContent=d.count?d.minHumidity+' / '+d.maxHumidity:'—';
    drawChart('tempChart',a,'temperature','°C');
    drawChart('humChart',a,'humidity','%');
  }catch(e){toast(e.message)}
}
function drawChart(id,data,key,unit){
  const c=$(id),r=c.getBoundingClientRect(),dpr=devicePixelRatio||1,w=r.width,h=r.height;
  c.width=w*dpr;c.height=h*dpr;const x=c.getContext('2d');x.scale(dpr,dpr);x.clearRect(0,0,w,h);
  x.strokeStyle='rgba(238,233,220,.08)';x.lineWidth=1;
  for(let i=1;i<4;i++){x.beginPath();x.moveTo(0,i*h/4);x.lineTo(w,i*h/4);x.stroke()}
  if(!data.length)return;
  const a=data.map(v=>+v[key]),mn=Math.min(...a),mx=Math.max(...a),rg=mx-mn||1;
  x.strokeStyle='#d4ff4d';x.lineWidth=1.5;x.beginPath();
  a.forEach((v,i)=>{const px=2+i*(w-4)/(a.length-1||1),py=h-12-((v-mn)/rg)*(h-28);i?x.lineTo(px,py):x.moveTo(px,py)});
  x.stroke();x.fillStyle='#818778';x.font='10px JetBrains Mono';
  x.fillText(mx.toFixed(1)+' '+unit,5,12);x.fillText(mn.toFixed(1)+' '+unit,5,h-4);
}

let sparkData=null;
async function loadSparkData(){
  try{
    const d=await api('/api/history?hours=24');
    sparkData=d.samples||[];
    drawSparklines();
  }catch(e){}
}
function drawSparklines(){
  if(!sparkData||!sparkData.length)return;
  setSparkPoints('tempSpark',sparkData.map(s=>+s.temperature));
  setSparkPoints('humSpark',sparkData.map(s=>+s.humidity));
}
function setSparkPoints(id,values){
  const el=$(id);if(!el)return;
  const poly=el.querySelector('polyline');if(!poly)return;
  const clean=values.filter(v=>isFinite(v));
  if(clean.length<2){poly.setAttribute('points','');return}
  const mn=Math.min(...clean),mx=Math.max(...clean),rg=mx-mn||1;
  const pts=clean.map((v,i)=>{
    const x=(i/(clean.length-1))*100;
    const y=21-((v-mn)/rg)*20;
    return `${x.toFixed(2)},${y.toFixed(2)}`;
  }).join(' ');
  poly.setAttribute('points',pts);
}

async function clearHistory(){if(!confirm('Очистить все измерения?'))return;try{await api('/api/history/clear');loadHistory();toast('Измерения очищены')}catch(e){toast(e.message)}}
async function loadJournal(){try{const d=await api('/api/journal');$('eventList').innerHTML=d.events&&d.events.length?d.events.map(e=>`<div class="row"><div class="row-main"><div class="row-title">${esc(e.message)}</div><div class="row-sub">${esc(e.type)} · ${esc(e.date)} ${esc(e.time)}</div></div></div>`).join(''):'<div class="empty">Журнал пуст</div>'}catch(e){toast(e.message)}}
async function clearJournal(){if(!confirm('Очистить журнал?'))return;try{await api('/api/journal/clear');loadJournal();toast('Журнал очищен')}catch(e){toast(e.message)}}

function tickCountdown(){
  if(state.cycleRemaining>0){
    state.cycleRemaining--;
    const txt=(state.cyclePhase||'цикл').toLowerCase()+' · осталось '+formatCountdown(state.cycleRemaining);
    $('waterPageDetail').textContent=txt;
    if(state.view==='overview')$('heroNote').textContent=txt;
  }
}

function syncRtc(){const n=new Date();return fetch('/api/time-sync?y='+n.getFullYear()+'&mo='+(n.getMonth()+1)+'&d='+n.getDate()+'&h='+n.getHours()+'&mi='+n.getMinutes()+'&s='+n.getSeconds()).catch(()=>{})}
async function init(){
  updateScheduleUI();
  await syncRtc();
  await loadCultures();
  await loadTrays();
  await updateStatus();
  await loadSparkData();
  setInterval(updateStatus,2500);
  setInterval(tickCountdown,1000);
  setInterval(loadTrays,12000);
  setInterval(loadJournal,12000);
  setInterval(()=>{if(state.view==='stats')loadHistory()},15000);
  setInterval(loadSparkData,300000);
}
window.addEventListener('resize',()=>{if(state.view==='stats'){loadHistory()}});
init();
</script></div></body></html>
)HTML";
  h.replace("__DATE__",formatDate(now));h.replace("__TIME__",formatTime(now));
  String times="[";
  for(int i=0;i<scheduleCount;i++){if(scheduleTimes[i].hour<0)continue;if(times!="[")times+=",";times+='"'+twoDigits(scheduleTimes[i].hour)+":"+twoDigits(scheduleTimes[i].minute)+'"';}
  times+="]";
  h.replace("__TIMES__",times);h.replace("__INTERVAL__",String(intervalDays));h.replace("__FILL__",String(fillDuration));h.replace("__SOAK__",String(soakDuration));h.replace("__DRAIN__",String(drainDuration));h.replace("__LONG__",String(longDrainDuration));h.replace("__LONGINT__",String(longDrainIntervalDays));h.replace("__HARD__",String(hardPumpTimeout));h.replace("__CL_ON__",String(coolerOnTemp,1));h.replace("__CL_OFF__",String(coolerOffTemp,1));h.replace("__CL_HON__",String(coolerOnHumidity,1));h.replace("__CL_HOFF__",String(coolerOffHumidity,1));
  return h;
}

// ============================================================
// API
// ============================================================

void sendOk(String msg="ok"){server.send(200,"application/json; charset=utf-8",String("{\"ok\":true,\"message\":\"")+escapeJson(msg)+"\"}");}

void apiCultures(){
  String j="[";
  for(int i=0;i<cultureCount;i++){
    if(i)j+=",";
    j+="{\"id\":"+String(cultures[i].id)+",\"name\":\""+escapeJson(cultures[i].name)+"\",\"days\":"+String(cultures[i].days)+"}";
  }
  j+="]";server.send(200,"application/json; charset=utf-8",j);
}

bool parseDateArg(const String& ds,DateTime& out){
  if(ds.length()!=10||ds[4]!='-'||ds[7]!='-')return false;
  int y=ds.substring(0,4).toInt(),m=ds.substring(5,7).toInt(),d=ds.substring(8,10).toInt();
  if(y<2024||y>2099||m<1||m>12||d<1||d>31)return false;
  out=DateTime(y,m,d,0,0,0);return true;
}

void apiCultureCreate(){
  if(cultureCount>=MAX_CULTURES){server.send(400,"application/json","{\"error\":\"Достигнут лимит культур\"}");return;}
  String n=server.arg("name");n.trim();int d=server.arg("days").toInt();
  if(!n.length()||d<1||d>60){server.send(400,"application/json","{\"error\":\"Некорректные данные\"}");return;}
  cultures[cultureCount++]={nextCultureId++,n,d};saveCultures();logEvent("Культуры","Создана культура: "+n);sendOk("Культура создана");
}

void apiCultureEdit(){
  int id=server.arg("id").toInt(),idx=findCultureIndex(id);
  if(idx<0){server.send(404,"application/json","{\"error\":\"Культура не найдена\"}");return;}
  String n=server.arg("name");n.trim();int d=server.arg("days").toInt();
  if(!n.length()||d<1||d>60){server.send(400,"application/json","{\"error\":\"Некорректные данные\"}");return;}
  String old=cultures[idx].name;cultures[idx].name=n;cultures[idx].days=d;saveCultures();logEvent("Культуры","Изменена культура: "+old+" → "+n);sendOk("Культура изменена");
}

void apiCultureDelete(){
  int id=server.arg("id").toInt(),idx=findCultureIndex(id);
  if(idx<0){server.send(404,"application/json","{\"error\":\"Культура не найдена\"}");return;}
  for(int i=0;i<trayCount;i++)if(trays[i].cultureId==id){server.send(400,"application/json","{\"error\":\"Нельзя удалить культуру с активными лотками\"}");return;}
  String n=cultures[idx].name;for(int i=idx;i<cultureCount-1;i++)cultures[i]=cultures[i+1];cultureCount--;saveCultures();logEvent("Культуры","Удалена культура: "+n);sendOk("Культура удалена");
}

void apiTrays(){
  DateTime now=rtc.now();String j="[";
  for(int i=0;i<trayCount;i++){
    int day,total,pct;String st=stageForTray(trays[i],now,day,total,pct);
    if(i)j+=",";
    j+="{\"id\":"+String(trays[i].id)+",\"cultureId\":"+String(trays[i].cultureId)+",\"culture\":\""+escapeJson(cultureNameById(trays[i].cultureId))+"\",\"sowDate\":\""+formatDate(trays[i].sowDate)+"\",\"day\":"+String(day)+",\"totalDays\":"+String(total)+",\"percent\":"+String(pct)+",\"status\":\""+escapeJson(st)+"\"}";
  }
  j+="]";server.send(200,"application/json; charset=utf-8",j);
}

void apiTrayCreate(){
  if(trayCount>=MAX_TRAYS){server.send(400,"application/json","{\"error\":\"Достигнут лимит лотков\"}");return;}
  int cid=server.arg("culture").toInt();DateTime dt;
  if(findCultureIndex(cid)<0||!parseDateArg(server.arg("date"),dt)){server.send(400,"application/json","{\"error\":\"Некорректные данные\"}");return;}
  int id=nextTrayId++;trays[trayCount++]={id,cid,dt};saveTrays();logEvent("Лотки","Создан лоток №"+String(id)+": "+cultureNameById(cid));sendOk("Лоток создан");
}

void apiTrayEdit(){
  int id=server.arg("id").toInt(),idx=findTrayIndex(id),cid=server.arg("culture").toInt();DateTime dt;
  if(idx<0){server.send(404,"application/json","{\"error\":\"Лоток не найден\"}");return;}
  if(findCultureIndex(cid)<0||!parseDateArg(server.arg("date"),dt)){server.send(400,"application/json","{\"error\":\"Некорректные данные\"}");return;}
  trays[idx].cultureId=cid;trays[idx].sowDate=dt;saveTrays();logEvent("Лотки","Изменён лоток №"+String(id));sendOk("Лоток изменён");
}

void apiTrayDelete(){
  int id=server.arg("id").toInt(),idx=findTrayIndex(id);
  if(idx<0){server.send(404,"application/json","{\"error\":\"Лоток не найден\"}");return;}
  for(int i=idx;i<trayCount-1;i++)trays[i]=trays[i+1];trayCount--;saveTrays();logEvent("Лотки","Удалён лоток №"+String(id));sendOk("Лоток удалён");
}

void apiTrayCollect(){
  int id=server.arg("id").toInt(),idx=findTrayIndex(id);
  if(idx<0){server.send(404,"application/json","{\"error\":\"Лоток не найден\"}");return;}
  String n=cultureNameById(trays[idx].cultureId);for(int i=idx;i<trayCount-1;i++)trays[i]=trays[i+1];trayCount--;saveTrays();logEvent("Лотки","Собран лоток №"+String(id)+": "+n);sendOk("Лоток собран");
}

void apiJournal(){
  String j="{\"events\":[";int start=eventCount==MAX_EVENTS?eventWriteIndex:0;
  for(int i=eventCount-1;i>=0;i--){int idx=(start+i)%MAX_EVENTS;if(i!=eventCount-1)j+=",";DateTime dt(events[idx].timestamp);j+="{\"date\":\""+formatDate(dt)+"\",\"time\":\""+formatTime(dt)+"\",\"type\":\""+escapeJson(events[idx].type)+"\",\"message\":\""+escapeJson(events[idx].message)+"\"}";}
  j+="]}";server.send(200,"application/json; charset=utf-8",j);
}

void apiJournalClear(){
  eventCount=0;eventWriteIndex=0;
  if(LittleFS.exists("/events.txt"))LittleFS.remove("/events.txt");
  File f=LittleFS.open("/events.txt","w");if(f)f.close();
  sendOk("Журнал очищен");
}

void apiWaterStart(){if(recoveryFault){server.send(423,"application/json","{\"error\":\"Авария: насосы заблокированы\"}");return;}if(cycleActive()){server.send(409,"application/json","{\"error\":\"Цикл уже выполняется\"}");return;}startWaterCycle(false,-1,true);sendOk("Цикл запущен");}
void apiLongDrain(){if(recoveryFault){server.send(423,"application/json","{\"error\":\"Авария: насосы заблокированы\"}");return;}if(cycleActive()){server.send(409,"application/json","{\"error\":\"Контур занят\"}");return;}startLongDrain(false);sendOk("Профилактический слив запущен");}

void apiWaterStop(){stopWaterCycle(true);sendOk("Цикл остановлен");}
void apiRecoveryReset(){
  if(waterState==WATER_LONG_DRAINING || recoveryNeeded || recoveryFault) skipLongDrainToday();
  recoveryFault=false;
  recoveryCount=0;
  recoveryNeeded=false;
  recoveryResumePump=false;
  recoveryDrainActive=false;
  cycleAutomatic=false;
  cycleLongDrain=false;
  cycleScheduleIndex=-1;
  allWaterRelaysOff();
  waterState=WATER_IDLE;
  pumpPersistenceActive=false;
  pumpStartedUnix=0;
  pumpPlannedEndUnix=0;
  pumpDuration=0;
  persistActiveState();
  saveWaterState();
  logEvent("Система","Авария сброшена вручную");
  sendOk("Авария сброшена");
}

bool parseUInt32Arg(const String& value, uint32_t& out){
  String v=value;v.trim();
  if(!v.length())return false;
  for(size_t i=0;i<v.length();i++)if(v[i]<'0'||v[i]>'9')return false;
  unsigned long long n=strtoull(v.c_str(),nullptr,10);
  if(n>4294967295ULL)return false;
  out=(uint32_t)n;
  return true;
}

void apiWaterConfig(){
  struct U32Field { const char* key; uint32_t* value; };
  U32Field fields[]={
    {"fill",&fillDuration},{"soak",&soakDuration},{"drain",&drainDuration},
    {"long",&longDrainDuration},
    {"hard",&hardPumpTimeout}
  };
  for(auto &f:fields){
    if(!server.hasArg(f.key))continue;
    uint32_t v;
    if(!parseUInt32Arg(server.arg(f.key),v)){
      server.send(400,"application/json",String("{\"error\":\"Некорректное значение: ")+f.key+"\"}");
      return;
    }
    *f.value=v;
  }
  if(server.hasArg("longInt"))longDrainIntervalDays=max(0L,server.arg("longInt").toInt());
  minWaterIntervalMinutes=0;
  saveConfig();
  sendOk("Параметры полива сохранены");
}

void apiClimateManual(){
  bool on=server.arg("on").toInt()!=0;
  coolerAuto=false;
  saveConfig();
  setCooler(on);
  logEvent("Климат",on?"Вентилятор включён вручную":"Вентилятор выключен вручную");
  sendOk(on?"Вентилятор включён":"Вентилятор выключен");
}

void apiClimateConfig(){
  coolerAuto=server.arg("auto").toInt()!=0;
  coolerOnTemp=server.arg("on").toFloat();
  coolerOffTemp=server.arg("off").toFloat();
  coolerOnHumidity=server.arg("humOn").toFloat();
  coolerOffHumidity=server.arg("humOff").toFloat();
  highHumidityVent=server.hasArg("humEnabled")?server.arg("humEnabled").toInt()!=0:true;
  if(!isfinite(coolerOnTemp))coolerOnTemp=23.0f;
  if(!isfinite(coolerOffTemp))coolerOffTemp=21.5f;
  if(!isfinite(coolerOnHumidity))coolerOnHumidity=70.0f;
  if(!isfinite(coolerOffHumidity))coolerOffHumidity=65.0f;
  if(coolerOffTemp>=coolerOnTemp)coolerOffTemp=coolerOnTemp-0.5f;
  if(coolerOffHumidity>=coolerOnHumidity)coolerOffHumidity=coolerOnHumidity-1.0f;
  saveConfig();
  if(!coolerAuto)setCooler(false);
  sendOk("Настройки климата сохранены");
}

void apiSchedule(){
  if(server.hasArg("interval"))intervalDays=max(0L,server.arg("interval").toInt());
  WaterTime ns[MAX_SCHEDULES];
  for(int i=0;i<MAX_SCHEDULES;i++)ns[i]={-1,-1};
  int c=0;
  for(int i=0;i<MAX_SCHEDULES;i++){
    String k="t"+String(i);
    if(!server.hasArg(k))continue;
    String v=server.arg(k);
    int p=v.indexOf(':');
    if(p<0)continue;
    int hh=v.substring(0,p).toInt(),mm=v.substring(p+1).toInt();
    if(hh<0||hh>23||mm<0||mm>59)continue;
    ns[c].hour=hh;ns[c].minute=mm;c++;
    if(c>=MAX_SCHEDULES)break;
  }
  if(c<1){server.send(400,"application/json","{\"error\":\"Нужно хотя бы одно время\"}");return;}
  scheduleCount=c;for(int i=0;i<MAX_SCHEDULES;i++)scheduleTimes[i]=ns[i];
  for(int i=0;i<MAX_SCHEDULES;i++)lastTriggeredDateKey[i]=-1;
  saveSchedule();sendOk("Расписание сохранено");
}

void apiHistoryClear(){historyCount=0;historyWriteIndex=0;lastHistorySave=millis();if(LittleFS.exists("/history.bin"))LittleFS.remove("/history.bin");sendOk("Измерения очищены");}

void apiHistory(){
  int hours=server.hasArg("hours")?server.arg("hours").toInt():24;
  if(hours<1)hours=24;if(hours>168)hours=168;
  uint32_t cutoff=rtc.now().unixtime()-(uint32_t)hours*3600UL;
  int buckets=hours<=24?96:168;
  uint32_t bucketSeconds=((uint32_t)hours*3600UL)/buckets;
  if(bucketSeconds<300)bucketSeconds=300;
  double sumT=0,sumH=0;float minT=1000,maxT=-1000,minH=1000,maxH=-1000;int total=0;
  String j="{\"samples\":[";bool first=true;
  int start=historyCount==MAX_HISTORY?historyWriteIndex:0;
  for(int b=0;b<buckets;b++){
    uint32_t bs=cutoff+(uint32_t)b*bucketSeconds,be=bs+bucketSeconds;
    double bt=0,bh=0;int bc=0;uint32_t lastTs=0;
    for(int n=0;n<historyCount;n++){
      int idx=(start+n)%MAX_HISTORY;SensorSample&s=historySamples[idx];
      if(s.timestamp<bs||s.timestamp>=be)continue;
      float t=s.temperature10/10.0f,h=s.humidity10/10.0f;
      bt+=t;bh+=h;bc++;lastTs=s.timestamp;
      sumT+=t;sumH+=h;total++;
      if(t<minT)minT=t;if(t>maxT)maxT=t;if(h<minH)minH=h;if(h>maxH)maxH=h;
    }
    if(bc){
      if(!first)j+=",";first=false;
      j+="{\"timestamp\":"+String(lastTs)+",\"temperature\":"+String((float)(bt/bc),1)+",\"humidity\":"+String((float)(bh/bc),1)+"}";
    }
  }
  j+="],\"count\":"+String(total);
  if(total){
    j+=",\"avgTemperature\":"+String((float)(sumT/total),1)+",\"avgHumidity\":"+String((float)(sumH/total),1);
    j+=",\"minTemperature\":"+String(minT,1)+",\"maxTemperature\":"+String(maxT,1);
    j+=",\"minHumidity\":"+String(minH,1)+",\"maxHumidity\":"+String(maxH,1);
  }
  j+="}";
  server.send(200,"application/json; charset=utf-8",j);
}

void apiStatus(){
  readSensors();DateTime now=rtc.now();int ready=0;
  for(int i=0;i<trayCount;i++){int d,t,p;if(stageForTray(trays[i],now,d,t,p)=="Готов к сбору")ready++;}

  String detail=waterStateName();
  if(waterState==WATER_IDLE)detail="Ожидание";
  else if(waterState==WATER_FILLING)detail="Заполнение";
  else if(waterState==WATER_DRAINING)detail="Слив";
  else if(waterState==WATER_LONG_DRAINING)detail=cycleLongDrain?"Профилактический слив":"Слив";
  else if(waterState==WATER_SOAKING)detail="Выдержка";
  if(recoveryFault)detail="Авария: насосы заблокированы";

  String lastWateringDisplay="—";
  if(lastWateringDateTime.year()>=2024){
    lastWateringDisplay=formatDate(lastWateringDateTime)+" · "+formatTime(lastWateringDateTime);
  } else if(lastWateringDate!="--.--.----" && lastWateringTime!="--:--"){
    lastWateringDisplay=lastWateringDate+" · "+lastWateringTime;
  }

  long cycleRemaining=-1;
  if(cycleActive()){
    uint32_t elapsed=(uint32_t)((millis()-waterStateStarted)/1000UL);
    uint32_t total=0;
    switch(waterState){
      case WATER_FILLING: total=fillDuration; break;
      case WATER_SOAKING: total=soakDuration; break;
      case WATER_DRAINING: total=drainDuration; break;
      case WATER_LONG_DRAINING: total=recoveryDrainActive?RECOVERY_DRAIN_DURATION:longDrainDuration; break;
      default: break;
    }
    cycleRemaining=(total>elapsed)?(long)(total-elapsed):0;
  }

  String j="{";
  j+="\"temperature\":"+(isnan(temperature)?String("null"):String(temperature,1));
  j+=",\"humidity\":"+(isnan(humidity)?String("null"):String(humidity,1));
  j+=",\"coolerRunning\":"+(coolerRunning?String("true"):String("false"));
  j+=",\"coolerAuto\":"+(coolerAuto?String("true"):String("false"));
  j+=",\"coolerOnTemp\":"+String(coolerOnTemp,1);
  j+=",\"coolerOffTemp\":"+String(coolerOffTemp,1);
  j+=",\"coolerOnHumidity\":"+String(coolerOnHumidity,1);
  j+=",\"coolerOffHumidity\":"+String(coolerOffHumidity,1);
  j+=",\"highHumidityVent\":"+(highHumidityVent?String("true"):String("false"));
  j+=",\"waterState\":\""+escapeJson(waterStateName())+"\"";
  j+=",\"cyclePhase\":\""+escapeJson(detail)+"\"";
  j+=",\"cycleDetail\":\""+escapeJson(detail)+"\"";
  j+=",\"cycleRemaining\":"+String(cycleRemaining);
  j+=",\"recoveryFault\":"+(recoveryFault?String("true"):String("false"));
  j+=",\"recoveryCount\":"+String(recoveryCount);
  j+=",\"time\":\""+formatTime(now)+"\"";
  j+=",\"date\":\""+formatDate(now)+"\"";
  j+=",\"lastWatering\":\""+escapeJson(lastWateringDisplay)+"\"";
  j+=",\"nextWatering\":\""+escapeJson(getNextWatering(now))+"\"";
  j+=",\"scheduleInterval\":"+String(intervalDays);
  j+=",\"longDrainDue\":"+(longDrainDue(now)?String("true"):String("false"));
  j+=",\"trayCount\":"+String(trayCount);
  j+=",\"readyCount\":"+String(ready)+"}";
  server.send(200,"application/json; charset=utf-8",j);
}

void apiTimeSync(){
  if(!server.hasArg("y"))return server.send(400,"text/plain","Missing time");
  int y=server.arg("y").toInt(),mo=server.arg("mo").toInt(),d=server.arg("d").toInt();
  int h=server.arg("h").toInt(),mi=server.arg("mi").toInt(),s=server.arg("s").toInt();
  if(y<2024||y>2099||mo<1||mo>12||d<1||d>31||h<0||h>23||mi<0||mi>59||s<0||s>59)
    return server.send(400,"text/plain","Invalid time");
  rtc.adjust(DateTime(y,mo,d,h,mi,s));
  server.send(200,"text/plain","OK");
}

// ============================================================
// SETUP / LOOP
// ============================================================

void setup(){
  Serial.begin(115200);
  esp_task_wdt_init(8, true);
  esp_task_wdt_add(NULL);
  pinMode(DRAIN_PUMP_PIN,OUTPUT);pinMode(FILL_PUMP_PIN,OUTPUT);pinMode(COOLER_PIN,OUTPUT);
  allWaterRelaysOff();setCooler(false);
  Wire.begin();lcd.init();lcd.backlight();lcd.clear();dht.begin();
  if(!rtc.begin()){Serial.println("RTC не найден");}
  else if(rtc.lostPower()||rtc.now().year()<2024){rtc.adjust(DateTime(2026,9,13,3,0,0));}
  loadConfig();loadSchedule();loadWaterState();
  if(LittleFS.begin(true)){fsReady=true;ensureFiles();loadCultures();loadTrays();loadHistory();loadEvents();logEvent("Система","Контроллер запущен");}
  WiFi.mode(WIFI_AP);WiFi.softAP(ssid,password);
  Serial.print("IP: ");Serial.println(WiFi.softAPIP());
  server.on("/",HTTP_GET,[](){server.send(200,"text/html; charset=utf-8",rootPage());});
  server.on("/manifest.json",HTTP_GET,[](){server.send_P(200,"application/manifest+json",PWA_MANIFEST);});
  server.on("/icon.svg",HTTP_GET,[](){server.send_P(200,"image/svg+xml",PWA_ICON);});
  server.on("/api/status",HTTP_GET,apiStatus);server.on("/api/time-sync",HTTP_GET,apiTimeSync);
  server.on("/api/cultures",HTTP_GET,apiCultures);
  server.on("/api/culture/create",HTTP_GET,apiCultureCreate);
  server.on("/api/culture/edit",HTTP_GET,apiCultureEdit);
  server.on("/api/culture/delete",HTTP_GET,apiCultureDelete);
  server.on("/api/trays",HTTP_GET,apiTrays);
  server.on("/api/tray/create",HTTP_GET,apiTrayCreate);
  server.on("/api/tray/edit",HTTP_GET,apiTrayEdit);
  server.on("/api/tray/delete",HTTP_GET,apiTrayDelete);
  server.on("/api/tray/collect",HTTP_GET,apiTrayCollect);
  server.on("/api/journal",HTTP_GET,apiJournal);
  server.on("/api/journal/clear",HTTP_GET,apiJournalClear);
  server.on("/api/water/start",HTTP_GET,apiWaterStart);
  server.on("/api/water/long-drain",HTTP_GET,apiLongDrain);
  server.on("/api/water/stop",HTTP_GET,apiWaterStop);
  server.on("/api/recovery/reset",HTTP_GET,apiRecoveryReset);
  server.on("/api/water/config",HTTP_GET,apiWaterConfig);
  server.on("/api/climate/config",HTTP_GET,apiClimateConfig);
  server.on("/api/climate/manual",HTTP_GET,apiClimateManual);
  server.on("/api/schedule",HTTP_GET,apiSchedule);
  server.on("/api/history",HTTP_GET,apiHistory);
  server.on("/api/history/clear",HTTP_GET,apiHistoryClear);
  server.onNotFound([](){server.send(404,"text/plain; charset=utf-8","Страница не найдена");});
  server.begin();
  allWaterRelaysOff();
  setCooler(false);
  if(recoveryNeeded) startRecovery();
  delay(1000);
}

void loop(){
  esp_task_wdt_reset();
  server.handleClient();
  readSensors();
  updateCooler();
  updateWaterCycle();
  checkSchedule();
  checkLongDrainSchedule();
  updateLCD();
  if(millis()-lastHistorySave>=300000UL){
    lastHistorySave=millis();
    addHistorySample();
    saveHistory();
  }
}