#!/usr/bin/env bash
# 開車頁連線層的電腦測試。把專案標頭複製到暫存資料夾，才會用到假的 Amb82Direct.h 與 CommandProcessor.h。
set -euo pipefail
cd "$(dirname "$0")/.."
tmp=$(mktemp -d); trap 'rm -rf "$tmp"' EXIT
cp src/PhoneDrive.h src/PhoneDriveSocket.h src/PhoneDrivePage.h src/DriveRelay.h tests/phone_drive_mocks/*.h "$tmp"
g++ -std=c++11 -Wall -Wextra -Werror -fsanitize=undefined,address -I"$tmp" tests/phone_drive_socket.cpp -o "$tmp/test" -pthread
"$tmp/test"
