// 원격 제어 PLC: 웹, 휴대폰, 시뮬레이터, 아마존 서버에서 출력과 규칙을 다룬다 (i2r-02, i2r-03, i2r-04)
//
// 이 두 줄(begin, update)만으로 아래가 모두 됩니다. protocol.md(i2r 프로토콜) 그대로입니다.
//   출력 켜고 끄기(so), 입력 규칙(bio), 시간표(sch), 센서 규칙과 보정(bs, i2r-03), 다른 보드 켜기
//   규칙은 보드 안에서 실행됩니다. 인터넷이나 서버가 끊겨도 계속 동작합니다.
//   규칙과 보정값은 보드에 저장되어 껐다 켜도 남습니다.
//
//   프로토콜: https://github.com/kdi6033/i2r-server/blob/main/protocol.md
//   시뮬레이터: https://github.com/kdi6033/i2r-server/tree/main/sim
//
// [필요한 라이브러리] I2R_PLC, I2R_IoT, PubSubClient, ArduinoJson (라이브러리 매니저에서)
// [보드 설정] ESP32 Dev Module, Flash Size 8MB, Partition Scheme "Huge APP" (블루투스가 들어가 기본 1.2MB 에는 안 들어갑니다)
//
// [준비] Wi-Fi와 서버는 USB로 si를 보내 넣습니다 (I2R_IoT의 tools\send-si.ps1, 시뮬레이터 화면의 USB 연결).
//   올린 뒤 시리얼 모니터(115200)를 열면 시뮬레이터를 켤 명령이 나옵니다.
//
// [블루투스] Wi-Fi 정보가 없으면(처음 올렸을 때, 또는 공장 초기화 버튼을 짧게 누른 뒤) "i2r-03-XXXX" 이름으로
//   블루투스 대기를 합니다 (ble.ino 탭). https://i2r.link/firmware 의 [설정만 다시 보내기 (블루투스)]로
//   SSID, 비밀번호를 보내면 저장하고 다시 시작합니다. (PC Chrome·Edge, 안드로이드 Chrome. 아이폰은 안 됨)
//
// [공장 초기화 버튼] 짧게 누르면 Wi-Fi만 지우고(블루투스 대기가 됩니다), 3초 이상 누르면 규칙과 보정까지 지웁니다.
//   누르는 동안 LED가 켜져 있고, 3초가 지나면 빠르게 깜박입니다. 손을 떼면 그때 지우고 다시 시작합니다.
//
// [LED] 계속 켜 있으면 접속 중, 1초에 한 번 깜박이면 Wi-Fi와 서버에 모두 접속됨, 빠르게 깜박이면 블루투스 대기.
//
// [주의]
// - 시험할 때는 릴레이에 아무것도 연결하지 않습니다 (시뮬레이터와 시험 스크립트가 출력을 켭니다).
// - loop()에서 plc.update(), rules.update()를 따로 부르지 않습니다. iot.update()가 모두 부릅니다.
// - 그룹과 MAC을 아는 사람은 이 보드에 명령을 보낼 수 있습니다. 공개된 곳에 적지 않습니다.
// - i2r-02, i2r-04 입력은 무전압 접점입니다. 입력 단자에 전압을 넣지 않습니다.

#include <I2R_PLC_IoT.h>

I2R_PLC plc(I2R_03);  // 내 보드에 맞게 I2R_02, I2R_04로 바꾸세요
I2R_Rules rules(plc);
I2R_PLC_IoT iot(plc, rules);

void bleSetup(const char *board, const String &mac);  // ble.ino
void bleLoop();
bool bleActive();

// ble.ino 가 블루투스로 받은 {"c":"si",..} 를 넘긴다. USB 로 받은 것과 똑같이 저장하고 다시 시작한다.
// (I2R_Net 은 USB 에서 온 si 만 받는다. 블루투스는 Wi-Fi 정보가 없을 때만 켜지고 가까이에서만 닿으므로 USB 와 같이 본다)
void applySi(const String &text) { iot.net().inject(text.c_str(), I2R_FROM_USB); }

// 공장 초기화 버튼 (plc.button(): i2r-04 GPIO36, i2r-02/03 GPIO34, 누르면 LOW)
//   짧게: Wi-Fi 설정(NVS "i2riot")만 지운다. 3초 이상: 규칙과 보정(NVS "i2r_rules")까지 지운다.
void checkFactoryReset() {
  if (!plc.button()) return;
  unsigned long t0 = millis();
  plc.led(true);  // 누르는 동안 켜 둔다
  while (plc.button()) {
    unsigned long now = millis() - t0;
    if (now >= 3000) plc.led((now / 100) % 2 == 0);  // 3초가 지나면 빠르게 깜박여 "길게"를 알린다
    delay(10);
  }
  unsigned long held = millis() - t0;
  if (held < 100) return;  // 잡음
  plc.led(true);
  Preferences p;
  if (held >= 3000) {
    Serial.println("[초기화] 3초 이상: 규칙과 보정까지 지웁니다");
    p.begin("i2r_rules", false);
    p.clear();
    p.end();
  }
  p.begin("i2riot", false);
  p.clear();
  p.end();
  Serial.println("[초기화] Wi-Fi 설정을 지웠습니다. 다시 시작하면 블루투스로 Wi-Fi 를 기다립니다.");
  Serial.flush();
  delay(1000);
  ESP.restart();
}

// 블루투스로 기다리는 동안 LED 를 빠르게(0.2초) 깜박인다
void bleLed() {
  static unsigned long at = 0;
  static bool on = true;
  if (!bleActive() || millis() - at < 100) return;
  at = millis();
  plc.led(on = !on);
}

// 서버에 접속될 때마다: 시뮬레이터 켜는 명령을 알려 준다
void onConnected() {
  I2R_Net &net = iot.net();
  Serial.println();
  Serial.println("[PLC_IoT] 서버 접속됨. 시뮬레이터를 이렇게 켜세요:");
  Serial.printf("  python sim.py --server %s", net.broker().c_str());
  if (net.port() != 1883) Serial.printf(" --port %u", net.port());
  Serial.printf(" --group %s\n", net.group().c_str());
  Serial.printf("  제어 화면 보드 목록에서 %s 를 고르세요.\n\n", net.mac().c_str());
}

void setup() {
  iot.begin();
  iot.link().onConnect(onConnected);
  if (!iot.net().configured()) {
    bleSetup(plc.type(), iot.net().mac());  // Wi-Fi 정보가 없으면 블루투스로 기다린다 (USB 로 넣어도 된다)
    if (bleActive()) iot.setLed(false);     // LED 는 bleLed() 가 깜박인다
  }
}

void loop() {
  iot.update();
  bleLoop();            // 블루투스로 받은 Wi-Fi 정보
  bleLed();
  checkFactoryReset();  // 공장 초기화 버튼
}
