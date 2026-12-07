// I2R_PLC_IoT: I2R_PLC(입출력, 규칙 엔진)와 I2R_IoT(Wi-Fi, MQTT, i2r 프로토콜)를 잇는 브리지
//
//   #include <I2R_PLC_IoT.h>
//   I2R_PLC     plc(I2R_03);
//   I2R_Rules   rules(plc);
//   I2R_PLC_IoT iot(plc, rules);
//   void setup() { iot.begin(); }
//   void loop()  { iot.update(); }   // plc.update(), rules.update()를 따로 부르지 않는다
//
// 프로토콜 원본: https://github.com/kdi6033/i2r-server/blob/main/protocol.md (6장 PLC 명령, 8장 보드끼리)
// 정답(가상 보드): i2r-server/sim/board.py. 값 검사 순서와 오류 이름을 그대로 따른다.
//
// 맡는 일
//   들어옴  so → plc.output(),  bio, sch, bs → I2R_Rules (번호: JSON 0부터 → 엔진 1부터)
//   나감    상태(in, out, 보정된 temp, humi)는 I2R_Link가 바뀔 때 보냄. 다른 보드 규칙은 so를 in 토픽으로
//   목록    한 줄씩 0.2초 간격 (delay 없이 update()에서)
//   저장    규칙과 보정값을 NVS("i2r_rules")에 저장, 켤 때 번호 그대로 되살림
//   시계    I2R_Time(NTP, st)을 시간표 시계로 넘김
//
// 헤더 하나로만 만든다. .cpp로 두면 이 파일을 쓰지 않는 예제도 I2R_IoT가 없을 때 컴파일에 실패한다.
// 필요한 라이브러리: I2R_IoT (>= 0.3.0), PubSubClient, ArduinoJson 7

#ifndef I2R_PLC_IOT_H
#define I2R_PLC_IOT_H

#include <Arduino.h>
#include <Preferences.h>
#include <I2R_IoT.h>
#include "I2R_PLC.h"
#include "I2R_Rules.h"

class I2R_PLC_IoT {
 public:
  static const unsigned long LIST_GAP_MS = 200;   // 목록 줄 사이 (protocol.md 6.2)
  static const unsigned long SAVE_AFTER_MS = 2000; // 바뀐 뒤 이만큼 조용하면 한 번 저장
  static const uint8_t SAVE_VERSION = 1;

  I2R_PLC_IoT(I2R_PLC &plc, I2R_Rules &rules) : _plc(plc), _rules(rules), _link(_net, &_time) { _self = this; }

  // ---- setup() 전에, 또는 begin() 전에 ----
  void setVersion(const char *ver) { _ver = ver; }  // hello의 ver (기본: 라이브러리 버전)
  void setLed(bool on) { _ledOn = on; }             // 보드 LED로 접속 상태 표시 (기본 켜짐)

  // ---- 안쪽 객체 (더 하고 싶은 사람용) ----
  I2R_Net &net() { return _net; }
  I2R_Link &link() { return _link; }
  I2R_Time &time() { return _time; }

  void begin() {
    Serial.begin(115200);
    _plc.begin();  // 출력은 모두 꺼진 상태에서 시작
    if (_ledOn) _plc.led(true);
    _rules.begin();
    _time.begin();

    _link.setBoard(_plc.type(), _ver, _plc.inputCount(), _plc.outputCount());
    if (hasSensor()) {
      _link.addSensor("temp", 0.2);  // 온도 0.2도, 습도 1% 바뀌면 상태를 보냄 (protocol.md 4.1)
      _link.addSensor("humi", 1.0);
    }
    _link.onState(stateThunk);
    _link.onCommand(cmdThunk);
    _link.begin();
    _net.begin();  // 기다리지 않는다. Wi-Fi가 없어도 PLC와 규칙은 돈다

    _rules.setSelf(_net.mac().c_str());
    _rules.setClock(clockThunk);
    _rules.onRemote(remoteThunk);
    _rules.onChange(changeThunk);
    load();

    Serial.printf("[I2R_PLC_IoT] 보드 %s, MAC %s\n", _plc.type(), _net.mac().c_str());
    if (!_net.configured()) Serial.println("[I2R_PLC_IoT] Wi-Fi 설정이 없습니다. USB로 si를 보내세요.");
  }

  // loop()에서 매번. PLC 제어가 먼저, 통신은 기다리지 않는다
  void update() {
    _plc.update();
    _rules.update();
    _time.update();
    _net.update();
    _link.update();
    sendListLine();
    if (_saveAt && millis() - _saveAt >= SAVE_AFTER_MS) save();
    updateLed();
  }

  bool hasSensor() const { return _plc.board() == I2R_03; }

 private:
  // ---------------------------------------------------------------- 상태
  I2R_PLC &_plc;
  I2R_Rules &_rules;
  I2R_Net _net;
  I2R_Time _time;
  I2R_Link _link;
  const char *_ver = "1.1.0";
  bool _ledOn = true;
  bool _restoring = false;
  unsigned long _saveAt = 0;

  inline static I2R_PLC_IoT *_self = nullptr;
  static void stateThunk(JsonObject s) { _self->fillState(s); }
  static bool cmdThunk(const char *c, JsonObjectConst j, JsonVariantConst id) { return _self->onCommand(c, j, id); }
  static bool clockThunk(uint32_t &sec, uint8_t &wday) { return _self->clock(sec, wday); }
  static void remoteThunk(const I2R_Target &t, uint32_t du, uint16_t si) { _self->sendRemote(t, du, si); }
  static void changeThunk(I2R_RuleKind, uint8_t) { if (!_self->_restoring) _self->_saveAt = millis() | 1; }

  // ---------------------------------------------------------------- 값 검사 (board.py와 같음)
  static bool isInt(JsonVariantConst v) { return I2R_Link::isInt(v); }
  static bool isNum(JsonVariantConst v) { return I2R_Link::isNum(v); }
  static bool isOnOff(JsonVariantConst v) { return I2R_Link::isOnOff(v); }
  static bool onOff(JsonVariantConst v) { return I2R_Link::onOff(v); }
  // 초: 숫자 0 ~ 86400, 없으면 0 (board.py _is_sec)
  static bool sec(JsonVariantConst v, uint32_t &out) {
    if (v.isNull()) { out = 0; return true; }
    if (!isNum(v)) return false;
    float x = v.as<float>();
    if (x < 0 || x > I2R_MAX_SEC) return false;
    out = (uint32_t)lroundf(x);
    return true;
  }
  static JsonVariantConst siOf(JsonObjectConst j) { return j["sI"].isNull() ? j["si"] : j["sI"]; }

  void err(const char *c, const char *code, JsonVariantConst id) { _link.sendErr(c, code, id); }

  // 대상 하나 읽기: ps[k] = {"m","n","v"}. m이 비면 이 보드. 형식이 틀리면 bad_v, 이 보드의 없는 출력이면 bad_n
  const char *readTarget(JsonVariantConst p, I2R_Target &t) {
    if (!p.is<JsonObjectConst>()) return "bad_v";
    JsonVariantConst m = p["m"], n = p["n"], v = p["v"];
    const char *mac = m.is<const char *>() ? m.as<const char *>() : "";
    if (!m.isNull() && !m.is<const char *>()) return "bad_v";
    if (!isInt(n) || n.as<long>() < 0 || n.as<long>() > 254 || !isOnOff(v)) return "bad_v";
    bool local = !*mac || _net.mac().equalsIgnoreCase(mac);
    if (local && n.as<long>() >= _plc.outputCount()) return "bad_n";
    t = local ? I2R_Target::local(n.as<long>() + 1, onOff(v)) : I2R_Target::remote(mac, n.as<long>() + 1, onOff(v));
    return nullptr;
  }

  uint8_t totalInputRules() const {
    uint8_t s = 0;
    for (uint8_t in = 1; in <= _plc.inputCount(); in++) s += _rules.inputCount(in);
    return s;
  }
  uint8_t totalSlots() const {
    uint8_t s = 0;
    for (uint8_t o = 1; o <= _plc.outputCount(); o++) s += _rules.scheduleCount(o);
    return s;
  }
  uint8_t totalSensorRules() const { return _rules.sensorCount(I2R_TEMP) + _rules.sensorCount(I2R_HUMI); }

  // ---------------------------------------------------------------- 상태 메시지
  void fillState(JsonObject s) {
    JsonArray in = s["in"].to<JsonArray>();
    for (uint8_t n = 1; n <= _plc.inputCount(); n++) in.add(_plc.input(n) ? 1 : 0);
    JsonArray out = s["out"].to<JsonArray>();
    for (uint8_t n = 1; n <= _plc.outputCount(); n++) out.add(_plc.outputState(n) ? 1 : 0);
    if (hasSensor()) {  // 보정된 값. 못 읽으면 빼고 보낸다 (protocol.md 4.1)
      float t = _rules.value(I2R_TEMP), h = _rules.value(I2R_HUMI);
      if (!isnan(t)) s["temp"] = t;
      if (!isnan(h)) s["humi"] = h;
    }
  }

  // ---------------------------------------------------------------- 명령
  bool onCommand(const char *c, JsonObjectConst j, JsonVariantConst id) {
    if (!strcmp(c, "so")) { cmdSo(j, id); return true; }
    if (!strcmp(c, "bio")) { cmdBio(j, id); return true; }
    if (!strcmp(c, "sch")) { cmdSch(j, id); return true; }
    if (!strcmp(c, "bs")) { cmdBs(j, id); return true; }
    return false;  // I2R_Link가 err unknown
  }

  // so: {"c":"so","m","n":0,"v":1,"d":5} (protocol.md 6.1)
  void cmdSo(JsonObjectConst j, JsonVariantConst id) {
    JsonVariantConst n = j["n"], v = j["v"];
    if (!isInt(n) || n.as<long>() < 0 || n.as<long>() >= _plc.outputCount()) return err("so", "bad_n", id);
    if (!isOnOff(v)) return err("so", "bad_v", id);
    uint32_t d;
    if (!sec(j["d"], d)) return err("so", "bad_v", id);
    bool on = onOff(v);
    _plc.output(n.as<long>() + 1, on, on ? d : 0);  // 같은 출력의 자동 끄기 예약은 취소된다
    _link.sendState(id);
  }

  // bio (protocol.md 6.2): n = 입력 번호(0부터)
  void cmdBio(JsonObjectConst j, JsonVariantConst id) {
    const char *o = j["o"] | "";
    if (strcmp(o, "insert") && strcmp(o, "list") && strcmp(o, "delete") && strcmp(o, "deleteAll"))
      return err("bio", "bad_o", id);
    JsonVariantConst n = j["n"];
    if (!isInt(n) || n.as<long>() < 0 || n.as<long>() >= _plc.inputCount()) return err("bio", "bad_n", id);
    uint8_t in = n.as<long>() + 1;

    if (!strcmp(o, "insert")) {
      JsonVariantConst tr = j["tr"];
      uint32_t d, du;
      if (!isOnOff(tr) || !sec(j["d"], d) || !sec(j["du"], du)) return err("bio", "bad_v", id);
      JsonArrayConst ps = j["ps"].as<JsonArrayConst>();
      if (ps.isNull() || ps.size() == 0 || ps.size() > I2R_MAX_INPUT_RULES) return err("bio", "bad_v", id);
      I2R_Target t[I2R_MAX_INPUT_RULES];
      uint8_t k = 0;
      for (JsonVariantConst p : ps) {  // 모두 검사한 뒤에 넣는다 (하나라도 틀리면 하나도 넣지 않음)
        const char *e = readTarget(p, t[k++]);
        if (e) return err("bio", e, id);
      }
      if (totalInputRules() + k > I2R_MAX_INPUT_RULES) return err("bio", "full", id);
      for (uint8_t i = 0; i < k; i++) _rules.addInput(in, onOff(tr), d, du, t[i]);
      return;  // 답 없음. 화면이 list로 다시 묻는다
    }
    if (!strcmp(o, "list")) return startList(LIST_BIO, in);
    if (!strcmp(o, "delete")) {
      JsonVariantConst si = siOf(j);
      if (!isInt(si) || _rules.removeInput(in, si.as<long>()) != I2R_OK) return err("bio", "bad_si", id);
      return;
    }
    _rules.clearInput(in);
  }

  // sch (protocol.md 6.3): pi = 출력 번호(0부터)
  void cmdSch(JsonObjectConst j, JsonVariantConst id) {
    const char *o = j["o"] | "";
    if (strcmp(o, "insert") && strcmp(o, "list") && strcmp(o, "delete") && strcmp(o, "deleteAll"))
      return err("sch", "bad_o", id);
    JsonVariantConst pi = j["pi"];
    if (!isInt(pi) || pi.as<long>() < 0 || pi.as<long>() >= _plc.outputCount()) return err("sch", "bad_n", id);
    uint8_t out = pi.as<long>() + 1;

    if (!strcmp(o, "insert")) {
      JsonVariantConst st = j["start"], en = j["end"];
      const char *rm = j["rm"] | "daily";
      if (!isInt(st) || !isInt(en) || st.as<long>() < 0 || st.as<long>() >= 86400 || en.as<long>() < 0 ||
          en.as<long>() >= 86400 || (strcmp(rm, "daily") && strcmp(rm, "weekly")))
        return err("sch", "bad_v", id);
      if (st.as<long>() == en.as<long>()) return err("sch", "bad_v", id);  // 시작 = 끝은 막는다
      int8_t days[7];
      uint8_t nd = 0;
      if (!strcmp(rm, "weekly")) {
        JsonVariantConst dw = j["dw"];
        if (dw.isNull()) days[nd++] = 0;  // board.py: dw 기본값 0
        else if (dw.is<JsonArrayConst>()) {
          JsonArrayConst a = dw.as<JsonArrayConst>();
          if (a.size() == 0 || a.size() > 7) return err("sch", "bad_v", id);
          for (JsonVariantConst d : a) {
            if (!isInt(d) || d.as<long>() < 0 || d.as<long>() > 6) return err("sch", "bad_v", id);
            days[nd++] = d.as<long>();
          }
        } else if (isInt(dw) && dw.as<long>() >= 0 && dw.as<long>() <= 6) days[nd++] = dw.as<long>();
        else return err("sch", "bad_v", id);
      } else {
        days[nd++] = -1;  // 매일
      }
      if (totalSlots() + nd > I2R_MAX_SLOTS) return err("sch", "full", id);
      for (uint8_t i = 0; i < nd; i++) _rules.addSchedule(out, st.as<long>(), en.as<long>(), days[i]);
      return startList(LIST_SCH, out);
    }
    if (!strcmp(o, "list")) return startList(LIST_SCH, out);
    if (!strcmp(o, "delete")) {
      JsonVariantConst si = siOf(j);
      if (!isInt(si) || si.as<long>() < 0 || si.as<long>() > 255 || _rules.removeSchedule(out, si.as<long>()) != I2R_OK)
        return err("sch", "bad_si", id);
      return startList(LIST_SCH, out);
    }
    _rules.clearSchedule(out);
  }

  // 센서 이름: temp, humi (temperature, humidity도 받음). 모르면 false
  static bool sensorOf(const char *ts, I2R_Sensor &s) {
    if (!strcmp(ts, "temp") || !strcmp(ts, "temperature")) { s = I2R_TEMP; return true; }
    if (!strcmp(ts, "humi") || !strcmp(ts, "humidity")) { s = I2R_HUMI; return true; }
    return false;
  }

  // bs (protocol.md 6.4)
  void cmdBs(JsonObjectConst j, JsonVariantConst id) {
    const char *o = j["o"] | "";
    if (!strcmp(o, "calibration")) o = "cali";
    if (strcmp(o, "insert") && strcmp(o, "list") && strcmp(o, "delete") && strcmp(o, "deleteAll") && strcmp(o, "cali"))
      return err("bs", "bad_o", id);
    I2R_Sensor sensor;
    if (!sensorOf(j["ts"] | "", sensor) || !hasSensor()) return err("bs", "bad_ts", id);  // 센서 없는 보드도 bad_ts

    if (!strcmp(o, "insert")) {
      JsonVariantConst tr = j["tr"], tv = j["tv"];
      uint32_t d, du;
      if (!isOnOff(tr) || !sec(j["d"], d) || !sec(j["du"], du)) return err("bs", "bad_v", id);
      if (!isNum(tv) || tv.as<float>() < -40 || tv.as<float>() > 100) return err("bs", "bad_v", id);
      JsonArrayConst ps = j["ps"].as<JsonArrayConst>();
      if (ps.isNull() || ps.size() != 1) return err("bs", "bad_v", id);  // 대상은 하나만
      I2R_Target t;
      const char *e = readTarget(ps[0], t);
      if (e) return err("bs", e, id);
      if (totalSensorRules() >= I2R_MAX_SENSOR_RULES) return err("bs", "full", id);
      _rules.addSensor(sensor, onOff(tr), tv.as<float>(), d, du, t);
      return;  // 답 없음
    }
    if (!strcmp(o, "list")) return startList(LIST_BS, sensor);
    if (!strcmp(o, "delete")) {
      JsonVariantConst si = siOf(j);
      if (!isInt(si) || _rules.removeSensor(sensor, si.as<long>()) != I2R_OK) return err("bs", "bad_si", id);
      return;
    }
    if (!strcmp(o, "deleteAll")) { _rules.clearSensor(sensor); return; }
    // cali: 지금 값이 v가 되도록
    JsonVariantConst v = j["v"];
    if (!isNum(v) || v.as<float>() < -40 || v.as<float>() > 100) return err("bs", "bad_v", id);
    if (_rules.calibrate(sensor, v.as<float>()) != I2R_OK) return err("bs", "bad_v", id);  // 센서를 못 읽음
    _link.sendState(id);  // 보정된 값으로 바로
  }

  // ---------------------------------------------------------------- 목록 (한 줄씩, 0.2초 간격)
  enum ListKind : uint8_t { LIST_BIO, LIST_SCH, LIST_BS };
  struct ListJob { ListKind kind; uint8_t key; uint8_t next; uint8_t total; };
  static const uint8_t MAX_JOBS = 8;
  ListJob _jobs[MAX_JOBS];
  uint8_t _nJobs = 0;
  unsigned long _lastLine = 0;

  uint8_t countOf(ListKind kind, uint8_t key) const {
    if (kind == LIST_BIO) return _rules.inputCount(key);
    if (kind == LIST_SCH) return _rules.scheduleCount(key);
    return _rules.sensorCount((I2R_Sensor)key);
  }

  void startList(ListKind kind, uint8_t key) {
    for (uint8_t i = 0; i < _nJobs; i++)  // 같은 목록을 이미 보내는 중이면 처음부터 다시
      if (_jobs[i].kind == kind && _jobs[i].key == key) { _jobs[i].next = 0; _jobs[i].total = countOf(kind, key); return; }
    if (_nJobs >= MAX_JOBS) return;
    uint8_t total = countOf(kind, key);
    if (total == 0) return;  // 규칙이 없으면 답 없음
    _jobs[_nJobs++] = {kind, key, 0, total};
  }

  void sendListLine() {
    if (!_nJobs || millis() - _lastLine < LIST_GAP_MS) return;
    if (!_net.mqttConnected()) return;
    _lastLine = millis();
    ListJob &job = _jobs[0];
    JsonDocument doc;
    bool ok = false;
    if (job.kind == LIST_BIO) {
      I2R_InputRule r;
      if ((ok = _rules.inputAt(job.key, job.next, r))) {
        doc["c"] = "bio"; doc["o"] = "list"; doc["m"] = _net.mac(); doc["n"] = job.key - 1;
        JsonObject p = doc["ps"].add<JsonObject>();
        p["tr"] = r.when ? 1 : 0; p["d"] = r.delaySec; p["du"] = r.durSec;
        p["m"] = r.target.isLocal() ? _net.mac().c_str() : r.target.mac;
        p["n"] = r.target.out - 1; p["v"] = r.target.on ? 1 : 0; p["sI"] = r.si;
      }
    } else if (job.kind == LIST_SCH) {
      I2R_Slot s;
      if ((ok = _rules.scheduleAt(job.key, job.next, s))) {
        doc["c"] = "sch"; doc["o"] = "list"; doc["m"] = _net.mac(); doc["pi"] = job.key - 1;
        doc["index"] = job.next; doc["start"] = s.startSec; doc["end"] = s.endSec;
        doc["rm"] = s.weekday < 0 ? "daily" : "weekly"; doc["dw"] = s.weekday;
        char pn[8];
        snprintf(pn, sizeof(pn), "%u/%u", job.next + 1, job.total);
        doc["pn"] = pn;
      }
    } else {
      I2R_SensorRule r;
      if ((ok = _rules.sensorAt((I2R_Sensor)job.key, job.next, r))) {
        doc["c"] = "bs"; doc["o"] = "list"; doc["m"] = _net.mac();
        doc["ts"] = r.sensor == I2R_TEMP ? "temp" : "humi";
        doc["tr"] = r.rising ? 1 : 0; doc["tv"] = r.level; doc["du"] = r.durSec; doc["d"] = r.delaySec; doc["sI"] = r.si;
        JsonObject p = doc["ps"].add<JsonObject>();
        p["m"] = r.target.isLocal() ? _net.mac().c_str() : r.target.mac;
        p["n"] = r.target.out - 1; p["v"] = r.target.on ? 1 : 0;
      }
    }
    if (ok) _link.send(doc);
    if (!ok || ++job.next >= job.total) {  // 이 목록은 끝. 다음 목록으로
      for (uint8_t i = 1; i < _nJobs; i++) _jobs[i - 1] = _jobs[i];
      _nJobs--;
    }
  }

  // ---------------------------------------------------------------- 시계, 다른 보드
  bool clock(uint32_t &secOfDay, uint8_t &wday) {
    if (!_time.valid()) return false;  // 시간이 맞기 전에는 시간표를 쉰다
    struct tm t;
    _time.local(t);
    secOfDay = t.tm_hour * 3600UL + t.tm_min * 60UL + t.tm_sec;
    wday = t.tm_wday;
    return true;
  }

  // 다른 보드 대상: {"c":"so","m":대상,"n","v","d":du,"sI"}를 같은 그룹 in 토픽으로 (protocol.md 8장)
  void sendRemote(const I2R_Target &t, uint32_t du, uint16_t si) {
    JsonDocument doc;
    doc["c"] = "so";
    doc["m"] = t.mac;
    doc["n"] = t.out - 1;
    doc["v"] = t.on ? 1 : 0;
    if (du && t.on) doc["d"] = du;
    doc["sI"] = si;
    _link.send(doc, true);
  }

  // ---------------------------------------------------------------- 저장 (NVS "i2r_rules")
  struct InRec { uint16_t si; uint8_t in, when; uint32_t d, du; char mac[18]; uint8_t out, on; };
  struct SlotRec { uint8_t out; int8_t wday; uint32_t start, end; };
  struct SensRec { uint16_t si; uint8_t sensor, rising; float level; uint32_t d, du; char mac[18]; uint8_t out, on; };

  static void putTarget(const I2R_Target &t, char *mac, uint8_t &out, uint8_t &on) {
    memcpy(mac, t.mac, 18);
    out = t.out;
    on = t.on;
  }
  static I2R_Target getTarget(const char *mac, uint8_t out, uint8_t on) {
    return mac[0] ? I2R_Target::remote(mac, out, on) : I2R_Target::local(out, on);
  }

  void save() {
    _saveAt = 0;
    static InRec ins[I2R_MAX_INPUT_RULES];
    static SlotRec slots[I2R_MAX_SLOTS];
    static SensRec sens[I2R_MAX_SENSOR_RULES];
    uint8_t ni = 0, ns = 0, nb = 0;
    for (uint8_t in = 1; in <= _plc.inputCount(); in++) {
      I2R_InputRule r;
      for (uint8_t k = 0; ni < I2R_MAX_INPUT_RULES && _rules.inputAt(in, k, r); k++) {
        InRec &x = ins[ni++];
        x.si = r.si; x.in = r.in; x.when = r.when; x.d = r.delaySec; x.du = r.durSec;
        putTarget(r.target, x.mac, x.out, x.on);
      }
    }
    for (uint8_t o = 1; o <= _plc.outputCount(); o++) {
      I2R_Slot s;
      for (uint8_t k = 0; ns < I2R_MAX_SLOTS && _rules.scheduleAt(o, k, s); k++)
        slots[ns++] = {s.out, s.weekday, s.startSec, s.endSec};
    }
    for (uint8_t sn = 0; sn < 2; sn++) {
      I2R_SensorRule r;
      for (uint8_t k = 0; nb < I2R_MAX_SENSOR_RULES && _rules.sensorAt((I2R_Sensor)sn, k, r); k++) {
        SensRec &x = sens[nb++];
        x.si = r.si; x.sensor = r.sensor; x.rising = r.rising; x.level = r.level; x.d = r.delaySec; x.du = r.durSec;
        putTarget(r.target, x.mac, x.out, x.on);
      }
    }
    Preferences p;
    if (!p.begin("i2r_rules", false)) return;
    p.putUChar("ver", SAVE_VERSION);
    if (ni) p.putBytes("bio", ins, ni * sizeof(InRec)); else if (p.isKey("bio")) p.remove("bio");
    if (ns) p.putBytes("sch", slots, ns * sizeof(SlotRec)); else if (p.isKey("sch")) p.remove("sch");
    if (nb) p.putBytes("bs", sens, nb * sizeof(SensRec)); else if (p.isKey("bs")) p.remove("bs");
    p.putFloat("calT", _rules.offset(I2R_TEMP));
    p.putFloat("calH", _rules.offset(I2R_HUMI));
    p.end();
    Serial.printf("[I2R_PLC_IoT] 규칙 저장: 입력 %u, 시간표 %u, 센서 %u\n", ni, ns, nb);
  }

  void load() {
    Preferences p;
    if (!p.begin("i2r_rules", true)) return;  // 저장한 적 없음
    if (p.getUChar("ver", 0) != SAVE_VERSION) { p.end(); return; }
    _restoring = true;
    static InRec ins[I2R_MAX_INPUT_RULES];
    static SlotRec slots[I2R_MAX_SLOTS];
    static SensRec sens[I2R_MAX_SENSOR_RULES];
    size_t ni = p.isKey("bio") ? p.getBytes("bio", ins, sizeof(ins)) / sizeof(InRec) : 0;
    size_t ns = p.isKey("sch") ? p.getBytes("sch", slots, sizeof(slots)) / sizeof(SlotRec) : 0;
    size_t nb = p.isKey("bs") ? p.getBytes("bs", sens, sizeof(sens)) / sizeof(SensRec) : 0;
    for (size_t i = 0; i < ni; i++) {
      I2R_InputRule r;
      r.si = ins[i].si; r.in = ins[i].in; r.when = ins[i].when; r.delaySec = ins[i].d; r.durSec = ins[i].du;
      ins[i].mac[17] = '\0';
      r.target = getTarget(ins[i].mac, ins[i].out, ins[i].on);
      r.waitSec = -1;
      _rules.restoreInput(r);  // 이 보드에 맞지 않는 규칙(다른 보드 종류에서 저장)은 엔진이 거른다
    }
    for (size_t i = 0; i < ns; i++) _rules.addSchedule(slots[i].out, slots[i].start, slots[i].end, slots[i].wday);
    if (hasSensor()) {
      for (size_t i = 0; i < nb; i++) {
        I2R_SensorRule r;
        r.si = sens[i].si; r.sensor = (I2R_Sensor)sens[i].sensor; r.rising = sens[i].rising; r.level = sens[i].level;
        r.delaySec = sens[i].d; r.durSec = sens[i].du;
        sens[i].mac[17] = '\0';
        r.target = getTarget(sens[i].mac, sens[i].out, sens[i].on);
        r.waitSec = -1;
        _rules.restoreSensor(r);
      }
      _rules.setOffset(I2R_TEMP, p.getFloat("calT", 0));
      _rules.setOffset(I2R_HUMI, p.getFloat("calH", 0));
    }
    p.end();
    _restoring = false;
    Serial.printf("[I2R_PLC_IoT] 규칙 되살림: 입력 %u, 시간표 %u, 센서 %u\n", (unsigned)ni, (unsigned)ns, (unsigned)nb);
  }

  // ---------------------------------------------------------------- LED
  // Wi-Fi와 MQTT가 모두 접속되면 1초에 한 번 깜박이고, 아니면 계속 켜 둔다 (02_PLC_Simulator와 같음)
  void updateLed() {
    if (!_ledOn) return;
    static unsigned long at = 0;
    static bool on = true;
    if (!_net.mqttConnected()) {
      if (!on) _plc.led(on = true);
      return;
    }
    if (millis() - at >= 500) {
      at = millis();
      _plc.led(on = !on);
    }
  }
};

#endif
