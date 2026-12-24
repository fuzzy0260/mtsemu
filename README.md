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

## 명령줄로 쓰기
Windows, Visual Studio(C++), Git Bash, Python 3이 필요합니다. Visual Studio 위치가 다르면 `core/build.bat`과 `win/build.bat`의 `VCVARS`를 고칩니다.

    sh tools/b.sh                       # 빌드
    sh tools/mkprov.sh                  # 설정 파일을 담은 카드 이미지 만들기
    sh tools/provision.sh firmware/mts250a/250a/MTS250A_MOF_56MB.bin run/mof.bin    # 쓰기 파티션 만들기
    FW=run/mof.bin sh tools/r.sh 110 -c firmware/mts250a/250a/cfc_250a_181116.bin -t 40 -S 6.5 -s run/shot- -K 34.5:6

마지막 명령은 전원을 켜고 34.5초에 내비 버튼을 눌러 지도까지 간 화면을 `run/`에 저장합니다. PC에서 20초쯤 걸립니다.
모든 옵션과 알아낸 하드웨어 정보는 [NOTES.md](NOTES.md)에 있습니다.

## 구성
- `core/` : 에뮬레이터(C). `sh4.c` CPU, `mach.c` 보드, `coral.c` 그래픽, `dev.c` 카드·소리·터치·마이컴
- `win/` : Windows 창 프로그램(C++)
- `tools/` : 빌드, 실행, 플래시 준비, 분석 도구
