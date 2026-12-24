#!/bin/sh
# build the Windows program from Git Bash
cd "$(dirname "$0")/../win" && cmd //c '.\build.bat' 2>&1 | iconv -f cp949 -t utf-8 | grep -v '^[a-z0-9_]*\.c[p]*$' | tail -${1:-30}
