#include "I2R_Rules.h"
#include <string.h>
#include <strings.h>

static const unsigned long SCHED_CHECK_MS = 500;  // 시간표는 0.5초마다 본다

// ---- 대상 ----
I2R_Target I2R_Target::local(uint8_t out, bool on) {
  I2R_Target t;
  t.mac[0] = '\0';
  t.out = out;
  t.on = on;
  return t;
}

I2R_Target I2R_Target::remote(const char *mac, uint8_t out, bool on) {
  I2R_Target t;
  strncpy(t.mac, mac ? mac : "", sizeof(t.mac) - 1);
  t.mac[sizeof(t.mac) - 1] = '\0';
  t.out = out;
  t.on = on;
  return t;
}

// ---- 기본 ----
I2R_Rules::I2R_Rules(I2R_PLC &plc) : _plc(plc) {
  for (uint8_t i = 0; i < I2R_PLC::MAX_CH; i++) _schedOn[i] = false;
}

void I2R_Rules::begin() {
  _nIn = 0;
  _nextInSi = 1;
  _nSlot = 0;
  _nSr = 0;
  _nextSrSi = 0;
  _offset[0] = _offset[1] = 0;
  for (uint8_t i = 0; i < I2R_PLC::MAX_CH; i++) _schedOn[i] = false;  // 켜자마자 시간대 안이면 곧바로 켜짐
  _lastSched = 0;
}

void I2R_Rules::setSelf(const char *mac) {
  strncpy(_self, mac ? mac : "", sizeof(_self) - 1);
  _self[sizeof(_self) - 1] = '\0';
}

void I2R_Rules::update() {
  unsigned long now = millis();
  updateInputs(now);
  updateSchedule(now);
  updateSensors(now);
}

const char *I2R_Rules::resultText(I2R_Result r) {
  switch (r) {
    case I2R_OK: return "ok";
    case I2R_BAD_N: return "bad_n";
    case I2R_BAD_V: return "bad_v";
    case I2R_BAD_SI: return "bad_si";
    case I2R_FULL: return "full";
  }
  return "bad_v";
}

// 이 보드 MAC이면 이 보드 출력으로 바꾸고, 이 보드 출력이면 번호를 확인한다
I2R_Result I2R_Rules::checkTarget(I2R_Target &t) const {
  if (_self[0] && strcasecmp(t.mac, _self) == 0) t.mac[0] = '\0';
  if (t.out == 0) return I2R_BAD_N;
  if (t.isLocal() && t.out > _plc.outputCount()) return I2R_BAD_N;
  return I2R_OK;
}

int32_t I2R_Rules::waitLeft(bool waiting, unsigned long start, uint32_t delaySec) {
  if (!waiting) return -1;
  unsigned long ms = delaySec * 1000UL, passed = millis() - start;
  if (passed >= ms) return 0;
  return (int32_t)((ms - passed + 999) / 1000);  // 올림
}

// 규칙 실행: 이 보드면 출력을 바꾸고(켜면 durSec 뒤 자동으로 끔), 다른 보드면 onRemote로 넘긴다.
// plc.output()은 같은 출력의 자동 끄기 예약을 취소한다 (다시 켜면 새 시간부터).
void I2R_Rules::run(const I2R_Target &t, uint32_t durSec, uint16_t si, I2R_RuleKind kind) {
  if (t.isLocal()) {
    _plc.output(t.out, t.on, t.on ? durSec : 0);
  } else if (_remote) {
    _remote(t, durSec, si);
  }
  if (_fire) _fire(kind, si, t);
}

// ======================================================================
// 입력 규칙 (bio)
// ======================================================================
I2R_Result I2R_Rules::addInput(uint8_t in, bool when, uint32_t delaySec, uint32_t durSec,
                               const I2R_Target &target, uint16_t *si) {
  if (in < 1 || in > _plc.inputCount()) return I2R_BAD_N;
  if (!validSec(delaySec) || !validSec(durSec)) return I2R_BAD_V;
  I2R_Target t = target;
  I2R_Result r = checkTarget(t);
  if (r != I2R_OK) return r;
  if (_nIn >= I2R_MAX_INPUT_RULES) return I2R_FULL;

  InRule &x = _in[_nIn++];
  x.si = _nextInSi++;
  x.in = in;
  x.when = when;
  x.delaySec = delaySec;
  x.durSec = durSec;
  x.target = t;
  x.waiting = false;
  x.start = 0;
  if (si) *si = x.si;
  changed(I2R_KIND_INPUT, in);
  return I2R_OK;
}

uint8_t I2R_Rules::inputCount(uint8_t in) const {
  uint8_t n = 0;
  for (uint8_t i = 0; i < _nIn; i++) if (_in[i].in == in) n++;
  return n;
}

bool I2R_Rules::inputAt(uint8_t in, uint8_t k, I2R_InputRule &r) const {
  for (uint8_t i = 0; i < _nIn; i++) {
    if (_in[i].in != in) continue;
    if (k-- != 0) continue;
    const InRule &x = _in[i];
    r.si = x.si;
    r.in = x.in;
    r.when = x.when;
    r.delaySec = x.delaySec;
    r.durSec = x.durSec;
    r.target = x.target;
    r.waitSec = waitLeft(x.waiting, x.start, x.delaySec);
    return true;
  }
  return false;
}

I2R_Result I2R_Rules::removeInput(uint8_t in, uint16_t si) {
  for (uint8_t i = 0; i < _nIn; i++) {
    if (_in[i].in == in && _in[i].si == si) {
      for (uint8_t j = i; j + 1 < _nIn; j++) _in[j] = _in[j + 1];  // 순서를 지키며 당긴다
      _nIn--;
      changed(I2R_KIND_INPUT, in);
      return I2R_OK;
    }
  }
  return I2R_BAD_SI;
}

void I2R_Rules::clearInput(uint8_t in) {
  uint8_t w = 0;
  for (uint8_t i = 0; i < _nIn; i++) if (_in[i].in != in) _in[w++] = _in[i];
  if (w != _nIn) {
    _nIn = w;
    changed(I2R_KIND_INPUT, in);
  }
}

I2R_Result I2R_Rules::restoreInput(const I2R_InputRule &r) {
  if (r.in < 1 || r.in > _plc.inputCount()) return I2R_BAD_N;
  if (!validSec(r.delaySec) || !validSec(r.durSec)) return I2R_BAD_V;
  I2R_Target t = r.target;
  I2R_Result res = checkTarget(t);
  if (res != I2R_OK) return res;
  if (_nIn >= I2R_MAX_INPUT_RULES) return I2R_FULL;

  InRule &x = _in[_nIn++];
  x.si = r.si;
  x.in = r.in;
  x.when = r.when;
  x.delaySec = r.delaySec;
  x.durSec = r.durSec;
  x.target = t;
  x.waiting = false;
  x.start = 0;
  if (r.si >= _nextInSi) _nextInSi = r.si + 1;  // 새 번호는 되살린 번호보다 크게
  return I2R_OK;  // 되살리기는 저장할 일이 아니므로 onChange를 부르지 않는다
}

void I2R_Rules::updateInputs(unsigned long now) {
  // 1. 입력이 바뀐 순간: 그 값과 같은 규칙은 기다리기 시작 (이미 기다리는 중이면 처음부터)
  for (uint8_t n = 1; n <= _plc.inputCount(); n++) {
    bool up = _plc.rising(n), down = _plc.falling(n);
    if (!up && !down) continue;
    for (uint8_t i = 0; i < _nIn; i++) {
      if (_in[i].in == n && _in[i].when == up) {
        _in[i].waiting = true;
        _in[i].start = now;
      }
    }
  }
  // 2. 기다리는 시간이 지난 규칙 실행. 입력이 그사이 반대로 돌아가도 취소하지 않는다 (예전 펌웨어, 시뮬레이터와 같음)
  for (uint8_t i = 0; i < _nIn; i++) {
    InRule &x = _in[i];
    if (x.waiting && now - x.start >= x.delaySec * 1000UL) {
      x.waiting = false;
      run(x.target, x.durSec, x.si, I2R_KIND_INPUT);
    }
  }
}

// ======================================================================
// 시간표 (sch)
// ======================================================================
I2R_Result I2R_Rules::addSchedule(uint8_t out, uint32_t startSec, uint32_t endSec, int8_t weekday) {
  if (out < 1 || out > _plc.outputCount()) return I2R_BAD_N;
  if (startSec >= I2R_MAX_SEC || endSec >= I2R_MAX_SEC) return I2R_BAD_V;
  if (startSec == endSec) return I2R_BAD_V;  // 시작 = 끝은 실수로 보고 막는다 (하루 종일 켜짐이 되지 않게)
  if (weekday < -1 || weekday > 6) return I2R_BAD_V;
  if (_nSlot >= I2R_MAX_SLOTS) return I2R_FULL;

  I2R_Slot &s = _slot[_nSlot++];
  s.out = out;
  s.startSec = startSec;
  s.endSec = endSec;
  s.weekday = weekday;
  changed(I2R_KIND_SCHEDULE, out);
  return I2R_OK;
}

uint8_t I2R_Rules::scheduleCount(uint8_t out) const {
  uint8_t n = 0;
  for (uint8_t i = 0; i < _nSlot; i++) if (_slot[i].out == out) n++;
  return n;
}

bool I2R_Rules::scheduleAt(uint8_t out, uint8_t index, I2R_Slot &s) const {
  for (uint8_t i = 0; i < _nSlot; i++) {
    if (_slot[i].out != out) continue;
    if (index-- != 0) continue;
    s = _slot[i];
    return true;
  }
  return false;
}

I2R_Result I2R_Rules::removeSchedule(uint8_t out, uint8_t index) {
  for (uint8_t i = 0; i < _nSlot; i++) {
    if (_slot[i].out != out) continue;
    if (index-- != 0) continue;
    for (uint8_t j = i; j + 1 < _nSlot; j++) _slot[j] = _slot[j + 1];
    _nSlot--;
    changed(I2R_KIND_SCHEDULE, out);
    return I2R_OK;
  }
  return I2R_BAD_SI;
}

void I2R_Rules::clearSchedule(uint8_t out) {
  uint8_t w = 0;
  for (uint8_t i = 0; i < _nSlot; i++) if (_slot[i].out != out) _slot[w++] = _slot[i];
  if (w != _nSlot) {
    _nSlot = w;
    changed(I2R_KIND_SCHEDULE, out);
  }
}

// 출력마다 지금 시간대 안인지 보고, 바뀌는 순간에만 출력을 바꾼다 (그사이 사람이 바꾼 것은 건드리지 않음)
void I2R_Rules::updateSchedule(unsigned long now) {
  if (now - _lastSched < SCHED_CHECK_MS) return;
  _lastSched = now;
  uint32_t sec;
  uint8_t wday;
  if (!_clock || !_clock(sec, wday)) return;  // 시간이 아직 맞지 않으면 판단하지 않는다

  for (uint8_t out = 1; out <= _plc.outputCount(); out++) {
    bool on = false;
    for (uint8_t i = 0; i < _nSlot && !on; i++) {
      const I2R_Slot &s = _slot[i];
      if (s.out != out) continue;
      if (s.weekday >= 0 && s.weekday != wday) continue;
      if (s.startSec < s.endSec) on = (sec >= s.startSec && sec <= s.endSec);
      else on = (sec >= s.startSec || sec <= s.endSec);  // 자정을 넘는 시간대
    }
    if (on != _schedOn[out - 1]) {
      _schedOn[out - 1] = on;
      _plc.output(out, on);  // 켤 때 자동 끄기 예약은 취소된다
    }
  }
}

// ======================================================================
// 센서 규칙 (bs), 보정
// ======================================================================
I2R_Result I2R_Rules::addSensor(I2R_Sensor sensor, bool rising, float level, uint32_t delaySec,
                                uint32_t durSec, const I2R_Target &target, uint16_t *si) {
  if (sensor != I2R_TEMP && sensor != I2R_HUMI) return I2R_BAD_V;
  if (!validLevel(level) || !validSec(delaySec) || !validSec(durSec)) return I2R_BAD_V;
  I2R_Target t = target;
  I2R_Result r = checkTarget(t);
  if (r != I2R_OK) return r;
  if (_nSr >= I2R_MAX_SENSOR_RULES) return I2R_FULL;

  SensorRuleInt &x = _sr[_nSr++];
  x.si = _nextSrSi++;
  x.sensor = sensor;
  x.rising = rising;
  x.level = level;
  x.delaySec = delaySec;
  x.durSec = durSec;
  x.target = t;
  x.last = -1.0f;  // 처음 값은 -1: 등록할 때 이미 level 이상이면 "올라갈 때" 규칙이 곧바로 실행된다
  x.waiting = false;
  x.start = 0;
  if (si) *si = x.si;
  changed(I2R_KIND_SENSOR, sensor);
  return I2R_OK;
}

uint8_t I2R_Rules::sensorCount(I2R_Sensor sensor) const {
  uint8_t n = 0;
  for (uint8_t i = 0; i < _nSr; i++) if (_sr[i].sensor == sensor) n++;
  return n;
}

bool I2R_Rules::sensorAt(I2R_Sensor sensor, uint8_t k, I2R_SensorRule &r) const {
  for (uint8_t i = 0; i < _nSr; i++) {
    if (_sr[i].sensor != sensor) continue;
    if (k-- != 0) continue;
    const SensorRuleInt &x = _sr[i];
    r.si = x.si;
    r.sensor = x.sensor;
    r.rising = x.rising;
    r.level = x.level;
    r.delaySec = x.delaySec;
    r.durSec = x.durSec;
    r.target = x.target;
    r.waitSec = waitLeft(x.waiting, x.start, x.delaySec);
    return true;
  }
  return false;
}

I2R_Result I2R_Rules::removeSensor(I2R_Sensor sensor, uint16_t si) {
  for (uint8_t i = 0; i < _nSr; i++) {
    if (_sr[i].sensor == sensor && _sr[i].si == si) {
      for (uint8_t j = i; j + 1 < _nSr; j++) _sr[j] = _sr[j + 1];
      _nSr--;
      changed(I2R_KIND_SENSOR, sensor);
      return I2R_OK;
    }
  }
  return I2R_BAD_SI;
}

void I2R_Rules::clearSensor(I2R_Sensor sensor) {
  uint8_t w = 0;
  for (uint8_t i = 0; i < _nSr; i++) if (_sr[i].sensor != sensor) _sr[w++] = _sr[i];
  if (w != _nSr) {
    _nSr = w;
    changed(I2R_KIND_SENSOR, sensor);
  }
}

I2R_Result I2R_Rules::restoreSensor(const I2R_SensorRule &r) {
  if (r.sensor != I2R_TEMP && r.sensor != I2R_HUMI) return I2R_BAD_V;
  if (!validLevel(r.level) || !validSec(r.delaySec) || !validSec(r.durSec)) return I2R_BAD_V;
  I2R_Target t = r.target;
  I2R_Result res = checkTarget(t);
  if (res != I2R_OK) return res;
  if (_nSr >= I2R_MAX_SENSOR_RULES) return I2R_FULL;

  SensorRuleInt &x = _sr[_nSr++];
  x.si = r.si;
  x.sensor = r.sensor;
  x.rising = r.rising;
  x.level = r.level;
  x.delaySec = r.delaySec;
  x.durSec = r.durSec;
  x.target = t;
  x.last = -1.0f;
  x.waiting = false;
  x.start = 0;
  if (r.si >= _nextSrSi) _nextSrSi = r.si + 1;
  return I2R_OK;
}

float I2R_Rules::raw(I2R_Sensor sensor) const {
  if (_reader) return _reader(sensor);
  return (sensor == I2R_TEMP) ? _plc.temperature() : _plc.humidity();
}

float I2R_Rules::value(I2R_Sensor sensor) const {
  float r = raw(sensor);
  if (isnan(r)) return NAN;
  return round1(r + _offset[sensor]);
}

I2R_Result I2R_Rules::calibrate(I2R_Sensor sensor, float target) {
  if (sensor != I2R_TEMP && sensor != I2R_HUMI) return I2R_BAD_V;
  if (!validLevel(target)) return I2R_BAD_V;
  float r = raw(sensor);
  if (isnan(r)) return I2R_BAD_V;  // 센서를 읽지 못하면 보정할 수 없다
  _offset[sensor] = round1(target - r);
  changed(I2R_KIND_CAL, sensor);
  return I2R_OK;
}

void I2R_Rules::updateSensors(unsigned long now) {
  for (uint8_t i = 0; i < _nSr; i++) {
    SensorRuleInt &x = _sr[i];
    if (x.waiting && now - x.start >= x.delaySec * 1000UL) {
      x.waiting = false;
      run(x.target, x.durSec, x.si, I2R_KIND_SENSOR);
    }
    float cur = value(x.sensor);
    if (isnan(cur)) continue;  // 못 읽으면 판단하지 않고 지난 값도 그대로
    bool hit = x.rising ? (x.last < x.level && x.level <= cur)
                        : (x.last > x.level && x.level >= cur);
    if (hit) {
      if (x.delaySec) {
        x.waiting = true;  // 기다리는 중에 다시 넘으면 처음부터 센다
        x.start = now;
      } else {
        run(x.target, x.durSec, x.si, I2R_KIND_SENSOR);
      }
    }
    x.last = cur;
  }
}
