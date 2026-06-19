@echo off
set PATH=\FREEDOS\BIN
echo rampage-jit on 86Box NEAT-286 + AST RAMpage > RESULT.TXT
echo. >> RESULT.TXT
echo [ckdetect - chipset id] >> RESULT.TXT
ckdetect.exe >> RESULT.TXT
echo [mmprobe - manager view] >> RESULT.TXT
mmprobe.exe >> RESULT.TXT
echo [umascan - real UMA classify] >> RESULT.TXT
umascan.exe >> RESULT.TXT
echo [umafill - scan+shadow+verify] >> RESULT.TXT
umafill.exe >> RESULT.TXT
echo [test - JIT golden vectors] >> RESULT.TXT
test.exe >> RESULT.TXT
echo [provtest - provider seam] >> RESULT.TXT
provtest.exe >> RESULT.TXT
echo --- DONE --- >> RESULT.TXT
copy RESULT.TXT COM1
fdapm poweroff
