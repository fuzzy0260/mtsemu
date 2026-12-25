# mtsemu — LG MTS-250A(모젠) 에뮬레이터

LG의 차량용 텔레매틱스 내비게이션 MTS-250A(Renesas **SH7760**, QNX 6, 400×234 화면)를 소프트웨어로 실행하는 프로젝트입니다.
원래 펌웨어를 패치하지 않고 부트로더부터 실행합니다.

> LG 펌웨어와 지도 데이터는 저장소에 들어 있지 않습니다. 각자 가진 업데이트 자료를 [firmware/](firmware/README.md)에 넣어야 합니다.

## 동작하는 것
- 부트로더, QNX, 앱 전체 부팅
- 라디오 화면, 내비게이션 지도, 목적지·정보관리·환경설정 메뉴
- GPS: 기본 위치는 양재동이고 위도·경도를 직접 넣을 수 있음. 서버 없이 기기 자체 경로 탐색과 길안내(교차로 그림, 음성, 이탈 시 재탐색), 경로추적
- 터치와 앞면 버튼, 플래시 쓰기, 지도 카드 읽기

- Windows 창 프로그램: 마우스 터치, 앞면 버튼, 소리, 이어하기, QNX 콘솔
- 안드로이드 앱: 폰 GPS로 실제 운행 중 길안내 시험(터치·앞면 버튼·소리)

## 아직 안 되는 것
- 통신 모뎀, DVD, 라디오 소리, 차량 신호
- WES 이미지 2종은 "지도 로딩 중" 화면까지만 확인했습니다.
- MTS-150은 자료에 부트로더와 커널이 없어 지원하지 않습니다.

## Windows 창으로 쓰기

    sh tools/bw.sh        # win/build/mtsemu.exe

`firmware/`에 자료를 넣고 실행하면 됩니다. 처음 한 번은 쓰기 파티션을 만드느라 15초쯤 걸립니다.
기본 크기는 기기의 한 픽셀이 모니터의 한 픽셀인 1:1이고, 보기 메뉴에서 키울 수 있습니다.
화면은 마우스로 누르고, 버튼은 마우스나 숫자 키로 누릅니다. F12를 누르면 QNX 셸이 열립니다. 닫으면 상태가 저장됩니다.
위치 메뉴에서 위도와 경도를 넣으면 GPS가 그곳을 알려 줍니다. 넣은 값은 `run/gps.txt`에 남습니다.
방향키로 운전합니다: ↑ ↓ 속도, ← → 방향, 스페이스 멈춤. 도로를 자동으로 따라가지는 않습니다.

## 안드로이드 앱으로 쓰기 (실제 운행 시험)
폰에서 돌리면서 폰의 GPS로 실제 길안내를 받아 볼 수 있습니다. 에뮬 코어는 Windows판과 같은 [core/session.cpp](core/session.cpp)를 씁니다.

빌드(안드로이드 SDK/NDK, JDK 17+ 필요):

    cd android
    gradle assembleDebug        # app/build/outputs/apk/debug/app-debug.apk

SDK 위치는 `android/local.properties`의 `sdk.dir`로 지정합니다. 처음 실행하면 **모든 파일 접근** 권한을 묻습니다(설정에서 mtsemu 허용). 그다음 아래 공개 폴더에 펌웨어를 복사합니다:

    /내장저장소/mtsemu/firmware/mts250a/...   (= /storage/emulated/0/mtsemu/...)

PC의 `firmware/mts250a` 폴더를 통째로 넣으면 됩니다(앱이 `mtsemu` 폴더를 미리 만들어 둡니다). 쓰기 파일은 `/내장저장소/mtsemu/run`에 생깁니다. 처음 부팅 때 쓰기 파티션을 만드느라 15초쯤 걸립니다.

- 화면은 도트 그대로(보간 없이) 전체 화면을 채웁니다.
- 손가락으로 화면을 누르면 터치, 아래 단추는 앞면 버튼(NAVI 등)입니다.
- 위치 권한을 허용하면 폰 GPS 좌표가 기기에 들어가, 달리는 동안 교차로 안내·음성·재탐색이 나옵니다. 권한이 없거나 신호가 없으면 기본 위치(양재동)에 머뭅니다.
- 화면을 꺼도 포그라운드 서비스로 계속 돌아갑니다(주행 중 안내 유지). 메뉴에서 전원 다시 켜기·시동·저장·종료를 할 수 있습니다.

## 명령줄로 쓰기
Windows, Visual Studio(C++), Git Bash, Python 3이 필요합니다. Visual Studio 위치가 다르면 `core/build.bat`과 `win/build.bat`의 `VCVARS`를 고칩니다.

    sh tools/b.sh                       # 빌드
    sh tools/mkprov.sh                  # 설정 파일을 담은 카드 이미지 만들기
    sh tools/provision.sh firmware/mts250a/250a/MTS250A_MOF_56MB.bin run/mof.bin    # 쓰기 파티션 만들기
    FW=run/mof.bin sh tools/r.sh 110 -c firmware/mts250a/250a/cfc_250a_181116.bin -t 40 -S 6.5 -s run/shot- -K 34.5:6

마지막 명령은 전원을 켜고 34.5초에 내비 버튼을 눌러 지도까지 간 화면을 `run/`에 저장합니다. PC에서 20초쯤 걸립니다.
모든 옵션과 알아낸 하드웨어 정보는 [NOTES.md](NOTES.md)에 있습니다.

## 구성
- `core/` : 에뮬레이터(C). `sh4.c` CPU, `mach.c` 보드, `coral.c` 그래픽, `dev.c` 카드·소리·터치·마이컴·GPS. `session.cpp` 부팅·provision·스냅샷·입력을 묶은 공용 계층(Windows·안드로이드 공용)
- `win/` : Windows 창 프로그램(C++)
- `android/` : 안드로이드 앱. `cpp/mtsjni.cpp` 네이티브 스레드·소리·JNI, `java/.../` 화면·버튼·GPS 포그라운드 서비스
- `tools/` : 빌드, 실행, 플래시 준비, 분석 도구
