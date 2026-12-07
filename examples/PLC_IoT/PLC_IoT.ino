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
//
// [준비] Wi-Fi와 서버는 USB로 si를 보내 넣습니다 (I2R_IoT의 tools\send-si.ps1, 시뮬레이터 화면의 USB 연결).
//   올린 뒤 시리얼 모니터(115200)를 열면 시뮬레이터를 켤 명령이 나옵니다.
//
// [LED] 계속 켜 있으면 접속 중, 1초에 한 번 깜박이면 Wi-Fi와 서버에 모두 접속됨.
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
}

void loop() {
  iot.update();
}
