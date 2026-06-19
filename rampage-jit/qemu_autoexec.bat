@echo off
set PATH=\FREEDOS\BIN
echo rampage-jit on FreeDOS / QEMU > RESULT.TXT
echo. >> RESULT.TXT
echo [test.exe - JIT golden vectors] >> RESULT.TXT
test.exe >> RESULT.TXT
echo [provtest.exe - provider seam] >> RESULT.TXT
provtest.exe >> RESULT.TXT
echo [umascan.exe - real UMA classify] >> RESULT.TXT
umascan.exe >> RESULT.TXT
echo [ckdetect.exe] >> RESULT.TXT
ckdetect.exe >> RESULT.TXT
echo [mmprobe.exe] >> RESULT.TXT
mmprobe.exe >> RESULT.TXT
echo [mmtsr.com - resident install] >> RESULT.TXT
mmtsr.com >> RESULT.TXT
echo --- DONE --- >> RESULT.TXT
fdapm poweroff
