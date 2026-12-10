@echo off
REM Build the OfficeWare Hub on Windows (run from this folder in cmd)
REM Needs: MinGW g++ (MSYS2 UCRT64)
REM
REM MinGW example (MSYS2 UCRT64):
REM   g++ -std=c++20 -O2 -DNDEBUG -municode -mwindows -static -static-libgcc -static-libstdc++ -o OfficeWare.exe hub.cpp -lgdi32 -luser32 -lshell32 -lurlmon
REM
REM Then run: OfficeWare.exe
REM The Hub looks for the four .ico files in the same folder, and for
REM Writer at Writer\OfficeWareWriter.exe (or OfficeWareWriter.exe
REM next to it). It reads writer-version.txt from the same folder.
