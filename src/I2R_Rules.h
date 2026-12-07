// I2R_Rules: i2r PLC 규칙 엔진 (통신 없음)
//
// 입력 규칙(bio), 시간표(sch), 센서 규칙(bs)과 센서 보정을 보드 안에서 돌린다.
// JSON, MQTT는 모른다. 원격 제어(I2R_PLC_IoT.h), i2r.link 공식 펌웨어, standalone 웹이 모두 이 엔진을 쓴다.
// 동작 규칙의 원본: https://github.com/kdi6033/i2r-server/blob/main/protocol.md 6장
//
//   #include <I2R_PLC.h>
//   #include <I2R_Rules.h>
//   I2R_PLC plc(I2R_03);
//   I2R_Rules rules(plc);
//   void setup() { plc.begin(); rules.begin();
//                  rules.addInput(1, ON, 3, 4, I2R_Target::local(2, ON)); }  // IN1이 켜지면 3초 뒤 OUT2를 4초 켜기
//   void loop()  { plc.update(); rules.update(); }                          // plc.update() 바로 뒤에
//
// 번호는 I2R_PLC와 같이 1부터 (IN1 = 1, OUT1 = 1). 시간은 초.
// 엔진은 저장하지 않는다. 규칙이 바뀌면 onChange()로 알려 주고, 저장과 되살리기(restore...)는 펌웨어가 한다.

#ifndef I2R_RULES_H
#define I2R_RULES_H

#include <Arduino.h>
#include "I2R_PLC.h"

// 함수의 결과. 원격 제어에서는 protocol.md 7장 오류 코드가 된다 (resultText)
enum I2R_Result : uint8_t {
  I2R_OK = 0,
  I2R_BAD_N,   // 없는 입력, 출력 번호
  I2R_BAD_V,   // 값이 범위 밖
  I2R_BAD_SI,  // 없는 규칙 번호 (목록 위치)
  I2R_FULL     // 규칙 수 한계
};

enum I2R_Sensor : uint8_t { I2R_TEMP = 0, I2R_HUMI = 1 };

// onChange()로 알리는 바뀐 것의 종류. key: 입력 번호 / 출력 번호 / 센서
enum I2R_RuleKind : uint8_t { I2R_KIND_INPUT, I2R_KIND_SCHEDULE, I2R_KIND_SENSOR, I2R_KIND_CAL };

// 규칙이 바꿀 출력: 이 보드(mac = "") 또는 다른 보드(mac = "AA:BB:CC:DD:EE:FF")
struct I2R_Target {
  char mac[18];
  uint8_t out;  // 1부터
  bool on;

  static I2R_Target local(uint8_t out, bool on);
  static I2R_Target remote(const char *mac, uint8_t out, bool on);
  bool isLocal() const { return mac[0] == '\0'; }
};

// 목록을 읽을 때 받는 모양
struct I2R_InputRule {
  uint16_t si;        // 규칙 번호 (1부터, 지워도 다시 쓰지 않음)
  uint8_t in;         // 입력 번호
  bool when;          // 입력이 이 값이 되는 순간 시작
  uint32_t delaySec;  // 기다리는 시간
  uint32_t durSec;    // 켠 뒤 동작 시간 (0 = 계속)
  I2R_Target target;
  int32_t waitSec;    // 지금 기다리는 중이면 남은 초, 아니면 -1
};

struct I2R_Slot {
  uint8_t out;        // 출력 번호
  uint32_t startSec;  // 0시부터 센 초 (9:00 = 32400)
  uint32_t endSec;    // start > end 이면 자정을 넘는 시간대 (22시 ~ 6시)
  int8_t weekday;     // -1 = 매일, 0 = 일요일 ~ 6 = 토요일
};

struct I2R_SensorRule {
  uint16_t si;        // 규칙 번호 (0부터)
  I2R_Sensor sensor;
  bool rising;        // true = level 아래에서 level 이상이 되는 순간, false = 위에서 이하가 되는 순간
  float level;
  uint32_t delaySec;
  uint32_t durSec;
  I2R_Target target;
  int32_t waitSec;
};

const uint8_t I2R_MAX_INPUT_RULES = 40;   // 입력 규칙 전체
const uint8_t I2R_MAX_SLOTS = 40;         // 시간표 칸 전체
const uint8_t I2R_MAX_SENSOR_RULES = 40;  // 센서 규칙 전체
const uint32_t I2R_MAX_SEC = 86400;       // 지연, 동작 시간의 최대값

class I2R_Rules {
public:
  // 지금 시각: 0시부터 센 초, 요일(0 = 일요일). 시간이 아직 맞지 않으면 false (시간표는 쉰다)
  typedef bool (*ClockFn)(uint32_t &secOfDay, uint8_t &weekday);
  // 대상이 다른 보드일 때. 엔진은 출력하지 않고 넘긴다 (원격 제어가 그 보드에 so를 보냄)
  typedef void (*RemoteFn)(const I2R_Target &t, uint32_t durSec, uint16_t si);
  // 규칙이나 보정값이 바뀌었을 때 (저장할 때 씀)
  typedef void (*ChangeFn)(I2R_RuleKind kind, uint8_t key);
  // 입력, 센서 규칙이 실행될 때 (시리얼에 남길 때 씀)
  typedef void (*FireFn)(I2R_RuleKind kind, uint16_t si, const I2R_Target &t);
  // 센서 측정값을 직접 넘겨줄 때 (보정 전 값, 못 읽으면 NAN)
  typedef float (*SensorFn)(I2R_Sensor sensor);

  explicit I2R_Rules(I2R_PLC &plc);

  // ---- 기본 ----
  void begin();   // 규칙을 모두 비우고 처음 상태로
  void update();  // loop()에서 매번, plc.update() 바로 뒤에

  // 이 보드의 MAC. 대상 MAC이 이것과 같으면 이 보드 출력으로 본다 (원격 제어가 정함)
  void setSelf(const char *mac);

  // ---- 입력 규칙 (bio) ----
  I2R_Result addInput(uint8_t in, bool when, uint32_t delaySec, uint32_t durSec,
                      const I2R_Target &target, uint16_t *si = nullptr);
  uint8_t inputCount(uint8_t in) const;                       // 입력 in의 규칙 수
  bool inputAt(uint8_t in, uint8_t k, I2R_InputRule &r) const; // k번째 (0부터)
  I2R_Result removeInput(uint8_t in, uint16_t si);
  void clearInput(uint8_t in);
  I2R_Result restoreInput(const I2R_InputRule &r);            // 저장된 규칙을 번호 그대로 (부팅 때)

  // ---- 시간표 (sch) ----
  I2R_Result addSchedule(uint8_t out, uint32_t startSec, uint32_t endSec, int8_t weekday = -1);
  uint8_t scheduleCount(uint8_t out) const;
  bool scheduleAt(uint8_t out, uint8_t index, I2R_Slot &s) const;
  I2R_Result removeSchedule(uint8_t out, uint8_t index);      // 뒤 칸들의 index가 하나씩 당겨진다
  void clearSchedule(uint8_t out);
  void setClock(ClockFn fn) { _clock = fn; }

  // ---- 센서 규칙 (bs) ----
  I2R_Result addSensor(I2R_Sensor sensor, bool rising, float level, uint32_t delaySec,
                       uint32_t durSec, const I2R_Target &target, uint16_t *si = nullptr);
  uint8_t sensorCount(I2R_Sensor sensor) const;
  bool sensorAt(I2R_Sensor sensor, uint8_t k, I2R_SensorRule &r) const;
  I2R_Result removeSensor(I2R_Sensor sensor, uint16_t si);
  void clearSensor(I2R_Sensor sensor);
  I2R_Result restoreSensor(const I2R_SensorRule &r);

  // ---- 보정 ----
  I2R_Result calibrate(I2R_Sensor sensor, float target);  // 지금 값이 target이 되도록
  float offset(I2R_Sensor sensor) const { return _offset[sensor]; }
  void setOffset(I2R_Sensor sensor, float v) { _offset[sensor] = round1(v); }  // 부팅 때 되살리기
  float value(I2R_Sensor sensor) const;  // 측정값 + 보정값 (0.1 단위). 못 읽으면 NAN. 규칙도 이 값을 쓴다
  // 센서 두 자리(I2R_TEMP, I2R_HUMI)에 온습도 대신 다른 값을 쓴다 (예: i2r-04 전압 voltAdc, voltBat).
  // 정하지 않으면 보드의 온습도(plc.temperature(), plc.humidity())
  void setSensorReader(SensorFn fn) { _reader = fn; }

  // ---- 알림 ----
  void onRemote(RemoteFn fn) { _remote = fn; }
  void onChange(ChangeFn fn) { _change = fn; }
  void onFire(FireFn fn) { _fire = fn; }

  static const char *resultText(I2R_Result r);  // "ok", "bad_n", "bad_v", "bad_si", "full"
  static float round1(float x) { return roundf(x * 10.0f) / 10.0f; }

private:
  struct InRule {
    uint16_t si;
    uint8_t in;
    bool when;
    uint32_t delaySec, durSec;
    I2R_Target target;
    bool waiting;
    unsigned long start;  // 기다리기 시작한 millis()
  };
  struct SensorRuleInt {
    uint16_t si;
    I2R_Sensor sensor;
    bool rising;
    float level;
    uint32_t delaySec, durSec;
    I2R_Target target;
    float last;  // 지난번 값 (처음 -1)
    bool waiting;
    unsigned long start;
  };

  I2R_PLC &_plc;
  char _self[18] = "";

  InRule _in[I2R_MAX_INPUT_RULES];
  uint8_t _nIn = 0;
  uint16_t _nextInSi = 1;

  I2R_Slot _slot[I2R_MAX_SLOTS];
  uint8_t _nSlot = 0;
  bool _schedOn[I2R_PLC::MAX_CH];  // 지난번에 시간표 안이었는지 (출력마다)
  unsigned long _lastSched = 0;

  SensorRuleInt _sr[I2R_MAX_SENSOR_RULES];
  uint8_t _nSr = 0;
  uint16_t _nextSrSi = 0;
  float _offset[2] = {0, 0};

  ClockFn _clock = nullptr;
  RemoteFn _remote = nullptr;
  ChangeFn _change = nullptr;
  FireFn _fire = nullptr;
  SensorFn _reader = nullptr;
  float raw(I2R_Sensor sensor) const;  // 보정 전 측정값

  I2R_Result checkTarget(I2R_Target &t) const;  // 이 보드 MAC이면 ""로 바꾸고 번호 확인
  static bool validSec(uint32_t s) { return s <= I2R_MAX_SEC; }
  static bool validLevel(float v) { return !isnan(v) && v >= -40.0f && v <= 100.0f; }
  static int32_t waitLeft(bool waiting, unsigned long start, uint32_t delaySec);
  void run(const I2R_Target &t, uint32_t durSec, uint16_t si, I2R_RuleKind kind);
  void changed(I2R_RuleKind kind, uint8_t key) { if (_change) _change(kind, key); }
  void updateInputs(unsigned long now);
  void updateSchedule(unsigned long now);
  void updateSensors(unsigned long now);
};

#endif
