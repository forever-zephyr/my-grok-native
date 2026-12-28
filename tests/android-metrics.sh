#!/bin/bash
set -euo pipefail
app=dev.mygrok.nativeapp
adb shell am force-stop "$app"
adb shell am start -W -n "$app/.MainActivity" | tee "$RUNNER_TEMP/startup.txt"
grep -q 'Status: ok' "$RUNNER_TEMP/startup.txt"
sleep 2
adb shell dumpsys meminfo "$app" > "$RUNNER_TEMP/memory.txt"
{
  echo "Android x86_64 emulator (debug)"
  grep 'TotalTime:' "$RUNNER_TEMP/startup.txt"
  grep 'TOTAL PSS:' "$RUNNER_TEMP/memory.txt"
} | tee -a "$GITHUB_STEP_SUMMARY"
adb shell am force-stop "$app"
