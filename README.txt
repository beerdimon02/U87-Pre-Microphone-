Cream 87 Preamp - วิธี build

ต้องมี: CMake 3.22+, Git และ
  Windows: Visual Studio 2022 (Desktop development with C++)
  macOS:   Xcode

เปิด Terminal ในโฟลเดอร์นี้ แล้วรัน:
  cmake -B build
  cmake --build build --config Release

ไฟล์ปลั๊กอินอยู่ที่ build/Cream87_artefacts/Release/VST3/
คัดลอกทั้งโฟลเดอร์ "Cream 87 Preamp.vst3" ไปที่
  Windows: C:\Program Files\Common Files\VST3
  macOS:   /Library/Audio/Plug-Ins/VST3
แล้วสั่ง rescan ใน DAW
