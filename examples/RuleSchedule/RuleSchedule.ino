// 시간표 (sch): 정한 시간대에 출력을 켜고, 벗어나면 끈다
// 인터넷 없이 확인할 수 있게, 컴파일한 순간의 PC 시각(한국 시간)을 보드의 시작 시각으로 쓴다.
//   OUT1: 보드가 켜진 뒤 30초에 켜지고, 1분 뒤 꺼짐 (시각은 켤 때 정해서 시리얼에 찍음)
// 컴파일 시각은 업로드에 걸린 시간(수십 초)만큼 실제 시각보다 늦고, 보드를 껐다 켜면 처음 시각부터 다시 센다.
// 시간대 안에서 사람이 출력을 바꾸면 그대로 둔다. 시간표는 들어가는 순간과 나가는 순간에만 바꾼다.
// 실제로 쓸 때는 setClock()에 인터넷 시계(I2R_IoT의 I2R_Time)나 RTC를 넘긴다.

#include <I2R_PLC.h>
#include <I2R_Rules.h>

I2R_PLC plc(I2R_03);  // 내 보드에 맞게 I2R_02, I2R_04로 바꾸세요
I2R_Rules rules(plc);

// 컴파일한 시각 "hh:mm:ss"를 0시부터 센 초로
uint32_t compileSec() {
  const char *t = __TIME__;
  return ((t[0] - '0') * 10 + (t[1] - '0')) * 3600UL + ((t[3] - '0') * 10 + (t[4] - '0')) * 60UL +
         ((t[6] - '0') * 10 + (t[7] - '0'));
}

// 컴파일한 날짜 "Mmm dd yyyy"의 요일 (0 = 일요일 ~ 6 = 토요일)
uint8_t compileWeekday() {
  const char *d = __DATE__;
  const char *names = "JanFebMarAprMayJunJulAugSepOctNovDec";
  char mon[4] = {d[0], d[1], d[2], 0};
  int m = (strstr(names, mon) - names) / 3 + 1;
  int day = (d[4] == ' ' ? 0 : d[4] - '0') * 10 + (d[5] - '0');
  int y = atoi(d + 7);
  static const int k[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
  if (m < 3) y -= 1;
  return (y + y / 4 - y / 100 + y / 400 + k[m - 1] + day) % 7;
}

const uint32_t START_AT = compileSec();       // 켤 때의 시각 (한국 시간)
const uint8_t START_WEEKDAY = compileWeekday();

// 지금 시각: 0시부터 센 초와 요일 (0 = 일요일). 시간을 모르면 false를 돌려준다
bool compileClock(uint32_t &secOfDay, uint8_t &weekday) {
  uint32_t total = START_AT + millis() / 1000;
  secOfDay = total % 86400;
  weekday = (START_WEEKDAY + total / 86400) % 7;
  return true;
}

void printTime(uint32_t s) {
  Serial.printf("%02u:%02u:%02u", (unsigned)(s / 3600), (unsigned)(s / 60 % 60), (unsigned)(s % 60));
}

unsigned long lastPrint = 0;

void setup() {
  Serial.begin(115200);
  plc.begin();
  rules.begin();
  rules.setClock(compileClock);

  uint32_t now, start, end;
  uint8_t w;
  compileClock(now, w);
  start = (now + 30) % 86400;  // 30초 뒤
  end = (now + 90) % 86400;    // 그로부터 1분 뒤 (자정을 넘어도 됨)

  //                출력, 시작(초), 끝(초), 요일(-1 = 매일)
  rules.addSchedule(1, start, end, -1);

  Serial.print("시간표 시작 (한국 시간): OUT1 ");
  printTime(start);
  Serial.print(" ~ ");
  printTime(end);
  Serial.print("  (지금 ");
  printTime(now);
  Serial.println(")");
}

void loop() {
  plc.update();
  rules.update();

  if (millis() - lastPrint >= 5000) {
    lastPrint = millis();
    uint32_t s;
    uint8_t w;
    compileClock(s, w);
    printTime(s);
    Serial.printf("  OUT1 %s\n", plc.outputState(1) ? "켜짐" : "꺼짐");
  }
}
