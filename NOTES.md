# MTS-250A 에뮬레이터 메모

순정 펌웨어를 패치 없이 부트로더부터 실행한다(SH7760 + QNX 6 + Photon). 원본은 `firmware/`에 있고 바꾸지 않는다.

## 빌드와 실행 (Git Bash)
    sh tools/b.sh 20                                         # MSVC 빌드 -> core/build/mts250.exe
    C=firmware/mts250a/250a/cfc_250a_181116.bin
    FW=run/mof.bin sh tools/r.sh 110 -c $C -t 40 -S 6.5 -s /tmp/f- -K 34.5:6     # 전원 -> 지도 (PC에서 약 20초)
    FW=run/mof.bin sh tools/r.sh 60 -l run/map.snap -c $C -t 46 -S 1 -s /tmp/m- -p 41:88,215   # 지도 상태에서 이어서 메뉴 누르기
`tools/r.sh`의 첫 인자는 PC 기준 제한 시간(초). 이 시간에 걸려 끊기면 스냅샷(-w)은 저장되지 않는다.

| 옵션 | 뜻 (시각은 모두 전원을 켠 뒤의 초) |
|---|---|
| -t 초 | 끝낼 시각 |
| -c 파일 | CF 카드 이미지(읽기 전용, 쓰기는 메모리에만) |
| -K 초:번호 | 앞면 버튼 0.4초. 0 축소, 1 FM/AM, 2 DVD, 3 확대, 4 콜센터, 5 음성통화, 6 내비(TBT), 7 인터넷, 8 정보, 9 TV |
| -K 초:번호:길이 | 위와 같고 누르는 시간(초)을 정함 |
| -i 0/1 | 발전기(시동) 신호. 기본 1 |
| -g 위도,경도[,방향[,km/h]] | GPS 위치(WGS84 도). 속도를 주면 그 방향으로 곧게 달린다. 앞에 `초:`를 붙이면 그때 옮김. `off`는 위성 수신 없음 |
| -T 파일 | "16진주소 이름" 줄로 적은 코드 주소가 몇 번 실행됐는지 주소 공간별로 셈 |
| -p 초:x,y | 터치 0.3초 (400x234 좌표) |
| -k 초:글자\n | 디버그 콘솔 입력 |
| -u 초:명령,번호,값 | 마이컴이 보내는 프레임(16진) |
| -S 간격 -s 접두 | 화면 BMP 연속 저장 (-S 없이 -s 파일은 끝날 때 한 장) |
| -a 파일.wav | 소리 녹음 |
| -w / -l 파일 | 스냅샷 저장 / 불러오기. 상태 구조(coral_snap 등)를 바꾸면 옛 스냅샷은 못 쓴다 |
| -o 파일 | 플래시 내용 저장 |
로그: 환경변수 PROG=1, LOGMCU=1, LOGDEV=n, LOGCORAL=n(음수면 표시목록 원시값), LOGMODE=1.

## Windows 창 (win/)
- `sh tools/bw.sh` -> `win/build/mtsemu.exe`. 실행 파일 위쪽 폴더에서 `firmware/mts250a`를 찾고 `run/`에 쓴다.
- `run/mof.bin`이 없으면 provision.sh와 같은 일을 스스로 한다(약 15초). 만든 플래시는 스크립트 결과와 바이트까지 같다.
- 닫으면 `run/window.snap`에 상태를 저장하고 다음에 이어서 시작한다. 지우면 `run/mof.bin`으로 새로 부팅.
- player.cpp = 에뮬 스레드·소리·저장(얇은 플랫폼 계층), main.cpp = 창·메뉴·콘솔, card.h = mkcard.py의 C++판(core/).
- 부팅·provision·스냅샷·입력·GPS는 `core/session.cpp`(Session)로 빼서 안드로이드와 공용. player.cpp는 Session을 호출만 한다.

## 안드로이드 (android/)
- 시스템 gradle로 빌드: `cd android && gradle assembleDebug`. 필요: SDK(android-35), NDK 28.2.13676358, JDK 17+. SDK 위치는 `android/local.properties`.
- `app/src/main/cpp/mtsjni.cpp` = 네이티브 스레드·페이싱·AAudio 소리·JNI. 코어 C 파일 + `core/session.cpp`를 ndk-build(Android.mk)로 같이 컴파일. `Application.mk`에 `APP_STL := c++_static`(session.cpp가 std::filesystem 사용).
- 자바: `MainActivity`(화면+버튼 바+메뉴), `DeviceView`(400×234 프레임버퍼를 1:1 스케일로 그림, 터치 매핑), `PlayerService`(포그라운드+위치 업데이트+웨이크락), `Native`(JNI 선언), `Setup`(펌웨어 경로·존재 확인).
- 펌웨어/쓰기 파일은 공개 폴더 `/storage/emulated/0/mtsemu/firmware/mts250a`, `.../run`(Android/data는 폰에서 접근 불가라). 읽기엔 `MANAGE_EXTERNAL_STORAGE`(모든 파일 접근) 필요 — MainActivity가 설정 화면으로 보냄(API<30은 WRITE_EXTERNAL_STORAGE 런타임). 앱이 `Setup.ensure()`로 폴더를 미리 만든다.
- 화면(DeviceView)은 도트 그대로(filterBitmap=false) 뷰 전체를 채움(FILL, 비율 무시). 앱 이름(app_name)·런처 라벨 = mtsemu.
- 폰 GPS는 절대 좌표라 코어의 추측항법을 끈다: `gps.feed=1`(Session::gpsFeed, dev.c gps_tick). 알터네이터 선이 없으니 `ignition(1)` 고정.
- MSVC 전용 `_fseeki64/_ftelli64`는 dev.c에서 `FSEEK64/FTELL64` 매크로로 분기(비 Windows는 `fseeko64/ftello64`).
- 빌드는 arm64-v8a·armeabi-v7a·x86_64(에뮬레이터용). 코어 로직은 Windows(동일 session.cpp)에서 provision→지도·주행까지 검증함. 실기기 운행 시험은 사용자 몫.

## QNX 셸과 숨은 화면
- 시리얼 콘솔(SCIF1)에 ksh가 떠 있다. 창에서는 F12, 명령줄에서는 -k.
- `/tg/bin/vulcan &` = 서비스 모드, `calib_tg` = 터치 보정. 지도 상태에서 정보·인터넷 버튼을 8~14초 누르고 있는 것으로는 열리지 않았다.

## 플래시
- `run/mof.bin`: MOF 이미지에 공장에서 만드는 쓰기 파티션(/var/data, /var/backup)을 펌웨어 자체 flashctl·cp로 만든 것. `tools/provision.sh`.
- `run/dbg.bin`: 위와 같고 tg_script에서 `kronos -d`, `deucalion -v -d`로 상세 로그만 켠 것.

## 하드웨어에서 알아낸 것
- 외부 인터럽트: 0x13800000/4 마스크(1=막음), IRQ n -> INTEVT 0x200+0x20n. Coral 0x820, 터치 0x840.
- 앞면 버튼: 0x13400000 하위 10비트, 눌리면 0. 0으로 읽히면 모든 키가 눌린 것으로 보인다.
- 발전기 신호: 0xfe400048 비트 1 (1=도는 중). 0이면 kronos가 "배터리 방전 주의"를 띄운다.
- 소리 DMA(0xfe3c0050 ACR): 비트 0 시작, 비트 1 정지 요청, 비트 2 반복. 정지를 무시하면 버퍼 밖 메모리가 잡음으로 나온다. 표본율은 코덱 0x2c.
- 유휴: 커널 유휴 스레드가 88044cfc의 trapa 2를 돈다. 여기서 다음 사건까지 건너뛴다.
- 마이컴: SCIF0 38400, 5바이트 프레임 [머리, 명령, 번호, 값, 앞 4바이트 합]. 기기->마이컴 f5, 마이컴->기기 fa.
  - 부팅 때 f5 23 00 00(왜 켜졌나) -> fa 23 01 00(정상 시작). 05로 답하면 전원을 끈다.
  - fa 21 2e 00 = 전원 키 켜짐. 이것이 없으면 kronos가 "동의함"을 거절한다(power_onkey_0).
  - 그 밖의 fa 21 nn 이벤트 번호는 deucalion의 0x8041a40 표(1부터).
- I2C0 0xfe140000: 7비트 주소 0x25 하나만 쓰임(정체 미확인, 단순 메모리로 응답).
- Coral: L0 = Photon 화면(투명색 0x3ff, 레지스터 0xbc 비트31=검정 불투명), L2 = 지도, L4 = 부팅 그림.
  지도는 21 12(다각형), e1 15(굵은 선 스트립), 30(꼭짓점, GMDR0=0x60이면 16:16 정수), ce(색), 0f 44(투명 복사: MDR4 비트1, 색 0x280)로 그린다.

## GPS 수신기와 길안내
- SCIF2(/dev/ser3) 115200. NMEA가 아니라 LG 고유 문장 `$LGGDR`(위치)과 `$LGGSV`(위성)를 1초마다 보낸다. `$`와 체크섬 사이를 모두 XOR한 16진 두 글자 + CR LF. 필드 순서는 `core/dev.c`의 gps_tick.
- 좌표는 WGS84 도 x 10^7. 위도 30~40, 경도 120~140 밖은 tg_position이 버린다. 날짜는 일일월월년년년년, 시각은 기기가 그대로 표시하므로 한국 시각을 보낸다.
- 기본 위치: hercules가 저장된 위치(/var/data/hercules/env/mmpos)가 없을 때 쓰는 상수, 베셀 37.4617309, 127.0448989(현대기아차 본사). WGS84로 37.4645265, 127.0427813.
- 경로 탐색은 기기 안의 librp가 한다. 모젠 센터 탐색은 옵션 화면의 별도 선택지다. 수신기가 아예 없으면 출발지가 (0,0)이라 "탐색 중"에서 멈춘다.
- `off`에서도 모듈이 마지막 좌표를 계속 보내므로 탐색은 된다. "Critical Positioning Error ... data_flag = 1"은 수신 여부와 관계없이 나오며 원인은 확인하지 못했다.
- 회전 안내는 차가 움직여야 나온다. `-g 74:37.46507,127.04270,45,36`처럼 달리게 하면 교차로 그림·남은 거리·음성이 나오고, 경로를 벗어나면 재탐색한다. 속도 필드 단위는 0.1 m/s.
- 경로정보 > 경로추적: 경로를 따라 커서가 움직인다.
- 모의주행: 출발지를 사용자가 지정하면(FN_GUI_IsCurrentPosUserInput) 경로정보의 "길안내시작" 자리에 "모의주행 시작"이 나온다(코드로 확인). 출발지를 지정하는 화면은 아직 못 찾았다.

## 지도에 건물 면이 없는 이유
실물 사진(양재, 100m)에는 건물·부지가 색 면으로 나오지만 여기서는 선만 나온다. 그리기 누락이 아니라 지도 데이터 차이다.
- `Korea_LG.hafp`(2018-11-06)의 타일 17,002개를 모두 세면 면 항목은 물(1061, 1063)과 행정구역(1093)이 거의 전부이고 건물 면은 없다. 양재 타일의 배경 1,197개도 대부분 선(a013)이다.
- nereus는 타일의 항목을 빠짐없이 읽으며, 축소하면 한강·양재천은 면으로 채워진다.

## 아직 없는 것
- CDMA 모뎀(USB), DVD 덱, 라디오 소리, 차량 CAN/K-line.
- 선 안티에일리어싱·점선, 알파 블렌딩, 3D 변환(지금까지 본 화면은 단위 행렬만 사용).
- WES 이미지 2종은 원본 그대로(쓰기 파티션 없이) 40초까지 돌려 "지도 로딩 중"까지만 확인.
