#!/bin/sh
# build from Git Bash
cd "$(dirname "$0")/../core" && cmd //c '.\build.bat' 2>&1 | iconv -f cp949 -t utf-8 | grep -v '^[a-z0-9_]*\.c$' | tail -${1:-15}
