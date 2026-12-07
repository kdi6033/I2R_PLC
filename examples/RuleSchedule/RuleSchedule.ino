// 시간표 (sch): 정한 시간대에 출력을 켜고, 벗어나면 끈다
// 인터넷 시계 없이 확인할 수 있게, 보드를 켠 순간을 "8시 59분 30초"로 정한 가짜 시계를 쓴다.
//   OUT1: 9시 00분 00초 ~ 9시 01분 00초 (켠 뒤 30초에 켜지고 90초에 꺼짐)
// 시간대 안에서 사람이 출력을 바꾸면 그대로 둔다. 시간표는 들어가는 순간과 나가는 순간에만 바꾼다.
// 실제로 쓸 때는 setClock()에 인터넷 시계(I2R_IoT의 I2R_Time)나 RTC를 넘긴다.

#include <I2R_PLC.h>
#include <I2R_Rules.h>

I2R_PLC plc(I2R_03);  // 내 보드에 맞게 I2R_02, I2R_04로 바꾸세요
I2R_Rules rules(plc);

const uint32_t START_AT = 8 * 3600UL + 59 * 60 + 30;  // 켤 때의 가짜 시각 8:59:30

// 지금 시각: 0시부터 센 초와 요일 (0 = 일요일). 시간을 모르면 false를 돌려준다
bool fakeClock(uint32_t &secOfDay, uint8_t &weekday) {
  secOfDay = (START_AT + millis() / 1000) % 86400;
  weekday = 1;  // 월요일로 둔다
  return true;
}

unsigned long lastPrint = 0;

void setup() {
  Serial.begin(115200);
  plc.begin();
  rules.begin();
  rules.setClock(fakeClock);

  //                출력, 시작(초),           끝(초),             요일(-1 = 매일)
  rules.addSchedule(1, 9 * 3600UL, 9 * 3600UL + 60, -1);
  Serial.println("시간표 시작: OUT1 9:00:00 ~ 9:01:00 (지금 8:59:30)");
}

void loop() {
  plc.update();
  rules.update();

  if (millis() - lastPrint >= 5000) {
    lastPrint = millis();
    uint32_t s;
    uint8_t w;
    fakeClock(s, w);
    Serial.printf("%02u:%02u:%02u  OUT1 %s\n", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60),
                  plc.outputState(1) ? "켜짐" : "꺼짐");
  }
}
