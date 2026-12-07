// 입력 규칙 (bio): 입력이 바뀌면 정한 시간 뒤 출력을 바꾼다
//   규칙 1: IN1이 켜지면 3초 뒤 OUT2를 켜고, 4초 뒤 저절로 끈다
//   규칙 2: IN2가 켜지면 바로 OUT1을 켠다 (계속)
//   규칙 3: IN2가 꺼지면 바로 OUT1을 끈다
// 규칙은 loop()에 if 문을 쓰지 않고 rules에 등록만 한다. 원격 제어(i2r.link, 아마존 서버)의 "입력 규칙"과 같은 엔진이다.

#include <I2R_PLC.h>
#include <I2R_Rules.h>

I2R_PLC plc(I2R_03);  // 내 보드에 맞게 I2R_02, I2R_04로 바꾸세요
I2R_Rules rules(plc);

// 규칙이 실행될 때 시리얼에 알린다
void fired(I2R_RuleKind kind, uint16_t si, const I2R_Target &t) {
  Serial.printf("규칙 %u 실행 → OUT%u %s\n", si, t.out, t.on ? "켜짐" : "꺼짐");
}

void setup() {
  Serial.begin(115200);
  plc.begin();
  rules.begin();
  rules.onFire(fired);

  //             입력, 될 때, 지연초, 동작초, 바꿀 출력
  rules.addInput(1, ON, 3, 4, I2R_Target::local(2, ON));
  rules.addInput(2, ON, 0, 0, I2R_Target::local(1, ON));
  rules.addInput(2, OFF, 0, 0, I2R_Target::local(1, OFF));

  Serial.println("입력 규칙 시작: IN1 → 3초 뒤 OUT2 4초, IN2 켜짐/꺼짐 → OUT1 켜짐/꺼짐");
  for (uint8_t in = 1; in <= plc.inputCount(); in++) {
    I2R_InputRule r;
    for (uint8_t k = 0; rules.inputAt(in, k, r); k++) {
      Serial.printf("  규칙 %u: IN%u %s → %u초 뒤 OUT%u %s, 동작 %u초\n", r.si, r.in,
                    r.when ? "켜짐" : "꺼짐", (unsigned)r.delaySec, r.target.out,
                    r.target.on ? "켜짐" : "꺼짐", (unsigned)r.durSec);
    }
  }
}

void loop() {
  plc.update();
  rules.update();  // plc.update() 바로 뒤에
}
