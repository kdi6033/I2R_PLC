// 센서 규칙 (bs): 온도가 기준을 넘는 순간 출력을 바꾼다 (i2r-03 전용)
//   지금 온도보다 1도 높은 값을 기준으로 정한다. 손가락으로 센서를 데우면
//   기준 이상으로 올라가는 순간 OUT1을 10초 켠다.
// 규칙은 보정된 값으로 판단한다. rules.calibrate(I2R_TEMP, 25.0)처럼 보정하면 이후 값과 규칙이 모두 바뀐다.

#include <I2R_PLC.h>
#include <I2R_Rules.h>

I2R_PLC plc(I2R_03);  // 온습도 센서는 i2r-03에만 있습니다
I2R_Rules rules(plc);

unsigned long lastPrint = 0;

void fired(I2R_RuleKind kind, uint16_t si, const I2R_Target &t) {
  Serial.printf("센서 규칙 %u 실행 → OUT%u %s\n", si, t.out, t.on ? "켜짐" : "꺼짐");
}

void setup() {
  Serial.begin(115200);
  plc.begin();
  rules.begin();
  rules.onFire(fired);

  float now = rules.value(I2R_TEMP);
  if (isnan(now)) {
    Serial.println("온습도 센서를 찾지 못했습니다. i2r-03 보드인지 확인하세요.");
    return;
  }
  float level = I2R_Rules::round1(now + 1.0f);
  //              센서,    올라갈 때, 기준, 지연초, 동작초, 바꿀 출력
  rules.addSensor(I2R_TEMP, true, level, 0, 10, I2R_Target::local(1, ON));
  Serial.printf("센서 규칙 시작: 지금 %.1f도, %.1f도 이상으로 올라가면 OUT1 10초\n", now, level);
}

void loop() {
  plc.update();
  rules.update();

  if (millis() - lastPrint >= 2000) {
    lastPrint = millis();
    Serial.printf("온도 %.1f°C  OUT1 %s\n", rules.value(I2R_TEMP),
                  plc.outputState(1) ? "켜짐" : "꺼짐");
  }
}
