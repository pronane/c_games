COMPLETE AUDIO CAPTURE + SCREEN RECORDER BUNDLE

Contents:
- AudioCapture/: Audio Capture Studio desktop source, tests, Windows installer build files, Android source, and the debug-signed Android APK.
- screen-recorder/: a standalone Windows/Linux desktop recorder. It captures browser tabs, application windows, or screens through the browser's native capture picker, supports drag-to-select area cropping, and records supported tab/system audio to WebM. It includes a Python UI, source, tests, and Windows/Linux PyInstaller build scripts.

Screen Recorder:
See screen-recorder/README.md for Python/Tkinter/browser requirements, run instructions, audio limitations, packaging, and tests. The packaged app still requires a supported browser; capture permissions and audio-sharing options are provided by the browser and operating system.

Windows installer:
Run AudioCapture/build_windows.bat on Windows with Python 3 installed. Install Inno Setup 6 to have the script create dist/AudioCaptureStudio-Setup.exe. The installer itself is not prebuilt in this Linux-produced archive.

Android APK:
Install AudioCapture/AudioCapture-Mobile-debug.apk on Android 10 or later for testing/sideloading. Android will prompt for playback capture. Some source apps disallow capture; this app does not bypass those restrictions.

Android source is in AudioCapture/android-app/. Build with Android Studio or ./gradlew assembleDebug (Java 17 and Android SDK Platform 35 required).
