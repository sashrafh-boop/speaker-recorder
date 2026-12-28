#!/bin/sh
# ज़रूरत: mingw-w64, miniaudio 0.11.22 (MA=फ़ोल्डर), LAME 3.100 का static build (LAME=फ़ोल्डर)
set -e
x86_64-w64-mingw32-windres app.rc app.o
x86_64-w64-mingw32-gcc -O2 -Wall -municode -mwindows -static -s -I"$MA" -I"$LAME/include" recorder.c app.o "$LAME/libmp3lame/.libs/libmp3lame.a" -o SpeakerRecorder.exe -lcomctl32 -lshell32 -lole32 -luuid -lgdi32 -ladvapi32
rm app.o
